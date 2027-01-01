// Objets tournés, livres, combiné filaire, télévision et chaise roulante.
#include <algorithm>
#include <cmath>
#include <utility>

#include "world_impl.hpp"

namespace mute {

namespace {

FQuaternion YawQ(float yaw) noexcept { return FQuaternion::AxisAngle({0.f, 1.f, 0.f}, yaw); }

float YawOf(const FQuaternion &q) noexcept {
	const FVector3 front = Rotate(q, {0.f, 0.f, 1.f});
	return WrapAngle(std::atan2(front.x, front.z));
}

float Rad(float degrees) noexcept { return degrees * kPi / 180.f; }

} // namespace

// ── Rotation manuelle (T / Maj+T / Ctrl+T) ───────────────────────────────────

void MissionSimulation::Impl::Rattle(uint16_t itemId, float hint, const FVector3 &at, uint16_t player) {
	ItemC *ic = Of<ItemC>(items, itemId);
	if (!ic)
		return;
	const ItemDefinition &def = ItemDef(ic->kind);
	float db = 27.f;
	if (IsToolBox(ic->kind))
		db = 40.f + 2.8f * float(ic->tools.size()); // caisse à outils : cliquetis métallique modéré, plus fort si pleine
	else if (ic->kind == ItemKind::Television || ic->kind == ItemKind::TVBox || ic->kind == ItemKind::DVDPlayer)
		db = 33.f;
	else if (def.material == SurfaceMaterial::Metal)
		db = 38.f;
	else if (def.material == SurfaceMaterial::Electronics)
		db = 31.f;
	else if (def.material == SurfaceMaterial::Glass || def.material == SurfaceMaterial::Ceramic)
		db = 34.f;
	else if (def.material == SurfaceMaterial::Paper || def.material == SurfaceMaterial::Fabric)
		db = 22.f;
	if (hint > 0.f)
		db = std::max(db, hint);
	db = std::clamp(db, 20.f, 72.f);
	MakeNoise(audio::NoiseSourceKind::Other, at, db, 0.22f, 5000.f, player);
	SimEvent &ev = Emit(SimEvent::Type::RotationStep, at, db);
	ev.player = player;
	ev.subject = itemId;
	ev.kind = uint8_t(ic->kind);
	ev.detail = uint8_t(def.material);
	ev.surface = uint8_t(def.material);
	ev.value = db;
}

bool MissionSimulation::Impl::RotateObject(uint16_t playerId, int axis, float degrees) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	if (!p || axis < 0 || axis > 2 || !std::isfinite(degrees))
		return false;
	uint16_t itemId = p->heldItem;
	if (itemId == 0) {
		const Aim aim = AimFrom(playerId);
		if (aim.kind == Aim::Kind::Item)
			itemId = aim.id;
		else if (aim.prop >= 0 && size_t(aim.prop) < level.props.size() && level.props[size_t(aim.prop)].kind == PropKind::Wheelchair) {
			// Une chaise roulante ne se retourne pas sur elle-même : on ne fait que la pousser.
			return false;
		}
	}
	ItemC *ic = Of<ItemC>(items, itemId);
	if (!ic || ic->state == net::kItemBroken || ic->state == net::kItemExtracted)
		return false;
	if (itemId != p->heldItem) {
		const physics::Body *body = BodyOf(items, itemId);
		if (!body || body->center.Distance(Of<TransformC>(players, playerId)->position + FVector3{0.f, EyeHeight(*p), 0.f}) > kInteractRange + body->half.Length())
			return false;
	}
	if (!Returnable(ic->kind, axis)) {
		SimEvent &ev = Emit(SimEvent::Type::RotationRefused, BodyOf(items, itemId)->center);
		ev.player = playerId;
		ev.subject = itemId;
		ev.kind = uint8_t(ic->kind);
		ev.detail = uint8_t(axis);
		p->turnedThisStep = true;
		p->rotationRefused = true;
		return false;
	}
	const FVector3 axisVec = axis == 0 ? FVector3{1.f, 0.f, 0.f} : axis == 1 ? FVector3{0.f, 1.f, 0.f} : FVector3{0.f, 0.f, 1.f};
	const FQuaternion next = (FQuaternion::AxisAngle(axisVec, Rad(degrees)) * ic->rotation).Normalized();
	physics::Body *body = BodyOf(items, itemId);
	if (body && (ic->state == net::kItemWorld || ic->state == net::kItemHeld)) {
		physics::Body tried = *body;
		const FVector3 h = ItemDef(ic->kind).half;
		const FVector3 x = Rotate(next, {h.x, 0.f, 0.f}), y = Rotate(next, {0.f, h.y, 0.f}), z = Rotate(next, {0.f, 0.f, h.z});
		tried.half = {std::abs(x.x) + std::abs(y.x) + std::abs(z.x), std::abs(x.y) + std::abs(y.y) + std::abs(z.y), std::abs(x.z) + std::abs(y.z) + std::abs(z.z)};
		const BodyC *bc = Of<BodyC>(items, itemId);
		if (physics.Blocked(tried, bc ? bc->id : -1))
			return false;
	}
	ic->rotation = next;
	ic->oriented = true;
	ic->yaw = YawOf(next);
	if (ic->state == net::kItemStored) {
		ic->localRotation = (YawQ(-cart.yaw) * next).Normalized();
		if (body)
			body->center = CartPoint(ic->slot);
	}
	if (std::abs(degrees) >= 60.f)
		Rattle(itemId, 0.f, body ? body->center : Of<TransformC>(items, itemId)->position, playerId);
	p->turnedThisStep = true;
	p->rotationRefused = false;
	return true;
}

