// Chariot : poussée, chargement, limite de poids, déchargement au camion.
#include <algorithm>
#include <cmath>

#include "world_impl.hpp"

namespace mute {

namespace {

constexpr float kCartHalf = 0.42f, kCartLong = 0.68f; ///< demi-largeur (une porte fait 1,10 m) et demi-longueur
constexpr float kCartAligned = 0.42f;	  ///< écart à l'axe d'un couloir en deçà duquel il prend toute sa longueur (rad)
constexpr float kCartHalfHeight = 0.4f;
constexpr float kCartKg = 60.f;
constexpr float kPushAhead = 1.16f;		  ///< du pousseur au centre du chariot (m)
constexpr float kPushRange = 2.4f;		  ///< au-delà, la poignée échappe
constexpr float kBedX = 0.4f, kBedZ = 0.66f, kBedFloor = 0.365f, kBedHeight = 1.15f; ///< bac : demi-côtés, plancher, hauteur de pile
constexpr float kUnloadEvery = 0.3f;
constexpr int kSeats = 2;
constexpr float kSeatDepth = 0.66f;		  ///< longueur de bac que prend un robot replié

} // namespace

FVector3 MissionSimulation::Impl::CartPoint(const FVector3 &local) const noexcept {
	const float a = cart.yaw + kPi, sn = std::sin(a), cs = std::cos(a); // l'avant du modèle regarde +z
	return cart.position + FVector3{local.x * cs + local.z * sn, local.y, -local.x * sn + local.z * cs};
}

FVector3 MissionSimulation::Impl::SeatPoint(uint8_t seat, const FVector3 &base) const noexcept {
	return CartPoint({0.f, kBedFloor, seat == 1 ? kSeatDepth * 0.5f : -kSeatDepth * 0.5f}) - cart.position + base;
}

void MissionSimulation::Impl::FitCart() {
	const float quarter = std::round(cart.yaw / (kPi * 0.5f));
	const bool aligned = std::abs(cart.yaw - quarter * kPi * 0.5f) < kCartAligned, across = (int(quarter) & 1) != 0;
	physics::Body &body = physics.GetBody(cart.body), tried = body;
	tried.half.x = aligned && across ? kCartLong : kCartHalf;
	tried.half.z = aligned && !across ? kCartLong : kCartHalf;
	if (tried.half.x == body.half.x && tried.half.z == body.half.z)
		return;
	tried.center.y += 0.02f;
	if (aligned && physics.Blocked(tried, cart.body, false)) { // pas encore la place de s'allonger
		body.half.x = body.half.z = kCartHalf;
		return;
	}
	body.half = tried.half;
}

void MissionSimulation::Impl::PlaceCart() {
	cart = {};
	physics::Body body;
	body.half = {kCartHalf, kCartHalfHeight, kCartHalf};
	body.mass = kCartKg;
	body.bounce = 0.f;
	body.friction = 0.9f;
	body.stepHeight = 0.36f;
	body.dynamic = !Client();
	body.user = kCartUser;
	// À côté de la zone du camion, là où il ne gêne ni le départ des robots ni le dépôt des objets.
	const FVector3 zone = level.extractionCenter;
	std::vector<FVector3> ways; // la sortie reste libre
	FVector3 last = level.nav.Nearest(zone, 3.f);
	if (!level.enemySpawns.empty())
		for (const FVector3 &next : level.nav.FindPath(last, level.enemySpawns.front())) {
			for (float d = 0.5f; d < last.Distance(next) && ways.size() < 40; d += 0.5f)
				ways.push_back(last + (next - last) * (d / last.Distance(next)));
			last = next;
		}
	for (const Door &door : level.doors)
		ways.push_back(door.center);
	float best = 1e9f;
	cart.position = level.cartPosition;
	for (int i = 0; i < 32; ++i) {
		const float a = float(i) * kPi / 16.f, reach = kCartLong + 0.1f;
		const FVector3 at = zone + FVector3{std::cos(a) * (level.extractionHalf.x + reach), 0.f, std::sin(a) * (level.extractionHalf.z + reach)};
		const FVector3 out = at - zone;
		const float yaw = std::round(std::atan2(-out.x, -out.z) / (kPi * 0.5f)) * kPi * 0.5f;
		const bool across = std::abs(std::sin(yaw)) > 0.5f;
		body.half = {across ? kCartLong : kCartHalf, kCartHalfHeight, across ? kCartHalf : kCartLong};
		body.center = at + FVector3{0.f, kCartHalfHeight + 0.03f, 0.f};
		if (level.RoomAt(at) < 0 || physics.Blocked(body))
			continue;
		float crowd = 0.f;
		for (const FVector3 &spawn : level.playerSpawns)
			crowd += FlatDistance(spawn, at) < 1.f ? 3.f : 0.f;
		for (const FVector3 &way : ways)
			crowd += FlatDistance(way, at) < 1.2f && std::abs(way.y - at.y) < 1.5f ? 2.f : 0.f;
		// De préférence du côté du bâtiment.
		const float path = level.enemySpawns.empty() ? 0.f : 0.1f * at.Distance(level.enemySpawns.front());
		if (crowd + path < best) {
			best = crowd + path;
			cart.position = at;
			cart.yaw = WrapAngle(yaw);
		}
	}
	const bool across = std::abs(std::sin(cart.yaw)) > 0.5f;
	body.half = {across ? kCartLong : kCartHalf, kCartHalfHeight, across ? kCartHalf : kCartLong};
	cart.visual = cart.position;
	body.center = cart.position + FVector3{0.f, kCartHalfHeight + 0.01f, 0.f};
	cart.body = physics.AddBody(body);
}

int MissionSimulation::Impl::Needed(ItemKind kind) const noexcept { return std::max(1, int(std::ceil(ItemDef(kind).massKg / rules[Rule::Carry] - 1e-3f))); }

int MissionSimulation::Impl::CarriersOf(uint16_t itemId) const {
	int n = 0;
	Each<PlayerC>(players, [&](uint16_t, const TransformC &, const physics::Body &, const PlayerC &p) { n += itemId != 0 && p.heldItem == itemId; });
	return n;
}

/// Range le chargement par rangées puis par couches, derrière les robots à bord ; faux s'il dépasse.
bool MissionSimulation::Impl::ArrangeCart(const std::vector<uint16_t> &load, int riders) {
	const float front = kBedZ - kSeatDepth * float(riders);
	struct Slot {
		FVector3 at;
		bool turned;
	};
	std::vector<Slot> slots;
	float x = -kBedX, z = -kBedZ, y = 0.f, row = 0.f, layer = 0.f;
	for (const uint16_t id : load) {
		const ItemC &ic = *Of<ItemC>(items, id);
		const FVector3 half = ItemDef(ic.kind).half;
		const bool turned = half.x > half.z && half.x > 0.3f; // les longs dans le sens du bac
		const float w = turned ? half.z : half.x, d = turned ? half.x : half.z;
		if (x + 2.f * w > kBedX + 0.02f && x > -kBedX) {
			x = -kBedX;
			z += row;
			row = 0.f;
		}
		if (z + 2.f * d > front + 0.02f && z > -kBedZ) {
			x = -kBedX;
			z = -kBedZ;
			y += layer;
			row = layer = 0.f;
		}
		if ((y > 0.f && y + 2.f * half.y > kBedHeight) || (riders > 0 && z + 2.f * d > front + 0.02f))
			return false;
		slots.push_back({{std::min(x + w, std::max(0.f, kBedX - w)), kBedFloor + y + half.y, std::min(z + d, std::max(-kBedZ + d, front - d))}, turned});
		x += 2.f * w + 0.01f;
		row = std::max(row, 2.f * d + 0.01f);
		layer = std::max(layer, 2.f * half.y + 0.005f);
	}
	for (size_t i = 0; i < load.size(); ++i) {
		ItemC &ic = *Of<ItemC>(items, load[i]);
		ic.slot = slots[i].at;
		ic.turned = slots[i].turned;
	}
	return true;
}

void MissionSimulation::Impl::WeighCart() {
	cart.count = 0;
	cart.weight = 0.f;
	cart.value = 0;
	Each<ItemC>(items, [&](uint16_t, const TransformC &, const physics::Body &, const ItemC &ic) {
		if (ic.state != net::kItemStored)
			return;
		const ItemDefinition &def = ItemDef(ic.kind);
		++cart.count;
		cart.weight += def.massKg;
		cart.value += CurrentValue(def, ic.integrity);
	});
	cart.riders = 0;
	Each<PlayerC>(players, [&](uint16_t, const TransformC &, const physics::Body &, const PlayerC &p) { cart.riders += p.seat != 0; });
	cart.weight += kRobotKg * float(cart.riders);
	mission.cartValue = cart.value;
}

bool MissionSimulation::Impl::Refuse(uint16_t playerId, uint16_t subject, uint8_t kind, bool heavy) {
	(void)ArrangeCart(cart.load, cart.riders);
	bool &told = heavy ? cart.refused : cart.crammed; // l'écran ne rougit que pour le poids
	if (!told || playerId != 0) {
		SimEvent &ev = Emit(SimEvent::Type::CartFull, cart.position + FVector3{0.f, 0.8f, 0.f}, 0.f);
		ev.player = playerId;
		ev.subject = subject;
		ev.kind = kind;
		ev.detail = heavy;
	}
	told = true;
	return false;
}

bool MissionSimulation::Impl::Board(uint16_t riderId, uint16_t by) {
	PlayerC *p = Of<PlayerC>(players, riderId);
	if (!Active() || !p || p->seat != 0 || cart.pusher == riderId)
		return false;
	const bool heavy = cart.weight + kRobotKg > rules[Rule::CartLoad] + 0.01f;
	if (heavy || cart.riders >= kSeats || !ArrangeCart(cart.load, cart.riders + 1))
		return Refuse(by, 0, 0, heavy);
	if (PlayerC *carrier = Of<PlayerC>(players, p->carriedBy))
		carrier->mate = 0;
	p->carriedBy = 0;
	bool first = true; // la place de devant d'abord
	Each<PlayerC>(players, [&](uint16_t, TransformC &, physics::Body &, PlayerC &o) { first = first && o.seat != 1; });
	p->seat = first ? 1 : 2;
	physics::Body &body = *BodyOf(players, riderId);
	SetPosture(*p, body, true);
	body.enabled = false;
	body.velocity = {};
	cart.refused = cart.crammed = false;
	WeighCart();
	CarryRiders();
	SimEvent &ev = Emit(SimEvent::Type::Grab, cart.position + FVector3{0.f, 0.5f, 0.f}, 38.f);
	ev.player = by;
	return true;
}

void MissionSimulation::Impl::LeaveCart(uint16_t playerId) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	if (!p || p->seat == 0)
		return;
	p->seat = 0;
	cart.refused = cart.crammed = false;
	Each<PlayerC>(players, [&](uint16_t, TransformC &, physics::Body &, PlayerC &o) { o.seat = std::min<uint8_t>(o.seat, 1); }); // l'autre passe devant
	WeighCart();
	(void)ArrangeCart(cart.load, cart.riders);
	PlaceNear(playerId, cart.position, cart.yaw + kPi * 0.5f, 0.95f);
}

