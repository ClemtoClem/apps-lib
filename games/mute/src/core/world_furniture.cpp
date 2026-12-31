// Meubles que l'on déplace, portes qu'ils bloquent, et cachettes derrière leurs portes.
#include <algorithm>
#include <cmath>

#include "world_impl.hpp"

namespace mute {

namespace {

constexpr float kHaulRange = 1.5f;		///< entre le robot et le bord du meuble à saisir (m)
constexpr float kHandGap = 0.05f;		///< entre eux une fois la prise assurée (m)
constexpr float kRobotHalf = 0.28f;
constexpr float kDragForce = 520.f;		///< effort horizontal maximal (N)
constexpr float kWheelShare = 0.35f;	///< part de sa masse que fait sentir un meuble à roulettes
constexpr float kLooseSpeed = 0.06f, kLooseSeconds = 0.12f; ///< immobile depuis ce temps, il rejoint le décor

/// Emprise au sol qui se recouvre, avec une marge.
bool Above(const FVector3 &a, const FVector3 &ha, const FVector3 &b, const FVector3 &hb, float margin) {
	return std::abs(a.x - b.x) < ha.x + hb.x + margin && std::abs(a.z - b.z) < ha.z + hb.z + margin;
}

/// Bruit d'un meuble qu'on traîne à `speed` (dB à 1 m) : sa masse d'abord, puis les deux matières.
float HaulNoiseDb(float speed, float kg, PropKind kind, SurfaceMaterial own, SurfaceMaterial ground) {
	using enum SurfaceMaterial;
	const float mine = kind == PropKind::CardboardBox ? -5.f : own == Metal ? 4.f : own == Fabric ? -5.f : 0.f;
	const float under = ground == Metal ? 4.f : ground == Concrete || ground == Ceramic ? 2.f : ground == Fabric ? -7.f : 0.f;
	return 38.f + 14.f * std::log10(std::max(2.f, kg)) + 10.f * std::log10(std::max(0.2f, speed)) + mine + under - (PropDef(kind).wheels ? 13.f : 0.f);
}

} // namespace

// ── Portes bloquées ──────────────────────────────────────────────────────────

int MissionSimulation::Impl::Obstacle(size_t door) const {
	const Door &d = level.doors[door];
	for (size_t i = 0; i < level.props.size(); ++i) {
		const PropSpawn &p = level.props[i];
		if (!Movable(p.kind) || FlatDistance(p.position, d.center) > d.width + 1.6f || std::abs(p.position.y - d.center.y) > 2.2f)
			continue;
		const FVector3 h = p.Half();
		if (SweepsOver(d, {p.position - FVector3{h.x, 0.f, h.z}, p.position + FVector3{h.x, 2.f * h.y, h.z}}))
			return int(i);
	}
	return -1;
}

void MissionSimulation::Impl::RefreshBars() {
	for (size_t i = 0; i < doors.size(); ++i)
		level.nav.SetBarred(level.doors[i].id, !doors[i].opening && Obstacle(i) >= 0);
}

// ── Prise ────────────────────────────────────────────────────────────────────

float MissionSimulation::Impl::HaulKg(size_t prop) const {
	float kg = PropDef(level.props[prop].kind).massKg;
	for (const auto &entry : items) {
		const ItemC &ic = *Of<ItemC>(items, entry.first);
		if (ic.riding == int(prop) || ic.wheelchair == int(prop) || (ic.state == net::kItemHidden && ic.container >= 0 && containers[size_t(ic.container)].prop == prop))
			kg += ItemDef(ic.kind).massKg;
	}
	for (const auto &entry : players)
		if (const PlayerC &p = *Of<PlayerC>(players, entry.first); p.nook >= 0 && containers[size_t(p.nook)].prop == prop)
			kg += kRobotKg;
	return kg;
}

float MissionSimulation::Impl::HaulReach(size_t prop, float yaw) const noexcept {
	const FVector3 h = level.props[prop].Half(), way = ForwardXZ(yaw);
	const auto along = [](float half, float share) { return std::abs(share) > 1e-3f ? (half + kRobotHalf) / std::abs(share) : 1e9f; };
	return std::min(along(h.x, way.x), along(h.z, way.z)) + kHandGap;
}

float MissionSimulation::Impl::HaulPace(const PlayerC &p, const FVector3 &feet, const FVector3 &wish) const {
	const size_t prop = size_t(p.hauling);
	const float kg = HaulKg(prop) * (PropDef(level.props[prop].kind).wheels ? kWheelShare : 1.f) * (0.4f + 0.5f * rules.Of(RobotTrait::Strength)); // la force d'un robot ordinaire vaut 1,2
	const float pace = std::clamp(1.f / (1.f + kg / 45.f), 0.25f, 0.95f);
	// Calé, il retient le robot ; à la traîne, il l'empêche de partir sans lui.
	const FVector3 to = level.props[prop].position - feet;
	const float yaw = std::atan2(-to.x, -to.z), away = std::hypot(to.x, to.z) - HaulReach(prop, yaw);
	const float toward = wish.Dot(ForwardXZ(yaw));
	const float held = toward > 0.2f ? std::clamp((-away - 0.03f) / 0.2f, 0.f, 1.f) : toward < -0.2f ? std::clamp((away - 0.6f) / 0.4f, 0.f, 1.f) : 0.f;
	return pace * (1.f - held);
}

SimEvent &MissionSimulation::Impl::TellProp(SimEvent::Type type, size_t prop, float db, float seconds, uint16_t player) {
	const PropSpawn &p = level.props[prop];
	const SurfaceMaterial own = PropMaterial(p.kind), ground = ContactMaterialOf(level.FloorAt(p.position + FVector3{0.f, 0.05f, 0.f}));
	const FVector3 at = p.position + FVector3{0.f, 0.3f, 0.f};
	if (db > 0.f)
		MakeNoise(player != 0 ? audio::NoiseSourceKind::Impact : audio::NoiseSourceKind::Enemy, at, db, seconds, ContactLowPassHz(own, ground), player);
	SimEvent &ev = Emit(type, at, db);
	ev.player = player;
	ev.subject = uint16_t(prop);
	ev.kind = uint8_t(p.kind);
	ev.detail = uint8_t(own);
	ev.surface = uint8_t(ground);
	return ev;
}

MovedProp &MissionSimulation::Impl::Loosen(size_t prop) {
	const PropSpawn &p = level.props[prop];
	const auto [it, first] = moved.try_emplace(uint16_t(prop));
	MovedProp &m = it->second;
	if (m.loose)
		return m;
	if (first) {
		physics.RemoveTriangles(kMovableUser + prop);
		m.visual = p.position;
		m.visualYaw = p.Yaw();
	} else if (m.mesh >= 0) {
		physics.RemoveMesh(std::exchange(m.mesh, -1));
	}
	LiftProp(level, prop);
	const FVector3 half = p.Half();
	const PropDefinition &def = PropDef(p.kind);
	if (m.body < 0) {
		physics::Body body;
		body.bounce = 0.f;
		body.stepHeight = 0.12f; // un seuil, pas une marche : on ne hisse pas un meuble à l'étage
		body.user = kMovableUser + prop;
		m.body = physics.AddBody(body);
	}
	physics::Body &body = physics.GetBody(m.body);
	body.half = half;
	body.center = p.position + FVector3{0.f, half.y + 0.004f, 0.f};
	body.mass = def.massKg;
	body.velocity = {};
	body.friction = 0.9f;
	body.ignoreUser = physics::kWorld;
	body.grounded = true;
	body.dynamic = !Client();
	body.enabled = !Client(); // chez un client, seul l'hôte le fait bouger
	m.loose = true;
	m.home = p.position;
	m.rest = m.strain = m.knock = 0.f;
	if (Client())
		return m;
	// Ce qui est posé dessus l'accompagne.
	const float top = p.position.y + (def.surface > 0.f ? def.surface : def.size.y);
	Each<ItemC>(items, [&](uint16_t id, TransformC &, physics::Body &load, ItemC &ic) {
		const float foot = load.center.y - load.half.y;
		if (ic.state != net::kItemWorld || !ic.carriers.empty() || ic.riding >= 0 || !Above(load.center, {}, p.position, half, 0.02f) || foot < p.position.y - 0.05f || foot > top + 0.7f)
			return;
		ic.riding = int(prop);
		load.enabled = false;
		load.velocity = {};
		m.cargo.emplace_back(id, load.center - p.position);
	});
	const float lid = p.position.y + def.size.y;
	for (size_t i = 0; i < level.props.size(); ++i) // un carton empilé perd son appui
		if (const PropSpawn &o = level.props[i]; i != prop && Movable(o.kind) && std::abs(o.position.y - lid) < 0.06f && Above(o.position, o.Half(), p.position, half, 0.f))
			(void)Loosen(i);
	RefreshBars();
	return m;
}

void MissionSimulation::Impl::DropCargo(MovedProp &m, bool scattered) {
	for (const auto &[id, place] : std::exchange(m.cargo, {})) {
		ItemC *ic = Of<ItemC>(items, id);
		if (!ic || ic->riding < 0)
			continue;
		ic->riding = -1;
		physics::Body &load = *BodyOf(items, id);
		load.enabled = ic->state == net::kItemWorld;
		load.velocity = physics.GetBody(m.body).velocity;
		ic->wasAirborne = scattered;
	}
}

void MissionSimulation::Impl::Fix(size_t prop) {
	MovedProp &m = moved.at(uint16_t(prop));
	PropSpawn &p = level.props[prop];
	physics::Body &body = physics.GetBody(m.body);
	p.position = body.center - FVector3{0.f, body.half.y, 0.f};
	p.room = level.RoomAt(p.position + FVector3{0.f, 0.1f, 0.f});
	DropCargo(m, false);
	body.enabled = false;
	m.loose = false;
	std::vector<FVector3> shape;
	for (const math::FAABB &b : PropBoxes(p)) {
		const auto box = BoxTriangles(b.min, b.max);
		shape.insert(shape.end(), box.begin(), box.end());
	}
	if (!shape.empty())
		m.mesh = physics.AddMesh(shape, math::FMatrix4::Identity(), kMovableUser + prop);
	RefreshBars();
	SettleProp(level, prop);
}

void MissionSimulation::Impl::MirrorProp(size_t prop, const FVector3 &position, uint8_t quarter, bool loose, uint16_t holder) {
	if (prop >= level.props.size() || !Movable(level.props[prop].kind))
		return;
	PropSpawn &p = level.props[prop];
	const bool still = moved.contains(uint16_t(prop)) && !moved.at(uint16_t(prop)).loose && !loose && p.quarter == quarter && p.position.Distance(position) < 1e-3f;
	if (still)
		return;
	MovedProp &m = Loosen(prop);
	p.position = position;
	p.quarter = quarter & 3;
	m.holder = holder;
	physics::Body &body = physics.GetBody(m.body);
	body.half = p.Half();
	body.center = position + FVector3{0.f, body.half.y, 0.f};
	if (!loose)
		Fix(prop);
}

bool MissionSimulation::Impl::InArms(const FVector3 &feet, size_t prop) const noexcept {
	const FVector3 to = level.props[prop].position - feet, half = level.props[prop].Half();
	return std::hypot(std::max(0.f, std::abs(to.x) - half.x), std::max(0.f, std::abs(to.z) - half.z)) < kHaulRange && std::abs(to.y) < 1.2f;
}

bool MissionSimulation::Impl::Haul(uint16_t playerId, size_t prop) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	if (!Active() || !p || p->health <= 0.f || Busy(*p) || prop >= level.props.size() || !Movable(level.props[prop].kind))
		return false;
	const auto known = moved.find(uint16_t(prop));
	if ((known != moved.end() && known->second.holder != 0) || (known == moved.end() && moved.size() >= net::kMaxFixturesInSnapshot))
		return false;
	const PropSpawn &spawn = level.props[prop];
	const FVector3 feet = Of<TransformC>(players, playerId)->position, to = spawn.position - feet, half = spawn.Half();
	if (!InArms(feet, prop))
		return false;
	// Personne dessous, dedans ni dessus.
	const FVector3 inner = half - FVector3{0.04f, 0.f, 0.04f};
	const math::FAABB room{spawn.position - FVector3{inner.x, 0.f, inner.z}, spawn.position + FVector3{inner.x, 2.f * half.y + 0.08f, inner.z}};
	bool busy = false;
	const auto check = [&](uint16_t, const TransformC &, const physics::Body &b, const auto &) { busy = busy || (b.enabled && room.Intersects(b.Bounds())); };
	Each<PlayerC>(players, check);
	Each<MonsterC>(monsters, check);
	if (busy) {
		TellProp(SimEvent::Type::PropRefused, prop, 0.f, 0.f, playerId).detail = 0;
		return false;
	}
	for (size_t k = 0, first = size_t(std::max(0, firstContainer[prop])); firstContainer[prop] >= 0 && k < CompartmentsOf(spawn.kind).size(); ++k)
		UseContainer(first + k, false, true, false, playerId); // on ne traîne pas une armoire portes battantes
	MovedProp &m = Loosen(prop);
	physics::Body &body = physics.GetBody(m.body);
	body.friction = 0.02f; // tenu, c'est l'effort du robot qui le freine
	body.ignoreUser = kPlayerUser + playerId;
	m.holder = m.lastHolder = playerId;
	m.bearing = std::atan2(-to.x, -to.z);
	m.offset = WrapAngle(m.bearing - Of<TransformC>(players, playerId)->yaw);
	m.slack = std::clamp(std::hypot(to.x, to.z) - HaulReach(prop, m.bearing), 0.f, kHaulRange);
	m.strain = 0.f;
	p->hauling = int(prop);
	Emit(SimEvent::Type::Grab, spawn.position + FVector3{0.f, 0.6f, 0.f}, 38.f).player = playerId;
	return true;
}