void MissionSimulation::Impl::UpdateRotation(uint16_t playerId, float dt) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	if (!p)
		return;
	p->turnedThisStep = false;
	p->rotationRefused = false;
	if (p->health <= 0.f)
		return;
	const PlayerSimInput &in = p->input;
	uint16_t bit = 0;
	int axis = 0; // 1 X, 2 Y, 3 Z
	if (in.Has(net::kInputRotateZ)) {
		axis = 3;
		bit = net::kInputRotateZ;
	} else if (in.Has(net::kInputRotateX)) {
		axis = 1;
		bit = net::kInputRotateX;
	} else if (in.Has(net::kInputRotateY)) {
		axis = 2;
		bit = net::kInputRotateY;
	}
	if (axis == 0) {
		p->rotateAxis = 0;
		p->rotateTime = p->rotateSector = 0.f;
		return;
	}
	const bool fresh = p->rotateAxis != axis || (p->before & bit) == 0;
	if (fresh) {
		const bool rotated = RotateObject(playerId, axis - 1, 90.f);
		p->rotateAxis = uint8_t(axis);
		p->rotateTime = 0.f;
		p->rotateSector = 0.f;
		p->turnedThisStep = true;
		(void)rotated;
		return;
	}
	if (p->rotateAxis != axis)
		return;
	p->rotateTime += dt;
	if (p->rotateTime > 0.35f) {
		constexpr float kDegPerSec = 150.f;
		const float step = kDegPerSec * dt;
		const uint16_t before = p->heldItem != 0 ? p->heldItem : (AimFrom(playerId).kind == Aim::Kind::Item ? AimFrom(playerId).id : uint16_t(0));
		const bool ok = RotateObject(playerId, axis - 1, step);
		p->turnedThisStep = true;
		if (ok) {
			p->rotateSector += Rad(step);
			if (p->rotateSector >= kPi * 0.5f) {
				p->rotateSector -= kPi * 0.5f;
				const uint16_t target = before != 0 ? before : (p->heldItem != 0 ? p->heldItem : (AimFrom(playerId).kind == Aim::Kind::Item ? AimFrom(playerId).id : uint16_t(0)));
				if (target != 0)
					Rattle(target, 0.f, BodyOf(items, target) ? BodyOf(items, target)->center : Of<TransformC>(items, target)->position, playerId);
			}
		}
	}
}

// ── Livres ───────────────────────────────────────────────────────────────────

void MissionSimulation::Impl::SpoilBook(uint16_t itemId, const FVector3 &at, float db) {
	ItemC *ic = Of<ItemC>(items, itemId);
	if (!ic || ic->kind != ItemKind::BookPristine)
		return;
	SetKind(itemId, ItemKind::BookDamaged);
	ic->integrity = 40.f;
	SimEvent &ev = Emit(SimEvent::Type::BookRuined, at, std::max(30.f, db * 0.7f));
	ev.player = ic->lastHolder;
	ev.subject = itemId;
	ev.kind = uint8_t(ItemKind::BookDamaged);
	ev.detail = uint8_t(SurfaceMaterial::Paper);
	ev.surface = uint8_t(SurfaceMaterial::Paper);
	ev.value = float(ItemDef(ItemKind::BookPristine).baseValue);
	// Une page déchirée ne fait pas de bruit fort : le papier étouffe le choc.
	MakeNoise(audio::NoiseSourceKind::Impact, at, std::clamp(db - 14.f, 24.f, 48.f), 0.25f, 3600.f, ic->lastHolder);
}

bool MissionSimulation::Impl::TearBook(uint16_t playerId, uint16_t itemId) {
	ItemC *ic = Of<ItemC>(items, itemId);
	if (!ic || ic->kind != ItemKind::BookDamaged || (ic->state != net::kItemWorld && ic->state != net::kItemHeld && ic->state != net::kItemMounted))
		return false;
	if (ic->state == net::kItemHeld || ic->state == net::kItemMounted) {
		PlayerC *p = Of<PlayerC>(players, playerId);
		if (p && p->heldItem == itemId)
			p->heldItem = 0;
		if (ic->wheelchair >= 0) {
			if (auto it = wheelchairs.find(uint16_t(ic->wheelchair)); it != wheelchairs.end() && it->second.cargo == itemId)
				it->second.cargo = 0;
			ic->wheelchair = -1;
		}
	}
	ReleaseItem(itemId);
	physics::Body &body = *BodyOf(items, itemId);
	const FVector3 at = body.center;
	ic->state = net::kItemBroken;
	ic->container = -1;
	ic->socketProp = -1;
	ic->wasAirborne = false;
	body.enabled = false;
	const uint16_t paper = MakeTool(ItemKind::Paper, at + FVector3{0.f, 0.04f, 0.f});
	ItemC *sheet = Of<ItemC>(items, paper);
	if (sheet) {
		sheet->state = net::kItemWorld;
		sheet->wasAirborne = true;
		sheet->lastHolder = playerId;
		physics::Body *pb = BodyOf(items, paper);
		if (pb) {
			pb->enabled = true;
			pb->velocity = {dice.Range(-0.25f, 0.25f), 0.35f, dice.Range(-0.25f, 0.25f)};
		}
		if (TransformC *t = Of<TransformC>(items, paper))
			t->position = t->visual = at + FVector3{0.f, 0.04f, 0.f};
	}
	MakeNoise(audio::NoiseSourceKind::Impact, at, 27.f, 0.3f, 3600.f, playerId);
	SimEvent &ev = Emit(SimEvent::Type::BookTorn, at, 27.f);
	ev.player = playerId;
	ev.subject = itemId;
	ev.kind = uint8_t(ItemKind::BookDamaged);
	ev.detail = ev.surface = uint8_t(SurfaceMaterial::Paper);
	ev.value = 1.f;
	return true;
}

