// Meubles à portes et à tiroirs : ouverture par compartiment, objets cachés, rangés et repris.
#include <algorithm>
#include <cmath>

#include "world_impl.hpp"

namespace mute {

namespace {

constexpr float kReachIn = 0.45f; ///< ouverture à partir de laquelle on voit et on atteint l'intérieur
constexpr float kRateQuiet = 0.6f, kRateNormal = 1.7f, kRateSlam = 4.2f; ///< par seconde

/// Rayon tourné de `angle` autour d'un axe vertical passant par `pivot`.
FVector3 Swing(const FVector3 &v, float angle) {
	const float cs = std::cos(angle), sn = std::sin(angle);
	return {v.x * cs + v.z * sn, v.y, -v.x * sn + v.z * cs};
}

} // namespace

void MissionSimulation::Impl::BuildContainers() {
	containers.clear();
	firstContainer.assign(level.props.size(), -1);
	for (size_t i = 0; i < level.props.size(); ++i) {
		const size_t count = CompartmentsOf(level.props[i].kind).size();
		if (count == 0 || containers.size() + count > size_t(kContainerObjectBase) - 1)
			continue;
		firstContainer[i] = int(containers.size());
		for (size_t k = 0; k < count; ++k)
			containers.push_back(ContainerState{uint16_t(i), uint8_t(k)});
	}
}

int MissionSimulation::Impl::ContainerAt(int prop, int compartment) const noexcept {
	if (prop < 0 || size_t(prop) >= firstContainer.size() || firstContainer[size_t(prop)] < 0)
		return -1;
	const int count = int(CompartmentsOf(level.props[size_t(prop)].kind).size());
	return compartment >= 0 && compartment < count ? firstContainer[size_t(prop)] + compartment : -1;
}

const PropSpawn &MissionSimulation::Impl::Furniture(size_t index) const noexcept { return level.props[containers[index].prop]; }
const Compartment &MissionSimulation::Impl::Shape(size_t index) const noexcept { return CompartmentsOf(Furniture(index).kind)[containers[index].compartment]; }

uint16_t MissionSimulation::Impl::Occupant(size_t index) const noexcept {
	for (const auto &entry : items)
		if (const ItemC &ic = *Of<ItemC>(items, entry.first); ic.state == net::kItemHidden && ic.container == int(index))
			return entry.first;
	return 0;
}

bool MissionSimulation::Impl::CanStow(size_t index, uint16_t itemId) const noexcept {
	const ItemC *ic = Of<ItemC>(items, itemId);
	return ic && (IsOpenShelf(Shape(index)) || (containers[index].opening && containers[index].open > 0.9f)) && ic->state == net::kItemHeld && Needed(ic->kind) == 1 &&
		   Occupant(index) == 0 && Sitter(index) == 0 && FitsIn(Shape(index), ItemDef(ic->kind).half);
}

/// Range l'objet dans le compartiment ; il en suit ensuite le mouvement.
void MissionSimulation::Impl::PutInside(size_t index, uint16_t itemId) {
	ItemC &ic = *Of<ItemC>(items, itemId);
	bool turned = false;
	(void)FitsIn(Shape(index), ItemDef(ic.kind).half, &turned);
	ic.state = net::kItemHidden;
	ic.container = int(index);
	ic.turned = turned;
	ic.wasAirborne = false;
	ic.half = ItemDef(ic.kind).half;
	if ((Furniture(index).quarter % 2 != 0) != turned)
		std::swap(ic.half.x, ic.half.z);
	physics::Body &body = *BodyOf(items, itemId);
	body.half = ic.half;
	body.enabled = false;
	body.velocity = {};
	body.ignoreUser = physics::kWorld;
	FollowContainer(ic, body);
}

/// Place l'objet caché d'après l'ouverture de son tiroir.
void MissionSimulation::Impl::FollowContainer(ItemC &ic, physics::Body &body) const noexcept {
	const size_t index = size_t(ic.container);
	const Compartment &c = Shape(index);
	const PropSpawn &p = Furniture(index);
	const FVector3 half = ItemDef(ic.kind).half;
	const float depth = ic.turned ? half.x : half.z;
	// Posé sur le fond, plutôt vers l'avant : on le voit en ouvrant.
	const float z = c.inside.z + 0.4f * std::max(0.f, c.room.z - depth) + c.travel * containers[index].open;
	body.center = p.Point({c.inside.x, c.inside.y - c.room.y + half.y, z});
	ic.yaw = WrapAngle(p.Yaw() + (ic.turned ? kPi * 0.5f : 0.f));
}

bool MissionSimulation::Impl::Stow(uint16_t playerId, size_t index) {
	const PlayerC &p = *Of<PlayerC>(players, playerId);
	const uint16_t itemId = p.heldItem;
	if (!CanStow(index, itemId))
		return false;
	const bool careful = p.crouching;
	ReleaseItem(itemId);
	PutInside(index, itemId);
	const ItemC &ic = *Of<ItemC>(items, itemId);
	const ItemDefinition &def = ItemDef(ic.kind);
	const SurfaceMaterial shelf = Shape(index).material;
	const FVector3 at = BodyOf(items, itemId)->center;
	const float db = std::clamp(ContactNoiseDb(0.55f, def.massKg, def.material, shelf) - (careful ? 36.f : 20.f), 26.f, 80.f);
	MakeNoise(audio::NoiseSourceKind::Impact, at, db, 0.22f, ContactLowPassHz(def.material, shelf), playerId);
	Contact(SimEvent::Type::Place, itemId, at, db, shelf).player = playerId;
	return true;
}

/// Tire l'objet hors du meuble. Debout, on le racle contre les parois : la tôle résonne et l'abîme.
bool MissionSimulation::Impl::TakeOut(uint16_t playerId, uint16_t itemId) {
	ItemC &ic = *Of<ItemC>(items, itemId);
	const size_t index = size_t(ic.container);
	if (ic.container < 0 || index >= containers.size())
		return false;
	const Compartment &c = Shape(index);
	if (!IsOpenShelf(c) && containers[index].open < kReachIn)
		return false;
	const PlayerC &p = *Of<PlayerC>(players, playerId);
	const PropSpawn &where = Furniture(index);
	const ItemDefinition &def = ItemDef(ic.kind);
	physics::Body &body = *BodyOf(items, itemId);
	// Le meuble est un bloc pour la physique : l'objet y reparaît devant, et l'image l'accompagne.
	const float depth = ic.turned ? def.half.x : def.half.z;
	body.center = where.Point({c.inside.x, c.inside.y - c.room.y + def.half.y + 0.03f, std::max(c.front.z, PropDef(where.kind).size.z * 0.5f) + depth + 0.04f});
	body.enabled = true;
	body.velocity = {};
	ic.container = -1;
	ic.state = net::kItemWorld;
	ic.emerging = 0.35f;
	Of<TransformC>(items, itemId)->position = body.center;
	if (p.crouching)
		return true;
	if (IsTool(ic.kind)) { // rangé pour être pris : il tinte à peine
		const float db = std::clamp(ContactNoiseDb(0.7f, def.massKg, def.material, c.material) - 22.f, 30.f, 50.f);
		MakeNoise(audio::NoiseSourceKind::Impact, body.center, db, 0.2f, ContactLowPassHz(def.material, c.material), playerId);
		Contact(SimEvent::Type::Place, itemId, body.center, db, c.material).player = playerId;
		return true;
	}
	const bool ringing = c.material == SurfaceMaterial::Metal || c.material == SurfaceMaterial::Glass;
	const float haste = (p.sprinting || p.input.Has(net::kInputSprint) ? 5.2f : 3.6f) * (c.motion == LeafMotion::Drawer ? 0.8f : 1.f) + std::min(1.5f, def.massKg * 0.04f);
	const float db = ringing ? std::clamp(ContactNoiseDb(haste, def.massKg, def.material, c.material, true) - 20.f, 62.f, 88.f)
							 : std::clamp(ContactNoiseDb(haste, def.massKg, def.material, c.material, true) - 32.f, 34.f, 54.f);
	const float before = ic.integrity;
	if (ringing)
		ic.integrity = std::max(0.f, before - ContactDamage(haste, def.fragility, def.material, c.material));
	MakeNoise(audio::NoiseSourceKind::Other, body.center, db, 0.4f, ContactLowPassHz(def.material, c.material), playerId);
	SimEvent &ev = Contact(SimEvent::Type::Slide, itemId, body.center, db, c.material);
	ev.player = playerId;
	ev.value = before - ic.integrity;
	return !Suffer(itemId, before, db);
}

void MissionSimulation::Impl::UseContainer(size_t index, bool open, bool quiet, bool slam, uint16_t player) {
	ContainerState &c = containers[index];
	if (Shape(index).motion == LeafMotion::Open) {
		c.opening = true;
		c.open = c.goal = 1.f;
		return;
	}
	if (c.opening == open)
		return;
	c.opening = open;
	c.rate = quiet ? kRateQuiet : slam ? kRateSlam : kRateNormal;
	c.user = player;
	if (open)
		RingContainer(index, 50.f);
}

/// Bruit d'un meuble manœuvré : la charnière à l'ouverture, le battant quand il se referme.
void MissionSimulation::Impl::RingContainer(size_t index, float db) {
	const ContainerState &c = containers[index];
	const Compartment &shape = Shape(index);
	const bool quiet = c.rate <= kRateQuiet, slam = c.rate >= kRateSlam;
	db += (quiet ? -16.f : slam ? 16.f : 0.f) + (shape.material == SurfaceMaterial::Metal ? 4.f : 0.f);
	const FVector3 at = Furniture(index).Point(shape.front);
	MakeNoise(audio::NoiseSourceKind::Other, at, db, quiet ? 0.9f : 0.4f, SurfaceLowPassHz(shape.material), c.user);
	SimEvent &ev = Emit(c.opening ? SimEvent::Type::ContainerOpen : SimEvent::Type::ContainerClose, at, db);
	ev.player = c.user;
	ev.subject = uint16_t(index);
	ev.kind = uint8_t(Furniture(index).kind);
	ev.detail = ev.surface = uint8_t(shape.material);
	ev.value = quiet ? 1.f : slam ? 2.f : 0.f;
}

void MissionSimulation::Impl::UpdateContainers(float dt) {
	for (size_t i = 0; i < containers.size(); ++i) {
		ContainerState &c = containers[i];
		if (Client()) { // l'hôte donne l'ouverture vingt fois par seconde
			c.open += (c.goal - c.open) * (1.f - std::exp(-20.f * dt));
			continue;
		}
		const float goal = c.opening ? 1.f : 0.f;
		if (c.open == goal)
			continue;
		c.open = c.opening ? std::min(1.f, c.open + c.rate * dt) : std::max(0.f, c.open - c.rate * dt);
		if (c.open != goal)
			continue;
		if (!c.opening)
			RingContainer(i, 53.f);
		// Ouvert ou claqué à la volée, le contenu cogne contre les parois.
		if (const uint16_t id = c.rate >= kRateSlam ? Occupant(i) : uint16_t(0); id != 0) {
			ItemC &ic = *Of<ItemC>(items, id);
			const ItemDefinition &def = ItemDef(ic.kind);
			const SurfaceMaterial wall = Shape(i).material;
			constexpr float kKnock = 2.6f;
			const FVector3 at = BodyOf(items, id)->center;
			const float before = ic.integrity, db = std::clamp(ContactNoiseDb(kKnock, def.massKg, def.material, wall) - 24.f, 40.f, 80.f);
			ic.integrity = std::max(0.f, before - ContactDamage(kKnock, def.fragility, def.material, wall));
			MakeNoise(audio::NoiseSourceKind::Impact, at, db, 0.3f, ContactLowPassHz(def.material, wall), c.user);
			SimEvent &ev = Contact(SimEvent::Type::Impact, id, at, db, wall);
			ev.player = c.user;
			ev.value = before - ic.integrity;
			(void)Suffer(id, before, db);
		}
	}
}

/// Compartiment visé : vantail, façade de tiroir ou ouverture béante. `limit` : premier obstacle du regard.
void MissionSimulation::Impl::AimAtContainers(const FVector3 &eye, const FVector3 &dir, const std::optional<physics::Hit> &wall, bool handsFree, Aim &best) const {
	int found = -1;
	bool opening = false;
	float nearest = kInteractRange + 0.35f, shown = 0.f;
	const FVector3 stop = wall ? eye + dir * wall->distance : eye;
	for (size_t p = 0; p < level.props.size(); ++p) {
		if (firstContainer[p] < 0)
			continue;
		const PropSpawn &prop = level.props[p];
		if (FlatDistance(prop.position, eye) > kInteractRange + 2.f || std::abs(prop.position.y - eye.y) > 2.6f)
			continue;
		// Le caisson plein arrête le regard ; les autres obstacles le bouchent vraiment.
		const FVector3 h = prop.Half() + FVector3{0.06f, 0.f, 0.06f}, at = stop - prop.position;
		const bool own = wall && (wall->user == kPropUser || wall->user == kMovableUser + p) && std::abs(at.x) < h.x && std::abs(at.z) < h.z && at.y > -0.05f && at.y < PropDef(prop.kind).size.y + 0.06f;
		const float limit = !wall || own ? 1e9f : wall->distance;
		const FVector3 rel = eye - prop.position, right = RightXZ(prop.Yaw()), front = prop.Front();
		const FVector3 from{rel.Dot(right), rel.y, rel.Dot(front)}, way{dir.Dot(right), dir.y, dir.Dot(front)};
		if (from.z < 0.f)
			continue; // on ne l'ouvre pas de derrière
		const auto shapes = CompartmentsOf(prop.kind);
		for (size_t k = 0; k < shapes.size(); ++k) {
			const Compartment &c = shapes[k];
			const float open = containers[size_t(firstContainer[p]) + k].open;
			const auto offer = [&](float d, bool gap) {
				if (d < 0.f || d >= nearest || d > limit)
					return;
				nearest = d;
				found = firstContainer[p] + int(k);
				opening = gap;
				shown = own ? std::min(d, wall->distance) : d;
			};
			const float z = c.front.z + c.travel * open;
			if (c.motion == LeafMotion::Open) {
				offer(RayBox(from, way, {c.inside.x - c.room.x, c.inside.y - c.room.y, c.inside.z - c.room.z}, {c.inside.x + c.room.x, c.inside.y + c.room.y, c.inside.z + c.room.z}), true);
				continue;
			}
			if (c.motion == LeafMotion::Drawer) {
				offer(RayBox(from, way, {c.front.x - c.halfWidth, c.front.y - c.halfHeight, z - 0.02f}, {c.front.x + c.halfWidth, c.front.y + c.halfHeight, z + 0.04f}), false);
				if (open > kReachIn)
					offer(RayBox(from, way, {c.front.x - c.halfWidth, c.front.y - c.halfHeight, c.front.z}, {c.front.x + c.halfWidth, c.front.y + c.halfHeight * 0.9f, z - 0.03f}), true);
				continue;
			}
			offer(RayBox(from, way, {c.front.x - c.halfWidth, c.front.y - c.halfHeight, c.front.z - 0.04f}, {c.front.x + c.halfWidth, c.front.y + c.halfHeight, c.front.z + 0.01f}), open > kReachIn);
			if (open < 0.02f)
				continue;
			const float width = 2.f * c.halfWidth, side = c.motion == LeafMotion::HingeLeft ? -1.f : 1.f;
			const FVector3 pivot{c.front.x + side * c.halfWidth, c.front.y, c.front.z};
			const float back = -side * kLeafAngle * open, lo = side < 0.f ? 0.f : -width;
			offer(RayBox(Swing(from - pivot, back), Swing(way, back), {lo, -c.halfHeight, -0.03f}, {lo + width, c.halfHeight, 0.03f}), false);
		}
	}
	if (found < 0 || shown >= best.distance)
		return;
	const uint16_t inside = opening && handsFree ? Occupant(size_t(found)) : uint16_t(0);
	const bool nook = opening && handsFree && inside == 0 && Hideable(Shape(size_t(found))) && Sitter(size_t(found)) == 0;
	best = inside != 0 ? Aim{Aim::Kind::Item, inside, shown} : Aim{nook ? Aim::Kind::Nook : Aim::Kind::Container, uint16_t(found), shown};
	best.interior = inside == 0 && opening; // le pointeur touche l'intérieur, pas la porte
}

} // namespace mute
