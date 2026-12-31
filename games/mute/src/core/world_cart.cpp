// Chariot : poussée, chargement, limite de poids, déchargement au camion.
#include <algorithm>
#include <cmath>

#include "world_impl.hpp"

namespace mute {

namespace {

constexpr float kCartHalf = 0.42f, kCartLong = 0.68f; ///< demi-largeur (une porte fait 1,10 m) et demi-longueur
constexpr float kCartAligned = 0.42f;	  ///< écart à l'axe d'un couloir en deçà duquel il prend toute sa longueur (rad)
constexpr float kCartHalfHeight = 0.4f;
constexpr float kPushRange = 2.4f;		  ///< au-delà, la poignée échappe
constexpr float kBedX = 0.4f, kBedZ = 0.66f, kBedFloor = 0.365f, kBedHeight = 1.15f; ///< bac : demi-côtés, plancher, hauteur de pile
constexpr float kRail = 0.465f;			  ///< hauteur des ridelles au-dessus du plancher
constexpr float kPushForce = 320.f, kBrakeForce = 470.f, kRollForce = 360.f; ///< poussée, retenue, et ralentissement lâché (N)
constexpr float kGripFloor = 4.8f, kGripStack = 2.4f; ///< retenue du plancher, et d'une pile (m/s²)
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
	body.friction = 0.02f; // le chariot roule : son freinage dépend de sa charge (`UpdateCart`)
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

/// Emprise d'un objet dans le bac : demi-largeur, demi-hauteur, demi-longueur.
FVector3 MissionSimulation::Impl::CargoHalf(const ItemC &ic) noexcept {
	const FVector3 h = ItemDef(ic.kind).half;
	return ic.turned ? FVector3{h.z, h.y, h.x} : h;
}

/// Ce qui porte un objet du bac : le plancher, ou le dessus le plus haut sous lui.
MissionSimulation::Impl::CargoSupport MissionSimulation::Impl::SupportOf(const std::vector<uint16_t> &load, uint16_t itemId, const FVector3 &at, const FVector3 &half, float foot) const {
	CargoSupport s;
	s.top = kBedFloor;
	const auto each = [&](auto &&use) {
		for (const uint16_t other : load) {
			const ItemC &o = *Of<ItemC>(items, other);
			if (other == itemId || o.state != net::kItemStored)
				continue;
			const FVector3 oh = CargoHalf(o);
			const float x0 = std::max(at.x - half.x, o.slot.x - oh.x), x1 = std::min(at.x + half.x, o.slot.x + oh.x), z0 = std::max(at.z - half.z, o.slot.z - oh.z), z1 = std::min(at.z + half.z, o.slot.z + oh.z);
			if (x1 - x0 > 0.02f && z1 - z0 > 0.02f && o.slot.y + oh.y <= foot)
				use(o, o.slot.y + oh.y, x0, x1, z0, z1);
		}
	};
	each([&](const ItemC &o, float top, float, float, float, float) {
		if (top > s.top) {
			s.top = top;
			s.material = ItemDef(o.kind).material;
			s.stacked = true;
		}
	});
	if (!s.stacked)
		return s;
	// Il tient si son centre est au-dessus de l'étendue de ses appuis.
	float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
	each([&](const ItemC &, float top, float ax, float bx, float az, float bz) {
		if (top < s.top - 0.03f)
			return;
		x0 = std::min(x0, ax);
		x1 = std::max(x1, bx);
		z0 = std::min(z0, az);
		z1 = std::max(z1, bz);
	});
	s.lean = {at.x > x1 ? 1.f : at.x < x0 ? -1.f : 0.f, 0.f, at.z > z1 ? 1.f : at.z < z0 ? -1.f : 0.f};
	return s;
}

/// Cherche pour un objet la place stable la plus basse, sans déplacer les autres ; faux s'il n'y en a pas.
bool MissionSimulation::Impl::FitAboard(const std::vector<uint16_t> &load, uint16_t itemId, int riders) {
	ItemC &ic = *Of<ItemC>(items, itemId);
	const bool turned = ic.turned;
	const float front = kBedZ - kSeatDepth * float(riders);
	const uint8_t state = ic.state;
	float best = 1e9f;
	FVector3 slot{};
	bool across = false;
	for (const bool turn : {false, true}) {
		ic.turned = turn;
		const FVector3 half = CargoHalf(ic);
		const float x1 = kBedX - half.x, z0 = -kBedZ + half.z, z1 = front - half.z;
		if (x1 < -0.03f || z1 < z0 - 0.03f)
			continue;
		const int nx = std::max(1, int(2.f * x1 / 0.05f)), nz = std::max(1, int((z1 - z0) / 0.05f));
		for (int i = 0; i <= nx; ++i)
			for (int j = 0; j <= nz; ++j) {
				FVector3 at{x1 <= 0.f ? 0.f : -x1 + 2.f * x1 * float(i) / float(nx), 0.f, z1 <= z0 ? (z0 + z1) * 0.5f : z0 + (z1 - z0) * float(j) / float(nz)};
				const CargoSupport s = SupportOf(load, itemId, at, half, 1e9f);
				if (s.top + 2.f * half.y > kBedFloor + kBedHeight || s.lean.x != 0.f || s.lean.z != 0.f)
					continue;
				at.y = s.top + half.y;
				// Bas d'abord, puis contre une ridelle et vers le fond du bac.
				const float score = at.y + half.y + (s.top > kBedFloor ? 0.1f : 0.f) + 0.05f * (x1 - std::abs(at.x)) + 0.02f * (at.z - z0);
				if (score < best) {
					best = score;
					slot = at;
					across = turn;
				}
			}
	}
	ic.state = state;
	ic.turned = best < 1e9f ? across : turned;
	if (best >= 1e9f)
		return false;
	ic.slot = slot;
	ic.cargoVel = {};
	return true;
}

/// Trouve une place à chacun, derrière les robots à bord ; faux, et rien ne bouge, s'il en manque une.
bool MissionSimulation::Impl::ArrangeCart(const std::vector<uint16_t> &load, int riders) {
	struct Before {
		uint8_t state;
		FVector3 slot, velocity;
		bool turned;
	};
	std::vector<Before> before;
	const float front = kBedZ - kSeatDepth * float(riders);
	std::vector<uint16_t> order;
	for (const uint16_t id : load) {
		ItemC &ic = *Of<ItemC>(items, id);
		before.push_back({ic.state, ic.slot, ic.cargoVel, ic.turned});
		// Déjà à bord et hors de la place des robots : il reste où il est.
		if (ic.state != net::kItemStored || ic.slot.z + CargoHalf(ic).z > front + 0.03f) {
			ic.state = net::kItemWorld;
			order.push_back(id);
		}
	}
	const auto settle = [&] {
		std::ranges::sort(order, std::greater{}, [&](uint16_t id) { const FVector3 h = ItemDef(Of<ItemC>(items, id)->kind).half; return h.x * h.z; });
		for (const uint16_t id : order) {
			if (!FitAboard(load, id, riders))
				return false;
			Of<ItemC>(items, id)->state = net::kItemStored;
		}
		return true;
	};
	bool fits = settle();
	if (!fits) { // en rangeant tout à nouveau, les plus larges d'abord
		order = load;
		for (const uint16_t id : load)
			Of<ItemC>(items, id)->state = net::kItemWorld;
		fits = settle();
	}
	for (size_t i = 0; i < load.size(); ++i) {
		ItemC &ic = *Of<ItemC>(items, load[i]);
		ic.state = before[i].state;
		if (!fits) {
			ic.slot = before[i].slot;
			ic.cargoVel = before[i].velocity;
			ic.turned = before[i].turned;
		}
	}
	return fits;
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
		if (p.seat == 0 && p.nook < 0)
			return;
		t.position = p.nook >= 0 ? NookPoint(size_t(p.nook)) : SeatPoint(p.seat, cart.position);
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
	ic.cargoVel = {};
	ic.wasAirborne = false;
	ic.slideClock = 0.f;
	if (playerId != 0)
		ic.lastHolder = playerId;
	physics::Body &body = *BodyOf(items, itemId);
	const FVector3 at = CartPoint(ic.slot);
	body.center = at;
	body.enabled = false;
	body.velocity = {};
	body.gravityScale = 1.f;
	body.drag = 0.05f;
	body.ignoreUser = physics::kWorld;
	TransformC &t = *Of<TransformC>(items, itemId);
	t.position = t.visual = at;
	ic.yaw = WrapAngle(cart.yaw + (ic.turned ? kPi * 0.5f : 0.f));
	const ItemDefinition &def = ItemDef(ic.kind);
	SimEvent &ev = Emit(SimEvent::Type::Drop, cart.position + FVector3{0.f, 0.5f, 0.f}, 42.f);
	ev.player = playerId;
	ev.subject = itemId;
	ev.kind = uint8_t(ic.kind);
	ev.detail = uint8_t(def.material);
	ev.surface = uint8_t(SurfaceMaterial::Metal);
	WeighCart();
	return true;
}

/// Sort l'objet du bac ; il redevient un corps libre.
void MissionSimulation::Impl::Unload(uint16_t itemId, bool rearrange) {
	std::erase(cart.load, itemId);
	cart.refused = cart.crammed = false;
	ItemC &ic = *Of<ItemC>(items, itemId);
	if (ic.state == net::kItemStored || ic.state == net::kItemWorld)
		ic.state = net::kItemWorld;
	ic.cargoVel = {};
	physics::Body &body = *BodyOf(items, itemId);
	body.center = CartPoint(ic.slot);
	body.enabled = true;
	body.velocity = {};
	body.gravityScale = 1.f;
	body.drag = 0.05f;
	body.ignoreUser = kCartUser;
	TransformC &t = *Of<TransformC>(items, itemId);
	t.position = body.center;
	if (rearrange)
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
		// Il pivote autour du robot, la poignée dans ses mains, même quand celui-ci se retourne d'un coup.
		const FVector3 delta = t.position + ForwardXZ(cart.yaw) * kPushAhead - cart.position;
		const float gap = std::hypot(delta.x, delta.z);
		cart.strain = gap > 0.95f && cart.speed < 0.25f ? cart.strain + dt : 0.f; // coincé derrière un mur
		if (p->health <= 0.f || cart.strain > 1.2f || FlatDistance(t.position, cart.position) > kPushRange + 0.4f || std::abs(delta.y) > 1.6f) {
			LetGoCart();
		} else {
			// Ressort amorti : le chariot suit les mains sans osciller. La force des bras est limitée : plus il
			// pèse, plus il tarde à partir comme à s'arrêter. Accroupi, on le mène en douceur.
			const float gentle = p->crouching ? 0.5f : 1.f, accel = kPushForce * gentle / body.mass, brake = kBrakeForce * gentle / body.mass;
			const FVector3 vel{body.velocity.x, 0.f, body.velocity.z};
			const float turn = (3.4f - 1.9f * full) * gentle * std::clamp(1.2f - gap * 1.6f, 0.35f, 1.f) * dt; // on attend le chariot qui traîne
			const float swing = std::clamp(WrapAngle(t.yaw - cart.yaw), -turn, turn);
			const FVector3 hands = BodyOf(players, cart.pusher)->velocity - RightXZ(cart.yaw) * (swing / dt * kPushAhead);
			const FVector3 command = delta * 40.f + (FVector3{hands.x, 0.f, hands.z} - vel) * 12.f;
			const float limit = command.Dot(vel) < 0.f ? brake : accel;
			FVector3 step = command * dt;
			if (step.Length() > limit * dt)
				step = step.Normalized() * (limit * dt);
			body.velocity.x += step.x;
			body.velocity.z += step.z;
			cart.yaw = WrapAngle(cart.yaw + swing);
			FitCart();
		}
	} else if (body.grounded) { // roulement : plus chargé, plus long à arrêter
		const float speed = std::hypot(body.velocity.x, body.velocity.z), k = std::max(0.f, 1.f - kRollForce / body.mass * dt / std::max(speed, 1e-4f));
		body.velocity.x *= k;
		body.velocity.z *= k;
		const physics::Body *last = body.ignoreUser == physics::kWorld ? nullptr : BodyOf(players, uint16_t(body.ignoreUser - kPlayerUser));
		if (!last || !last->Bounds().Intersects(body.Bounds()))
			body.ignoreUser = physics::kWorld;
	}
}

/// Après la physique : position, chocs, chargement instable et déchargement.
void MissionSimulation::Impl::SettleCart(float dt) {
	physics::Body &body = physics.GetBody(cart.body);
	if (body.center.y < -8.f) {
		body.center = level.cartPosition + FVector3{0.f, body.half.y + 0.05f, 0.f};
		body.velocity = {};
	}
	cart.position = body.center - FVector3{0.f, body.half.y, 0.f};
	cart.speed = std::hypot(body.velocity.x, body.velocity.z);
	cart.rest = std::max(0.f, cart.rest - dt);

	// Il roule sans bruit ; seul un choc s'entend, et secoue le chargement.
	const float shock = mission.elapsedSeconds > 0.5f ? body.impact : 0.f;
	if (shock > 2.0f && cart.rest <= 0.f) {
		cart.rest = 0.4f;
		const SurfaceMaterial wall = SurfaceAt(body);
		const float db = std::clamp(ContactNoiseDb(shock, 20.f, SurfaceMaterial::Metal, wall, false) - 20.f, 38.f, 92.f);
		MakeNoise(audio::NoiseSourceKind::Impact, cart.position, db, 0.3f, ContactLowPassHz(SurfaceMaterial::Metal, wall), cart.pusher);
		SimEvent &ev = Emit(SimEvent::Type::Impact, cart.position + FVector3{0.f, 0.4f, 0.f}, db);
		ev.player = cart.pusher;
		ev.kind = uint8_t(ItemKind::Toolbox);
		ev.detail = uint8_t(SurfaceMaterial::Metal);
		ev.surface = uint8_t(wall);
	}
	UpdateCargo(dt, body);
	CarryRiders();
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

/// Un objet du bac cogne à `speed` contre `surface` : bruit, dégâts ; vrai s'il casse.
bool MissionSimulation::Impl::Knock(uint16_t itemId, float speed, SurfaceMaterial surface) {
	ItemC &ic = *Of<ItemC>(items, itemId);
	if (ic.cooldown > 0.f)
		return false;
	ic.cooldown = 0.3f;
	const ItemDefinition &def = ItemDef(ic.kind);
	const FVector3 at = CartPoint(ic.slot);
	const float before = ic.integrity, db = std::clamp(ContactNoiseDb(speed, def.massKg, def.material, surface) - 24.f, 28.f, 84.f);
	ic.integrity = std::max(0.f, before - ContactDamage(speed, def.fragility, def.material, surface));
	MakeNoise(audio::NoiseSourceKind::Impact, at, db, 0.22f, ContactLowPassHz(def.material, surface), ic.lastHolder);
	Contact(SimEvent::Type::Impact, itemId, at, db, surface).value = before - ic.integrity;
	return Suffer(itemId, before, db);
}

/// Chargement en équilibre : chaque objet garde son élan quand le chariot accélère, tourne ou cogne.
/// Le frottement du plancher le retient, les ridelles l'arrêtent, à moins qu'il ne bascule par-dessus.
void MissionSimulation::Impl::UpdateCargo(float dt, physics::Body &body) {
	const FVector3 velocity{body.velocity.x, 0.f, body.velocity.z};
	const float omega = WrapAngle(cart.yaw - cart.prevYaw) / dt, spin = omega - cart.prevOmega;
	const FVector3 change = velocity - cart.prevVelocity;
	cart.prevVelocity = velocity;
	cart.prevYaw = cart.yaw;
	cart.prevOmega = omega;
	if (cart.load.empty())
		return;
	const float a = cart.yaw + kPi, ca = std::cos(a), sa = std::sin(a);
	const FVector3 kick{change.x * ca - change.z * sa, 0.f, change.x * sa + change.z * ca}; // dans le repère du bac
	const float shock = mission.elapsedSeconds > 0.5f ? body.impact : 0.f;
	const std::vector<uint16_t> load = cart.load;
	std::vector<uint16_t> fallen;
	for (const uint16_t id : load) {
		ItemC &ic = *Of<ItemC>(items, id);
		const ItemDefinition &def = ItemDef(ic.kind);
		const FVector3 half = CargoHalf(ic);
		FVector3 &at = ic.slot, &v = ic.cargoVel;
		ic.cooldown = std::max(0.f, ic.cooldown - dt);
		ic.slideClock = std::max(0.f, ic.slideClock - dt);
		// Inertie, vue du chariot : élan conservé, force centrifuge, Coriolis, accélération du virage.
		v.x += -kick.x + (omega * omega * at.x - 2.f * omega * v.z) * dt - spin * at.z;
		v.z += -kick.z + (omega * omega * at.z + 2.f * omega * v.x) * dt + spin * at.x;
		if (shock > 1.2f)
			v.y += std::min(2.2f, shock * 0.4f);
		const CargoSupport s = SupportOf(load, id, at, half, at.y - half.y + 0.06f);
		const float support = s.top;
		if (at.y - half.y > support + 0.004f || v.y > 0.f) { // en l'air
			v.y -= kGravity * dt;
			at.y += v.y * dt;
			if (at.y - half.y <= support) {
				const float landing = -v.y;
				at.y = support + half.y;
				v.y = 0.f;
				if (landing > 1.f && Knock(id, landing, s.material))
					continue;
			}
		} else {
			at.y = support + half.y;
			v.y = 0.f;
			if (v.Dot(s.lean) < 0.4f)
				v += s.lean * (6.f * dt); // en porte-à-faux, il glisse du côté du vide
			const bool slick = def.material == SurfaceMaterial::Metal || def.material == SurfaceMaterial::Glass;
			const float grip = (s.stacked ? kGripStack : kGripFloor) * (slick ? 0.85f : 1.f) * dt, speed = std::hypot(v.x, v.z);
			const float kept = speed > grip ? (speed - grip) / speed : 0.f;
			v.x *= kept;
			v.z *= kept;
			if (speed > 0.35f && ic.slideClock <= 0.f) {
				ic.slideClock = 0.24f;
				const float db = std::clamp(ContactNoiseDb(speed, def.massKg, def.material, s.material, true) - 22.f, 24.f, 80.f);
				const FVector3 where = CartPoint(at);
				MakeNoise(audio::NoiseSourceKind::Impact, where, db, 0.25f, ContactLowPassHz(def.material, s.material), ic.lastHolder);
				Contact(SimEvent::Type::Slide, id, where, db, s.material);
			}
		}
		at.x += v.x * dt;
		at.z += v.z * dt;
		// Ridelles : il bascule par-dessus si son élan suffit à hisser son centre au-dessus du rebord.
		const float base = at.y - half.y - kBedFloor, above = base + half.y - kRail;
		const float topple = base >= kRail ? 0.f : above >= 0.f ? std::max(0.25f, 0.6f - above) : 0.5f + std::sqrt(-20.f * above);
		bool out = false, broke = false;
		for (const int axis : {0, 2}) {
			const float limit = std::max(0.f, (axis == 0 ? kBedX : kBedZ) - half[axis]);
			if (std::abs(at[axis]) <= limit)
				continue;
			const float outward = v[axis] * (at[axis] > 0.f ? 1.f : -1.f);
			if (outward > topple) {
				out = true;
				continue;
			}
			at[axis] = std::clamp(at[axis], -limit, limit);
			v[axis] *= -0.2f;
			broke = broke || (outward > 0.5f && Knock(id, outward, SurfaceMaterial::Metal));
		}
		if (out && !broke)
			fallen.push_back(id);
	}
	// Les objets se poussent entre eux, et s'abîment l'un contre l'autre.
	const auto aboard = [&](uint16_t id) { return Of<ItemC>(items, id)->state == net::kItemStored; };
	for (size_t i = 0; i < load.size(); ++i)
		for (size_t j = i + 1; j < load.size() && aboard(load[i]); ++j) {
			if (!aboard(load[j]))
				continue;
			ItemC &one = *Of<ItemC>(items, load[i]), &two = *Of<ItemC>(items, load[j]);
			const FVector3 apart = two.slot - one.slot, reach = CargoHalf(one) + CargoHalf(two);
			const FVector3 deep{reach.x - std::abs(apart.x), reach.y - std::abs(apart.y), reach.z - std::abs(apart.z)};
			if (std::min({deep.x, deep.y, deep.z}) <= 0.004f)
				continue;
			if (deep.y <= std::min({deep.x, deep.z, 0.06f}))
				continue; // l'un est posé sur l'autre
			const int axis = deep.x <= deep.z ? 0 : 2;
			const float side = apart[axis] >= 0.f ? 1.f : -1.f, m1 = ItemDef(one.kind).massKg, m2 = ItemDef(two.kind).massKg, share = m2 / (m1 + m2);
			one.slot[axis] -= side * deep[axis] * share;
			two.slot[axis] += side * deep[axis] * (1.f - share);
			const float closing = (one.cargoVel[axis] - two.cargoVel[axis]) * side;
			if (closing <= 0.f)
				continue;
			one.cargoVel[axis] -= side * 1.15f * closing * share;
			two.cargoVel[axis] += side * 1.15f * closing * (1.f - share);
			if (closing > 0.6f) {
				const SurfaceMaterial first = ItemDef(one.kind).material, second = ItemDef(two.kind).material;
				(void)Knock(load[i], closing, second);
				(void)Knock(load[j], closing, first);
			}
		}
	for (const uint16_t id : load) {
		if (!aboard(id)) { // brisé en route
			std::erase(cart.load, id);
			continue;
		}
		ItemC &ic = *Of<ItemC>(items, id);
		const FVector3 at = CartPoint(ic.slot);
		BodyOf(items, id)->center = Of<TransformC>(items, id)->position = at;
		ic.yaw = WrapAngle(cart.yaw + (ic.turned ? kPi * 0.5f : 0.f));
		if (std::find(fallen.begin(), fallen.end(), id) == fallen.end())
			continue;
		// Passé par-dessus bord, avec l'élan du chariot et le sien.
		const FVector3 local{ic.cargoVel.x + omega * ic.slot.z, 0.f, ic.cargoVel.z - omega * ic.slot.x};
		Unload(id);
		ic.wasAirborne = true;
		BodyOf(items, id)->velocity = velocity + FVector3{local.x * ca + local.z * sa, 0.8f, -local.x * sa + local.z * ca};
	}
	WeighCart();
}

} // namespace mute