void MissionSimulation::Impl::LetGoProp(uint16_t playerId) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	if (!p || p->hauling < 0)
		return;
	const auto it = moved.find(uint16_t(std::exchange(p->hauling, -1)));
	if (it == moved.end() || it->second.holder != playerId)
		return;
	MovedProp &m = it->second;
	m.holder = 0;
	m.rest = 0.f;
	physics::Body &body = physics.GetBody(m.body);
	body.friction = 0.9f;
	Emit(SimEvent::Type::Drop, level.props[it->first].position + FVector3{0.f, 0.5f, 0.f}, 38.f).player = playerId;
}

bool MissionSimulation::Impl::TurnProp(uint16_t playerId) {
	const PlayerC &p = *Of<PlayerC>(players, playerId);
	if (p.hauling < 0)
		return false;
	const size_t prop = size_t(p.hauling);
	MovedProp &m = moved.at(uint16_t(prop));
	PropSpawn &spawn = level.props[prop];
	physics::Body &body = physics.GetBody(m.body), tried = body;
	const uint8_t before = spawn.quarter;
	spawn.quarter = (spawn.quarter + 1) & 3;
	tried.half = spawn.Half();
	const FVector3 base{body.center.x, body.center.y + 0.02f, body.center.z}, feet = Of<TransformC>(players, playerId)->position, way = ForwardXZ(m.bearing);
	const float reach = HaulReach(prop, m.bearing) + 0.01f;
	const FVector3 hands{feet.x + way.x * reach, base.y, feet.z + way.z * reach};
	const FVector3 side = RightXZ(m.bearing);
	for (const FVector3 &from : {hands, base})
		for (const FVector3 &off : {FVector3{}, side * 0.2f, side * -0.2f, side * 0.45f, side * -0.45f, way * 0.25f}) {
			tried.center = from + off;
			if (physics.Blocked(tried, m.body) || !ClearSight(base, tried.center))
				continue;
			body.half = tried.half;
			body.center = tried.center;
			spawn.position = body.center - FVector3{0.f, body.half.y, 0.f};
			for (auto &[id, place] : m.cargo) { // l'avant (+z) passe vers +x
				place = {place.z, place.y, -place.x};
				ItemC &ic = *Of<ItemC>(items, id);
				physics::Body &load = *BodyOf(items, id);
				std::swap(ic.half.x, ic.half.z);
				load.half = ic.half;
				ic.yaw = WrapAngle(ic.yaw + kPi * 0.5f);
			}
			const FVector3 to = spawn.position - feet;
			m.bearing = std::atan2(-to.x, -to.z);
			m.offset = WrapAngle(m.bearing - Of<TransformC>(players, playerId)->yaw);
			m.slack = 0.f;
			const SurfaceMaterial ground = ContactMaterialOf(level.FloorAt(spawn.position + FVector3{0.f, 0.05f, 0.f}));
			const float db = HaulNoiseDb(0.6f, HaulKg(prop), spawn.kind, PropMaterial(spawn.kind), ground) - (p.crouching ? 8.f : 0.f);
			TellProp(SimEvent::Type::PropSlide, prop, std::max(26.f, db), 0.4f, playerId).value = 0.6f;
			if (IsToolCabinet(spawn.kind)) {
				int tools = 0;
				for (size_t k = 0; k < CompartmentsOf(spawn.kind).size(); ++k) {
					const int index = ContainerAt(int(prop), int(k));
					if (index < 0)
						continue;
					const uint16_t occ = Occupant(size_t(index));
					if (const ItemC *ic = Of<ItemC>(items, occ); ic && IsTool(ic->kind))
						++tools;
				}
				const float rattleDb = std::clamp(34.f + 3.2f * float(tools), 30.f, 68.f) - (p.crouching ? 6.f : 0.f);
				const FVector3 at = spawn.position + FVector3{0.f, 1.0f, 0.f};
				MakeNoise(audio::NoiseSourceKind::Other, at, rattleDb, 0.25f, 5200.f, playerId);
				SimEvent &rattle = Emit(SimEvent::Type::RotationStep, at, rattleDb);
				rattle.player = playerId;
				rattle.subject = uint16_t(prop);
				rattle.kind = uint8_t(spawn.kind);
				rattle.detail = uint8_t(SurfaceMaterial::Metal);
				rattle.surface = uint8_t(SurfaceMaterial::Metal);
				rattle.value = float(tools);
			}
			return true;
		}
	spawn.quarter = before;
	TellProp(SimEvent::Type::PropRefused, prop, 0.f, 0.f, playerId).detail = 1;
	return false;
}

