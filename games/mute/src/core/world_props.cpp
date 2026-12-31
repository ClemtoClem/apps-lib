// Décor solide : murs, meubles, portes battantes et gravats.
#include <algorithm>
#include <array>
#include <cmath>
#include <span>

#include "world_impl.hpp"

namespace mute {

namespace {

constexpr float kLeafHalf = 0.03f;		   ///< demi-épaisseur d'un vantail
constexpr float kDoorAngle = 1.62f;		   ///< ouverture complète (rad)
constexpr float kDigSeconds = 6.5f, kDigHits = 7.f;

} // namespace

std::array<FVector3, 36> BoxTriangles(const FVector3 &lo, const FVector3 &hi) {
	const std::array<FVector3, 8> c = {FVector3{lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z}, {hi.x, lo.y, hi.z}, {lo.x, lo.y, hi.z}, {lo.x, hi.y, lo.z}, {hi.x, hi.y, lo.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z}};
	static constexpr std::array<uint8_t, 36> kIndex = {0, 1, 2, 0, 2, 3, 4, 6, 5, 4, 7, 6, 0, 4, 5, 0, 5, 1, 3, 2, 6, 3, 6, 7, 0, 3, 7, 0, 7, 4, 1, 5, 6, 1, 6, 2};
	std::array<FVector3, 36> out;
	for (size_t i = 0; i < out.size(); ++i)
		out[i] = c[kIndex[i]];
	return out;
}

void MissionSimulation::Impl::BuildObstacles() {
	for (const LevelBox &b : level.statics)
		if (b.solid) {
			const bool slab = b.half.y < 0.3f && std::min(b.half.x, b.half.z) > 0.4f;
			physics.AddTriangles(BoxTriangles(b.center - b.half, b.center + b.half), slab ? kFloorUser : kWallUser);
		}
	for (size_t i = 0; i < level.props.size(); ++i) {
		const physics::UserId user = Movable(level.props[i].kind) ? kMovableUser + i : kPropUser;
		for (const math::FAABB &b : PropBoxes(level.props[i]))
			physics.AddTriangles(BoxTriangles(b.min, b.max), user);
		if (user != kPropUser)
			field.SetSurfaceLoss(user, 5.f);
	}
	doors.assign(level.doors.size(), {});
	for (size_t i = 0; i < doors.size(); ++i) {
		const Door &d = level.doors[i];
		const physics::UserId user = kDoorUser + d.id;
		field.SetSurfaceLoss(user, 11.f);
		doors[i].mesh = physics.AddMesh(BoxTriangles({0.02f, 0.01f, -kLeafHalf}, {d.width - 0.02f, d.height - 0.01f, kLeafHalf}), DoorTransform(i), user);
	}
	rubble.assign(level.rubble.size(), {});
	for (size_t i = 0; i < rubble.size(); ++i) {
		const Rubble &r = level.rubble[i];
		const physics::UserId user = kRubbleUser + r.id;
		field.SetSurfaceLoss(user, 12.f);
		const FVector3 h = r.alongX ? FVector3{r.width * 0.5f, r.height, 0.28f} : FVector3{0.28f, r.height, r.width * 0.5f};
		rubble[i].mesh = physics.AddMesh(BoxTriangles({-h.x, 0.f, -h.z}, {h.x, h.y, h.z}), math::FMatrix4::Translation(r.center), user);
	}
}

math::FMatrix4 MissionSimulation::Impl::DoorTransform(size_t index) const {
	const Door &d = level.doors[index];
	const float side = d.hinge > 0 ? 1.f : -1.f, reach = d.width * 0.5f * side;
	const FVector3 pivot = d.center + (d.alongX ? FVector3{reach, 0.f, 0.f} : FVector3{0.f, 0.f, reach});
	// Fermée, le vantail va du gond vers l'autre montant ; ouverte, il part du côté `swing`.
	const float closed = d.alongX ? (side > 0.f ? kPi : 0.f) : side * kPi * 0.5f;
	const float opened = d.alongX ? -float(d.swing) * kPi * 0.5f : (d.swing > 0 ? 0.f : kPi);
	const float turn = WrapAngle(opened - closed) > 0.f ? 1.f : -1.f;
	return math::FMatrix4::Translation(pivot) * math::FMatrix4::Rotation({0.f, 1.f, 0.f}, closed + turn * kDoorAngle * doors[index].open);
}

void MissionSimulation::Impl::PlaceDoor(size_t index) {
	physics.SetTransform(doors[index].mesh, DoorTransform(index));
	// En mouvement, le vantail ne coince personne : il ne redevient solide qu'arrêté.
	const float open = doors[index].open;
	physics.SetMeshEnabled(doors[index].mesh, open <= 0.001f || open >= 0.999f);
}

void MissionSimulation::Impl::UseDoor(size_t index, bool open, bool quiet, bool slam, uint16_t player) {
	DoorState &door = doors[index];
	if (door.opening == open)
		return;
	const Door &d = level.doors[index];
	if (Locked(d)) {
		if (player != 0) {
			const FVector3 at = d.center + FVector3{0.f, 1.1f, 0.f};
			MakeNoise(audio::NoiseSourceKind::Other, at, 44.f, 0.3f, 4000.f, player);
			SimEvent &ev = Emit(SimEvent::Type::DoorLocked, at, 44.f);
			ev.player = player;
			ev.subject = d.id;
		}
		return;
	}
	if (const int prop = Obstacle(index); prop >= 0) { // un meuble la bloque, dans un sens comme dans l'autre
		if (player != 0) {
			const FVector3 at = d.center + FVector3{0.f, 1.f, 0.f};
			MakeNoise(audio::NoiseSourceKind::Other, at, 48.f, 0.3f, 2500.f, player);
			SimEvent &ev = Emit(SimEvent::Type::DoorStuck, at, 48.f);
			ev.player = player;
			ev.subject = d.id;
			ev.kind = uint8_t(level.props[size_t(prop)].kind);
			ev.detail = uint8_t(d.surface == Surface::Steel ? SurfaceMaterial::Metal : SurfaceMaterial::Wood);
		}
		return;
	}
	if (!open) {
		// On ne referme pas sur quelqu'un.
		const FVector3 h = d.alongX ? FVector3{d.width * 0.5f, 0.9f, 0.15f} : FVector3{0.15f, 0.9f, d.width * 0.5f};
		const math::FAABB way{d.center - FVector3{h.x, 0.f, h.z}, d.center + FVector3{h.x, 1.8f, h.z}};
		bool busy = false;
		const auto check = [&](uint16_t, const TransformC &, const physics::Body &b, const auto &) { busy = busy || (b.enabled && way.Intersects(b.Bounds())); };
		Each<PlayerC>(players, check);
		Each<MonsterC>(monsters, check);
		Each<ItemC>(items, check);
		if (busy)
			return;
	}
	door.opening = open;
	level.nav.SetBarred(d.id, false);
	door.rate = quiet ? 0.45f : slam ? 4.5f : 1.5f;
	const float rusty = d.surface == Surface::Steel ? 4.f : 0.f;
	const float db = (quiet ? 38.f : slam ? 68.f : 53.f) + rusty;
	const FVector3 at = d.center + FVector3{0.f, 1.1f, 0.f};
	// Une porte poussée par une créature n'intrigue pas les autres.
	MakeNoise(player != 0 ? audio::NoiseSourceKind::Other : audio::NoiseSourceKind::Enemy, at, db, quiet ? 1.2f : 0.5f, 5000.f, player);
	SimEvent &ev = Emit(slam ? SimEvent::Type::DoorSlam : open ? SimEvent::Type::DoorOpen : SimEvent::Type::DoorClose, at, db);
	ev.player = player;
	ev.subject = d.id;
	ev.detail = uint8_t(d.surface == Surface::Steel ? SurfaceMaterial::Metal : SurfaceMaterial::Wood);
	ev.value = quiet ? 1.f : 0.f;
}

SurfaceMaterial MissionSimulation::Impl::SurfaceAt(const physics::Body &body) const noexcept {
	const FVector3 feet = body.center - FVector3{0.f, body.half.y * 0.85f, 0.f};
	for (const physics::UserId user : body.touching) {
		if (user == kCartUser)
			return SurfaceMaterial::Metal;
		if (user >= kDoorUser && user < kRubbleUser) {
			for (const Door &d : level.doors)
				if (d.id == uint16_t(user - kDoorUser))
					return d.surface == Surface::Steel ? SurfaceMaterial::Metal : SurfaceMaterial::Wood;
		} else if (user >= kMovableUser && user < kMovableUser + level.props.size()) {
			return PropMaterial(level.props[size_t(user - kMovableUser)].kind);
		} else if (user >= kRubbleUser && user < kItemUser) {
			return SurfaceMaterial::Concrete;
		} else if (user == kPropUser) {
			const math::FAABB around{body.center - body.half - FVector3{0.06f, 0.06f, 0.06f}, body.center + body.half + FVector3{0.06f, 0.06f, 0.06f}};
			for (const PropSpawn &p : level.props)
				if (FlatDistance(p.position, body.center) < 4.f)
					for (const math::FAABB &b : PropBoxes(p))
						if (around.Intersects(b))
							return PropMaterial(p.kind);
		} else if (user == kWallUser && !body.grounded) {
			if (const int room = level.RoomAt(feet); room >= 0)
				return ContactMaterialOf(FloorOf(level.rooms[size_t(room)].wall));
		}
	}
	return ContactMaterialOf(level.FloorAt(feet));
}

void MissionSimulation::Impl::UpdateDoors(float dt) {
	for (size_t i = 0; i < doors.size(); ++i) {
		DoorState &door = doors[i];
		const float next = std::clamp(door.open + (door.opening ? door.rate : -door.rate) * dt, 0.f, 1.f);
		if (next == door.open)
			continue;
		door.open = next;
		PlaceDoor(i);
	}
}

void MissionSimulation::Impl::Dig(size_t index, float dt, uint16_t player) {
	RubbleState &r = rubble[index];
	if (r.cleared >= 1.f)
		return;
	const float before = r.cleared;
	r.cleared = std::min(1.f, r.cleared + dt / kDigSeconds);
	const FVector3 at = level.rubble[index].center + FVector3{0.f, 0.8f, 0.f};
	const auto tell = [&](SimEvent::Type type, float db) {
		MakeNoise(audio::NoiseSourceKind::Impact, at, db, 0.3f, 3500.f, player);
		SimEvent &ev = Emit(type, at, db);
		ev.player = player;
		ev.subject = level.rubble[index].id;
		ev.value = r.cleared;
	};
	if (r.cleared >= 1.f) {
		physics.SetMeshEnabled(r.mesh, false);
		level.nav.ClearRubble(level.rubble[index].id);
		tell(SimEvent::Type::RubbleCleared, 66.f);
	} else if (std::floor(before * kDigHits) != std::floor(r.cleared * kDigHits)) {
		tell(SimEvent::Type::RubbleHit, 58.f);
	}
}

} // namespace mute