// ── Téléphone filaire ────────────────────────────────────────────────────────

void MissionSimulation::Impl::PhoneSound(uint16_t itemId, bool offHook, uint16_t player) {
	const ItemC *ic = Of<ItemC>(items, itemId);
	if (!ic)
		return;
	const FVector3 at = BodyOf(items, itemId)->center;
	const float db = offHook ? 42.f : 36.f;
	MakeNoise(audio::NoiseSourceKind::Other, at, db, 0.3f, 3600.f, player);
	SimEvent &ev = Emit(offHook ? SimEvent::Type::PhoneTone : SimEvent::Type::PhoneHangup, at, db);
	ev.player = player;
	ev.subject = itemId;
	ev.kind = uint8_t(ic->kind);
	ev.detail = ev.surface = uint8_t(ItemDef(ic->kind).material);
	ev.value = offHook ? 1.f : 0.f;
}

bool MissionSimulation::Impl::ToggleHandset(uint16_t playerId, uint16_t itemId) {
	ItemC *ic = Of<ItemC>(items, itemId);
	if (!ic || ic->kind != ItemKind::CordedPhone || ic->state == net::kItemBroken || ic->state == net::kItemExtracted)
		return false;
	ic->handsetOff = !ic->handsetOff;
	PhoneSound(itemId, ic->handsetOff, playerId);
	return true;
}

// ── Appareils électriques ────────────────────────────────────────────────────

bool MissionSimulation::Impl::SetPlugged(uint16_t itemId, bool plugged, uint16_t player) {
	ItemC *ic = Of<ItemC>(items, itemId);
	if (!ic)
		return false;
	const bool device = ic->kind == ItemKind::Television || ic->kind == ItemKind::TVBox || ic->kind == ItemKind::DVDPlayer;
	if (!device)
		return false;
	ic->plugged = plugged;
	ic->powered = plugged;
	const FVector3 at = BodyOf(items, itemId)->center;
	const float db = 34.f;
	MakeNoise(audio::NoiseSourceKind::Other, at, db, 0.2f, 5000.f, player);
	SimEvent &ev = Emit(SimEvent::Type::TelevisionPower, at, db);
	ev.player = player;
	ev.subject = itemId;
	ev.kind = uint8_t(ic->kind);
	ev.detail = plugged ? 1 : 0;
	ev.surface = uint8_t(SurfaceMaterial::Electronics);
	return true;
}

void MissionSimulation::Impl::UpdateDevices(float dt) {
	// Caisse à outils : le couvercle s'ouvre tant qu'un robot consulte son contenu.
	Each<ItemC>(items, [&](uint16_t id, const TransformC &, const physics::Body &, ItemC &ic) {
		if (ic.kind != ItemKind::ToolChest) {
			ic.chestOpen = 0.f;
			return;
		}
		bool open = false;
		if (ic.state == net::kItemWorld || ic.state == net::kItemHeld)
			Each<PlayerC>(players, [&](uint16_t, const TransformC &, const physics::Body &, const PlayerC &p) {
				if (p.openChest == id && p.health > 0.f)
					open = true;
			});
		const float target = open ? 1.f : 0.f;
		const float speed = open ? 4.2f : 6.5f;
		const float step = speed * dt;
		ic.chestOpen = ic.chestOpen < target ? std::min(target, ic.chestOpen + step) : std::max(target, ic.chestOpen - step);
	});
	// Un téléviseur branché bourdonne discrètement : les créatures proches l'entendent.
	Each<ItemC>(items, [&](uint16_t id, const TransformC &t, const physics::Body &body, ItemC &ic) {
		if (ic.state != net::kItemWorld || !ic.plugged || !ic.powered)
			return;
		if (ic.kind != ItemKind::Television && ic.kind != ItemKind::TVBox)
			return;
		ic.cooldown = std::max(0.f, ic.cooldown - dt);
		if (ic.cooldown <= 0.f) {
			ic.cooldown = 2.8f;
			const float db = ic.kind == ItemKind::Television ? 31.f : 27.f;
			MakeNoise(audio::NoiseSourceKind::Machine, body.center, db, 2.f, 5200.f, 0);
			(void)t;
			(void)id;
		}
	});
}

// ── Chaise roulante ──────────────────────────────────────────────────────────

bool MissionSimulation::Impl::WheelchairFits(uint16_t itemId) const noexcept {
	const ItemC *ic = Of<ItemC>(items, itemId);
	if (!ic)
		return false;
	return mute::WheelchairFits(ItemDef(ic->kind).half, MassOf(*ic));
}

FVector3 MissionSimulation::Impl::WheelchairSeatPoint(size_t prop, const ItemC &ic) const noexcept {
	const PropSpawn &p = level.props[prop];
	return p.Point({0.f, kWheelchairSeat + ic.half.y, 0.f});
}

bool MissionSimulation::Impl::LoadWheelchair(uint16_t prop, uint16_t itemId) {
	if (prop >= level.props.size() || level.props[prop].kind != PropKind::Wheelchair)
		return false;
	ItemC *ic = Of<ItemC>(items, itemId);
	if (!ic || !WheelchairFits(itemId))
		return false;
	auto &state = wheelchairs[prop];
	if (state.tipped || (state.cargo != 0 && state.cargo != itemId))
		return false;
	if (ic->wheelchair >= 0 && ic->wheelchair != int(prop))
		if (auto old = wheelchairs.find(uint16_t(ic->wheelchair)); old != wheelchairs.end() && old->second.cargo == itemId)
			old->second.cargo = 0;
	if (ic->state == net::kItemStored)
		Unload(itemId);
	else if (ic->state == net::kItemHidden)
		return false;
	ReleaseItem(itemId);
	ic->state = net::kItemMounted;
	ic->wheelchair = int(prop);
	ic->carriers.clear();
	ic->heldBy = 0;
	ic->wasAirborne = false;
	if (physics::Body *body = BodyOf(items, itemId)) {
		body->enabled = false;
		body->velocity = {};
		body->center = WheelchairSeatPoint(prop, *ic);
	}
	TransformC &t = *Of<TransformC>(items, itemId);
	t.position = t.visual = WheelchairSeatPoint(prop, *ic);
	ic->rotation = YawQ(level.props[prop].Yaw());
	ic->yaw = WrapAngle(level.props[prop].Yaw());
	ic->localRotation = ic->rotation;
	state.cargo = itemId;
	return true;
}