// ── Mouvement ────────────────────────────────────────────────────────────────

void MissionSimulation::Impl::UpdateHauling(float dt) {
	for (auto &[prop, m] : moved) {
		if (m.holder == 0)
			continue;
		physics::Body &body = physics.GetBody(m.body);
		const PlayerC &p = *Of<PlayerC>(players, m.holder);
		const TransformC &t = *Of<TransformC>(players, m.holder);
		const float kg = HaulKg(prop) * (PropDef(level.props[prop].kind).wheels ? kWheelShare : 1.f), gentle = p.crouching ? 0.6f : 1.f;
		body.mass = std::max(4.f, HaulKg(prop));
		// Il suit le regard, d'autant plus lentement qu'il est lourd.
		const float turn = std::clamp(70.f / std::max(10.f, kg), 0.7f, 3.6f) * gentle * dt;
		const float swing = std::clamp(WrapAngle(t.yaw + m.offset - m.bearing), -turn, turn);
		const FVector3 forward = ForwardXZ(m.bearing), hands = BodyOf(players, m.holder)->velocity;
		m.slack = std::max(0.f, m.slack - std::max(0.f, hands.Dot(forward)) * dt); // il s'en approche avant de le pousser
		const float now = HaulReach(prop, m.bearing) + m.slack, next = HaulReach(prop, m.bearing + swing) + m.slack;
		const FVector3 before = t.position + forward * now, target = t.position + ForwardXZ(m.bearing + swing) * next;
		const FVector3 here = body.center - FVector3{0.f, body.half.y, 0.f}, lag{before.x - here.x, 0.f, before.z - here.z};
		const float gap = lag.Length();
		if (gap < 0.45f)
			m.bearing = WrapAngle(m.bearing + swing); // on attend celui qui traîne
		const FVector3 vel{body.velocity.x, 0.f, body.velocity.z};
		m.strain = gap > 0.7f && vel.Length() < 0.2f ? m.strain + dt : 0.f;
		if (p.health <= 0.f || m.strain > 1.f || gap > 1.6f || std::abs(t.position.y - here.y) > 1.1f) {
			LetGoProp(m.holder);
			continue;
		}
		const FVector3 orbit = gap < 0.45f ? (target - before) / dt : FVector3{};
		const FVector3 want = FVector3{hands.x, 0.f, hands.z} * (m.slack > 0.f && hands.Dot(forward) > 0.f ? 0.f : 1.f) + orbit + lag * 7.f;
		FVector3 step = (want - vel) * std::min(1.f, 16.f * dt);
		if (const float most = kDragForce * gentle / std::max(12.f, kg) * dt; step.Length() > most)
			step = step.Normalized() * most;
		body.velocity.x += step.x;
		body.velocity.z += step.z;
	}
}

