// Robots : déplacement, posture, visée et interactions.
#include <algorithm>
#include <cmath>
#include <utility>

#include "world_impl.hpp"

namespace mute {

namespace {

constexpr float kSprint = 1.56f, kCrouch = 0.5f; ///< par rapport à la marche
constexpr float kRebootSeconds = 7.f;
constexpr float kReviveSeconds = 3.f, kReviveRange = 2.4f;
constexpr float kGiveSeconds = 0.6f;
constexpr float kTapShare = 0.12f; ///< part de l'effort en deçà de laquelle l'appui était bref (0,36 s)

} // namespace

float RayBox(const FVector3 &from, const FVector3 &dir, const FVector3 &min, const FVector3 &max) noexcept {
	float near = 0.f, far = 1e9f;
	for (int axis = 0; axis < 3; ++axis) {
		if (std::abs(dir[axis]) < 1e-6f) {
			if (from[axis] < min[axis] || from[axis] > max[axis])
				return -1.f;
			continue;
		}
		float a = (min[axis] - from[axis]) / dir[axis], b = (max[axis] - from[axis]) / dir[axis];
		if (a > b)
			std::swap(a, b);
		near = std::max(near, a);
		far = std::min(far, b);
	}
	return near <= far ? near : -1.f;
}

void MissionSimulation::Impl::SpawnPlayer(uint16_t id, const std::string &name) {
	const FVector3 feet = level.playerSpawns.empty() ? FVector3{} : level.playerSpawns[players.size() % level.playerSpawns.size()];
	physics::Body body;
	body.center = feet + FVector3{0.f, kPlayerHalfHeight + 0.02f, 0.f};
	body.half = {0.28f, kPlayerHalfHeight, 0.28f};
	body.mass = kRobotKg;
	body.bounce = 0.f;
	body.friction = 0.9f;
	body.stepHeight = 0.36f;
	body.user = kPlayerUser + id;
	PlayerC p;
	p.id = id;
	p.name = name;
	players[id] = ecs.Spawn(TransformC{feet, feet, 0.f, 0.f}, BodyC{physics.AddBody(body)}, std::move(p));
}

void MissionSimulation::Impl::SetPosture(PlayerC &p, physics::Body &body, bool crouch) {
	const float half = crouch ? kCrouchHalfHeight : kPlayerHalfHeight;
	if (std::abs(body.half.y - half) < 1e-3f) {
		p.crouching = crouch;
		return;
	}
	physics::Body next = body;
	next.center.y += half - body.half.y;
	next.half.y = half;
	if (!crouch) {
		// Se relever demande de la place : sous un bureau, on reste replié.
		next.center.y += 0.02f;
		if (physics.Blocked(next, Of<BodyC>(players, p.id)->id, false))
			return;
	}
	body.center = next.center;
	body.half = next.half;
	p.crouching = crouch;
}

void MissionSimulation::Impl::MovePlayer(uint16_t id, TransformC &t, physics::Body &body, PlayerC &p, float dt) {
	const auto put = [&](uint8_t flag, bool on) { p.flags = uint8_t(on ? p.flags | flag : p.flags & ~flag); };
	const PlayerSimInput &in = p.input;
	const bool down = p.health <= 0.f;
	put(net::kPlayerAlive, !down);
	put(net::kPlayerDowned, down);
	put(net::kPlayerSpeaking, p.voice && p.voiceDb > -62.f);
	put(net::kPlayerRadio, (in.Has(net::kInputRadio) && p.voice) || PhoneConnected(id));
	t.yaw = WrapAngle(in.yaw);
	t.pitch = in.pitch;
	{
		const size_t wanted = size_t(std::min<uint8_t>(in.slot, uint8_t(kToolSlots - 1)));
		const bool pressed = in.Has(net::kInputSlotSelect) && (p.before & net::kInputSlotSelect) == 0;
		if (pressed)
			SelectToolSlot(p, wanted);
	}
	p.momentum = body.velocity;
	SetPosture(p, body, down || p.seat != 0 || p.nook >= 0 || in.Has(net::kInputCrouch));
	put(net::kPlayerCrouching, p.crouching);
	if (down) {
		put(net::kPlayerSprinting, false);
		put(net::kPlayerLamp, false);
		p.sprinting = false;
		body.velocity.x = body.velocity.z = 0.f;
		return;
	}
	const bool lamp = in.Has(net::kInputLamp);
	if (lamp != ((p.flags & net::kPlayerLamp) != 0)) {
		put(net::kPlayerLamp, lamp);
		if (!Client()) {
			SimEvent &ev = Emit(SimEvent::Type::Lamp, t.position + FVector3{0.f, EyeHeight(p), 0.f}, 34.f);
			ev.player = id;
			ev.detail = lamp;
		}
	}

	if (p.seat != 0 || p.nook >= 0) { // assis dans le chariot, ou caché : il regarde autour de lui et souffle
		p.sprinting = false;
		put(net::kPlayerSprinting, false);
		p.stamina = std::min(100.f, p.stamina + 18.f * dt);
		body.velocity = {};
		if (Client())
			p.before = in.flags;
		return;
	}

	FVector3 wish = ForwardXZ(t.yaw) * in.moveForward + RightXZ(t.yaw) * in.moveRight;
	if (const float len = wish.Length(); len > 1.f)
		wish /= len;
	const bool moving = wish.LengthSq() > 0.01f;
	// Épuisé, il faut souffler avant de recourir.
	if (p.stamina <= 0.f)
		p.exhausted = true;
	else if (p.stamina > 25.f)
		p.exhausted = false;
	const float loaded = p.pushing ? std::clamp(cart.weight / rules[Rule::CartLoad], 0.f, 1.f) : 0.f;
	p.sprinting = moving && !p.crouching && !p.exhausted && in.Has(net::kInputSprint) && p.mate == 0 && p.hauling < 0 && loaded < 0.6f;
	put(net::kPlayerSprinting, p.sprinting);
	const float walk = rules.Of(RobotTrait::Speed);
	float speed = walk * (p.crouching ? kCrouch : p.sprinting ? kSprint : 1.f);
	float effort = p.sprinting ? 100.f / rules.Of(RobotTrait::Endurance) : 0.f;
	if (p.mate != 0)
		speed *= 0.62f; // un robot pèse son poids
	else if (p.pushing)
		speed *= 1.f - 0.4f * loaded;
	else if (p.hauling >= 0 && size_t(p.hauling) < level.props.size())
		speed *= HaulPace(p, t.position, wish);
	if (const ItemC *held = Of<ItemC>(items, p.heldItem); held && held->state == net::kItemHeld) {
		const float mass = MassOf(*held) / float(std::max(1, CarriersOf(p.heldItem)));
		speed *= std::clamp(1.f - std::max(0.f, mass - 6.f) * rules.Of(RobotTrait::Strength) * 0.01f, 0.4f, 1.f);
		if (mass > 20.f && moving)
			effort += 4.f;
	}
	p.stamina = std::clamp(p.stamina + (effort > 0.f ? -effort : p.crouching ? 18.f : 13.f) * dt, 0.f, 100.f);
	// Au chariot, l'allure ne change qu'à la mesure de la charge : elle retient au départ, elle entraîne à l'arrêt.
	// Tant qu'il n'est pas revenu devant le robot, celui-ci tourne presque sur place ; calé, il le retient.
	if (p.pushing) {
		const FVector3 apart = t.position + ForwardXZ(cart.yaw) * kPushAhead - cart.position;
		const float aside = std::clamp((std::abs(WrapAngle(t.yaw - cart.yaw)) - 0.5f) / 0.8f, 0.f, 1.f) * 0.9f;
		const float held = wish.Dot(apart) > 0.f ? std::clamp((std::hypot(apart.x, apart.z) - 0.4f) / 0.7f, 0.f, 1.f) : 0.f;
		speed *= 1.f - std::max(aside, held);
	}
	const FVector3 pace = wish * speed, change = pace - p.pace;
	const float most = kCartEffort / (kCartKg + cart.weight) * dt;
	p.pace = p.pushing && change.Length() > most ? p.pace + change.Normalized() * most : pace;
	const float k = std::min(1.f, (body.grounded ? 14.f : 3.f) * dt);
	body.velocity.x += (p.pace.x - body.velocity.x) * k;
	body.velocity.z += (p.pace.z - body.velocity.z) * k;
	if (in.Has(net::kInputJump) && (p.before & net::kInputJump) == 0 && body.grounded && !p.crouching && !p.pushing && p.mate == 0 && p.hauling < 0)
		body.velocity.y = 5.6f;

	if (Client()) {
		p.before = in.flags;
		return;
	}
	const FloorKind floor = level.FloorAt(t.position);
	if (body.grounded && !p.grounded && p.fallSpeed > 3.6f) {
		const float db = rules.StepDb(false, false) + 2.f + 3.f * p.fallSpeed + FloorNoiseDb(floor);
		MakeNoise(audio::NoiseSourceKind::Footstep, t.position, db, 0.25f, 2400.f, id);
		SimEvent &ev = Emit(SimEvent::Type::Land, t.position, db);
		ev.player = id;
		ev.detail = uint8_t(floor);
		if (p.fallSpeed > 8.5f)
			(void)Hurt(id, (p.fallSpeed - 8.5f) * 9.f, t.position);
	}
	p.grounded = body.grounded;
	p.fallSpeed = body.grounded ? 0.f : std::max(p.fallSpeed, -body.velocity.y);
	if (moving && body.grounded) {
		const float step = std::hypot(body.velocity.x, body.velocity.z) * dt;
		p.stride += step;
		p.tally.distance += step;
		if (p.stride >= (p.crouching ? 0.8f : p.sprinting ? 1.25f : 0.95f)) {
			p.stride = 0.f;
			const float db = rules.StepDb(p.crouching, p.sprinting) + FloorNoiseDb(floor);
			MakeNoise(audio::NoiseSourceKind::Footstep, t.position + FVector3{0.f, 0.1f, 0.f}, db, 0.2f, 2400.f, id);
			SimEvent &ev = Emit(SimEvent::Type::Footstep, t.position, db);
			ev.player = id;
			ev.detail = uint8_t(floor);
		}
	}
}

void MissionSimulation::Impl::SyncPlayers() {
	Each<PlayerC>(players, [&](uint16_t id, TransformC &t, physics::Body &body, PlayerC &p) {
		if ((Client() && id != localPlayer) || p.seat != 0 || p.nook >= 0)
			return;
		if (body.center.y < -8.f && !level.playerSpawns.empty()) { // hors du monde : retour au camion
			body.center = level.playerSpawns.front() + FVector3{0.f, body.half.y + 0.05f, 0.f};
			body.velocity = {};
		}
		t.position = body.center - FVector3{0.f, body.half.y, 0.f};
	});
}

Aim MissionSimulation::Impl::AimFrom(uint16_t playerId) const {
	Aim best;
	const PlayerC *p = Of<PlayerC>(players, playerId);
	const TransformC *t = Of<TransformC>(players, playerId);
	if (!p || !t || p->health <= 0.f || p->seat != 0 || p->hauling >= 0 || p->nook >= 0)
		return best;
	const FVector3 eye = t->position + FVector3{0.f, EyeHeight(*p), 0.f}, dir = LookDirection(t->yaw, t->pitch);
	physics::RayFilter solid;
	solid.bodies = false;
	const auto wall = physics.Raycast({eye, dir}, kInteractRange, solid);
	const float reach = wall ? wall->distance + 0.05f : kInteractRange;
	best.distance = reach;
	const auto offer = [&](Aim::Kind kind, uint16_t id, float distance) {
		if (distance >= 0.f && distance < best.distance)
			best = {kind, id, distance};
	};
	const FVector3 slack{0.1f, 0.1f, 0.1f}; // les petits objets restent faciles à viser
	const bool busy = Busy(*p);
	// Repère du chariot. Derrière lui, les mains libres, on ne fait que le pousser : on se sert par les côtés.
	const float turned = cart.yaw + kPi, sn = std::sin(turned), cs = std::cos(turned);
	const auto local = [&](const FVector3 &v) { return FVector3{v.x * cs - v.z * sn, v.y, v.x * sn + v.z * cs}; };
	const FVector3 from = local(eye - cart.position), way = local(dir);
	const bool behind = !busy && from.z < -0.8f && std::abs(from.x) < 0.6f;
	if (!busy)
		Each<ItemC>(items, [&](uint16_t id, const TransformC &, const physics::Body &body, const ItemC &ic) {
			if (ic.state == net::kItemWorld || ic.state == net::kItemMounted || (ic.state == net::kItemStored && !behind && Needed(ic.kind) == 1) || (ic.state == net::kItemHeld && Needed(ic.kind) > 1))
				offer(Aim::Kind::Item, id, RayBox(eye, dir, body.center - body.half - slack, body.center + body.half + slack));
		});
	Each<PlayerC>(players, [&](uint16_t id, const TransformC &, const physics::Body &body, const PlayerC &o) {
		if (id != playerId && o.health <= 0.f && o.carriedBy == 0)
			offer(Aim::Kind::Teammate, id, RayBox(eye, dir, body.center - body.half - slack * 3.f, body.center + body.half + slack * 3.f));
	});
	if (!p->pushing) {
		// La poignée passe devant le chargement, le bac derrière.
		const bool inside = best.kind == Aim::Kind::Item && Of<ItemC>(items, best.id)->state == net::kItemStored;
		if (!busy)
			offer(Aim::Kind::Cart, kCartHandle, RayBox(from, way, {-0.45f, 0.8f, -0.94f}, {0.45f, 1.22f, -0.64f}));
		if (!inside)
			offer(Aim::Kind::Cart, behind ? kCartHandle : kCartBed, RayBox(from, way, {-0.45f, 0.05f, -0.74f}, {0.45f, busy || behind ? 1.f : 0.7f, 0.74f}));
		AimAtContainers(eye, dir, wall, !busy, best);
		AimAtMachines(playerId, eye, dir, !busy, best);
	}
	if (best.kind == Aim::Kind::None && wall) {
		if (wall->user >= kDoorUser && wall->user < kRubbleUser)
			best = {Aim::Kind::Door, uint16_t(wall->user - kDoorUser), wall->distance};
		else if (wall->user >= kRubbleUser && wall->user < kItemUser)
			best = {Aim::Kind::Rubble, uint16_t(wall->user - kRubbleUser), wall->distance};
	}
	if (!busy) { // un meuble à déplacer, quoi que fasse l'autre commande
		int prop = wall && wall->user >= kMovableUser ? int(wall->user - kMovableUser) : -1;
		if (best.kind == Aim::Kind::Container || best.kind == Aim::Kind::Nook)
			prop = int(containers[best.id].prop);
		float nearest = wall ? wall->distance + 0.05f : kInteractRange;
		for (size_t i = 0; i < level.props.size() && prop < 0; ++i) // le regard passe par-dessus les gravats, et sous une table
			if (const PropSpawn &o = level.props[i]; Movable(o.kind) && (!PropDef(o.kind).solid || (PropDef(o.kind).underside > 0.f && !level.Hidden(t->position))) && FlatDistance(o.position, eye) < kInteractRange + 1.f) {
				const FVector3 h = o.Half();
				if (const float d = RayBox(eye, dir, o.position - FVector3{h.x, 0.f, h.z}, o.position + FVector3{h.x, 2.f * h.y, h.z}); d >= 0.f && d < nearest)
					prop = int(i);
			}
		if (prop >= 0 && size_t(prop) < level.props.size() && Movable(level.props[size_t(prop)].kind) && InArms(t->position, size_t(prop))) {
			const auto known = moved.find(uint16_t(prop));
			if (known == moved.end() || known->second.holder == 0) {
				if (best.kind == Aim::Kind::None)
					best = {Aim::Kind::Prop, uint16_t(prop), wall ? wall->distance : 1.f};
				best.prop = prop;
			}
		}
	}
	if (busy && p->heldItem != 0) { // poser l'objet tenu sur une chaise roulante à portée
		float nearest = wall ? wall->distance + 0.05f : kInteractRange;
		for (size_t i = 0; i < level.props.size(); ++i)
			if (const PropSpawn &o = level.props[i]; o.kind == PropKind::Wheelchair && FlatDistance(o.position, eye) < kInteractRange + 1.f) {
				const FVector3 h = o.Half();
				if (const float d = RayBox(eye, dir, o.position - FVector3{h.x, 0.f, h.z}, o.position + FVector3{h.x, 2.f * h.y, h.z}); d >= 0.f && d < nearest) {
					nearest = d;
					best.prop = int(i);
					if (best.kind == Aim::Kind::None)
						best = {Aim::Kind::Prop, uint16_t(i), d};
				}
			}
	}
	if (best.kind == Aim::Kind::None)
		best.distance = 0.f;
	return best;
}

void MissionSimulation::Impl::Interact(float dt) {
	for (const auto &[id, entity] : players) {
		PlayerC &p = *ecs.Get<PlayerC>(entity);
		const bool held = p.input.Has(net::kInputInteract), pressed = held && (p.before & net::kInputInteract) == 0;
		const bool thrown = p.input.Has(net::kInputDrop) && (p.before & net::kInputDrop) == 0;
		if (p.health > 0.f && p.seat != 0) { // à bord, une seule action : descendre
			p.action = 0.f;
			if (pressed || (p.input.Has(net::kInputJump) && (p.before & net::kInputJump) == 0))
				LeaveCart(id);
			p.spent = held;
			continue;
		}
		const bool moves = p.input.Has(net::kInputGrab) && (p.before & net::kInputGrab) == 0;
		const bool usePressed = p.input.Has(net::kInputUse) && (p.before & net::kInputUse) == 0;
		if (p.health > 0.f && p.nook >= 0) { // caché : sortir, ou se servir du téléphone de la cabine
			p.action = 0.f;
			const bool booth = size_t(p.nook) < containers.size() && Furniture(size_t(p.nook)).kind == PropKind::PhoneBooth;
			if (booth && (usePressed || moves)) {
				(void)TogglePhone(id, 0xffff);
				p.spent = held;
				continue;
			}
			if (pressed || (p.input.Has(net::kInputJump) && (p.before & net::kInputJump) == 0))
				Emerge(id);
			p.spent = held;
			continue;
		}
		if (p.health > 0.f && p.hauling >= 0) { // les mains sur un meuble : le tourner, ou le lâcher
			p.action = 0.f;
			if (pressed || moves)
				LetGoProp(id);
			else if (thrown)
				(void)TurnProp(id);
			p.spent = held;
			continue;
		}
		if (p.health > 0.f && p.input.Has(net::kInputLetGo) && (p.before & net::kInputLetGo) == 0)
			(void)DropTool(id);
		if (p.health > 0.f && moves && !p.turnedThisStep)
			if (const uint16_t box = BoxAtHand(id, AimFrom(id)); box != 0) {
				(void)UseToolbox(id, box);
				continue;
			}
		if (p.health > 0.f && moves && !p.turnedThisStep && !Busy(p)) {
			if (const Aim aim = AimFrom(id); aim.prop >= 0)
				(void)Haul(id, size_t(aim.prop));
			continue;
		}
		if (p.health > 0.f && usePressed) {
			if (const Aim aim = AimFrom(id); aim.kind == Aim::Kind::Item) {
				const ItemC &ic = *Of<ItemC>(items, aim.id);
				if (ic.kind == ItemKind::Television || ic.kind == ItemKind::TVBox || ic.kind == ItemKind::DVDPlayer) {
					(void)SetPlugged(aim.id, !ic.plugged, id);
					continue;
				}
			}
		}
		// Objet maintenu (combiné ou caisse) : au relâchement on abandonne, après un temps on emporte.
		if (p.holdItem != 0) {
			p.holdTime += dt;
			const uint16_t waiting = p.holdItem;
			const ItemC *ic = Of<ItemC>(items, waiting);
			if (!held) {
				p.holdItem = 0;
				p.holdTime = 0.f;
				p.action = 0.f;
				p.spent = false;
				continue;
			}
			if (p.holdTime > 0.7f && ic && (ic->kind == ItemKind::CordedPhone || ic->kind == ItemKind::ToolChest)) {
				p.holdItem = 0;
				p.holdTime = 0.f;
				if (ic->kind == ItemKind::ToolChest && p.openChest == waiting)
					CloseChest(id);
				if (!Busy(p))
					(void)Grab(id, waiting);
				p.spent = true;
			}
			continue;
		}
		// Livre abîmé : maintenu pour le déchirer, relâché tôt pour le ramasser.
		if (p.tearItem != 0) {
			const uint16_t target = p.tearItem;
			ItemC *book = Of<ItemC>(items, target);
			if (!held) {
				const float spentTime = p.tearTime;
				p.tearItem = 0;
				p.tearTime = 0.f;
				p.action = 0.f;
				if (spentTime < 0.5f && book && book->kind == ItemKind::BookDamaged && book->state == net::kItemWorld && !Busy(p))
					(void)Grab(id, target);
				p.spent = true;
				continue;
			}
			if (book && book->kind == ItemKind::BookDamaged && book->state == net::kItemWorld) {
				p.tearTime += dt;
				p.action = std::clamp(p.tearTime / 1.1f, 0.f, 1.f);
				if (p.tearTime >= 1.1f) {
					(void)TearBook(id, target);
					p.tearItem = 0;
					p.tearTime = 0.f;
					p.action = 0.f;
					p.spent = true;
				}
				continue;
			}
			p.tearItem = 0;
			p.tearTime = 0.f;
			p.action = 0.f;
		}
		if (p.health > 0.f && !held && p.action > 0.f && p.action < kTapShare && !Busy(p)) // appui bref sur un robot hors service
			if (const Aim aim = AimFrom(id); aim.kind == Aim::Kind::Teammate && aim.distance <= kReviveRange)
				(void)Lift(id, aim.id);
		p.spent = p.spent && held;
		if (p.health <= 0.f || (!held && !thrown)) {
			p.action = 0.f;
			continue;
		}
		if (thrown && Busy(p)) {
			if (p.heldItem != 0)
				(void)Drop(id, true);
			else
				Release(id);
			continue;
		}
		if (!held)
			continue;
		const Aim aim = AimFrom(id);
		// Poser sur une chaise roulante ou en reprendre l'objet.
		if (aim.prop >= 0 && size_t(aim.prop) < level.props.size() && level.props[size_t(aim.prop)].kind == PropKind::Wheelchair &&
			(aim.kind == Aim::Kind::Prop || p.heldItem != 0)) {
			if (pressed) {
				p.spent = true;
				if (p.heldItem != 0)
					(void)PlaceOnWheelchair(id, uint16_t(aim.prop));
				else
					(void)TakeOffWheelchair(id, uint16_t(aim.prop));
			}
			continue;
		}
		if (aim.kind == Aim::Kind::Item) {
			ItemC &target = *Of<ItemC>(items, aim.id);
			// Livre abîmé : on commence l'appui maintenu ; le relâchement décide de ramasser ou déchirer.
			if (pressed && p.heldItem == 0 && !Busy(p) && target.kind == ItemKind::BookDamaged && target.state == net::kItemWorld) {
				p.tearItem = aim.id;
				p.tearTime = 0.f;
				p.action = 0.f;
				p.spent = true;
				continue;
			}
			// Combiné filaire : appui bref = décrocher/raccrocher, appui long = emporter la base.
			if (pressed && p.heldItem == 0 && !Busy(p) && target.kind == ItemKind::CordedPhone && target.state == net::kItemWorld) {
				(void)ToggleHandset(id, aim.id);
				p.holdItem = aim.id;
				p.holdTime = 0.f;
				p.spent = true;
				continue;
			}
			// Caisse à outils : E ouvre le menu ; appui long pour emporter la caisse.
			if (pressed && p.heldItem == 0 && !Busy(p) && target.kind == ItemKind::ToolChest && target.state == net::kItemWorld) {
				if (p.openChest == aim.id)
					CloseChest(id);
				else
					(void)OpenChest(id, aim.id);
				p.holdItem = aim.id;
				p.holdTime = 0.f;
				p.spent = true;
				continue;
			}
		}
		if (aim.kind == Aim::Kind::Teammate && aim.distance <= kReviveRange) {
			if (p.spent) // il vient de le poser : le même appui ne le reprend pas
				continue;
			p.action += dt / kReviveSeconds;
			if (p.action >= 1.f) {
				p.action = 0.f;
				PlayerC &mate = *Of<PlayerC>(players, aim.id);
				mate.health = 40.f;
				mate.stamina = 50.f;
				++p.tally.revives;
				SimEvent &ev = Emit(SimEvent::Type::Revived, Of<TransformC>(players, aim.id)->position, 50.f);
				ev.player = aim.id;
			}
			continue;
		}
		if (aim.kind == Aim::Kind::Partner) { // tendre l'outil un instant : on ne le donne pas par mégarde
			if (p.spent)
				continue;
			p.action += dt / kGiveSeconds;
			if (p.action >= 1.f) {
				p.action = 0.f;
				p.spent = true;
				(void)Give(id, aim.id);
			}
			continue;
		}
		p.action = 0.f;
		if (aim.kind == Aim::Kind::System) {
			Mend(id, aim.id, dt, pressed);
			continue;
		}
		if (aim.kind == Aim::Kind::Rubble) {
			for (size_t i = 0; i < rubble.size(); ++i)
				if (level.rubble[i].id == aim.id)
					Dig(i, dt, id);
			continue;
		}
		if (!pressed)
			continue;
		p.spent = true;
		if (aim.kind == Aim::Kind::Door) {
			for (size_t i = 0; i < doors.size(); ++i)
				if (level.doors[i].id == aim.id)
					UseDoor(i, !doors[i].opening, p.crouching, p.sprinting, id);
		} else if (aim.kind == Aim::Kind::Button) {
			(void)RunPlatform(id, aim.id);
		} else if (aim.kind == Aim::Kind::FireAlarm) {
			TriggerFireAlarm(id);
		} else if (aim.kind == Aim::Kind::Lift) {
			CallLift(id, int(aim.id));
		} else if (aim.kind == Aim::Kind::Container) {
			const ContainerState &c = containers[aim.id];
			const uint16_t prop = c.prop;
			const PropKind fk = Furniture(aim.id).kind;
			if (IsToolCabinet(fk)) {
				// Le pointeur décide : sur l'intérieur d'un casier on y dépose l'outil en main ;
				// sur la porte on ouvre ou ferme sans rien déposer.
				if (aim.interior) {
					if (p.heldItem == 0 && p.hand != 0)
						(void)StoreToolInCabinet(id, prop, int(c.compartment));
				} else if (c.opening ? c.open > 0.9f : c.open < 0.1f)
					UseContainer(aim.id, !c.opening, p.crouching, p.sprinting || p.input.Has(net::kInputSprint), id);
			} else if (CanStow(aim.id, p.heldItem))
				(void)Stow(id, aim.id);
			else if (c.opening ? c.open > 0.9f : c.open < 0.1f)
				UseContainer(aim.id, !c.opening, p.crouching, p.sprinting || p.input.Has(net::kInputSprint), id);
		} else if (p.heldItem != 0) {
			const ItemC &ic = *Of<ItemC>(items, p.heldItem);
			if (aim.kind != Aim::Kind::Cart)
				(void)Drop(id, false);
			else if (ic.state == net::kItemHeld)
				(void)Store(p.heldItem, id);
		} else if (p.mate != 0 && aim.kind == Aim::Kind::Cart) {
			(void)Board(p.mate, id);
		} else if (Busy(p)) {
			Release(id);
		} else if (aim.kind == Aim::Kind::Item) {
			(void)Grab(id, aim.id);
		} else if (aim.kind == Aim::Kind::Nook) {
			(void)Enter(id, aim.id);
		} else if (aim.kind == Aim::Kind::Cart) {
			(void)(aim.id == kCartHandle ? Push(id) : Board(id, id));
		}
	}
}

bool MissionSimulation::Impl::Hurt(uint16_t playerId, float damage, const FVector3 &from) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	if (!p || p->health <= 0.f)
		return false;
	p->health = std::max(0.f, p->health - damage * 100.f / rules.Of(RobotTrait::Toughness)); // la jauge est un pourcentage
	Release(playerId); // sous le choc, il lâche ce qu'il porte
	p->action = 0.f;
	SimEvent &hit = Emit(SimEvent::Type::Hit, Of<TransformC>(players, playerId)->position, 66.f);
	hit.player = playerId;
	hit.value = damage;
	const FVector3 way = Of<TransformC>(players, playerId)->position - from;
	if (p->health > 0.f) {
		Jolt(playerId, damage * 5.f, way);
		return false;
	}
	Scatter(playerId);
	++p->tally.downs;
	Emit(SimEvent::Type::Downed, from, 70.f).player = playerId;
	if (players.size() == 1 && p->spares > 0) {
		--p->spares;
		p->reboot = kRebootSeconds;
	}
	return true;
}