bool MissionSimulation::Impl::PlaceOnWheelchair(uint16_t playerId, uint16_t prop) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	if (!p || prop >= level.props.size() || level.props[prop].kind != PropKind::Wheelchair)
		return false;
	const uint16_t itemId = p->heldItem;
	ItemC *ic = Of<ItemC>(items, itemId);
	if (!ic)
		return false;
	const auto &state = wheelchairs[prop];
	if (state.tipped || (state.cargo != 0 && state.cargo != itemId)) {
		SimEvent &ev = Emit(SimEvent::Type::WheelchairRefused, level.props[prop].position + FVector3{0.f, kWheelchairSeat, 0.f});
		ev.player = playerId;
		ev.subject = itemId;
		ev.kind = uint8_t(ic->kind);
		ev.detail = 0;
		return false;
	}
	if (MassOf(*ic) > kWheelchairMaxKg) {
		SimEvent &ev = Emit(SimEvent::Type::WheelchairRefused, BodyOf(items, itemId)->center);
		ev.player = playerId;
		ev.subject = itemId;
		ev.kind = uint8_t(ic->kind);
		ev.detail = 1;
		return false;
	}
	if (!WheelchairFits(itemId)) {
		SimEvent &ev = Emit(SimEvent::Type::WheelchairRefused, BodyOf(items, itemId)->center);
		ev.player = playerId;
		ev.subject = itemId;
		ev.kind = uint8_t(ic->kind);
		ev.detail = 0;
		return false;
	}
	p->heldItem = 0;
	ReleaseItem(itemId);
	if (!LoadWheelchair(prop, itemId)) {
		p->heldItem = itemId;
		return false;
	}
	const FVector3 at = WheelchairSeatPoint(prop, *ic);
	const ItemDefinition &def = ItemDef(ic->kind);
	const float db = std::clamp(ContactNoiseDb(0.5f, def.massKg, def.material, SurfaceMaterial::Metal) - (p->crouching ? 30.f : 16.f), 26.f, 58.f);
	MakeNoise(audio::NoiseSourceKind::Impact, at, db, 0.22f, ContactLowPassHz(def.material, SurfaceMaterial::Metal), playerId);
	SimEvent &ev = Emit(SimEvent::Type::WheelchairLoad, at, db);
	ev.player = playerId;
	ev.subject = itemId;
	ev.kind = uint8_t(ic->kind);
	ev.detail = uint8_t(def.material);
	ev.surface = uint8_t(SurfaceMaterial::Metal);
	return true;
}

bool MissionSimulation::Impl::TakeOffWheelchair(uint16_t playerId, uint16_t prop) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	if (!p || p->heldItem != 0 || p->health <= 0.f || prop >= level.props.size() || level.props[prop].kind != PropKind::Wheelchair)
		return false;
	if (auto it = wheelchairs.find(prop); it == wheelchairs.end() || it->second.cargo == 0)
		return false;
	const uint16_t itemId = wheelchairs[prop].cargo;
	ItemC *ic = Of<ItemC>(items, itemId);
	if (!ic)
		return false;
	if (ic->state == net::kItemMounted) {
		ic->state = net::kItemWorld;
		ic->wheelchair = -1;
		ic->wasAirborne = false;
	}
	wheelchairs[prop].cargo = 0;
	if (physics::Body *body = BodyOf(items, itemId)) {
		body->enabled = true;
		body->center = WheelchairSeatPoint(prop, *ic);
		body->velocity = {};
	}
	TransformC &t = *Of<TransformC>(items, itemId);
	t.position = t.visual = WheelchairSeatPoint(prop, *ic);
	return Grab(playerId, itemId);
}

void MissionSimulation::Impl::TipWheelchair(size_t prop, const FVector3 &velocity) {
	if (prop >= level.props.size())
		return;
	WheelchairState &state = wheelchairs[uint16_t(prop)];
	if (state.tipped)
		return;
	state.tipped = true;
	state.tilt = 1.15f;
	const PropSpawn &spawn = level.props[prop];
	const FVector3 at = spawn.position + FVector3{0.f, 0.5f, 0.f};
	if (state.cargo != 0) {
		ItemC *ic = Of<ItemC>(items, state.cargo);
		if (ic) {
			ic->state = net::kItemWorld;
			ic->wheelchair = -1;
			ic->wasAirborne = true;
			if (physics::Body *body = BodyOf(items, state.cargo)) {
				body->enabled = true;
				body->center = WheelchairSeatPoint(prop, *ic);
				body->velocity = velocity * 1.25f + FVector3{dice.Range(-1.4f, 1.4f), 2.4f, dice.Range(-1.4f, 1.4f)};
				body->gravityScale = 1.f;
			}
			if (TransformC *t = Of<TransformC>(items, state.cargo))
				t->position = t->visual = BodyOf(items, state.cargo)->center;
			state.cargo = 0;
		}
	}
	const PlayerC *holder = moved.contains(uint16_t(prop)) ? Of<PlayerC>(players, moved.at(uint16_t(prop)).holder) : nullptr;
	if (holder && holder->hauling == int(prop))
		LetGoProp(holder->id);
	if (moved.contains(uint16_t(prop))) {
		physics::Body &body = physics.GetBody(moved.at(uint16_t(prop)).body);
		body.friction = 0.5f;
		body.velocity = velocity * 0.8f + FVector3{0.f, 0.8f, 0.f};
		body.ignoreUser = physics::kWorld;
	}
	const float db = 84.f;
	MakeNoise(audio::NoiseSourceKind::Impact, at, db, 0.5f, 4200.f, holder ? holder->id : uint16_t(0));
	SimEvent &ev = Emit(SimEvent::Type::WheelchairTipped, at, db);
	ev.player = holder ? holder->id : uint16_t(0);
	ev.subject = uint16_t(prop);
	ev.kind = uint8_t(PropKind::Wheelchair);
	ev.detail = uint8_t(SurfaceMaterial::Metal);
	ev.surface = uint8_t(SurfaceMaterial::Concrete);
}