void MissionSimulation::Impl::SettleFurniture(float dt) {
	std::vector<uint16_t> still;
	for (auto &[prop, m] : moved) {
		if (!m.loose)
			continue;
		physics::Body &body = physics.GetBody(m.body);
		PropSpawn &p = level.props[prop];
		if (body.center.y < -8.f || !std::isfinite(body.center.LengthSq())) { // hors du monde : il revient
			body.center = m.home + FVector3{0.f, body.half.y + 0.02f, 0.f};
			body.velocity = {};
			LetGoProp(m.holder);
		}
		p.position = body.center - FVector3{0.f, body.half.y, 0.f};
		const PlayerC *by = Of<PlayerC>(players, m.lastHolder);
		const bool careful = by && by->crouching;
		const float kg = HaulKg(prop), speed = std::hypot(body.velocity.x, body.velocity.z);
		const SurfaceMaterial own = PropMaterial(p.kind), ground = ContactMaterialOf(level.FloorAt(p.position + FVector3{0.f, 0.05f, 0.f}));
		m.scrape = std::max(0.f, m.scrape - dt);
		m.knock = std::max(0.f, m.knock - dt);
		if (body.grounded && speed > 0.22f && m.scrape <= 0.f) {
			m.scrape = 0.3f;
			const float db = HaulNoiseDb(speed, kg, p.kind, own, ground) - (careful ? 8.f : 0.f);
			TellProp(SimEvent::Type::PropSlide, prop, std::clamp(db, 26.f, 76.f), 0.32f, m.lastHolder).value = speed;
		}
		if (body.impact > 1.1f && m.knock <= 0.f) {
			m.knock = 0.45f;
			const float db = HaulNoiseDb(body.impact * body.impact, kg, p.kind, own, ground) + 8.f; // l'énergie du choc
			TellProp(SimEvent::Type::PropKnock, prop, std::clamp(db, 34.f, 88.f), 0.3f, m.lastHolder).value = body.impact;
			if (body.impact > 1.7f)
				DropCargo(m, true); // la secousse fait tomber ce qui était posé dessus
		}
		for (const auto &[id, place] : m.cargo) {
			physics::Body &load = *BodyOf(items, id);
			load.center = Of<TransformC>(items, id)->position = p.position + place;
			load.velocity = {};
		}
		if (m.holder != 0)
			continue;
		if (body.ignoreUser != physics::kWorld) {
			const physics::Body *last = BodyOf(players, uint16_t(body.ignoreUser - kPlayerUser));
			if (!last || !last->enabled || !last->Bounds().Intersects(body.Bounds()))
				body.ignoreUser = physics::kWorld;
		}
		m.rest = body.grounded && speed < kLooseSpeed && !(lift.Moving() && OnLift(p.position)) ? m.rest + dt : 0.f;
		if (m.rest < kLooseSeconds)
			continue;
		// Il ne se fige pas à travers quelqu'un.
		const std::vector<math::FAABB> boxes = PropBoxes(p);
		bool busy = false;
		const auto check = [&](uint16_t, const TransformC &, const physics::Body &b, const auto &) {
			const math::FAABB own_{b.center - b.half + FVector3{0.03f, 0.03f, 0.03f}, b.center + b.half - FVector3{0.03f, 0.03f, 0.03f}};
			busy = busy || (b.enabled && std::ranges::any_of(boxes, [&](const math::FAABB &box) { return box.Intersects(own_); }));
		};
		Each<PlayerC>(players, check);
		Each<MonsterC>(monsters, check);
		if (!busy)
			still.push_back(prop);
	}
	for (const uint16_t prop : still)
		Fix(prop);
}