void MissionSimulation::Impl::CarryRiders() {
	Each<PlayerC>(players, [&](uint16_t, TransformC &t, physics::Body &body, PlayerC &p) {
		if (p.seat == 0)
			return;
		t.position = SeatPoint(p.seat, cart.position);
		body.center = t.position + FVector3{0.f, body.half.y, 0.f};
		body.velocity = {};
	});
}

bool MissionSimulation::Impl::Store(uint16_t itemId, uint16_t playerId) {
	ItemC &ic = *Of<ItemC>(items, itemId);
	std::vector<uint16_t> load = cart.load;
	load.push_back(itemId);
	const bool heavy = cart.weight + ItemDef(ic.kind).massKg > rules[Rule::CartLoad] + 0.01f;
	if (heavy || !ArrangeCart(load, cart.riders))
		return Refuse(playerId, itemId, uint8_t(ic.kind), heavy);
	ReleaseItem(itemId);
	cart.load = std::move(load);
	cart.refused = cart.crammed = false;
	ic.state = net::kItemStored;
	if (playerId != 0)
		ic.lastHolder = playerId;
	physics::Body &body = *BodyOf(items, itemId);
	body.enabled = false;
	body.velocity = {};
	body.ignoreUser = physics::kWorld;
	SimEvent &ev = Emit(SimEvent::Type::Drop, cart.position + FVector3{0.f, 0.5f, 0.f}, 42.f);
	ev.player = playerId;
	ev.subject = itemId;
	ev.kind = uint8_t(ic.kind);
	WeighCart();
	return true;
}