void MissionSimulation::Impl::UpdateWheelchairMotion(size_t prop, float dt) {
	if (prop >= level.props.size() || level.props[prop].kind != PropKind::Wheelchair || Client())
		return;
	const PropSpawn &p = level.props[prop];
	WheelchairState &state = wheelchairs[uint16_t(prop)];
	state.sound = std::max(0.f, state.sound - dt);
	state.tip = std::max(0.f, state.tip - dt);
	if (state.tipped)
		return;
	const auto mv = moved.find(uint16_t(prop));
	const physics::Body *body = mv != moved.end() && mv->second.body >= 0 ? &physics.GetBody(mv->second.body) : nullptr;
	const FVector3 feet = mv != moved.end() && mv->second.loose && body ? body->center - FVector3{0.f, level.props[prop].Half().y, 0.f} : p.position;
	const float speed = body && mv->second.loose ? std::hypot(body->velocity.x, body->velocity.z) : 0.f;
	const bool heavy = state.cargo != 0;
	const float rawDb = 34.f + 4.f * std::log10(std::max(1.f, speed * 4.f)) + (heavy ? 5.f : 0.f);
	if (speed > 0.5f && state.sound <= 0.f) {
		state.sound = 0.55f;
		const FVector3 at = feet + FVector3{0.f, 0.25f, 0.f};
		MakeNoise(audio::NoiseSourceKind::Impact, at, std::clamp(rawDb, 28.f, 48.f), 0.25f, 4200.f, mv->second.lastHolder);
	}
	// Inclinaison : pente locale ou cage d'escalier. Au-delà de 30°, la chaise bascule.
	physics::RayFilter solid;
	solid.bodies = false;
	float tilt = 0.f;
	const FVector3 probe = feet + FVector3{0.f, 1.1f, 0.f};
	const FVector3 dirs[] = {{0.28f, 0.f, 0.f}, {-0.28f, 0.f, 0.f}, {0.f, 0.f, 0.32f}, {0.f, 0.f, -0.32f}};
	float low = 1e9f, high = -1e9f;
	for (const FVector3 &off : dirs) {
		if (const auto hit = physics.Raycast({probe + FVector3{off.x, 0.f, off.z}, {0.f, -1.f, 0.f}}, 3.f, solid)) {
			low = std::min(low, hit->point.y);
			high = std::max(high, hit->point.y);
			const float slope = std::acos(std::clamp(hit->normal.y, -1.f, 1.f));
			tilt = std::max(tilt, slope);
		}
	}
	if (high > low)
		tilt = std::max(tilt, std::atan2(high - low, 0.6f));
	const int room = level.RoomAt(feet + FVector3{0.f, 0.1f, 0.f});
	const bool held = mv != moved.end() && mv->second.holder != 0;
	if (room >= 0 && level.rooms[size_t(room)].kind == RoomKind::Stairs && (speed > 0.2f || held))
		tilt = std::max(tilt, kPi * 0.5f);
	state.tilt = tilt;
	state.pushed = held || speed > 0.15f;
	if (tilt > kPi / 6.f && !Client()) {
		const FVector3 velocity = body ? body->velocity : FVector3{};
		TipWheelchair(prop, velocity);
	}
}

void MissionSimulation::Impl::UpdateWheelchairs(float dt) {
	for (size_t i = 0; i < level.props.size(); ++i) {
		if (level.props[i].kind != PropKind::Wheelchair)
			continue;
		WheelchairState &state = wheelchairs[uint16_t(i)];
		UpdateWheelchairMotion(i, dt);
		if (state.cargo != 0) {
			ItemC *ic = Of<ItemC>(items, state.cargo);
			if (!ic || ic->wheelchair != int(i) || ic->state != net::kItemMounted) {
				state.cargo = 0;
			} else {
				const FVector3 at = WheelchairSeatPoint(i, *ic);
				if (physics::Body *body = BodyOf(items, state.cargo)) {
					body->center = at;
					body->velocity = {};
				}
				TransformC &t = *Of<TransformC>(items, state.cargo);
				t.position = at;
				ic->rotation = YawQ(level.props[i].Yaw());
				ic->yaw = WrapAngle(level.props[i].Yaw());
			}
		}
	}
}