void MissionSimulation::Impl::Reboot(float dt) {
	Each<PlayerC>(players, [&](uint16_t id, TransformC &t, physics::Body &, PlayerC &p) {
		if (p.health > 0.f || p.reboot <= 0.f || (p.reboot -= dt) > 0.f)
			return;
		p.reboot = 0.f;
		p.health = 45.f;
		p.stamina = 80.f;
		Emit(SimEvent::Type::Revived, t.position, 50.f).player = id;
	});
}

// ── Robots hors service ─────────────────────────────────────────────────────

bool MissionSimulation::Impl::Lift(uint16_t playerId, uint16_t mateId) {
	PlayerC *p = Of<PlayerC>(players, playerId), *mate = Of<PlayerC>(players, mateId);
	if (!p || !mate || playerId == mateId || p->health <= 0.f || mate->health > 0.f || Busy(*p) || mate->carriedBy != 0)
		return false;
	if (mate->seat != 0) { // il le sort du chariot
		mate->seat = 0;
		cart.refused = cart.crammed = false;
		WeighCart();
	}
	p->mate = mateId;
	mate->carriedBy = playerId;
	BodyOf(players, mateId)->enabled = false;
	Emit(SimEvent::Type::Grab, Of<TransformC>(players, mateId)->position, 42.f).player = playerId;
	return true;
}