/// Sort l'objet du bac ; il redevient un corps libre.
void MissionSimulation::Impl::Unload(uint16_t itemId) {
	std::erase(cart.load, itemId);
	cart.refused = cart.crammed = false;
	ItemC &ic = *Of<ItemC>(items, itemId);
	ic.state = net::kItemWorld;
	physics::Body &body = *BodyOf(items, itemId);
	body.enabled = true;
	body.velocity = {};
	body.ignoreUser = kCartUser;
	(void)ArrangeCart(cart.load, cart.riders);
	WeighCart();
}

bool MissionSimulation::Impl::Push(uint16_t playerId) {
	PlayerC &p = *Of<PlayerC>(players, playerId);
	if (!Active() || p.health <= 0.f || Busy(p) || cart.pusher != 0 || FlatDistance(Of<TransformC>(players, playerId)->position, cart.position) > kPushRange)
		return false;
	cart.pusher = playerId;
	cart.strain = 0.f;
	p.pushing = true;
	physics.GetBody(cart.body).ignoreUser = kPlayerUser + playerId;
	Emit(SimEvent::Type::Grab, cart.position + FVector3{0.f, 0.9f, 0.f}, 38.f).player = playerId;
	return true;
}

void MissionSimulation::Impl::LetGoCart() {
	if (PlayerC *p = Of<PlayerC>(players, cart.pusher))
		p->pushing = false;
	cart.pusher = 0;
}