// ── Se cacher dans un meuble ─────────────────────────────────────────────────

uint16_t MissionSimulation::Impl::Sitter(size_t index) const noexcept {
	for (const auto &entry : players)
		if (Of<PlayerC>(players, entry.first)->nook == int(index))
			return entry.first;
	return 0;
}

FVector3 MissionSimulation::Impl::NookPoint(size_t index) const {
	const Compartment &c = Shape(index);
	return Furniture(index).Point({c.inside.x, c.inside.y - c.room.y, c.inside.z});
}

FVector3 MissionSimulation::Impl::Doorstep(const PlayerC &p, const FVector3 &feet) const {
	if (p.nook < 0)
		return feet;
	const PropSpawn &where = Furniture(size_t(p.nook));
	return where.Point({Shape(size_t(p.nook)).front.x, 0.f, PropDef(where.kind).size.z * 0.5f + kRobotHalf + 0.1f});
}

FVector3 MissionSimulation::Impl::EyeOf(const PlayerC &p, const FVector3 &feet) const {
	if (p.nook < 0)
		return feet + FVector3{0.f, EyeHeight(p), 0.f};
	const Compartment &c = Shape(size_t(p.nook));
	const PropSpawn &where = Furniture(size_t(p.nook));
	const float eye = std::min(c.inside.y - c.room.y + kCrouchEyeHeight, c.front.y + c.halfHeight - 0.08f);
	return where.Point({c.front.x, eye, PropDef(where.kind).size.z * 0.5f + 0.05f});
}