void MissionSimulation::Impl::PutDown(uint16_t playerId) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	if (!p || p->mate == 0)
		return;
	PlayerC *mate = Of<PlayerC>(players, std::exchange(p->mate, uint16_t(0)));
	if (!mate)
		return;
	mate->carriedBy = 0;
	const TransformC &t = *Of<TransformC>(players, playerId);
	PlaceNear(mate->id, t.position, t.yaw, 0.75f);
	Emit(SimEvent::Type::Drop, t.position, 44.f).player = playerId;
}

void MissionSimulation::Impl::PlaceNear(uint16_t playerId, const FVector3 &from, float yaw, float reach) {
	physics::Body &body = *BodyOf(players, playerId);
	body.enabled = true;
	body.velocity = {};
	// Devant, sinon à côté, sinon sur place.
	const physics::BodyId self = Of<BodyC>(players, playerId)->id;
	const FVector3 ahead = ForwardXZ(yaw), side = RightXZ(yaw);
	const FVector3 feet = from + FVector3{0.f, body.half.y + 0.03f, 0.f};
	body.center = feet;
	for (const FVector3 &way : {ahead, ahead * -1.f, side * 1.35f, side * -1.35f}) {
		physics::Body tried = body;
		tried.center = feet + way * reach;
		if (ClearSight(feet, tried.center) && !physics.Blocked(tried, self)) {
			body.center = tried.center;
			break;
		}
	}
	Of<TransformC>(players, playerId)->position = body.center - FVector3{0.f, body.half.y, 0.f};
}