void MissionSimulation::Impl::UpdateCart(float dt) {
	physics::Body &body = physics.GetBody(cart.body);
	const float full = std::clamp(cart.weight / rules[Rule::CartLoad], 0.f, 1.f);
	body.mass = kCartKg + cart.weight;
	if (PlayerC *p = Of<PlayerC>(players, cart.pusher)) {
		const TransformC &t = *Of<TransformC>(players, cart.pusher);
		const FVector3 delta = t.position + ForwardXZ(t.yaw) * kPushAhead - cart.position;
		const float gap = std::hypot(delta.x, delta.z);
		cart.strain = gap > 1.1f ? cart.strain + dt : 0.f; // coincé derrière un mur
		if (p->health <= 0.f || cart.strain > 1.2f || FlatDistance(t.position, cart.position) > kPushRange + 0.4f || std::abs(delta.y) > 1.6f) {
			LetGoCart();
		} else {
			const float most = 7.f - 2.f * full, k = std::min(1.f, dt * (16.f - 7.f * full));
			const float speed = std::min(gap * 11.f, most) / std::max(gap, 1e-3f);
			body.velocity.x += (delta.x * speed - body.velocity.x) * k;
			body.velocity.z += (delta.z * speed - body.velocity.z) * k;
			const float turn = (5.f - 2.5f * full) * dt;
			cart.yaw = WrapAngle(cart.yaw + std::clamp(WrapAngle(t.yaw - cart.yaw), -turn, turn));
			FitCart();
		}
	} else if (body.grounded) { // freins serrés
		body.velocity.x *= std::max(0.f, 1.f - 8.f * dt);
		body.velocity.z *= std::max(0.f, 1.f - 8.f * dt);
		const physics::Body *last = body.ignoreUser == physics::kWorld ? nullptr : BodyOf(players, uint16_t(body.ignoreUser - kPlayerUser));
		if (!last || !last->Bounds().Intersects(body.Bounds()))
			body.ignoreUser = physics::kWorld;
	}
}

/// Après la physique : position, chocs, chargement et déchargement.
void MissionSimulation::Impl::SettleCart(float dt) {
	physics::Body &body = physics.GetBody(cart.body);
	if (body.center.y < -8.f) {
		body.center = level.cartPosition + FVector3{0.f, body.half.y + 0.05f, 0.f};
		body.velocity = {};
	}
	cart.position = body.center - FVector3{0.f, body.half.y, 0.f};
	cart.speed = std::hypot(body.velocity.x, body.velocity.z);
	cart.rest = std::max(0.f, cart.rest - dt);

	// Il roule sans bruit ; seul un choc s'entend, et secoue le chargement, amorti par le bac.
	const float shock = mission.elapsedSeconds > 0.5f ? body.impact : 0.f;
	if (shock > 2.8f && cart.rest <= 0.f) {
		cart.rest = 0.4f;
		const float db = ImpactNoiseDb(shock, 20.f, SurfaceMaterial::Metal) - 22.f;
		MakeNoise(audio::NoiseSourceKind::Impact, cart.position, db, 0.3f, 6000.f, cart.pusher);
		SimEvent &ev = Emit(SimEvent::Type::Impact, cart.position + FVector3{0.f, 0.4f, 0.f}, db);
		ev.player = cart.pusher;
		ev.kind = uint8_t(ItemKind::Toolbox);
		ev.detail = uint8_t(SurfaceMaterial::Metal);
		for (const uint16_t id : std::vector<uint16_t>(cart.load)) {
			ItemC &ic = *Of<ItemC>(items, id);
			const ItemDefinition &def = ItemDef(ic.kind);
			ic.integrity = std::max(0.f, ic.integrity - ImpactDamage(shock * 0.45f, def.fragility, def.material));
			if (ic.integrity <= 0.f) {
				Unload(id);
				Break(id);
			}
		}
		WeighCart();
	}
	CarryRiders();
	for (const uint16_t id : cart.load) {
		ItemC &ic = *Of<ItemC>(items, id);
		physics::Body &load = *BodyOf(items, id);
		load.center = CartPoint(ic.slot);
		load.velocity = body.velocity;
		ic.yaw = WrapAngle(cart.yaw + (ic.turned ? kPi * 0.5f : 0.f));
		Of<TransformC>(items, id)->position = load.center;
	}
	// Au camion, il se vide pièce par pièce.
	if (!cart.load.empty() && level.InExtraction(cart.position, 0.35f) && cart.speed < 0.9f) {
		if ((cart.unload += dt) > kUnloadEvery) {
			cart.unload = 0.f;
			const uint16_t id = cart.load.back();
			Unload(id);
			Extract(id);
		}
	} else {
		cart.unload = 0.f;
	}
}

} // namespace mute
