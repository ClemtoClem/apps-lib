// Définitions de mute/core/world.hpp : construction, boucle, règles de mission et vues.
#include "mute/core/world.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "world_impl.hpp"

namespace mute {

namespace {

constexpr float kEvacuationSeconds = 6.f;
constexpr float kFarStart = 35.f;	 ///< chemin souhaité entre les robots et les créatures déjà là (m)
constexpr float kEventRepeat = 0.4f; ///< durée pendant laquelle un évènement est répété aux clients (s)

} // namespace

// ── Construction ─────────────────────────────────────────────────────────────

void MissionSimulation::Impl::Build(LevelData built) {
	level = std::move(built);
	++revision;
	ecs.Clear();
	physics = physics::World();
	players.clear();
	items.clear();
	monsters.clear();
	departed.clear();
	noises.clear();
	inputTrail.clear();
	moved.clear();
	wheelchairs.clear();
	events.clear();
	recent.clear();
	result = {};
	accumulator = clock = 0.f;
	nextNoise = 100000;
	nextMonster = 1;
	eventSerial = lastSerial = 0;
	stocked = false;
	nextTool = kFirstTool;
	dice = Dice(uint64_t(setup.seed) * 77u + 5u);
	mission.campaignLevel = setup.campaignLevel;
	mission.lunarPhase = LunarPhaseFor(setup.campaignLevel);
	rules = setup.ActiveRules();
	rules.Campaign(setup.campaignLevel, mission.lunarPhase);
	for (size_t i = 0; i < kSpecies; ++i)
		tuned[i] = rules.Tuned(Species(i));
	director.Reset(rules, int(level.rooms.size()));

	audio::AcousticConfig config;
	config.occlusionRays = 3;
	config.ambientFloorDb = 20.f;
	field = audio::AcousticField(config);
	field.SetWorld(&physics);
	field.SetSurfaceLoss(kWallUser, 16.f);
	field.SetSurfaceLoss(kFloorUser, 30.f); // un étage isole mieux qu'une cloison
	field.SetSurfaceLoss(kPropUser, 5.f);
	BuildObstacles();
	BuildContainers();
	InitSpecial();
	for (size_t i = 0; i < level.props.size(); ++i)
		if (level.props[i].kind == PropKind::Wheelchair)
			wheelchairs[uint16_t(i)] = {};
	BuildSystems();
	RefreshBars();
	for (const LootSpawn &spawn : level.loots)
		SpawnItem(spawn);
	PlaceCart();
	// Objectif de campagne : 80 % des objets générés, répartis sur plusieurs manches.
	int objects = 0;
	uint64_t totalValue = 0;
	for (const LootSpawn &l : level.loots) {
		const ItemDefinition &def = ItemDef(l.kind);
		if (def.baseValue > 0) {
			++objects;
			totalValue += def.baseValue;
		}
	}
	mission.round = 1;
	mission.totalObjects = uint32_t(objects);
	mission.requiredObjects = uint32_t((objects * 4 + 4) / 5); // plafond de 80 %
	campaignObjective = setup.quota == 0 && objects >= 20;
	if (campaignObjective) {
		mission.rounds = uint8_t(std::min<int>(MissionRounds(setup), std::max(1, objects)));
		mission.quota = uint32_t(std::ceil(double(totalValue) * 0.68 * double(CampaignEconomicFactor(setup.campaignLevel))));
		mission.quota = std::max<uint32_t>(1, std::min<uint32_t>(mission.quota, uint32_t(std::max<uint64_t>(1, totalValue))));
		RefreshRoundTargets();
	} else {
		mission.rounds = 1;
		mission.roundTarget = 0;
		mission.roundValueTarget = 0;
	}
	radarPending = false;
	InitExploration();
	for (size_t i = 0; i < level.machines.size(); ++i) {
		const MachineSpawn &m = level.machines[i];
		audio::AcousticSource s;
		s.id = uint32_t(1 + i);
		s.position = m.position;
		s.levelDb = m.levelDb;
		s.kind = m.kind;
		s.lowPassHz = m.lowPassHz;
		s.maxDistance = 26.f;
		field.SetSource(s);
	}
}

// ── Sons et évènements ───────────────────────────────────────────────────────

SimEvent &MissionSimulation::Impl::Emit(SimEvent::Type type, const FVector3 &at, float intensity) {
	SimEvent ev;
	ev.type = type;
	ev.position = at;
	ev.intensity = intensity;
	ev.serial = ++eventSerial;
	events.push_back(ev);
	return events.back();
}

void MissionSimulation::Impl::MakeNoise(audio::NoiseSourceKind kind, const FVector3 &at, float db, float seconds, float lowPass, uint16_t player) {
	audio::AcousticSource s;
	s.id = nextNoise++;
	s.position = at;
	s.levelDb = std::clamp(db, 15.f, 108.f);
	s.kind = kind;
	s.lowPassHz = lowPass;
	s.maxDistance = db > 90.f ? 90.f : 45.f;
	field.SetSource(s);
	noises.push_back({s.id, std::max(seconds, 0.2f), player});
	if (PlayerC *p = Of<PlayerC>(players, player)) {
		p->ownNoise = std::max(p->ownNoise, s.levelDb);
		if (s.levelDb >= 60.f) {
			++p->tally.noises;
			++mission.noiseEvents;
		}
	}
}

void MissionSimulation::Impl::UpdateSources(float dt) {
	std::erase_if(noises, [&](Noise &n) {
		if (n.source >= 100000) {
			n.left -= dt;
			if (n.left > 0.f)
				return false;
			field.RemoveSource(n.source);
		}
		return true; // les voix sont reconstruites ci-dessous
	});
	Each<PlayerC>(players, [&](uint16_t id, TransformC &t, physics::Body &, PlayerC &p) {
		const uint32_t source = 1000u + id;
		p.ownNoise = std::max(0.f, p.ownNoise - 26.f * dt);
		if (!p.voice || p.voiceDb < -62.f) {
			field.RemoveSource(source);
			return;
		}
		audio::AcousticSource s;
		s.id = source;
		s.position = t.position + FVector3{0.f, EyeHeight(p), 0.f}; // dans un meuble, ses parois l'étouffent un peu
		s.levelDb = std::clamp(52.f + (p.voiceDb + 45.f) * 0.8f, 40.f, 80.f); // chuchoter reste possible
		s.kind = audio::NoiseSourceKind::Voice;
		s.lowPassHz = 6500.f;
		s.maxDistance = 45.f;
		field.SetSource(s);
		p.ownNoise = std::max(p.ownNoise, s.levelDb);
		noises.push_back({source, 0.f, id});
	});
}

// ── Boucle ───────────────────────────────────────────────────────────────────

void MissionSimulation::Impl::StepFixed(float dt) {
	clock += dt;
	if (mission.phase == net::kPhaseTransit) {
		mission.evacuation = std::min(1.f, mission.evacuation + dt / kTransitSeconds);
		if (mission.evacuation >= 1.f && !Client()) // un client attend l'ordre de l'hôte
			Deploy();
		return;
	}
	const FVector3 gravity{0.f, -kGravity, 0.f};
	if (Client()) {
		// Le client ne fait bouger que son robot ; le reste vient de l'hôte.
		UpdateSources(dt);
		if (PlayerC *p = Of<PlayerC>(players, localPlayer); p && Active()) {
			MovePlayer(localPlayer, *Of<TransformC>(players, localPlayer), *BodyOf(players, localPlayer), *p, dt);
			UpdateRotation(localPlayer, dt);
			UpdateSystems(dt);
			physics.Step(dt, gravity);
			SyncPlayers();
		}
		CarryRiders();
		CarryTools();
		UpdateContainers(dt);
		UpdateWheelchairs(dt);
		if (platform.clock >= 0.f)
			platform.clock += dt;
		// L'avancement d'une remise en service se déduit de la position : il ne voyage pas.
		Each<PlayerC>(players, [&](uint16_t, TransformC &t, physics::Body &, PlayerC &p) { p.repair = p.health <= 0.f && level.InExtraction(t.position, 0.3f) ? std::min(0.99f, p.repair + dt / kRepairSeconds) : 0.f; });
		return;
	}
	if (!Active() || players.empty()) // un serveur dédié attend son premier joueur
		return;
	mission.elapsedSeconds += dt;
	UpdateSources(dt);
	Each<PlayerC>(players, [&](uint16_t id, TransformC &t, physics::Body &body, PlayerC &p) { MovePlayer(id, t, body, p, dt); });
	Each<PlayerC>(players, [&](uint16_t id, TransformC &, physics::Body &, PlayerC &) { UpdateRotation(id, dt); });
	UpdateItemSleep(dt);
	Reboot(dt);
	Interact(dt);
	CarryItems(dt);
	UpdateCart(dt);
	UpdateHauling(dt);
	UpdateDoors(dt);
	UpdateContainers(dt);
	UpdateSpecial(dt);
	if (directed)
		Direct(dt);
	UpdateMonsters(dt);
	UpdateSystems(dt);
	physics.Step(dt, gravity);
	SyncPlayers();
	CarryMates();
	Collide(dt);
	UpdateItems(dt);
	CarryTools();
	SettleFurniture(dt);
	SettleCart(dt);
	UpdateWheelchairs(dt);
	UpdateDevices(dt);
	UpdatePlatform(dt);
	Repair(dt);
	Each<PlayerC>(players, [&](uint16_t, TransformC &, physics::Body &, PlayerC &p) { p.before = p.input.flags; });
	UpdateMission(dt);
}

void MissionSimulation::Impl::UpdateMission(float dt) {
	if (!Active())
		return;
	UpdateExploration(dt);
	int standing = 0, ready = 0;
	Each<PlayerC>(players, [&](uint16_t, TransformC &t, physics::Body &, PlayerC &p) {
		if (p.health <= 0.f) {
			standing += p.reboot > 0.f || p.repair > 0.f;
			return;
		}
		++standing;
		const bool inside = level.InExtraction(t.position, 0.6f);
		ready += inside;
		if (inside && p.health < 60.f) // le camion répare ce qu'il peut
			p.health = std::min(60.f, p.health + 3.5f * dt);
	});
	mission.tension = director.Tension();
	if (standing == 0 || mission.elapsedSeconds >= mission.timeLimitSeconds) {
		Finish(false);
		return;
	}
	if (mission.phase == net::kPhaseDeployed) {
		if (campaignObjective) {
			if (mission.extractedItems >= mission.roundTarget && mission.collected >= mission.roundValueTarget)
				CompleteRound();
		} else if (mission.collected >= mission.quota) {
			mission.phase = net::kPhaseExtraction;
			// Le camion démarre : tout le bâtiment sait où il est.
			MakeNoise(audio::NoiseSourceKind::Alarm, level.extractionCenter + FVector3{0.f, 1.5f, 0.f}, 88.f, 4.f, 4000.f, 0);
			SimEvent &ev = Emit(SimEvent::Type::QuotaReached, level.extractionCenter, 88.f);
			ev.value = float(mission.quota);
		}
		return;
	}
	mission.evacuation = std::clamp(mission.evacuation + (ready == standing ? dt : -2.f * dt) / kEvacuationSeconds, 0.f, 1.f);
	if (mission.evacuation >= 1.f)
		Finish(true);
}
void MissionSimulation::Impl::Finish(bool success) {
	mission.phase = success ? net::kPhaseSuccess : net::kPhaseFailed;
	result = {};
	result.success = success ? 1 : 0;
	result.quota = mission.quota;
	result.collected = mission.collected;
	result.extractedItems = mission.extractedItems;
	result.brokenItems = mission.brokenItems;
	result.noiseEvents = mission.noiseEvents;
	result.elapsedSeconds = mission.elapsedSeconds;
	Each<PlayerC>(players, [&](uint16_t id, TransformC &, physics::Body &, PlayerC &p) {
		p.tally.id = id;
		p.tally.name = p.name;
		p.tally.alive = p.health > 0.f;
		result.players.push_back(p.tally);
	});
	for (const auto &[id, tally] : departed)
		if (!players.contains(id))
			result.players.push_back(tally);
	Emit(SimEvent::Type::MissionEnd, level.extractionCenter).detail = success ? 1 : 0;
}

void MissionSimulation::Impl::Smooth(float dt) {
	const float follow = Client() ? 1.f - std::exp(-dt * 14.f) : 1.f;
	const auto ease = [&](TransformC &t, float k) {
		const FVector3 gap = t.position - t.visual;
		t.visual = gap.Length() > 6.f ? t.position : t.visual + gap * k;
	};
	Each<PlayerC>(players, [&](uint16_t id, TransformC &t, physics::Body &, PlayerC &) { ease(t, id == localPlayer ? 1.f : follow); });
	Each<ItemC>(items, [&](uint16_t, TransformC &t, physics::Body &, ItemC &ic) { ease(t, ic.emerging > 0.f ? 1.f - std::exp(-dt * 12.f) : follow); });
	Each<MonsterC>(monsters, [&](uint16_t, TransformC &t, physics::Body &, MonsterC &) { ease(t, follow); });
	lift.visual += (lift.height - lift.visual) * follow;
	cart.visual += (cart.position - cart.visual) * (cart.position.Distance(cart.visual) > 6.f ? 1.f : follow);
	Each<PlayerC>(players, [&](uint16_t, TransformC &t, physics::Body &, PlayerC &p) {
		if (p.seat != 0)
			t.visual = SeatPoint(p.seat, cart.visual);
		else if (p.nook >= 0)
			t.visual = NookPoint(size_t(p.nook));
	});
	for (auto &[prop, m] : moved) {
		const PropSpawn &p = level.props[prop];
		m.visual += (p.position - m.visual) * (p.position.Distance(m.visual) > 3.f ? 1.f : follow);
		m.visualYaw = WrapAngle(m.visualYaw + WrapAngle(p.Yaw() - m.visualYaw) * (1.f - std::exp(-dt * 10.f)));
	}
}

// ── MissionSimulation ────────────────────────────────────────────────────────

MissionSimulation::MissionSimulation() : m_impl(std::make_unique<Impl>()) { Reset(BuiltinFacilityLevel(), {}, GameMode::Solo); }
MissionSimulation::~MissionSimulation() = default;

float MissionDurationSeconds(const MissionSetup &setup, int players) noexcept {
	const int size = std::clamp(int(setup.mapSize), 0, int(MapSize::Count) - 1);
	static constexpr float kMinutes[3] = {20.f, 40.f, 80.f};
	static constexpr float kSoloBonus[3] = {5.f, 10.f, 20.f};
	if (setup.difficulty == Difficulty::Custom)
		return setup.ActiveRules()[Rule::Minutes] * 60.f;
	if (setup.difficulty == Difficulty::Standard)
		return (kMinutes[size] + (players <= 1 ? kSoloBonus[size] : 0.f)) * 60.f;
	return setup.ActiveRules()[Rule::Minutes] * (kMinutes[size] / kMinutes[0]) * 60.f;
}

int MissionRounds(const MissionSetup &setup) noexcept {
	if (setup.rounds != 0)
		return std::clamp(int(setup.rounds), 5, 20);
	switch (setup.mapSize) {
	case MapSize::Medium: return 8;
	case MapSize::Large: return 12;
	default: return 5;
	}
}

uint8_t LunarPhaseFor(uint8_t campaignLevel) noexcept { return uint8_t((int(campaignLevel) / 2) % 8); }

const char *LunarPhaseName(uint8_t phase) noexcept {
	static constexpr std::array<const char *, 8> kNames = {"new_moon", "waxing_crescent", "first_quarter", "waxing_gibbous", "full_moon", "waning_gibbous", "last_quarter", "waning_crescent"};
	return kNames[std::min<size_t>(phase, kNames.size() - 1)];
}

float CampaignEconomicFactor(uint8_t campaignLevel) noexcept { return 1.f + 0.015f * float(std::min<int>(campaignLevel, 20)); }

Rules MissionRules(const MissionSetup &setup) noexcept {
	Rules rules = setup.ActiveRules();
	rules.Campaign(setup.campaignLevel, LunarPhaseFor(setup.campaignLevel));
	return rules;
}

void MissionSimulation::Impl::RefreshRoundTargets() {
	if (!campaignObjective || mission.rounds == 0)
		return;
	const uint64_t r = std::max<uint8_t>(1, std::min(mission.round, mission.rounds));
	mission.roundTarget = uint32_t((uint64_t(mission.requiredObjects) * r + mission.rounds - 1) / mission.rounds);
	mission.roundValueTarget = uint32_t((uint64_t(mission.quota) * r + mission.rounds - 1) / mission.rounds);
}

void MissionSimulation::Impl::InitExploration() {
	const auto &nav = level.nav;
	exploredCells.assign(size_t(std::max(0, nav.Storeys())) * size_t(std::max(0, nav.Depth())) * size_t(std::max(0, nav.Width())), 0);
	exploredWalkable = 0;
	exploredSeen = 0;
	exploreTimer = 0.f;
	for (int s = 0; s < nav.Storeys(); ++s)
		for (int z = 0; z < nav.Depth(); ++z)
			for (int x = 0; x < nav.Width(); ++x)
				if (const NavGrid::Cell *c = nav.At({s, x, z}); c && c->walkable)
					++exploredWalkable;
	mission.explored = 0;
}

void MissionSimulation::Impl::UpdateExploration(float dt) {
	if (Client() || !campaignObjective || (mission.phase != net::kPhaseDeployed && mission.phase != net::kPhaseExtraction))
		return;
	if ((exploreTimer -= dt) > 0.f)
		return;
	exploreTimer = 0.1f;
	const auto &nav = level.nav;
	const int W = nav.Width(), D = nav.Depth(), S = nav.Storeys();
	if (W <= 0 || D <= 0 || S <= 0)
		return;
	int added = 0;
	Each<PlayerC>(players, [&](uint16_t, const TransformC &t, const physics::Body &, const PlayerC &p) {
		if (p.health <= 0.f || p.nook >= 0)
			return;
		const FVector3 at = t.position;
		constexpr float kSee = 5.5f;
		const int x0 = std::max(0, int(std::floor((at.x - kSee - nav.MinX()) / NavGrid::kCell)));
		const int x1 = std::min(W - 1, int(std::floor((at.x + kSee - nav.MinX()) / NavGrid::kCell)));
		const int z0 = std::max(0, int(std::floor((at.z - kSee - nav.MinZ()) / NavGrid::kCell)));
		const int z1 = std::min(D - 1, int(std::floor((at.z + kSee - nav.MinZ()) / NavGrid::kCell)));
		for (int s = 0; s < S; ++s)
			for (int z = z0; z <= z1; ++z)
				for (int x = x0; x <= x1; ++x) {
					const size_t idx = (size_t(s) * size_t(D) + size_t(z)) * size_t(W) + size_t(x);
					if (exploredCells[idx] || !nav.At({s, x, z}) || !nav.At({s, x, z})->walkable)
						continue;
					const FVector3 c = nav.Center({s, x, z});
					if (std::abs(c.y - at.y) > 2.6f || std::hypot(c.x - at.x, c.z - at.z) > kSee)
						continue;
					exploredCells[idx] = 1;
					++added;
				}
	});
	if (added > 0) {
		exploredSeen += added;
		const uint8_t pct = uint8_t(std::min(100, int(std::lround(100.f * float(exploredSeen) / float(std::max(1, exploredWalkable))))));
		mission.explored = std::max(mission.explored, pct); // une reprise ne fait pas reculer l'exploration
		if (mission.explored >= 40 && !mission.radar && !radarPending)
			radarPending = true;
	}
}

void MissionSimulation::Impl::CompleteRound() {
	if (radarPending && !mission.radar) {
		mission.radar = 1;
		radarPending = false;
		SimEvent &ev = Emit(SimEvent::Type::RadarFound, level.extractionCenter, 48.f);
		ev.value = 1.f;
	}
	if (mission.round < mission.rounds) {
		++mission.round;
		RefreshRoundTargets();
		mission.timeLimitSeconds = mission.elapsedSeconds + std::max(1.f, roundDuration);
		SimEvent &ev = Emit(SimEvent::Type::RoundComplete, level.extractionCenter, 65.f);
		ev.detail = mission.round;
		ev.value = float(mission.roundTarget);
		return;
	}
	mission.phase = net::kPhaseExtraction;
	mission.evacuation = 0.f;
	mission.timeLimitSeconds = mission.elapsedSeconds + std::max(1.f, roundDuration);
	MakeNoise(audio::NoiseSourceKind::Alarm, level.extractionCenter + FVector3{0.f, 1.5f, 0.f}, 88.f, 4.f, 4000.f, 0);
	SimEvent &ev = Emit(SimEvent::Type::QuotaReached, level.extractionCenter, 88.f);
	ev.value = float(mission.quota);
}

void MissionSimulation::Reset(const MissionSetup &setup, GameMode mode) {
	MissionSetup effective = setup;
	effective.rounds = uint8_t(MissionRounds(setup));
	Reset(MakeLevel(setup.map, setup.seed, setup.mapSize, setup.campaignLevel, effective.rounds), effective, mode);
}

void MissionSimulation::Reset(LevelData level, const MissionSetup &setup, GameMode mode) {
	Impl &im = *m_impl;
	im.setup = setup;
	im.setup.custom.rules.Snap(); // mêmes valeurs que celles que recevront les clients
	im.mode = mode;
	im.mission = {};
	im.mission.seed = setup.seed;
	im.mission.map = uint8_t(setup.map);
	im.mission.mapSize = uint8_t(setup.mapSize);
	im.mission.difficulty = uint8_t(setup.difficulty);
	im.mission.quota = setup.quota;
	im.mission.timeLimitSeconds = setup.timeLimit > 0.f ? setup.timeLimit : MissionDurationSeconds(im.setup, 1);
	im.mission.rounds = uint8_t(MissionRounds(im.setup));
	im.mission.round = 1;
	im.mission.campaignLevel = im.setup.campaignLevel;
	im.mission.lunarPhase = LunarPhaseFor(im.setup.campaignLevel);
	if (setup.difficulty == Difficulty::Custom)
		im.mission.custom = PackMode(im.setup.custom);
	im.Build(std::move(level));
}

void MissionSimulation::BeginTransit() {
	Impl &im = *m_impl;
	if (im.mission.phase != net::kPhaseLobby)
		return;
	im.mission.phase = net::kPhaseTransit;
	im.mission.evacuation = 0.f;
	if (im.setup.timeLimit <= 0.f && !im.Client())
		im.mission.timeLimitSeconds = MissionDurationSeconds(im.setup, int(im.players.size()));
	im.FixQuota();
}

void MissionSimulation::BeginMission() {
	if (m_impl->mission.phase == net::kPhaseLobby || m_impl->mission.phase == net::kPhaseTransit)
		m_impl->Deploy();
}

bool MissionSimulation::Travelling() const noexcept { return m_impl->mission.phase == net::kPhaseTransit; }

void MissionSimulation::Impl::FixQuota() {
	if (!Client())
		FitLoot();
	if (campaignObjective)
		RefreshRoundTargets();
	else if (mission.quota == 0)
		mission.quota = QuotaFor(level.LootValue(), rules, int(players.size()));
}

void MissionSimulation::Impl::Deploy() {
	Impl &im = *this;
	im.mission.phase = net::kPhaseDeployed;
	im.mission.evacuation = 0.f;
	im.roundDuration = im.setup.timeLimit > 0.f ? im.setup.timeLimit : MissionDurationSeconds(im.setup, int(im.players.size()));
	if (im.setup.timeLimit <= 0.f && !Client())
		im.mission.timeLimitSeconds = MissionDurationSeconds(im.setup, int(im.players.size()));
	im.FixQuota();
	im.StockTools();
	im.Each<PlayerC>(im.players, [&](uint16_t, const TransformC &, const physics::Body &, PlayerC &p) { p.spares = im.players.size() == 1 ? im.rules.Int(Rule::Spares) : 0; });
	// Le serpent géant vit dehors : au moins un rôde sur chaque lieu qui possède un extérieur.
	if (!im.Client() && !im.level.outdoorEnemySpawns.empty()) {
		FVector3 at = im.level.outdoorEnemySpawns.front();
		float away = -1.f;
		for (const FVector3 &from : im.level.outdoorEnemySpawns) {
			const float d = im.PathToPlayers(from, 80.f);
			if (d > away) {
				away = d;
				at = from;
			}
		}
		(void)im.SpawnMonster(Species::Serpent, at);
	}
	if (im.directed && !im.Client()) {
		const int start = im.director.StartCount(int(im.players.size()));
		for (int i = 0; i < start && !im.level.enemySpawns.empty(); ++i) {
			std::vector<Species> pool;
			for (size_t s = 0; s < size_t(Species::Count); ++s)
				for (int w = 0; w < int(SpeciesWeight(im.level.map, Species(s)) * 2.f); ++w)
					pool.push_back(Species(s));
			// Loin du camion : on doit pouvoir prendre ses marques.
			FVector3 at{};
			float away = -1.f;
			for (int tries = 0; tries < 12 && away < kFarStart; ++tries) {
				const FVector3 from = im.dice.Pick(im.level.enemySpawns);
				if (const float d = im.PathToPlayers(from, kFarStart); d > away) {
					away = d;
					at = from;
				}
			}
			(void)im.SpawnMonster(im.dice.Pick(pool), at);
		}
	}
}

GameMode MissionSimulation::Mode() const noexcept { return m_impl->mode; }
void MissionSimulation::SetDirector(bool enabled) noexcept { m_impl->directed = enabled; }

bool MissionSimulation::AddPlayer(uint16_t id, const std::string &name) {
	if (m_impl->players.contains(id))
		return false;
	m_impl->SpawnPlayer(id, name);
	if (m_impl->setup.timeLimit <= 0.f && !m_impl->Client() && m_impl->mission.phase == net::kPhaseLobby)
		m_impl->mission.timeLimitSeconds = MissionDurationSeconds(m_impl->setup, int(m_impl->players.size()));
	return true;
}

void MissionSimulation::RemovePlayer(uint16_t id) {
	Impl &im = *m_impl;
	const auto it = im.players.find(id);
	if (it == im.players.end())
		return;
	im.Release(id);
	im.Scatter(id);
	if (PlayerC *carrier = im.Of<PlayerC>(im.players, im.Of<PlayerC>(im.players, id)->carriedBy))
		carrier->mate = 0;
	if (PlayerC *p = im.ecs.Get<PlayerC>(it->second)) {
		p->tally.id = id;
		p->tally.name = p->name;
		p->tally.alive = false;
		im.departed[id] = p->tally;
	}
	im.physics.RemoveBody(im.ecs.Get<BodyC>(it->second)->id);
	im.ecs.Despawn(it->second);
	im.players.erase(it);
	im.WeighCart(); // il était peut-être à bord
	im.field.RemoveSource(1000u + id);
	if (im.setup.timeLimit <= 0.f && !im.Client() && im.mission.phase == net::kPhaseLobby)
		im.mission.timeLimitSeconds = MissionDurationSeconds(im.setup, int(im.players.size()));
}

void MissionSimulation::SetPlayerInput(uint16_t id, const PlayerSimInput &input) {
	PlayerC *p = m_impl->Of<PlayerC>(m_impl->players, id);
	if (!p || (input.sequence != 0 && input.sequence <= p->input.sequence))
		return;
	const uint32_t sequence = input.sequence != 0 ? input.sequence : p->input.sequence;
	p->input = input;
	p->input.sequence = sequence;
	p->input.pitch = std::clamp(input.pitch, -1.45f, 1.45f);
	p->input.slot = std::min<uint8_t>(input.slot, uint8_t(kToolSlots - 1));
}

void MissionSimulation::ApplyNetInput(uint16_t playerId, const net::PlayerInput &in) {
	SetPlayerInput(playerId, {in.sequence, in.moveRight, in.moveForward, in.yaw, in.pitch, in.flags, in.slot});
}

void MissionSimulation::SetPlayerVoice(uint16_t id, float voiceDb, bool active) {
	if (PlayerC *p = m_impl->Of<PlayerC>(m_impl->players, id)) {
		p->voiceDb = voiceDb;
		p->voice = active;
	}
}

bool MissionSimulation::HasPlayer(uint16_t id) const { return m_impl->players.contains(id); }
bool MissionSimulation::Grab(uint16_t playerId, uint16_t itemId) { return m_impl->Grab(playerId, itemId); }
bool MissionSimulation::Drop(uint16_t playerId, bool throwIt) { return m_impl->Drop(playerId, throwIt); }
void MissionSimulation::Release(uint16_t playerId) { m_impl->Release(playerId); }
Aim MissionSimulation::AimOf(uint16_t playerId) const { return m_impl->AimFrom(playerId); }

void MissionSimulation::Step(float dt) {
	Impl &im = *m_impl;
	if (dt <= 0.f)
		return;
	im.accumulator = std::min(im.accumulator + dt, 0.2f);
	while (im.accumulator >= kSimDt - 1e-6f) {
		im.StepFixed(kSimDt);
		im.accumulator -= kSimDt;
	}
	im.Smooth(dt);
	// Les évènements restent disponibles un moment pour les instantanés suivants.
	for (auto &[left, ev] : im.recent)
		left -= dt;
	while (!im.recent.empty() && im.recent.front().first <= 0.f)
		im.recent.pop_front();
	if (!im.Client())
		for (const SimEvent &ev : im.events)
			if (im.recent.empty() || ev.serial > im.recent.back().second.serial)
				im.recent.push_back({kEventRepeat, ev});
}

// ── Vues ─────────────────────────────────────────────────────────────────────

const net::MissionState &MissionSimulation::Mission() const noexcept { return m_impl->mission; }
MissionSetup MissionSimulation::Setup() const { return m_impl->setup; }
const Rules &MissionSimulation::ActiveRules() const noexcept { return m_impl->rules; }
net::MissionResult MissionSimulation::Result() const { return m_impl->result; }
const LevelData &MissionSimulation::Level() const noexcept { return m_impl->level; }
uint32_t MissionSimulation::LevelRevision() const noexcept { return m_impl->revision; }
const physics::World &MissionSimulation::Physics() const noexcept { return m_impl->physics; }
const audio::AcousticField &MissionSimulation::Field() const noexcept { return m_impl->field; }
float MissionSimulation::NoiseAt(const FVector3 &point) const { return m_impl->field.TotalDbAt(point); }
bool MissionSimulation::MissionActive() const noexcept { return m_impl->Active(); }
bool MissionSimulation::MissionEnded() const noexcept { return m_impl->mission.phase == net::kPhaseSuccess || m_impl->mission.phase == net::kPhaseFailed; }

std::vector<SimEvent> MissionSimulation::TakeEvents() { return std::exchange(m_impl->events, {}); }

std::vector<PlayerView> MissionSimulation::Players() const {
	std::vector<PlayerView> out;
	m_impl->Each<PlayerC>(m_impl->players, [&](uint16_t id, const TransformC &t, const physics::Body &body, const PlayerC &p) {
		PlayerView v;
		v.id = id;
		v.name = p.name;
		v.feet = t.position;
		v.visualFeet = t.visual;
		v.velocity = body.velocity;
		v.yaw = t.yaw;
		v.pitch = t.pitch;
		v.eyeHeight = Impl::EyeHeight(p);
		v.health = p.health;
		v.stamina = p.stamina;
		v.downed = p.health <= 0.f;
		v.sprinting = p.sprinting;
		v.crouching = p.crouching;
		v.lamp = (p.flags & net::kPlayerLamp) != 0;
		v.speaking = (p.flags & net::kPlayerSpeaking) != 0;
		v.radio = (p.flags & net::kPlayerRadio) != 0;
		v.hidden = m_impl->Concealed(p, t.position);
		v.heldItem = p.heldItem;
		v.carriedMate = p.mate;
		v.carriedBy = p.carriedBy;
		v.pushing = p.pushing;
		v.seat = p.seat;
		v.hauling = p.hauling;
		v.nook = p.nook;
		v.lookout = m_impl->EyeOf(p, t.visual);
		if (const ItemC *held = m_impl->Of<ItemC>(m_impl->items, p.heldItem))
			v.carriedValue = CurrentValue(ItemDef(held->kind), held->integrity);
		v.collectedValue = p.tally.collectedValue;
		v.voiceDb = p.voiceDb;
		for (size_t i = 0; i < kToolSlots; ++i)
			v.tools[i] = m_impl->ToolInfo(p.tools[i]);
		v.hand = m_impl->ToolInfo(p.hand);
		v.slot = p.slot;
		out.push_back(std::move(v));
	});
	return out;
}

std::optional<PlayerView> MissionSimulation::Player(uint16_t id) const {
	for (PlayerView &v : Players())
		if (v.id == id)
			return std::move(v);
	return std::nullopt;
}

std::vector<ItemView> MissionSimulation::Items() const {
	std::vector<ItemView> out;
	out.reserve(m_impl->items.size());
	m_impl->Each<ItemC>(m_impl->items, [&](uint16_t id, const TransformC &t, const physics::Body &body, const ItemC &ic) {
		out.push_back({id, ic.kind, t.position, t.visual, body.velocity, ic.half, ic.yaw, ic.integrity, CurrentValue(ItemDef(ic.kind), ic.integrity), ic.state, ic.heldBy, int16_t(ic.container), int(ic.tools.size()),
					   ic.rotation, ic.plugged, ic.powered, ic.handsetOff, ic.socketProp, ic.chestOpen});
	});
	return out;
}

std::optional<ItemView> MissionSimulation::Item(uint16_t id) const {
	for (const ItemView &v : Items())
		if (v.id == id)
			return v;
	return std::nullopt;
}

std::vector<MonsterView> MissionSimulation::Monsters() const {
	std::vector<MonsterView> out;
	m_impl->Each<MonsterC>(m_impl->monsters, [&](uint16_t id, const TransformC &t, const physics::Body &, const MonsterC &m) {
		out.push_back({id, m.brain.Kind(), t.position, t.visual, t.yaw, m.speed, m.brain.State(), m.brain.StateTime(), m.brain.Target(), m.brain.Awareness(), m.heads});
	});
	return out;
}

CartView MissionSimulation::Cart() const {
	const CartState &c = m_impl->cart;
	CartView v{c.position, c.visual, c.yaw, c.speed, c.pusher, c.count, c.riders, c.value, c.weight, m_impl->rules[Rule::CartLoad], m_impl->CartFull()};
	const float a = c.yaw + kPi, ca = std::cos(a), sa = std::sin(a);
	size_t slot = 0;
	const auto add = [&](uint16_t id, const ItemC &ic, const TransformC &t) {
		if (ic.state != net::kItemStored || slot >= v.slots.size())
			return;
		const FVector3 delta = t.position - c.position;
		const FVector3 local{delta.x * ca - delta.z * sa, delta.y, delta.x * sa + delta.z * ca};
		const FQuaternion localRot = (FQuaternion::AxisAngle({0.f, 1.f, 0.f}, -c.yaw) * ic.rotation).Normalized();
		v.slots[slot++] = {id, local, localRot};
	};
	for (const uint16_t id : c.load)
		if (const auto it = m_impl->items.find(id); it != m_impl->items.end())
			add(id, *m_impl->ecs.Get<ItemC>(it->second), *m_impl->ecs.Get<TransformC>(it->second));
	for (const auto &[id, entity] : m_impl->items)
		if (std::ranges::find(c.load, id) == c.load.end())
			add(id, *m_impl->ecs.Get<ItemC>(entity), *m_impl->ecs.Get<TransformC>(entity));
	return v;
}

std::vector<DoorView> MissionSimulation::Doors() const {
	std::vector<DoorView> out;
	for (size_t i = 0; i < m_impl->doors.size(); ++i)
		out.push_back({m_impl->level.doors[i].id, m_impl->doors[i].open, m_impl->DoorTransform(i), &m_impl->level.doors[i]});
	return out;
}

std::vector<RubbleView> MissionSimulation::RubbleHeaps() const {
	std::vector<RubbleView> out;
	for (size_t i = 0; i < m_impl->rubble.size(); ++i)
		out.push_back({m_impl->level.rubble[i].id, m_impl->rubble[i].cleared, &m_impl->level.rubble[i]});
	return out;
}

std::vector<ContainerView> MissionSimulation::Containers() const {
	std::vector<ContainerView> out;
	out.reserve(m_impl->containers.size());
	for (size_t i = 0; i < m_impl->containers.size(); ++i)
		out.push_back(*Container(uint16_t(i)));
	return out;
}

std::optional<ContainerView> MissionSimulation::Container(uint16_t index) const {
	const Impl &im = *m_impl;
	if (index >= im.containers.size())
		return std::nullopt;
	const ContainerState &c = im.containers[index];
	const PropSpawn &p = im.Furniture(index);
	const Compartment &shape = im.Shape(index);
	return ContainerView{index, c.prop, c.compartment, p.kind, p.Point(shape.front), p.Front(), c.open, c.opening, shape.material, im.Occupant(index)};
}

float MissionSimulation::ContainerOpen(size_t prop, size_t compartment) const noexcept {
	const int index = m_impl->ContainerAt(int(prop), int(compartment));
	return index >= 0 ? m_impl->containers[size_t(index)].open : 0.f;
}

HudState MissionSimulation::Hud(uint16_t playerId) const {
	const Impl &im = *m_impl;
	HudState h;
	h.playerId = playerId;
	h.mode = im.mode;
	h.mission = im.mission;
	const PlayerC *p = im.Of<PlayerC>(im.players, playerId);
	const TransformC *t = im.Of<TransformC>(im.players, playerId);
	if (!p || !t)
		return h;
	h.valid = true;
	const FVector3 feet = t->position, ear = im.EyeOf(*p, feet);
	const auto angle = [&](const FVector3 &to) { return std::atan2(to.Dot(RightXZ(t->yaw)), to.Dot(ForwardXZ(t->yaw))); };
	std::vector<audio::AcousticProbe> probes;
	h.ambientDb = im.field.Evaluate(ear, &probes).totalDb;
	for (const audio::AcousticProbe &probe : probes)
		if (probe.kind == audio::NoiseSourceKind::Enemy && probe.audible && probe.effectiveDb > std::max(26.f, h.threatDb)) {
			h.threat = true;
			h.threatDb = probe.effectiveDb;
			h.threatAngle = angle(probe.direction);
		}
	h.ownNoiseDb = p->ownNoise;
	h.noiseWarning = p->ownNoise >= kAlarmThresholdDb;
	const int here = im.level.RoomAt(feet);
	if (here >= 0)
		h.room = im.level.rooms[size_t(here)].kind;
	float nearestExit = 1e9f;
	int there = -1;
	for (size_t ei = 0; ei < im.level.ExtractionPointCount(); ++ei) {
		const FVector3 c = im.level.ExtractionCenter(ei), to = c - feet;
		const float d = std::hypot(to.x, to.z);
		if (d < nearestExit) {
			nearestExit = d;
			h.extractionDistance = d;
			h.extractionAngle = angle(to);
			there = im.level.RoomAt(c);
		}
	}
	if (here >= 0 && there >= 0)
		h.extractionStoreys = im.level.rooms[size_t(here)].storey - im.level.rooms[size_t(there)].storey;
	h.inExtraction = im.level.InAnyExtraction(feet, 0.6f);
	if (im.mission.radar) {
		h.radar = true;
		float best = 1e9f;
		im.Each<ItemC>(im.items, [&](uint16_t, const TransformC &it, const physics::Body &, const ItemC &ic) {
			if (ic.state != net::kItemWorld || ItemDef(ic.kind).baseValue == 0 || it.position.Distance(feet) > 60.f)
				return;
			const FVector3 to = it.position - feet;
			const float d = std::hypot(to.x, to.z);
			if (d < best) {
				best = d;
				h.radarDistance = d;
				h.radarAngle = angle(to);
			}
		});
	}
	h.health = p->health;
	h.stamina = p->stamina;
	h.downed = p->health <= 0.f;
	h.spares = p->spares;
	h.reboot = p->reboot;
	h.crouching = p->crouching;
	h.lamp = (p->flags & net::kPlayerLamp) != 0;
	h.hidden = im.Concealed(*p, feet);
	h.heldItem = p->heldItem;
	if (const ItemC *held = im.Of<ItemC>(im.items, p->heldItem)) {
		h.heldKind = held->kind;
		h.heldIntegrity = held->integrity;
		h.heldValue = CurrentValue(ItemDef(held->kind), held->integrity);
		h.heldKg = im.MassOf(*held);
		h.heldNeeds = im.Needed(held->kind);
		h.heldHands = im.CarriersOf(p->heldItem);
	}
	h.aim = im.AimFrom(playerId);
	h.action = p->action;
	h.carriedMate = p->mate;
	h.pushing = p->pushing;
	h.riding = p->seat != 0;
	h.carried = p->carriedBy != 0 || p->seat != 0;
	h.cart = Cart();
	const PlayerC *mate = im.Of<PlayerC>(im.players, p->mate);
	h.repair = mate ? mate->repair : p->repair;
	if (h.aim.kind == Aim::Kind::Item) {
		const ItemC &ic = *im.Of<ItemC>(im.items, h.aim.id);
		h.aimKind = ic.kind;
		h.aimIntegrity = ic.integrity;
		h.aimValue = CurrentValue(ItemDef(ic.kind), ic.integrity);
		h.aimKg = im.MassOf(ic);
		h.aimNeeds = im.Needed(ic.kind);
		if (ic.kind == ItemKind::Television || ic.kind == ItemKind::TVBox || ic.kind == ItemKind::DVDPlayer)
			h.aimTelevisionPlugged = ic.plugged;
		if (ic.kind == ItemKind::CordedPhone)
			h.aimPhoneOffHook = ic.handsetOff;
	} else if (h.aim.kind == Aim::Kind::Door) {
		for (size_t i = 0; i < im.doors.size(); ++i)
			if (im.level.doors[i].id == h.aim.id)
			{
				h.aimDoorOpen = im.doors[i].open > 0.5f;
				if (const int prop = im.Obstacle(i); prop >= 0)
					h.doorBlocker = int(im.level.props[size_t(prop)].kind);
			}
	} else if (h.aim.kind == Aim::Kind::Rubble) {
		for (size_t i = 0; i < im.rubble.size(); ++i)
			if (im.level.rubble[i].id == h.aim.id)
				h.action = im.rubble[i].cleared;
	} else if (h.aim.kind == Aim::Kind::Prop) {
		h.aimProp = im.level.props[h.aim.id].kind;
	} else if (h.aim.kind == Aim::Kind::Container || h.aim.kind == Aim::Kind::Nook) {
		const ContainerState &c = im.containers[h.aim.id];
		h.aimProp = im.Furniture(h.aim.id).kind;
		h.aimDrawer = im.Shape(h.aim.id).motion == LeafMotion::Drawer;
		h.aimDoorOpen = c.opening;
		h.aimMoving = c.opening ? c.open < 0.9f : c.open > 0.1f;
		h.aimStow = im.CanStow(h.aim.id, h.heldItem);
	}
	const auto where = [&](int system) { // la panne dont dépend ce qui est visé
		if (system < 0)
			return;
		const Room &room = im.level.rooms[size_t(std::max(0, im.level.systems[size_t(system)].room))];
		h.whereRoom = room.kind;
		h.whereStoreys = room.storey - (here >= 0 ? im.level.rooms[size_t(here)].storey : 0);
	};
	if (h.aim.kind == Aim::Kind::System) {
		const RepairSystem &s = im.level.systems[h.aim.id];
		h.aimSystem = s.kind;
		h.aimEffect = s.effect;
		h.aimTools = s.tools;
		h.aimReady = im.ToolsFor(playerId, s);
		h.aimPowered = im.Powered(h.aim.id);
		h.action = im.systems[h.aim.id].progress;
		if (!h.aimPowered)
			where(s.needs);
	} else if (h.aim.kind == Aim::Kind::Lift) {
		h.aimLocked = !im.systems[size_t(im.level.elevator->system)].repaired;
		h.liftMoving = im.lift.phase != LiftState::Phase::Idle;
		where(im.level.elevator->system);
	} else if (h.aim.kind == Aim::Kind::Door) {
		for (const Door &d : im.level.doors)
			if (d.id == h.aim.id && im.Locked(d)) {
				h.aimLocked = true;
				where(im.SystemAt(d.lock));
			}
	}
	for (size_t i = 0; i < kToolSlots; ++i)
		h.tools[i] = im.ToolInfo(p->tools[i]);
	h.hand = im.ToolInfo(p->hand);
	h.slot = p->slot;
	if (const FireAlarmView alarm = im.FireAlarmViewOf(); alarm.active || alarm.sprinklers) {
		h.fireAlarm = alarm.active;
		h.sprinklers = alarm.sprinklers;
		h.fireAlarmRemaining = alarm.remaining;
		h.fireAlarmVolume = alarm.volume;
		h.fireAlarmDistortion = alarm.distortion;
	}
	if (p->nook >= 0 && size_t(p->nook) < im.containers.size() && im.Furniture(size_t(p->nook)).kind == PropKind::PhoneBooth) {
		h.inPhoneBooth = true;
		h.phoneBooth = im.containers[size_t(p->nook)].prop;
		if (const int k = im.PhoneIndex(h.phoneBooth); k >= 0) {
			h.phoneState = im.phones[size_t(k)].state;
			h.phonePeer = im.phones[size_t(k)].peer;
		}
		h.phoneConnected = h.phoneState == PhoneState::Connected;
	}
	if (const uint16_t box = im.BoxAtHand(playerId, h.aim); box != 0)
		h.boxTools = int(im.Of<ItemC>(im.items, box)->tools.size());
	const size_t aimedPoint = h.aim.kind == Aim::Kind::Button && h.aim.id < im.level.ExtractionPointCount() ? size_t(h.aim.id) : size_t(0);
	const PlatformView deck = ExtractionPoint(aimedPoint);
	h.pendingCount = deck.count;
	h.pendingValue = deck.value;
	h.platformBusy = deck.running;
	if (h.aim.prop >= 0) {
		h.aimMovable = true;
		h.movable = im.level.props[size_t(h.aim.prop)].kind;
	}
	if (p->hauling >= 0 && size_t(p->hauling) < im.level.props.size()) {
		h.hauling = true;
		h.hauled = im.level.props[size_t(p->hauling)].kind;
		h.hauledKg = im.HaulKg(size_t(p->hauling));
	}
	if (p->nook >= 0) {
		h.inside = true;
		h.shelter = im.Furniture(size_t(p->nook)).kind;
		h.shelterYaw = WrapAngle(im.Furniture(size_t(p->nook)).Yaw() + kPi);
	}
	if (p->openChest != 0)
		if (const ItemC *box = im.Of<ItemC>(im.items, p->openChest); box && IsToolBox(box->kind)) {
			h.chestOpen = true;
			h.chestBox = p->openChest;
			h.chestTools = {};
			h.chestCount = 0;
			for (const uint16_t id : box->tools) {
				if (h.chestCount >= int(kToolChestSlots))
					break;
				h.chestTools[size_t(h.chestCount++)] = im.ToolInfo(id);
			}
		}
	if (h.aim.kind == Aim::Kind::Container && h.aim.id < im.containers.size()) {
		const uint16_t prop = im.containers[h.aim.id].prop;
		if (prop < im.level.props.size() && IsToolCabinet(im.level.props[prop].kind)) {
			h.aimCabinet = true;
			h.aimInterior = h.aim.interior;
			h.aimCompartment = int(im.containers[h.aim.id].compartment);
			h.cabinetTools = CabinetTools(prop);
			for (const ToolView &tool : h.cabinetTools)
				h.cabinetUsed += tool.id != 0;
		}
	}
	const int wp = h.aim.prop;
	if (wp >= 0 && size_t(wp) < im.level.props.size() && im.level.props[size_t(wp)].kind == PropKind::Wheelchair) {
		h.aimWheelchair = true;
		bool tipped = false;
		if (const auto view = Wheelchair(uint16_t(wp))) {
			h.wheelchairLoadKg = view->loadKg;
			h.wheelchairCargo = view->cargo;
			tipped = view->tipped;
		}
		if (p->heldItem != 0)
			h.wheelchairAccepts = im.WheelchairFits(p->heldItem) && h.wheelchairCargo == 0 && !tipped;
	}
	if (p->tearItem != 0)
		h.tearProgress = std::clamp(p->tearTime, 0.f, 1.f);
	h.rotationRefused = p->rotationRefused;
	im.Each<PlayerC>(im.players, [&](uint16_t, const TransformC &, const physics::Body &, const PlayerC &o) { h.standing += o.health > 0.f; });
	return h;
}

// ── Scénarios ────────────────────────────────────────────────────────────────

uint16_t MissionSimulation::SpawnMonster(Species species, const FVector3 &feet) { return m_impl->SpawnMonster(species, feet); }

float MissionSimulation::OpenDistance(const FVector3 &from, const FVector3 &direction, float most, uint16_t viewer) const {
	physics::RayFilter solid;
	solid.bodies = viewer != 0;
	solid.ignoreUser = kPlayerUser + viewer;
	const auto hit = m_impl->physics.Raycast({from, direction}, most, solid);
	return hit ? hit->distance : most;
}

void MissionSimulation::Teleport(uint16_t playerId, const FVector3 &feet) {
	if (physics::Body *body = m_impl->BodyOf(m_impl->players, playerId)) {
		PlayerC &p = *m_impl->Of<PlayerC>(m_impl->players, playerId);
		m_impl->LetGoProp(playerId);
		if (std::exchange(p.nook, -1) >= 0)
			body->enabled = true;
		body->center = feet + FVector3{0.f, body->half.y + 0.02f, 0.f};
		body->velocity = {};
		TransformC &t = *m_impl->Of<TransformC>(m_impl->players, playerId);
		t.position = t.visual = feet;
		if (physics::Body *held = m_impl->BodyOf(m_impl->items, p.heldItem)) {
			held->center = feet + FVector3{0.f, 1.2f, 0.f};
			held->velocity = {};
		}
		m_impl->UpdateItemSleep(0.f); // les objets proches se réveillent tout de suite
	}
}

void MissionSimulation::MoveCart(const FVector3 &feet, float yaw) {
	Impl &im = *m_impl;
	physics::Body &body = im.physics.GetBody(im.cart.body);
	body.center = feet + FVector3{0.f, body.half.y + 0.02f, 0.f};
	body.velocity = {};
	im.cart.position = im.cart.visual = feet;
	im.cart.yaw = WrapAngle(yaw);
	im.cart.prevVelocity = {};
	im.cart.prevYaw = im.cart.yaw;
	im.cart.prevOmega = 0.f;
	im.FitCart();
	for (const uint16_t id : im.cart.load) {
		ItemC &ic = *im.Of<ItemC>(im.items, id);
		ic.cargoVel = {};
		if (physics::Body *load = im.BodyOf(im.items, id))
			load->center = im.CartPoint(ic.slot);
		if (TransformC *t = im.Of<TransformC>(im.items, id))
			t->position = t->visual = im.CartPoint(ic.slot);
	}
}

bool MissionSimulation::MoveItem(uint16_t itemId, const FVector3 &center) {
	Impl &im = *m_impl;
	physics::Body *body = im.BodyOf(im.items, itemId);
	TransformC *t = im.Of<TransformC>(im.items, itemId);
	if (!body || !t)
		return false;
	body->center = center;
	body->velocity = {};
	t->position = t->visual = center;
	return true;
}

bool MissionSimulation::LoadCart(uint16_t itemId) {
	const ItemC *ic = m_impl->Of<ItemC>(m_impl->items, itemId);
	return ic && (ic->state == net::kItemWorld || ic->state == net::kItemHeld) && m_impl->Store(itemId, 0);
}

bool MissionSimulation::SetContainerOpen(uint16_t index, bool open) {
	Impl &im = *m_impl;
	if (index >= im.containers.size())
		return false;
	ContainerState &c = im.containers[index];
	c.opening = open;
	c.open = c.goal = open ? 1.f : 0.f;
	return true;
}

void MissionSimulation::Strike(uint16_t playerId, float damage) {
	if (const TransformC *t = m_impl->Of<TransformC>(m_impl->players, playerId))
		(void)m_impl->Hurt(playerId, damage, t->position);
}

void MissionSimulation::EmitNoise(audio::NoiseSourceKind kind, const FVector3 &position, float levelDb, float seconds, uint16_t player) {
	m_impl->MakeNoise(kind, position, levelDb, seconds, 12000.f, player);
}

} // namespace mute