void MissionSimulation::Impl::Release(uint16_t playerId) {
	(void)Drop(playerId, false, true);
	PutDown(playerId);
	LetGoProp(playerId);
	Emerge(playerId);
	if (PlayerC *p = Of<PlayerC>(players, playerId)) {
		p->tearItem = p->holdItem = 0;
		p->tearTime = p->holdTime = p->action = 0.f;
		if (p->openChest != 0)
			CloseChest(playerId);
	}
	if (cart.pusher == playerId)
		LetGoCart();
}

void MissionSimulation::Impl::CarryMates() {
	Each<PlayerC>(players, [&](uint16_t, TransformC &t, physics::Body &, PlayerC &p) {
		if (p.mate == 0)
			return;
		physics::Body &body = *BodyOf(players, p.mate);
		body.center = t.position + FVector3{0.f, body.half.y, 0.f};
		body.velocity = {};
		Of<TransformC>(players, p.mate)->position = t.position;
	});
}

void MissionSimulation::Impl::Repair(float dt) {
	Each<PlayerC>(players, [&](uint16_t id, TransformC &t, physics::Body &, PlayerC &p) {
		if (p.health > 0.f || !level.InExtraction(t.position, 0.3f)) {
			p.repair = 0.f;
			return;
		}
		if ((p.repair += dt / kRepairSeconds) < 1.f)
			return;
		if (PlayerC *carrier = Of<PlayerC>(players, p.carriedBy)) {
			++carrier->tally.revives;
			PutDown(carrier->id);
		}
		p.repair = 0.f;
		p.reboot = 0.f;
		p.health = p.stamina = 100.f;
		Emit(SimEvent::Type::Revived, t.position, 50.f).player = id;
	});
}

} // namespace mute
