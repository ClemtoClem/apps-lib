// Instantanés réseau : écriture par l'hôte, application et prédiction chez le client.
#include <algorithm>
#include <cmath>

#include "world_impl.hpp"

namespace mute {

net::GameSnapshot MissionSimulation::MakeSnapshot(uint32_t sequence, uint64_t timeMs) const {
	const Impl &im = *m_impl;
	net::GameSnapshot snap;
	snap.sequence = sequence;
	snap.timeMs = timeMs;
	snap.mission = im.mission;
	im.Each<PlayerC>(im.players, [&](uint16_t id, const TransformC &t, const physics::Body &, const PlayerC &p) {
		net::PlayerState s;
		s.id = id;
		s.name = p.name;
		s.lastInputSequence = p.input.sequence;
		s.position = t.position;
		s.yaw = t.yaw;
		s.pitch = t.pitch;
		s.health = p.health;
		s.stamina = p.stamina;
		s.heldItem = p.pushing ? kHeldCart : p.seat != 0 ? uint16_t(kHeldSeat + p.seat) : p.mate != 0 ? uint16_t(kHeldMate | p.mate) : p.nook >= 0 ? uint16_t(kHeldNook | p.nook) : p.hauling >= 0 ? uint16_t(kHeldProp | p.hauling) : p.heldItem;
		s.collectedValue = p.tally.collectedValue;
		s.flags = p.flags;
		s.voiceDb = p.voiceDb;
		s.pockets = p.tools;
		s.hand = p.hand;
		s.slot = p.slot;
		snap.players.push_back(std::move(s));
	});
	im.Each<ItemC>(im.items, [&](uint16_t id, const TransformC &t, const physics::Body &body, const ItemC &ic) {
		net::ItemState s;
		s.id = id;
		s.kind = uint8_t(ic.kind);
		s.position = t.position;
		s.velocity = body.velocity;
		s.yaw = ic.yaw;
		s.integrity = uint16_t(std::clamp(std::lround(ic.integrity * 10.f), 0l, 1000l));
		s.value = CurrentValue(ItemDef(ic.kind), ic.integrity);
		s.state = ic.wheelchair >= 0 ? uint8_t(net::kItemMounted) : ic.state;
		s.heldBy = ic.state == net::kItemHidden ? uint16_t(ic.container) : ic.wheelchair >= 0 ? uint16_t(ic.wheelchair) : ic.heldBy;
		s.weightGrams = uint16_t(std::min(im.MassOf(ic) * 1000.f, 65535.f));
		s.rotation = ic.rotation;
		s.flags = uint8_t((ic.plugged ? net::kItemPlugged : 0) | (ic.powered ? net::kItemPowered : 0) | (ic.handsetOff ? net::kItemHandsetOff : 0));
		s.socketProp = ic.socketProp;
		s.chestOpen = uint8_t(std::clamp(std::lround(ic.chestOpen * 255.f), 0l, 255l));
		snap.items.push_back(s);
	});
	net::ItemState trolley; // le chariot voyage avec les objets
	trolley.id = kCartItem;
	trolley.kind = 0xff;
	trolley.position = im.cart.position;
	trolley.yaw = im.cart.yaw;
	trolley.state = im.cart.refused;
	trolley.heldBy = im.cart.pusher;
	trolley.velocity = im.physics.GetBody(im.cart.body).velocity;
	snap.items.push_back(trolley);
	im.Each<MonsterC>(im.monsters, [&](uint16_t id, const TransformC &t, const physics::Body &, const MonsterC &m) {
		net::EnemyState s;
		s.id = id;
		s.kind = uint8_t(m.brain.Kind());
		s.position = t.position;
		s.investigateTarget = m.brain.Goal();
		s.yaw = t.yaw;
		s.state = uint8_t(m.brain.State());
		s.targetPlayer = uint8_t(m.brain.Target());
		s.alert = m.brain.Awareness();
		s.health = m.brain.Kind() == Species::FleshMass ? float(m.heads) : 100.f;
		snap.enemies.push_back(s);
	});
	for (size_t i = 0; i < im.doors.size(); ++i)
		snap.objects.push_back({im.level.doors[i].id, uint8_t(im.doors[i].opening), uint8_t(std::lround(im.doors[i].open * 255.f))});
	for (size_t i = 0; i < im.rubble.size(); ++i)
		snap.objects.push_back({im.level.rubble[i].id, uint8_t(im.rubble[i].cleared >= 1.f), uint8_t(im.rubble[i].cleared * 255.f)});
	for (size_t i = 0; i < im.systems.size(); ++i)
		snap.objects.push_back({im.level.systems[i].id, uint8_t((im.systems[i].repaired ? 1 : 0) | (im.systems[i].work > 0.f ? 2 : 0)), uint8_t(std::lround(im.systems[i].progress * 255.f))});
	if (im.level.elevator) {
		snap.objects.push_back({kLiftObject, uint8_t(uint8_t(im.lift.phase) | (im.lift.at << 4)), uint8_t(std::lround(-im.lift.height / im.level.elevator->drop * 255.f))});
		snap.objects.push_back({kGateObject, uint8_t(std::lround(im.lift.gates[0] * 255.f)), uint8_t(std::lround(im.lift.gates[1] * 255.f))});
	}
	if (im.water.drained > 0.f)
		snap.objects.push_back({kWaterObject, uint8_t(im.water.drained >= 1.f), uint8_t(std::lround(im.water.drained * 255.f))});
	if (im.platform.clock >= 0.f)
		snap.objects.push_back({kPlatformObject, 1, uint8_t(std::min(255.f, im.platform.clock * 10.f))});
	if (im.fireAlarm.active) {
		const float t = std::clamp(im.fireAlarm.elapsed / std::max(1.f, im.fireAlarm.duration), 0.f, 1.f);
		snap.objects.push_back({kFireAlarmObject, uint8_t(1 | (im.fireAlarm.sprinklers ? 2 : 0)), uint8_t(std::lround(t * 255.f))});
	}
	for (size_t i = 0; i < im.phones.size() && snap.objects.size() < net::kMaxObjectsInSnapshot; ++i) {
		const PhoneBoothState &p = im.phones[i];
		const int peer = p.peer == 0xffff ? -1 : im.PhoneIndex(p.peer);
		const uint8_t peerBits = uint8_t(std::clamp(peer + 1, 0, 63));
		const uint8_t state = uint8_t((uint8_t(p.state) & 3u) | (peerBits << 2));
		const uint8_t progress = uint8_t(std::clamp(std::lround(std::min(p.timer, 35.f) / 35.f * 255.f), 0l, 255l));
		snap.objects.push_back({uint16_t(kPhoneObjectBase | uint16_t(p.prop)), state, progress});
	}
	// Chaises roulantes : inclinaison, bascule et poussée en cours.
	for (size_t i = 0; i < im.level.props.size() && snap.objects.size() < net::kMaxObjectsInSnapshot; ++i) {
		if (im.level.props[i].kind != PropKind::Wheelchair)
			continue;
		const WheelchairState *state = nullptr;
		if (const auto it = im.wheelchairs.find(uint16_t(i)); it != im.wheelchairs.end())
			state = &it->second;
		const uint8_t flags = uint8_t((state && state->tipped ? 1 : 0) | (state && state->pushed ? 2 : 0));
		const float tilt = state ? std::clamp(state->tilt / (kPi * 0.5f), 0.f, 1.f) : 0.f;
		snap.objects.push_back({uint16_t(kWheelchairObjectBase | uint16_t(i)), flags, uint8_t(std::lround(tilt * 255.f))});
	}
	// Un compartiment absent est fermé.
	for (size_t i = 0; i < im.containers.size() && snap.objects.size() < net::kMaxObjectsInSnapshot; ++i)
		if (im.containers[i].opening || im.containers[i].open > 0.f)
			snap.objects.push_back({uint16_t(kContainerObjectBase | uint16_t(i)), uint8_t(im.containers[i].opening), uint8_t(std::lround(im.containers[i].open * 255.f))});
	for (const auto &[prop, m] : im.moved) {
		const PropSpawn &p = im.level.props[prop];
		snap.fixtures.push_back({prop, p.position, p.quarter, uint8_t(m.loose), m.holder});
	}
	const size_t skip = im.recent.size() > net::kMaxEventsInSnapshot ? im.recent.size() - net::kMaxEventsInSnapshot : 0;
	for (size_t i = skip; i < im.recent.size(); ++i) {
		const SimEvent &ev = im.recent[i].second;
		snap.events.push_back({ev.serial, uint8_t(ev.type), ev.kind, ev.detail, ev.surface, ev.player, ev.subject, ev.position, ev.intensity, ev.value});
	}
	return snap;
}

void MissionSimulation::RestoreSnapshot(const net::GameSnapshot &snapshot, uint16_t localPlayer) {
	ApplySnapshot(snapshot, 0); // tous les robots sont restaurés comme distants, positions comprises
	Impl &im = *m_impl;
	im.localPlayer = localPlayer;
	im.inputTrail.clear();
	for (auto &[id, entity] : im.players) // une reprise serveur reste autoritaire pour tous les robots
		if (physics::Body *body = im.BodyOf(im.players, id))
			body->dynamic = !im.Client();
	// Une exploration déjà suffisante mais sans radar reste en attente de la prochaine manche réussie.
	im.radarPending = im.campaignObjective && im.mission.radar == 0 && im.mission.explored >= 40;
}

void MissionSimulation::ApplyMission(const net::MissionState &mission) {
	Impl &im = *m_impl;
	const MapId map = MapId(std::min<uint8_t>(mission.map, uint8_t(MapId::Count) - 1));
	const MapSize mapSize = MapSize(std::min<uint8_t>(mission.mapSize, uint8_t(MapSize::Count) - 1));
	const bool restart = mission.phase == net::kPhaseLobby && im.mission.phase != net::kPhaseLobby;
	const bool campaign = mission.totalObjects >= 20 && im.setup.quota == 0;
	if (restart || map != im.setup.map || mapSize != im.setup.mapSize || mission.seed != im.setup.seed || mission.difficulty != uint8_t(im.setup.difficulty) || mission.campaignLevel != im.setup.campaignLevel ||
		(campaign && mission.rounds != im.setup.rounds) || mission.custom != im.mission.custom) {
		MissionSetup setup;
		setup.map = map;
		setup.mapSize = mapSize;
		setup.seed = mission.seed;
		setup.difficulty = Difficulty(std::min<uint8_t>(mission.difficulty, uint8_t(Difficulty::Count) - 1));
		setup.timeLimit = mission.timeLimitSeconds;
		setup.rounds = mission.rounds;
		setup.campaignLevel = mission.campaignLevel;
		if (setup.difficulty == Difficulty::Custom)
			setup.custom = UnpackMode(mission.custom).value_or(CustomMode{});
		Reset(setup, GameMode::Client);
	}
	im.mission = mission;
}

void MissionSimulation::ApplySnapshot(const net::GameSnapshot &snapshot, uint16_t localPlayer) {
	Impl &im = *m_impl;
	ApplyMission(snapshot.mission);
	im.localPlayer = localPlayer;

	for (const net::PlayerState &s : snapshot.players) {
		const bool fresh = !im.players.contains(s.id);
		if (fresh)
			im.SpawnPlayer(s.id, s.name);
		TransformC &t = *im.Of<TransformC>(im.players, s.id);
		PlayerC &p = *im.Of<PlayerC>(im.players, s.id);
		physics::Body &body = *im.BodyOf(im.players, s.id);
		const bool local = s.id == localPlayer;
		p.name = s.name;
		p.health = s.health;
		p.stamina = s.stamina;
		p.pushing = s.heldItem == kHeldCart;
		p.mate = (s.heldItem & kHeldMate) != 0 ? uint16_t(s.heldItem & ~kHeldMate) : uint16_t(0);
		p.seat = s.heldItem > kHeldSeat && s.heldItem < kHeldCart ? uint8_t(s.heldItem - kHeldSeat) : uint8_t(0);
		p.nook = p.hauling = -1;
		if (p.seat == 0 && !p.pushing && p.mate == 0) {
			if ((s.heldItem & kHeldNook) != 0 && size_t(s.heldItem & (kHeldNook - 1)) < im.containers.size())
				p.nook = int(s.heldItem & (kHeldNook - 1));
			else if ((s.heldItem & kHeldProp) != 0 && size_t(s.heldItem & (kHeldProp - 1)) < im.level.props.size())
				p.hauling = int(s.heldItem & (kHeldProp - 1));
		}
		p.heldItem = p.pushing || p.seat != 0 || s.heldItem >= kHeldProp ? uint16_t(0) : s.heldItem;
		p.carriedBy = 0;
		for (const net::PlayerState &o : snapshot.players)
			if (o.heldItem == uint16_t(kHeldMate | s.id))
				p.carriedBy = o.id;
		body.enabled = p.carriedBy == 0 && p.seat == 0 && p.nook < 0;
		p.tools = s.pockets;
		p.hand = s.hand;
		if (!local || fresh)
			p.slot = s.slot;
		p.voiceDb = s.voiceDb;
		p.voice = (s.flags & net::kPlayerSpeaking) != 0;
		p.tally.collectedValue = s.collectedValue;
		body.dynamic = local;
		if (!local || fresh) {
			p.flags = s.flags;
			p.crouching = (s.flags & (net::kPlayerCrouching | net::kPlayerDowned)) != 0;
			p.sprinting = (s.flags & net::kPlayerSprinting) != 0;
			body.velocity = fresh ? FVector3{} : (s.position - t.position) * 20.f; // 20 instantanés par seconde
			t.position = s.position;
			t.yaw = s.yaw;
			t.pitch = s.pitch;
			body.half.y = p.crouching ? kCrouchHalfHeight : kPlayerHalfHeight;
			body.center = s.position + FVector3{0.f, body.half.y + 0.01f, 0.f};
			if (fresh)
				t.visual = s.position;
			continue;
		}
		if (s.health <= 0.f || p.seat != 0 || p.nook >= 0) { // hors service, à bord du chariot ou caché, il ne prédit rien
			im.inputTrail.clear();
			t.position = s.position;
			body.center = s.position + FVector3{0.f, body.half.y + 0.01f, 0.f};
			body.velocity = {};
			continue;
		}
		// Robot local : l'écart entre ce que l'hôte a calculé et ce qu'on avait prédit pour la même entrée.
		while (!im.inputTrail.empty() && im.inputTrail.front().first < s.lastInputSequence)
			im.inputTrail.pop_front();
		if (im.inputTrail.empty() || im.inputTrail.front().first != s.lastInputSequence)
			continue;
		const FVector3 error = s.position - im.inputTrail.front().second;
		if (error.Length() < 0.1f)
			continue; // le décalage normal entre deux envois
		const FVector3 fix = error.Length() > 1.5f ? error : error * 0.2f;
		body.center += fix;
		t.position += fix;
		for (auto &[sequence, at] : im.inputTrail)
			at += fix;
	}
	for (auto it = im.players.begin(); it != im.players.end();) {
		const uint16_t id = (it++)->first;
		if (std::none_of(snapshot.players.begin(), snapshot.players.end(), [&](const net::PlayerState &s) { return s.id == id; }))
			RemovePlayer(id);
	}

	im.fireAlarm.active = false;
	im.fireAlarm.sprinklers = false;
	im.fireAlarm.elapsed = 0.f;
	for (PhoneBoothState &p : im.phones) {
		p.state = PhoneState::Idle;
		p.peer = 0xffff;
		p.timer = 0.f;
		p.ringTimer = 0.f;
	}
	im.cart.load.clear();
	for (size_t i = 0; i < im.level.props.size(); ++i)
		if (im.level.props[i].kind == PropKind::Wheelchair) {
			WheelchairState &state = im.wheelchairs[uint16_t(i)];
			state.cargo = 0;
			state.tipped = false;
			state.tilt = 0.f;
			state.pushed = false;
		}
	for (const net::ItemState &s : snapshot.items) {
		if (s.id == kCartItem) {
			im.cart.position = s.position;
			im.cart.yaw = s.yaw;
			im.cart.refused = s.state != 0;
			im.cart.pusher = s.heldBy;
			im.cart.speed = std::hypot(s.velocity.x, s.velocity.z);
			physics::Body &body = im.physics.GetBody(im.cart.body);
			body.center = s.position + FVector3{0.f, body.half.y, 0.f};
			im.FitCart();
			body.ignoreUser = s.heldBy != 0 ? kPlayerUser + s.heldBy : physics::kWorld;
			continue;
		}
		if (s.id >= kFirstTool && s.id < kHeldProp && s.kind < uint8_t(ItemKind::Count) && !im.items.contains(s.id)) { // outils, papier ou objets créés en jeu
			LootSpawn spawn;
			spawn.id = s.id;
			spawn.kind = ItemKind(s.kind);
			spawn.half = ItemDef(spawn.kind).half;
			spawn.center = s.position;
			spawn.yaw = s.yaw;
			im.SpawnItem(spawn);
		}
		ItemC *ic = im.Of<ItemC>(im.items, s.id);
		if (!ic)
			continue;
		im.SetKind(s.id, ItemKind(std::min<uint8_t>(s.kind, uint8_t(ItemKind::Count) - 1))); // l'hôte adapte les objets à l'escouade
		im.Of<TransformC>(im.items, s.id)->position = s.position;
		ic->yaw = s.yaw;
		ic->integrity = float(s.integrity) * 0.1f;
		ic->state = s.state;
		ic->rotation = s.rotation;
		if (!(s.rotation == math::FQuaternion{}))
			ic->oriented = true;
		ic->plugged = (s.flags & net::kItemPlugged) != 0;
		ic->powered = (s.flags & net::kItemPowered) != 0;
		ic->handsetOff = (s.flags & net::kItemHandsetOff) != 0;
		ic->socketProp = s.socketProp;
		ic->chestOpen = float(s.chestOpen) / 255.f;
		// Caché, un objet voyage avec le rang de son compartiment à la place du porteur.
		const bool hidden = s.state == net::kItemHidden;
		const bool mounted = s.state == net::kItemMounted;
		ic->heldBy = hidden || mounted ? uint16_t(0) : s.heldBy;
		ic->container = hidden && s.heldBy < im.containers.size() ? int(s.heldBy) : -1;
		ic->wheelchair = mounted ? int(s.heldBy) : -1;
		if (mounted && s.heldBy < im.level.props.size() && im.level.props[s.heldBy].kind == PropKind::Wheelchair)
			im.wheelchairs[s.heldBy].cargo = s.id;
		if (s.state == net::kItemStored) {
			im.cart.load.push_back(s.id);
			const float a = im.cart.yaw + kPi, ca = std::cos(a), sa = std::sin(a);
			const FVector3 delta = s.position - im.cart.position;
			ic->slot = {delta.x * ca - delta.z * sa, delta.y, delta.x * sa + delta.z * ca};
			ic->localRotation = (FQuaternion::AxisAngle({0.f, 1.f, 0.f}, -im.cart.yaw) * s.rotation).Normalized();
		}
		physics::Body &body = *im.BodyOf(im.items, s.id);
		body.center = s.position;
		body.velocity = s.state == net::kItemWorld ? s.velocity : FVector3{};
		// Un objet tenu, rangé, caché ou porté par une chaise ne gêne pas le robot prédit qui le porte.
		body.enabled = s.state == net::kItemWorld;
	}

	im.Each<ItemC>(im.items, [&](uint16_t, const TransformC &, const physics::Body &, ItemC &ic) { ic.tools.clear(); });
	im.Each<ItemC>(im.items, [&](uint16_t id, const TransformC &, const physics::Body &, const ItemC &ic) {
		if (ItemC *box = ic.state == net::kItemPacked ? im.Of<ItemC>(im.items, ic.heldBy) : nullptr)
			box->tools.push_back(id);
	});
	im.WeighCart();

	std::vector<uint16_t> alive;
	for (const net::EnemyState &s : snapshot.enemies) {
		const Species species = Species(std::min<uint8_t>(s.kind, uint8_t(Species::Count) - 1));
		if (!im.monsters.contains(s.id))
			(void)im.SpawnMonster(species, s.position, s.id);
		TransformC &t = *im.Of<TransformC>(im.monsters, s.id);
		MonsterC &m = *im.Of<MonsterC>(im.monsters, s.id);
		physics::Body &body = *im.BodyOf(im.monsters, s.id);
		m.speed = FlatDistance(s.position, t.position) * 20.f;
		t.position = s.position;
		t.yaw = m.yaw = s.yaw;
		m.brain.Mirror(AIState(std::min<uint8_t>(s.state, uint8_t(AIState::Count) - 1)), s.targetPlayer, s.alert, s.investigateTarget);
		if (species == Species::FleshMass)
			m.heads = uint8_t(std::clamp(std::lround(s.health), 0l, 6l));
		body.center = s.position + FVector3{0.f, body.half.y, 0.f};
		alive.push_back(s.id);
	}
	std::vector<uint16_t> gone;
	for (const auto &[id, entity] : im.monsters)
		if (std::ranges::find(alive, id) == alive.end())
			gone.push_back(id);
	for (const uint16_t id : gone) // têtes éclatées ou masse effondrée, disparues de l'instantané
		im.RemoveMonster(id);

	for (const net::FixtureState &f : snapshot.fixtures)
		im.MirrorProp(f.id, f.position, f.turn, f.state != 0, f.holder);

	for (ContainerState &c : im.containers) {
		c.opening = false;
		c.goal = 0.f;
	}
	bool running = false;
	for (const net::ObjectState &o : snapshot.objects) {
		const float share = float(o.progress) / 255.f;
		if (o.id == kLiftObject && im.level.elevator) {
			im.lift.phase = LiftState::Phase(std::min<uint8_t>(o.state & 15, uint8_t(LiftState::Phase::Opening)));
			im.lift.at = o.state >> 4 != 0 ? 1 : 0;
			// Le client fait avancer le plateau lui-même ; il ne se recale que s'il a pris de l'écart.
			if (const float height = -share * im.level.elevator->drop; std::abs(height - im.lift.height) > (im.lift.Moving() ? 0.2f : 0.02f))
				im.lift.height = height;
			im.PlaceLift();
			continue;
		}
		if (o.id == kGateObject && im.level.elevator) {
			im.lift.gates = {float(o.state) / 255.f, share};
			im.PlaceLift();
			continue;
		}
		if (o.id == kWaterObject) {
			if (std::abs(im.water.drained - share) > 0.03f || o.state != 0)
				im.water.drained = o.state != 0 && im.water.drained < 1.f ? 0.9999f : std::max(im.water.drained, share);
			continue;
		}
		if (o.id == kPlatformObject) {
			running = true;
			if (const float t = float(o.progress) * 0.1f; std::abs(im.platform.clock - t) > 0.4f)
				im.platform.clock = t;
			continue;
		}
		if (o.id == kFireAlarmObject) {
			im.fireAlarm.active = (o.state & 1) != 0;
			im.fireAlarm.sprinklers = im.fireAlarm.active && (o.state & 2) != 0;
			im.fireAlarm.elapsed = share * im.fireAlarm.duration;
			continue;
		}
		if ((o.id & 0xf000u) == kPhoneObjectBase) {
			const size_t prop = size_t(o.id & 0x0fffu);
			const int index = im.PhoneIndex(uint16_t(prop));
			if (index >= 0) {
				PhoneBoothState &p = im.phones[size_t(index)];
				p.state = PhoneState(o.state & 3u);
				const uint8_t peerBits = uint8_t(o.state >> 2);
				p.peer = peerBits > 0 && size_t(peerBits - 1) < im.phones.size() ? im.phones[size_t(peerBits - 1)].prop : 0xffff;
				p.timer = share * 35.f;
				p.ringTimer = 0.4f;
			}
			continue;
		}
		if (o.id >= kWheelchairObjectBase && o.id < kContainerObjectBase) {
			const size_t prop = size_t(o.id & uint16_t(~kWheelchairObjectBase));
			if (prop < im.level.props.size() && im.level.props[prop].kind == PropKind::Wheelchair) {
				WheelchairState &state = im.wheelchairs[uint16_t(prop)];
				state.tipped = (o.state & 1) != 0;
				state.pushed = (o.state & 2) != 0;
				state.tilt = share * kPi * 0.5f;
			}
			continue;
		}
		if (const int system = im.SystemAt(o.id); system >= 0) {
			SystemState &s = im.systems[size_t(system)];
			s.progress = share;
			s.work = (o.state & 2) != 0 ? 0.25f : 0.f;
			if ((o.state & 1) != 0)
				im.Restore(size_t(system), 0);
			continue;
		}
		if ((o.id & kContainerObjectBase) != 0) {
			const size_t index = size_t(o.id & uint16_t(~kContainerObjectBase));
			if (index < im.containers.size()) {
				im.containers[index].opening = o.state != 0;
				im.containers[index].goal = float(o.progress) / 255.f;
			}
			continue;
		}
		for (size_t i = 0; i < im.doors.size(); ++i)
			if (im.level.doors[i].id == o.id) {
				const float open = float(o.progress) / 255.f;
				im.doors[i].opening = o.state != 0;
				if (open != im.doors[i].open) {
					im.doors[i].open = open;
					im.PlaceDoor(i);
				}
			}
		for (size_t i = 0; i < im.rubble.size(); ++i)
			if (im.level.rubble[i].id == o.id) {
				im.rubble[i].cleared = o.state != 0 ? 1.f : float(o.progress) / 255.f;
				if (o.state != 0)
					im.physics.SetMeshEnabled(im.rubble[i].mesh, false);
			}
	}

	if (!running)
		im.platform = {};

	for (const net::WorldEvent &e : snapshot.events) {
		if (e.serial <= im.lastSerial)
			continue;
		im.lastSerial = e.serial;
		SimEvent ev;
		ev.type = SimEvent::Type(std::min<uint8_t>(e.type, uint8_t(SimEvent::Type::Count) - 1));
		ev.player = e.player;
		ev.subject = e.subject;
		ev.kind = e.kind;
		ev.detail = e.detail;
		ev.surface = e.surface;
		ev.position = e.position;
		ev.intensity = e.intensity;
		ev.value = e.value;
		ev.serial = e.serial;
		im.events.push_back(ev);
		// Rejoué dans le champ acoustique : jauge et indicateur de menace vivent aussi chez le client.
		using T = SimEvent::Type;
		const bool creature = ev.type == T::Growl || ((ev.type == T::DoorStuck || ev.type == T::PropKnock) && ev.player == 0) || ev.type == T::Scream || ev.type == T::Alert || ev.type == T::Swing || (ev.type == T::Footstep && ev.player == 0);
		if (ev.intensity > 30.f)
			im.MakeNoise(creature ? audio::NoiseSourceKind::Enemy : audio::NoiseSourceKind::Other, ev.position, ev.intensity, 0.4f, 6000.f, creature ? uint16_t(0) : ev.player);
	}
}

void MissionSimulation::RememberInput(uint16_t localPlayer, uint32_t sequence) {
	if (const TransformC *t = m_impl->Of<TransformC>(m_impl->players, localPlayer)) {
		m_impl->inputTrail.push_back({sequence, t->position});
		if (m_impl->inputTrail.size() > 120)
			m_impl->inputTrail.pop_front();
	}
}

} // namespace mute