bool MissionSimulation::RotateObject(uint16_t playerId, int axis, float degrees) { return m_impl->RotateObject(playerId, axis, degrees); }
bool MissionSimulation::TearBook(uint16_t playerId, uint16_t itemId) { return m_impl->TearBook(playerId, itemId); }
bool MissionSimulation::SetItemPlugged(uint16_t itemId, bool plugged) { return m_impl->SetPlugged(itemId, plugged, 0); }
bool MissionSimulation::TogglePhoneHandset(uint16_t playerId, uint16_t itemId) { return m_impl->ToggleHandset(playerId, itemId); }
bool MissionSimulation::PlaceInWheelchair(uint16_t playerId, uint16_t prop) { return m_impl->PlaceOnWheelchair(playerId, prop); }
bool MissionSimulation::RemoveFromWheelchair(uint16_t playerId, uint16_t prop) { return m_impl->TakeOffWheelchair(playerId, prop); }
bool MissionSimulation::LoadWheelchair(uint16_t prop, uint16_t itemId) { return m_impl->LoadWheelchair(prop, itemId); }

std::optional<WheelchairView> MissionSimulation::Wheelchair(uint16_t prop) const {
	const Impl &im = *m_impl;
	if (prop >= im.level.props.size() || im.level.props[prop].kind != PropKind::Wheelchair)
		return std::nullopt;
	WheelchairView v;
	v.prop = prop;
	if (const auto it = im.wheelchairs.find(prop); it != im.wheelchairs.end()) {
		v.cargo = it->second.cargo;
		v.tipped = it->second.tipped;
		v.tilt = it->second.tilt;
		v.pushed = it->second.pushed;
		if (it->second.cargo != 0)
			if (const ItemC *ic = im.Of<ItemC>(im.items, it->second.cargo))
				v.loadKg = im.MassOf(*ic);
	}
	return v;
}

// ── Alarme incendie et cabines téléphoniques ─────────────────────────────────

int MissionSimulation::Impl::PhoneIndex(uint16_t prop) const noexcept {
	for (size_t i = 0; i < phones.size(); ++i)
		if (phones[i].prop == prop)
			return int(i);
	return -1;
}

bool MissionSimulation::Impl::PhoneConnected(uint16_t playerId) const noexcept {
	const PlayerC *p = Of<PlayerC>(players, playerId);
	if (!p || p->nook < 0 || size_t(p->nook) >= containers.size())
		return false;
	if (Furniture(size_t(p->nook)).kind != PropKind::PhoneBooth)
		return false;
	const int index = PhoneIndex(containers[size_t(p->nook)].prop);
	return index >= 0 && phones[size_t(index)].state == PhoneState::Connected;
}

void MissionSimulation::Impl::InitSpecial() {
	phones.clear();
	fireAlarm = {};
	if (level.trapButton)
		fireAlarm.position = level.trapButton->position;
	for (const PhoneBoothSpawn &sp : level.phoneBooths)
		if (sp.prop < level.props.size() && level.props[sp.prop].kind == PropKind::PhoneBooth)
			phones.push_back(PhoneBoothState{sp.prop, sp.room});
}

void MissionSimulation::Impl::TriggerFireAlarm(uint16_t playerId) {
	if (fireAlarm.active || !level.trapButton)
		return;
	fireAlarm.active = true;
	fireAlarm.sprinklers = true;
	fireAlarm.elapsed = 0.f;
	fireAlarm.duration = 180.f;
	fireAlarm.tick = 0.f;
	fireAlarm.sprinklerTick = 0.f;
	fireAlarm.position = level.trapButton->position;
	MakeNoise(audio::NoiseSourceKind::Alarm, fireAlarm.position, 88.f, 2.2f, 4500.f, 0);
	SimEvent &ev = Emit(SimEvent::Type::FireAlarm, fireAlarm.position, 86.f);
	ev.player = playerId;
	ev.value = fireAlarm.duration;
}

FireAlarmView MissionSimulation::Impl::FireAlarmViewOf() const noexcept {
	FireAlarmView v;
	v.position = level.trapButton ? level.trapButton->position : fireAlarm.position;
	v.duration = fireAlarm.duration;
	v.active = fireAlarm.active;
	v.sprinklers = fireAlarm.active && fireAlarm.sprinklers;
	v.elapsed = std::min(fireAlarm.elapsed, fireAlarm.duration);
	v.remaining = fireAlarm.active ? std::max(0.f, fireAlarm.duration - fireAlarm.elapsed) : 0.f;
	if (fireAlarm.active) {
		const float t = std::clamp(fireAlarm.elapsed / std::max(1.f, fireAlarm.duration), 0.f, 1.f);
		const float s = t * t * (3.f - 2.f * t);
		v.volume = 1.f - s; // atténuation progressive
		v.distortion = std::clamp(t * 1.15f, 0.f, 1.f); // déformation du buzzer 555
	}
	return v;
}

bool MissionSimulation::Impl::DialPhone(PhoneBoothState &from, PhoneBoothState &to) {
	if (&from == &to || from.state != PhoneState::Idle || to.state != PhoneState::Idle)
		return false;
	from.state = PhoneState::Calling;
	from.peer = to.prop;
	from.timer = 0.f;
	from.ringTimer = 0.f;
	to.state = PhoneState::Ringing;
	to.peer = from.prop;
	to.timer = 0.f;
	to.ringTimer = 0.1f;
	const FVector3 atFrom = level.props[from.prop].position + FVector3{0.f, 1.4f, 0.f};
	const FVector3 atTo = level.props[to.prop].position + FVector3{0.f, 1.4f, 0.f};
	MakeNoise(audio::NoiseSourceKind::Other, atFrom, 34.f, 0.25f, 5000.f, 0);
	SimEvent &call = Emit(SimEvent::Type::PhoneCall, atFrom, 38.f);
	call.subject = from.prop;
	call.value = float(to.prop);
	SimEvent &ring = Emit(SimEvent::Type::PhoneRing, atTo, 74.f);
	ring.subject = to.prop;
	return true;
}

