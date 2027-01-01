// Installations en panne : réparation à deux outils, portes de sécurité, sous-sol noyé, monte-charge.
#include <algorithm>
#include <cmath>

#include "world_impl.hpp"

namespace mute {

namespace {

constexpr float kPartnerRange = 2.6f; ///< un coéquipier tend l'outil qui manque
constexpr float kTickEvery = 0.75f;	  ///< entre deux bruits de travail (s)
constexpr float kGateRate = 1.3f;	  ///< grilles du monte-charge (1/s)
constexpr float kFloorThick = 0.18f;
constexpr float kPumpDb = 54.f;

} // namespace

void MissionSimulation::Impl::BuildSystems() {
	systems.assign(level.systems.size(), {});
	lift = {};
	water = {};
	platform = {};
	extraPlatforms.assign(level.extraExtractions.size(), {});
	if (level.elevator) {
		const Elevator &e = *level.elevator;
		field.SetSurfaceLoss(kLiftUser, 14.f);
		field.SetSurfaceLoss(kLiftUser + 1, 4.f); // une grille laisse passer le son
		lift.floor = physics.AddMesh(BoxTriangles({-e.half.x + 0.02f, -kFloorThick, -e.half.z + 0.02f}, {e.half.x - 0.02f, 0.f, e.half.z - 0.02f}), math::FMatrix4::Translation(e.center), kLiftUser);
		for (size_t i = 0; i < 2; ++i)
			lift.gateMesh[i] = physics.AddMesh(BoxTriangles({-e.gateWidth * 0.5f, 0.f, 0.f}, {e.gateWidth * 0.5f, e.gateHeight, 0.08f}), math::FMatrix4::Translation(e.gate - FVector3{0.f, i == 1 ? e.drop : 0.f, 0.f}), kLiftUser + 1);
	}
	if (level.flood) {
		field.SetSurfaceLoss(kLiftUser + 2, 1.f);
		water.barrier = physics.AddMesh(BoxTriangles(level.flood->stopHalf * -1.f, level.flood->stopHalf), math::FMatrix4::Translation(level.flood->stop), kLiftUser + 2);
	}
}

int MissionSimulation::Impl::SystemAt(uint16_t id) const noexcept {
	const auto it = std::ranges::find(level.systems, id, &RepairSystem::id);
	return id == 0 || it == level.systems.end() ? -1 : int(it - level.systems.begin());
}

bool MissionSimulation::Impl::Locked(const Door &door) const noexcept {
	const int by = SystemAt(door.lock);
	return by >= 0 && !systems[size_t(by)].repaired;
}

// ── Réparations ──────────────────────────────────────────────────────────────

std::array<HudState::Reach, 2> MissionSimulation::Impl::ToolsFor(uint16_t playerId, const RepairSystem &system) const {
	using Reach = HudState::Reach;
	std::array<Reach, 2> out{Reach::Missing, Reach::Missing};
	const PlayerC *p = Of<PlayerC>(players, playerId);
	if (!p)
		return out;
	const auto fits = [&](uint16_t id, ItemKind kind) {
		const ItemC *ic = Of<ItemC>(items, id);
		return ic && ic->kind == kind && ic->integrity > 0.f;
	};
	const FVector3 feet = Of<TransformC>(players, playerId)->position;
	for (size_t i = 0; i < 2; ++i) {
		const ItemKind kind = system.tools[i];
		const auto carries = [&](const PlayerC &o) {
			return fits(o.hand, kind) || std::ranges::any_of(o.tools, [&](uint16_t id) { return fits(id, kind); });
		};
		if (fits(p->hand, kind)) {
			out[i] = Reach::Hand;
		} else if (carries(*p)) {
			out[i] = Reach::Pocket;
		} else {
			Each<PlayerC>(players, [&](uint16_t id, const TransformC &t, const physics::Body &, const PlayerC &o) {
				if (id != playerId && o.health > 0.f && o.nook < 0 && t.position.Distance(feet) < kPartnerRange && carries(o))
					out[i] = Reach::Partner;
			});
		}
	}
	return out;
}

void MissionSimulation::Impl::Mend(uint16_t playerId, size_t system, float dt, bool pressed) {
	using Reach = HudState::Reach;
	SystemState &state = systems[system];
	const RepairSystem &s = level.systems[system];
	if (state.repaired)
		return;
	const SystemDefinition &def = SystemDef(s.kind);
	const PropSpawn &prop = level.props[size_t(s.prop)];
	const FVector3 at = prop.Point({0.f, 1.f, PropDef(prop.kind).size.z * 0.5f});
	const std::array<Reach, 2> ready = ToolsFor(playerId, s);
	const bool lacks = std::ranges::contains(ready, Reach::Missing), hand = std::ranges::contains(ready, Reach::Hand), powered = Powered(system);
	if (!powered || lacks || !hand) {
		if (pressed) {
			SimEvent &ev = Emit(SimEvent::Type::RepairRefused, at);
			ev.player = playerId;
			ev.subject = uint16_t(system);
			ev.kind = uint8_t(s.kind);
			ev.detail = !powered ? 1 : lacks ? 0 : 2;
			ev.surface = uint8_t(s.tools[ready[0] == Reach::Missing || (!lacks && ready[0] == Reach::Pocket) ? 0 : 1]);
		}
		return;
	}
	const PlayerC &p = *Of<PlayerC>(players, playerId);
	if (state.work <= 0.f) {
		state.tick = 0.15f;
		if (const int door = ContainerAt(s.prop, 0); door >= 0) // l'armoire s'ouvre d'abord
			UseContainer(size_t(door), true, true, false, playerId);
	}
	state.work = 0.25f;
	state.progress = std::min(1.f, state.progress + dt / def.seconds);
	if ((state.tick -= dt) <= 0.f) {
		state.tick = kTickEvery;
		const float db = def.noiseDb - (p.crouching ? 5.f : 0.f);
		MakeNoise(audio::NoiseSourceKind::Impact, at, db, 0.35f, def.lowPassHz, playerId);
		SimEvent &ev = Emit(SimEvent::Type::RepairTick, at, db);
		ev.player = playerId;
		ev.subject = uint16_t(system);
		ev.kind = uint8_t(s.kind);
		ev.detail = uint8_t(def.material);
		ev.value = state.progress;
	}
	if (state.progress < 1.f)
		return;
	WearTools(playerId, s);
	Restore(system, playerId);
}

/// Chaque réparation use les deux outils ; une pièce reste dans la machine quand elle est épuisée.
void MissionSimulation::Impl::WearTools(uint16_t playerId, const RepairSystem &system) {
	const FVector3 feet = Of<TransformC>(players, playerId)->position;
	for (const ItemKind kind : system.tools) {
		PlayerC *owner = nullptr;
		int pocket = -2; // -1 : en main, >= 0 : emplacement
		float best = 1e9f;
		Each<PlayerC>(players, [&](uint16_t id, TransformC &t, physics::Body &, PlayerC &o) {
			const float d = id == playerId ? 0.f : t.position.Distance(feet);
			if (d >= kPartnerRange || o.health <= 0.f || o.nook >= 0)
				return;
			if (const ItemC *ic = Of<ItemC>(items, o.hand); ic && ic->kind == kind && ic->integrity > 0.f && d < best) {
				best = d;
				owner = &o;
				pocket = -1;
			}
			for (size_t i = 0; i < o.tools.size(); ++i)
				if (const ItemC *ic = Of<ItemC>(items, o.tools[i]); ic && ic->kind == kind && ic->integrity > 0.f && d + 0.01f < best) {
					best = d + 0.01f;
					owner = &o;
					pocket = int(i);
				}
		});
		if (!owner || pocket < -1)
			continue;
		const uint16_t id = pocket < 0 ? owner->hand : owner->tools[size_t(pocket)];
		ItemC &tool = *Of<ItemC>(items, id);
		tool.integrity -= 100.f / float(std::max(1, ToolUses(kind)));
		if (tool.integrity > 0.5f)
			continue;
		tool.integrity = 0.f;
		if (Consumable(kind)) {
			if (pocket < 0)
				owner->hand = 0;
			else
				owner->tools[size_t(pocket)] = 0;
			tool.state = net::kItemBroken;
			tool.heldBy = 0;
		}
		SimEvent &ev = Emit(SimEvent::Type::ToolWorn, feet + FVector3{0.f, 1.f, 0.f});
		ev.player = owner->id;
		ev.subject = id;
		ev.kind = uint8_t(kind);
	}
}

void MissionSimulation::Impl::Restore(size_t system, uint16_t playerId) {
	SystemState &state = systems[system];
	if (state.repaired)
		return;
	state.repaired = true;
	state.progress = 1.f;
	const RepairSystem &s = level.systems[system];
	PropSpawn &prop = level.props[size_t(s.prop)];
	prop.running = true;
	const FVector3 at = prop.position + FVector3{0.f, 1.f, 0.f};
	if (!Client()) {
		SimEvent &ev = Emit(SimEvent::Type::Repaired, at, 56.f);
		ev.player = playerId;
		ev.subject = uint16_t(system);
		ev.kind = uint8_t(s.kind);
		ev.detail = uint8_t(s.effect);
		MakeNoise(audio::NoiseSourceKind::Machine, at, 56.f, 0.8f, SystemDef(s.kind).lowPassHz, playerId);
	}
	switch (s.effect) {
	case SystemEffect::OpenElevator:
		if (lift.phase == LiftState::Phase::Idle)
			lift.phase = LiftState::Phase::Opening;
		break;
	case SystemEffect::UnlockDoor:
		level.nav.ClearRubble(s.id);
		if (!Client())
			for (const Door &d : level.doors)
				if (d.id == s.door) {
					const FVector3 lock = d.center + FVector3{0.f, 1.1f, 0.f};
					MakeNoise(audio::NoiseSourceKind::Machine, lock, 54.f, 0.4f, 5000.f, playerId);
					SimEvent &ev = Emit(SimEvent::Type::DoorLocked, lock, 54.f);
					ev.player = playerId;
					ev.subject = d.id;
					ev.detail = 1;
				}
		break;
	case SystemEffect::DrainWater: { // la pompe tourne désormais, et s'entend
		audio::AcousticSource source;
		source.id = uint32_t(900 + system);
		source.position = at;
		source.levelDb = kPumpDb;
		source.kind = audio::NoiseSourceKind::Machine;
		source.lowPassHz = 1800.f;
		source.maxDistance = 22.f;
		field.SetSource(source);
		break;
	}
	default: break;
	}
}

void MissionSimulation::Impl::UpdateSystems(float dt) {
	for (SystemState &s : systems)
		s.work = std::max(0.f, s.work - dt);
	UpdateWater(dt);
	UpdateLift(dt);
}

void MissionSimulation::Impl::UpdateWater(float dt) {
	if (!level.flood || water.drained >= 1.f || !systems[size_t(level.flood->system)].repaired)
		return;
	water.drained = std::min(1.f, water.drained + dt / Flood::kSeconds);
	if (water.drained < 1.f)
		return;
	physics.SetMeshEnabled(water.barrier, false);
	level.nav.ClearRubble(level.flood->id);
	if (!Client())
		Emit(SimEvent::Type::WaterDrained, level.flood->stop, 48.f);
}

// ── Monte-charge ─────────────────────────────────────────────────────────────

FVector3 MissionSimulation::Impl::LiftFloor() const noexcept { return level.elevator->center + FVector3{0.f, lift.height, 0.f}; }

void MissionSimulation::Impl::PlaceLift() {
	physics.SetTransform(lift.floor, math::FMatrix4::Translation(LiftFloor()));
	for (size_t i = 0; i < 2; ++i)
		physics.SetMeshEnabled(lift.gateMesh[i], lift.gates[i] < 0.85f);
}

void MissionSimulation::Impl::CallLift(uint16_t playerId, int panel) {
	const Elevator &e = *level.elevator;
	const FVector3 at = e.Panel(panel, LiftFloor().y);
	MakeNoise(audio::NoiseSourceKind::Other, at, 40.f, 0.2f, 5000.f, playerId);
	if (!systems[size_t(e.system)].repaired) {
		Emit(SimEvent::Type::LiftDead, at, 40.f).player = playerId;
		return;
	}
	const int to = panel == 0 ? 1 - lift.at : panel - 1;
	if (lift.phase != LiftState::Phase::Idle || to == lift.at)
		return;
	lift.at = to;
	lift.phase = LiftState::Phase::Closing;
}

void MissionSimulation::Impl::UpdateLift(float dt) {
	if (!level.elevator || !systems[size_t(level.elevator->system)].repaired)
		return;
	const Elevator &e = *level.elevator;
	using Phase = LiftState::Phase;
	const auto tell = [&](bool leaves) {
		if (Client())
			return;
		const FVector3 at = LiftFloor() + FVector3{0.f, 0.2f, 0.f};
		MakeNoise(audio::NoiseSourceKind::Machine, at, 60.f, leaves ? e.drop / Elevator::kSpeed : 0.4f, 1800.f, 0);
		Emit(SimEvent::Type::LiftMove, at, 60.f).detail = leaves;
	};
	switch (lift.phase) {
	case Phase::Idle: break;
	case Phase::Closing: {
		for (size_t i = 0; i < 2; ++i) {
			// La grille attend qu'on ait dégagé son passage.
			const FVector3 sill = e.gate - FVector3{0.f, i == 1 ? e.drop : 0.f, 0.f};
			const math::FAABB way{sill - FVector3{e.gateWidth * 0.5f, 0.f, 0.12f}, sill + FVector3{e.gateWidth * 0.5f, 1.9f, 0.2f}};
			bool busy = false;
			const auto check = [&](uint16_t, const TransformC &, const physics::Body &b, const auto &) { busy = busy || (b.enabled && way.Intersects(b.Bounds())); };
			Each<PlayerC>(players, check);
			Each<MonsterC>(monsters, check);
			Each<ItemC>(items, check);
			busy = busy || way.Intersects(physics.GetBody(cart.body).Bounds());
			if (lift.gates[i] > 0.f && !busy)
				lift.gates[i] = std::max(0.f, lift.gates[i] - kGateRate * dt);
		}
		if (lift.gates[0] <= 0.f && lift.gates[1] <= 0.f) {
			lift.phase = Phase::Moving;
			for (size_t i = 0; i < level.props.size() && !Client(); ++i) // un meuble posé dessus fait le voyage
				if (const PropSpawn &p = level.props[i]; Movable(p.kind) && OnLift(p.position))
					(void)Loosen(i);
			tell(true);
		}
		break;
	}
	case Phase::Moving: {
		const float goal = lift.at == 1 ? -e.drop : 0.f, step = std::clamp(goal - lift.height, -Elevator::kSpeed * dt, Elevator::kSpeed * dt);
		// Ce qui se trouve sur le plateau l'accompagne, sans attendre que la gravité le rattrape.
		const auto carry = [&](uint16_t, const TransformC &, physics::Body &b, const auto &) {
			if (b.enabled && b.dynamic && OnLift(b.center - FVector3{0.f, b.half.y, 0.f}))
				b.center.y += step;
		};
		Each<PlayerC>(players, carry);
		Each<ItemC>(items, carry);
		Each<MonsterC>(monsters, carry);
		if (physics::Body &b = physics.GetBody(cart.body); b.dynamic && OnLift(b.center - FVector3{0.f, b.half.y, 0.f}))
			b.center.y += step;
		for (auto &[prop, m] : moved)
			if (m.loose)
				if (physics::Body &b = physics.GetBody(m.body); b.enabled && OnLift(b.center - FVector3{0.f, b.half.y, 0.f}))
					b.center.y += step;
		lift.height += step;
		if (std::abs(goal - lift.height) < 1e-3f) {
			lift.height = goal;
			lift.phase = Phase::Opening;
			tell(false);
		}
		break;
	}
	case Phase::Opening: {
		float &gate = lift.gates[size_t(lift.at)];
		gate = std::min(1.f, gate + kGateRate * dt);
		if (gate >= 1.f)
			lift.phase = Phase::Idle;
		break;
	}
	}
	PlaceLift();
}

bool MissionSimulation::Impl::OnLift(const FVector3 &foot) const noexcept {
	if (!level.elevator)
		return false;
	const Elevator &e = *level.elevator;
	const float above = foot.y - (e.center.y + lift.height);
	return std::abs(foot.x - e.center.x) < e.half.x && std::abs(foot.z - e.center.z) < e.half.z && above > -0.3f && above < 2.4f;
}

// ── Visée ────────────────────────────────────────────────────────────────────

void MissionSimulation::Impl::AimAtMachines(uint16_t playerId, const FVector3 &eye, const FVector3 &dir, bool handsFree, Aim &best) const {
	const auto offer = [&](Aim::Kind kind, uint16_t id, float d) {
		if (d >= 0.f && d < best.distance)
			best = {kind, id, d};
	};
	const auto button = [&](Aim::Kind kind, uint16_t id, const FVector3 &at, const FVector3 &half) { offer(kind, id, RayBox(eye, dir, at - half, at + half)); };
	button(Aim::Kind::Button, 0, level.console + FVector3{0.f, 0.95f, 0.f}, {0.24f, 0.22f, 0.24f});
	for (size_t i = 0; i < level.extraExtractions.size(); ++i)
		button(Aim::Kind::Button, uint16_t(i + 1), level.extraExtractions[i].console + FVector3{0.f, 0.95f, 0.f}, {0.24f, 0.22f, 0.24f});
	if (level.trapButton)
		button(Aim::Kind::FireAlarm, 0, level.trapButton->position, level.trapButton->half);
	if (level.elevator)
		for (int i = 0; i < 3; ++i)
			button(Aim::Kind::Lift, uint16_t(i), level.elevator->Panel(i, LiftFloor().y), {0.2f, 0.24f, 0.2f});
	if (!handsFree)
		return;
	for (size_t i = 0; i < systems.size(); ++i) {
		if (systems[i].repaired)
			continue;
		const PropSpawn &p = level.props[size_t(level.systems[i].prop)];
		if (FlatDistance(p.position, eye) > kInteractRange + 1.5f || (eye - p.position).Dot(p.Front()) < 0.f)
			continue;
		const FVector3 h = p.Half() + FVector3{0.04f, 0.f, 0.04f};
		const float d = RayBox(eye, dir, p.position - FVector3{h.x, 0.f, h.z}, p.position + FVector3{h.x, 2.f * p.Half().y + 0.04f, h.z});
		// En panne, l'armoire se répare avant de se fouiller.
		const bool own = (best.kind == Aim::Kind::Container || best.kind == Aim::Kind::Nook) && containers[best.id].prop == level.systems[i].prop;
		if (d >= 0.f && d < kInteractRange && (own || d < best.distance))
			best = {Aim::Kind::System, uint16_t(i), d};
	}
	const PlayerC &p = *Of<PlayerC>(players, playerId);
	if (p.hand != 0)
		Each<PlayerC>(players, [&](uint16_t id, const TransformC &, const physics::Body &body, const PlayerC &o) {
			if (id != playerId && o.health > 0.f && o.seat == 0 && o.nook < 0)
				offer(Aim::Kind::Partner, id, RayBox(eye, dir, body.center - body.half - FVector3{0.08f, 0.f, 0.08f}, body.center + body.half + FVector3{0.08f, 0.1f, 0.08f}));
		});
}

// ── Vues et scénarios ────────────────────────────────────────────────────────

std::vector<SystemView> MissionSimulation::Systems() const {
	std::vector<SystemView> out;
	for (size_t i = 0; i < m_impl->systems.size(); ++i) {
		const SystemState &s = m_impl->systems[i];
		out.push_back({uint16_t(i), &m_impl->level.systems[i], s.repaired, m_impl->Powered(i), s.progress, s.work > 0.f});
	}
	return out;
}

std::optional<LiftView> MissionSimulation::Lift() const {
	const Impl &im = *m_impl;
	if (!im.level.elevator)
		return std::nullopt;
	const Elevator &e = *im.level.elevator;
	return LiftView{&e, e.center + FVector3{0.f, im.lift.visual, 0.f}, im.lift.gates, im.systems[size_t(e.system)].repaired, im.lift.phase != LiftState::Phase::Idle, im.lift.at == 1};
}

std::optional<float> MissionSimulation::WaterLevel() const {
	const Impl &im = *m_impl;
	if (!im.level.flood || im.water.drained >= 1.f)
		return std::nullopt;
	const Flood &f = *im.level.flood;
	return f.surface + (f.floor - f.surface) * im.water.drained;
}

bool MissionSimulation::FinishRepair(size_t system) {
	if (system >= m_impl->systems.size() || m_impl->systems[system].repaired)
		return false;
	m_impl->Restore(system, 0);
	return true;
}

} // namespace mute