bool MissionSimulation::Impl::Enter(uint16_t playerId, size_t index) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	if (!Active() || !p || p->health <= 0.f || Busy(*p) || index >= containers.size() || !Hideable(Shape(index)) || containers[index].open < 0.45f || Occupant(index) != 0 || Sitter(index) != 0)
		return false;
	physics::Body &body = *BodyOf(players, playerId);
	const bool careful = p->crouching;
	SetPosture(*p, body, true);
	p->nook = int(index);
	body.enabled = false;
	body.velocity = {};
	UseContainer(index, false, careful, false, playerId); // il tire la porte sur lui
	CarryRiders();
	return true;
}

void MissionSimulation::Impl::Emerge(uint16_t playerId) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	if (!p || p->nook < 0)
		return;
	const size_t index = size_t(p->nook);
	const PropSpawn &where = Furniture(index);
	const FVector3 step = Doorstep(*p, {}), out = where.Front(), side = RightXZ(where.Yaw());
	p->nook = -1;
	UseContainer(index, true, p->input.Has(net::kInputCrouch), false, playerId);
	physics::Body &body = *BodyOf(players, playerId);
	body.enabled = true;
	body.velocity = {};
	physics::Body tried = body;
	const physics::BodyId self = Of<BodyC>(players, playerId)->id;
	const FVector3 up{0.f, body.half.y + 0.03f, 0.f};
	body.center = level.nav.Nearest(step, 6.f) + up; // muré dans son meuble : là où il reste de la place
	bool found = false;
	for (const float ahead : {0.f, 0.15f, 0.4f, 0.7f})
		for (const float across : {0.f, 0.3f, -0.3f, 0.6f, -0.6f}) {
			tried.center = step + out * ahead + side * across + up;
			if (!found && !physics.Blocked(tried, self)) {
				body.center = tried.center;
				found = true;
			}
		}
	Of<TransformC>(players, playerId)->position = body.center - FVector3{0.f, body.half.y, 0.f};
}