void MissionSimulation::Impl::HangupPhone(PhoneBoothState &booth, uint16_t player, bool quiet) {
	if (booth.state == PhoneState::Idle)
		return;
	const uint16_t otherProp = booth.peer;
	if (const int other = PhoneIndex(otherProp); other >= 0 && &phones[size_t(other)] != &booth) {
		PhoneBoothState &peer = phones[size_t(other)];
		if (peer.peer == booth.prop) {
			peer.state = PhoneState::Idle;
			peer.peer = 0xffff;
			peer.timer = 0.f;
			peer.ringTimer = 0.f;
		}
	}
	booth.state = PhoneState::Idle;
	booth.peer = 0xffff;
	booth.timer = 0.f;
	booth.ringTimer = 0.f;
	if (!quiet) {
		const FVector3 at = level.props[booth.prop].position + FVector3{0.f, 1.4f, 0.f};
		SimEvent &ev = Emit(SimEvent::Type::PhoneHangup, at, 34.f);
		ev.subject = booth.prop;
		ev.player = player;
	}
}

bool MissionSimulation::Impl::TogglePhone(uint16_t playerId, uint16_t targetProp) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	if (!p || p->health <= 0.f || p->nook < 0 || size_t(p->nook) >= containers.size())
		return false;
	if (Furniture(size_t(p->nook)).kind != PropKind::PhoneBooth)
		return false;
	const uint16_t prop = containers[size_t(p->nook)].prop;
	const int self = PhoneIndex(prop);
	if (self < 0)
		return false;
	PhoneBoothState &booth = phones[size_t(self)];
	if (booth.state == PhoneState::Ringing) {
		const int peer = PhoneIndex(booth.peer);
		booth.state = PhoneState::Connected;
		booth.timer = 0.f;
		booth.ringTimer = 0.f;
		if (peer >= 0 && phones[size_t(peer)].peer == prop) {
			phones[size_t(peer)].state = PhoneState::Connected;
			phones[size_t(peer)].timer = 0.f;
			phones[size_t(peer)].ringTimer = 0.f;
		}
		const FVector3 at = level.props[prop].position + FVector3{0.f, 1.4f, 0.f};
		SimEvent &ev = Emit(SimEvent::Type::PhoneAnswer, at, 40.f);
		ev.player = playerId;
		ev.subject = prop;
		return true;
	}
	if (booth.state == PhoneState::Calling || booth.state == PhoneState::Connected) {
		HangupPhone(booth, playerId);
		return true;
	}
	// Idle : appeler la cabine demandée, sinon la suivante libre.
	int target = -1;
	if (targetProp != 0xffff) {
		target = PhoneIndex(targetProp);
		if (target == self)
			target = -1;
	} else if (phones.size() > 1) {
		for (size_t step = 1; step < phones.size(); ++step) {
			const int k = int((size_t(self) + step) % phones.size());
			if (k != self && phones[size_t(k)].state == PhoneState::Idle) {
				target = k;
				break;
			}
		}
	}
	if (target < 0 || phones[size_t(target)].state != PhoneState::Idle) {
		const FVector3 at = level.props[prop].position + FVector3{0.f, 1.4f, 0.f};
		SimEvent &ev = Emit(SimEvent::Type::PhoneBusy, at, 30.f);
		ev.player = playerId;
		ev.subject = prop;
		return false;
	}
	return DialPhone(booth, phones[size_t(target)]);
}

void MissionSimulation::Impl::UpdateSpecial(float dt) {
	if (fireAlarm.active) {
		fireAlarm.elapsed += dt;
		const float t = std::clamp(fireAlarm.elapsed / std::max(1.f, fireAlarm.duration), 0.f, 1.f);
		const float s = t * t * (3.f - 2.f * t);
		const float volume = 1.f - s;
		const float distortion = std::clamp(t * 1.15f, 0.f, 1.f);
		if ((fireAlarm.tick -= dt) <= 0.f) {
			fireAlarm.tick = 0.85f;
			MakeNoise(audio::NoiseSourceKind::Alarm, fireAlarm.position, 60.f + 28.f * volume, 1.1f, std::max(700.f, 5200.f - 3800.f * distortion), 0);
		}
		if ((fireAlarm.sprinklerTick -= dt) <= 0.f) {
			fireAlarm.sprinklerTick = 1.3f;
			MakeNoise(audio::NoiseSourceKind::Machine, fireAlarm.position, 48.f, 1.5f, 6500.f, 0);
		}
		if (fireAlarm.elapsed >= fireAlarm.duration) {
			fireAlarm.active = false;
			fireAlarm.sprinklers = false;
			Emit(SimEvent::Type::FireAlarmEnd, fireAlarm.position, 40.f);
		}
	}
	for (size_t i = 0; i < phones.size(); ++i) {
		PhoneBoothState &booth = phones[i];
		if (booth.state == PhoneState::Idle)
			continue;
		const int container = ContainerAt(int(booth.prop), 0);
		const uint16_t occupant = container >= 0 ? Sitter(size_t(container)) : uint16_t(0);
		const int peer = PhoneIndex(booth.peer);
		if (booth.state == PhoneState::Calling) {
			booth.timer += dt;
			if (occupant == 0 || peer < 0 || phones[size_t(peer)].state == PhoneState::Idle || booth.timer > 35.f) {
				HangupPhone(booth, 0, true);
				continue;
			}
		} else if (booth.state == PhoneState::Ringing) {
			booth.timer += dt;
			if ((booth.ringTimer -= dt) <= 0.f) {
				booth.ringTimer = 1.6f;
				const FVector3 at = level.props[booth.prop].position + FVector3{0.f, 1.5f, 0.f};
				MakeNoise(audio::NoiseSourceKind::Other, at, 86.f, 1.35f, 4200.f, 0); // la sonnerie attire les créatures
			}
			if (peer < 0 || phones[size_t(peer)].state == PhoneState::Idle || booth.timer > 35.f) {
				HangupPhone(booth, 0, true);
				continue;
			}
		} else if (booth.state == PhoneState::Connected) {
			booth.timer += dt;
			if (occupant == 0 || peer < 0 || phones[size_t(peer)].state != PhoneState::Connected) {
				HangupPhone(booth, 0, true);
				continue;
			}
		}
	}
}