// ── Vues et scénarios ────────────────────────────────────────────────────────

std::vector<PropView> MissionSimulation::MovedProps() const {
	std::vector<PropView> out;
	for (const auto &[prop, m] : m_impl->moved)
		out.push_back({prop, m.visual, m.visualYaw, m.holder, m.loose});
	return out;
}

bool MissionSimulation::PropMoved(size_t prop) const noexcept { return m_impl->moved.contains(uint16_t(prop)); }
int MissionSimulation::DoorObstacle(size_t index) const { return index < m_impl->doors.size() ? m_impl->Obstacle(index) : -1; }

bool MissionSimulation::PutProp(size_t prop, const FVector3 &position, uint8_t quarter) {
	Impl &im = *m_impl;
	if (prop >= im.level.props.size() || !Movable(im.level.props[prop].kind))
		return false;
	MovedProp &m = im.Loosen(prop);
	PropSpawn &p = im.level.props[prop];
	im.DropCargo(m, false);
	p.quarter = quarter & 3;
	physics::Body &body = im.physics.GetBody(m.body);
	body.half = p.Half();
	body.center = position + FVector3{0.f, body.half.y, 0.f};
	im.Fix(prop);
	m.visual = p.position;
	m.visualYaw = p.Yaw();
	return true;
}

} // namespace mute