std::vector<PhoneBoothView> MissionSimulation::PhoneBooths() const {
	std::vector<PhoneBoothView> out;
	const Impl &im = *m_impl;
	for (const PhoneBoothState &p : im.phones) {
		PhoneBoothView v;
		v.prop = p.prop;
		v.room = p.room;
		v.position = im.level.props[p.prop].position;
		v.state = p.state;
		v.peer = p.peer;
		v.timer = p.timer;
		if (const int c = im.ContainerAt(int(p.prop), 0); c >= 0) {
			v.occupied = im.Sitter(size_t(c)) != 0;
			v.doorOpen = im.containers[size_t(c)].open > 0.1f;
		}
		out.push_back(v);
	}
	return out;
}

std::optional<PhoneBoothView> MissionSimulation::PhoneBooth(uint16_t prop) const {
	for (const PhoneBoothView &v : PhoneBooths())
		if (v.prop == prop)
			return v;
	return std::nullopt;
}

bool MissionSimulation::UsePhoneBooth(uint16_t playerId, uint16_t targetProp) { return m_impl->TogglePhone(playerId, targetProp); }

bool MissionSimulation::CallPhoneBooth(uint16_t playerId, uint16_t boothProp, uint16_t targetProp) {
	Impl &im = *m_impl;
	PlayerC *p = im.Of<PlayerC>(im.players, playerId);
	if (!p || p->health <= 0.f)
		return false;
	const int self = im.PhoneIndex(boothProp);
	if (self < 0 || im.phones[size_t(self)].state != PhoneState::Idle)
		return false;
	if (p->nook >= 0 && size_t(p->nook) < im.containers.size() && im.containers[size_t(p->nook)].prop == boothProp) {
		const int target = targetProp == 0xffff ? -1 : im.PhoneIndex(targetProp);
		if (targetProp == 0xffff)
			return im.TogglePhone(playerId, 0xffff);
		if (target < 0 || target == self || im.phones[size_t(target)].state != PhoneState::Idle) {
			SimEvent &ev = im.Emit(SimEvent::Type::PhoneBusy, im.level.props[boothProp].position + FVector3{0.f, 1.4f, 0.f}, 30.f);
			ev.player = playerId;
			ev.subject = boothProp;
			return false;
		}
		return im.DialPhone(im.phones[size_t(self)], im.phones[size_t(target)]);
	}
	const TransformC *t = im.Of<TransformC>(im.players, playerId);
	if (!t || FlatDistance(t->position, im.level.props[boothProp].position) > 3.f)
		return false;
	int target = targetProp == 0xffff ? -1 : im.PhoneIndex(targetProp);
	if (target < 0) {
		for (size_t step = 1; step < im.phones.size(); ++step) {
			const int k = int((size_t(self) + step) % im.phones.size());
			if (k != self && im.phones[size_t(k)].state == PhoneState::Idle) {
				target = k;
				break;
			}
		}
	}
	if (target < 0 || target == self || im.phones[size_t(target)].state != PhoneState::Idle)
		return false;
	return im.DialPhone(im.phones[size_t(self)], im.phones[size_t(target)]);
}

bool MissionSimulation::HangupPhoneBooth(uint16_t playerId) {
	Impl &im = *m_impl;
	PlayerC *p = im.Of<PlayerC>(im.players, playerId);
	if (!p || p->nook < 0 || size_t(p->nook) >= im.containers.size() || im.Furniture(size_t(p->nook)).kind != PropKind::PhoneBooth)
		return false;
	const int index = im.PhoneIndex(im.containers[size_t(p->nook)].prop);
	if (index < 0 || im.phones[size_t(index)].state == PhoneState::Idle)
		return false;
	im.HangupPhone(im.phones[size_t(index)], playerId);
	return true;
}

bool MissionSimulation::OnPhone(uint16_t playerId) const noexcept { return m_impl->PhoneConnected(playerId); }

uint16_t MissionSimulation::PhonePartner(uint16_t playerId) const noexcept {
	const Impl &im = *m_impl;
	const PlayerC *p = im.Of<PlayerC>(im.players, playerId);
	if (!p || p->nook < 0 || size_t(p->nook) >= im.containers.size() || im.Furniture(size_t(p->nook)).kind != PropKind::PhoneBooth)
		return 0;
	const int self = im.PhoneIndex(im.containers[size_t(p->nook)].prop);
	if (self < 0 || im.phones[size_t(self)].state != PhoneState::Connected)
		return 0;
	const int peer = im.PhoneIndex(im.phones[size_t(self)].peer);
	if (peer < 0)
		return 0;
	const int container = im.ContainerAt(int(im.phones[size_t(peer)].prop), 0);
	return container >= 0 ? im.Sitter(size_t(container)) : uint16_t(0);
}

bool MissionSimulation::TriggerFireAlarm(uint16_t playerId) {
	if (m_impl->Client())
		return false;
	if (m_impl->fireAlarm.active || !m_impl->level.trapButton)
		return false;
	m_impl->TriggerFireAlarm(playerId);
	return true;
}

FireAlarmView MissionSimulation::FireAlarm() const { return m_impl->FireAlarmViewOf(); }

} // namespace mute
