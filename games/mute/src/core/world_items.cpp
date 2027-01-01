// Objets fragiles : prise, transport, chocs, casse et extraction.
#include <algorithm>
#include <cmath>

#include "world_impl.hpp"

namespace mute {

namespace {

/// Touche-t-il le décor, un meuble ou une porte (et pas seulement un robot) ?
bool RubsScenery(const physics::Body &body) {
	return std::any_of(body.touching.begin(), body.touching.end(), [](physics::UserId u) { return u < kPlayerUser || (u >= kDoorUser && u < kItemUser) || u == kCartUser || u >= kMovableUser; });
}

} // namespace

void MissionSimulation::Impl::SpawnItem(const LootSpawn &spawn) {
	const ItemDefinition &def = ItemDef(spawn.kind);
	physics::Body body;
	body.center = spawn.center;
	body.half = spawn.half;
	body.mass = def.massKg;
	body.bounce = 0.06f;
	body.friction = 0.7f;
	body.drag = 0.05f;
	body.dynamic = !Client();
	body.user = kItemUser + spawn.id;
	ItemC item;
	item.id = spawn.id;
	item.kind = spawn.kind;
	item.half = spawn.half;
	item.yaw = spawn.yaw;
	item.rotation = item.localRotation = FQuaternion::AxisAngle({0.f, 1.f, 0.f}, spawn.yaw);
	item.plugged = spawn.plugged;
	item.powered = spawn.plugged && (spawn.kind == ItemKind::Television || spawn.kind == ItemKind::TVBox);
	item.socketProp = spawn.socketProp;
	items[spawn.id] = ecs.Spawn(TransformC{spawn.center, spawn.center, 0.f, 0.f}, BodyC{physics.AddBody(body)}, item);
	if (const int inside = ContainerAt(spawn.container, spawn.compartment); inside >= 0) {
		PutInside(size_t(inside), spawn.id);
		TransformC &t = *Of<TransformC>(items, spawn.id);
		t.position = t.visual = BodyOf(items, spawn.id)->center;
	}
}

void MissionSimulation::Impl::SetKind(uint16_t itemId, ItemKind kind) {
	ItemC &ic = *Of<ItemC>(items, itemId);
	if (ic.kind == kind)
		return;
	physics::Body &body = *BodyOf(items, itemId);
	FVector3 half = ItemDef(kind).half;
	if (std::abs(std::sin(ic.yaw)) > 0.7f)
		std::swap(half.x, half.z);
	body.center.y += half.y - body.half.y; // il repose au même endroit
	body.half = ic.half = half;
	body.mass = ItemDef(kind).massKg;
	ic.kind = kind;
	TransformC &t = *Of<TransformC>(items, itemId);
	t.position = t.visual = body.center;
}

void MissionSimulation::Impl::FitLoot() {
	const int squad = std::max(1, int(players.size()));
	for (LootSpawn &spawn : level.loots) {
		if (Needed(spawn.kind) <= squad || !items.contains(spawn.id))
			continue;
		// De valeur voisine, et pas plus large que la place qu'il prend.
		const ItemDefinition &was = ItemDef(spawn.kind);
		const int hidden = ContainerAt(spawn.container, spawn.compartment);
		ItemKind best = ItemKind::Jewels;
		float gap = 1e9f;
		for (size_t k = 0; k < size_t(kTreasureKinds); ++k) {
			const ItemDefinition &def = ItemDef(ItemKind(k));
			const float d = std::abs(float(def.baseValue) - float(was.baseValue));
			if (Needed(def.kind) <= squad && std::max(def.half.x, def.half.z) <= std::max(was.half.x, was.half.z) + 0.06f && d < gap &&
				(hidden < 0 || FitsIn(Shape(size_t(hidden)), def.half))) {
				gap = d;
				best = def.kind;
			}
		}
		SetKind(spawn.id, best);
		spawn.kind = best;
		if (hidden >= 0)
			PutInside(size_t(hidden), spawn.id);
		spawn.half = Of<ItemC>(items, spawn.id)->half;
		spawn.center = BodyOf(items, spawn.id)->center;
	}
}

bool MissionSimulation::Impl::Grab(uint16_t playerId, uint16_t itemId) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	ItemC *ic = Of<ItemC>(items, itemId);
	if (!Active() || !p || !ic || p->health <= 0.f || (Busy(*p) && !IsTool(ic->kind)))
		return false;
	const int needed = Needed(ic->kind);
	const bool joins = ic->state == net::kItemHeld && needed > 1 && ic->carriers.size() < 4;
	const bool stored = ic->state == net::kItemStored && needed == 1; // à plusieurs, on ne ressort rien du bac
	const bool hidden = ic->state == net::kItemHidden;
	const bool mounted = ic->state == net::kItemMounted;
	if (ic->state != net::kItemWorld && !joins && !stored && !hidden && !mounted)
		return false;
	physics::Body &body = *BodyOf(items, itemId);
	const FVector3 eye = Of<TransformC>(players, playerId)->position + FVector3{0.f, EyeHeight(*p), 0.f};
	if (body.center.Distance(eye) > kInteractRange + body.half.Length())
		return false;
	if (IsTool(ic->kind))
		return Pocket(playerId, itemId);
	if (ic->socketProp >= 0) {
		if (ic->kind == ItemKind::Television || ic->kind == ItemKind::TVBox)
			if (ic->plugged)
				SetPlugged(itemId, false, playerId);
		ic->socketProp = -1;
	}
	if (ic->wheelchair >= 0) { // pris sur la chaise roulante : la contrainte est rompue
		const uint16_t chair = uint16_t(ic->wheelchair);
		if (auto it = wheelchairs.find(chair); it != wheelchairs.end() && it->second.cargo == itemId)
			it->second.cargo = 0;
		ic->wheelchair = -1;
		ic->state = net::kItemWorld;
		body.enabled = true;
		body.velocity = {};
	}
	if (mounted)
		ic->state = net::kItemWorld;
	if (hidden) {
		if (!TakeOut(playerId, itemId))
			return false;
		body.ignoreUser = kPlayerUser + playerId;
	} else if (stored) {
		Unload(itemId);
	}
	if (ic->riding >= 0) { // pris sur un meuble qu'on traîne
		if (auto it = moved.find(uint16_t(ic->riding)); it != moved.end())
			std::erase_if(it->second.cargo, [&](const auto &c) { return c.first == itemId; });
		ic->riding = -1;
		body.enabled = true;
	}
	ic->gentle = ic->strain = 0.f;
	ic->carriers.push_back(playerId);
	ic->heldBy = ic->carriers.front();
	ic->lastHolder = playerId;
	ic->struck = {0.f, -1e3f, 0.f};
	p->heldItem = itemId;
	if (int(ic->carriers.size()) >= needed) {
		ic->state = net::kItemHeld;
		body.gravityScale = 0.f;
		body.drag = 2.f;
		if (needed == 1)
			body.ignoreUser = kPlayerUser + playerId;
	}
	SimEvent &ev = Emit(SimEvent::Type::Grab, body.center, 38.f);
	ev.player = playerId;
	ev.subject = itemId;
	ev.kind = uint8_t(ic->kind);
	return true;
}

bool MissionSimulation::Impl::Drop(uint16_t playerId, bool throwIt, bool forced) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	if (!p || p->heldItem == 0)
		return false;
	const uint16_t itemId = p->heldItem;
	p->heldItem = 0;
	ItemC *ic = Of<ItemC>(items, itemId);
	if (!ic)
		return false;
	physics::Body &body = *BodyOf(items, itemId);
	std::erase(ic->carriers, playerId);
	ic->heldBy = ic->carriers.empty() ? uint16_t(0) : ic->carriers.front();
	const bool lifted = ic->state == net::kItemHeld;
	if (lifted && int(ic->carriers.size()) >= Needed(ic->kind))
		return true; // les autres suffisent
	if (lifted)
		ic->state = net::kItemWorld;
	body.gravityScale = 1.f;
	body.drag = 0.05f;
	if (!lifted)
		return true;
	ic->wasAirborne = true;
	ic->soft = p->crouching && !throwIt && !forced;
	const TransformC &t = *Of<TransformC>(players, playerId);
	if (throwIt && Needed(ic->kind) == 1) {
		body.velocity = LookDirection(t.yaw, t.pitch) * (5.5f / std::max(1.f, MassOf(*ic) * 0.12f)) + FVector3{0.f, 1.2f, 0.f};
	}
	else if (!forced) { // posé : la main accompagne l'objet jusqu'au sol
		body.velocity *= 0.25f;
		ic->gentle = 2.5f;
	}
	SimEvent &ev = Emit(SimEvent::Type::Drop, body.center, 40.f);
	ev.player = playerId;
	ev.subject = itemId;
	ev.kind = uint8_t(ic->kind);
	return true;
}

void MissionSimulation::Impl::ReleaseItem(uint16_t itemId) {
	ItemC &ic = *Of<ItemC>(items, itemId);
	for (const uint16_t id : ic.carriers)
		if (PlayerC *p = Of<PlayerC>(players, id))
			p->heldItem = 0;
	ic.carriers.clear();
	ic.heldBy = 0;
	if (ic.state == net::kItemHeld) {
		ic.state = net::kItemWorld;
		ic.wasAirborne = true;
	}
	if (ic.wheelchair >= 0) {
		if (auto it = wheelchairs.find(uint16_t(ic.wheelchair)); it != wheelchairs.end() && it->second.cargo == itemId)
			it->second.cargo = 0;
		ic.wheelchair = -1;
	}
	physics::Body &body = *BodyOf(items, itemId);
	body.gravityScale = 1.f;
	body.drag = 0.05f;
}

void MissionSimulation::Impl::CarryItems(float dt) {
	for (const auto &entry : items) {
		const ecs::Entity entity = entry.second;
		ItemC &ic = *ecs.Get<ItemC>(entity);
		if (ic.carriers.empty())
			continue;
		physics::Body &body = physics.GetBody(ecs.Get<BodyC>(entity)->id);
		// Trop loin de l'objet, la main lâche ; à plusieurs, les autres peuvent encore suffire.
		const float reach = kInteractRange + ic.half.Length() + 0.8f;
		for (const uint16_t who : std::vector<uint16_t>(ic.carriers)) {
			const PlayerC &p = *Of<PlayerC>(players, who);
			if (body.center.Distance(Of<TransformC>(players, who)->position + FVector3{0.f, EyeHeight(p), 0.f}) > reach)
				(void)Drop(who, false, true);
		}
		if (ic.state != net::kItemHeld)
			continue; // il manque des bras
		FVector3 target{};
		for (const uint16_t who : ic.carriers) {
			const PlayerC &p = *Of<PlayerC>(players, who);
			const TransformC &t = *Of<TransformC>(players, who);
			const FVector3 eye = t.position + FVector3{0.f, EyeHeight(p), 0.f};
			// Les gros objets sont tenus plus loin ; plié en deux, on les garde plus près.
			const float ahead = (p.crouching ? 0.95f : 1.2f) + std::max(ic.half.x, ic.half.z) * 0.8f;
			target += eye + LookDirection(t.yaw, std::clamp(t.pitch, -0.9f, 0.7f)) * ahead - FVector3{0.f, p.crouching ? 0.02f : 0.32f, 0.f};
		}
		target /= float(ic.carriers.size());
		const FVector3 delta = target - body.center;
		// Accroché derrière un mur ou une porte : la prise lâche, sauf le temps d'un demi-tour.
		ic.strain = delta.Length() > 1.4f ? ic.strain + dt : 0.f;
		if (ic.strain > 0.9f) {
			for (const uint16_t who : std::vector<uint16_t>(ic.carriers))
				(void)Drop(who, false, true);
			continue;
		}
		// Un objet lourd suit avec retard : tourner vite le cogne contre les murs.
		const float heavy = std::clamp(MassOf(ic) / float(ic.carriers.size()) / 45.f, 0.f, 1.f);
		FVector3 wish = delta * (12.f - 6.f * heavy);
		if (const float len = wish.Length(), top = 8.f - 3.f * heavy; len > top)
			wish *= top / len;
		body.velocity += (wish - body.velocity) * std::min(1.f, dt * (18.f - 8.f * heavy));
	}
}

SimEvent &MissionSimulation::Impl::Contact(SimEvent::Type type, uint16_t itemId, const FVector3 &at, float db, SurfaceMaterial surface) {
	const ItemC &ic = *Of<ItemC>(items, itemId);
	SimEvent &ev = Emit(type, at, db);
	ev.player = ic.lastHolder;
	ev.subject = itemId;
	ev.kind = uint8_t(ic.kind);
	ev.detail = uint8_t(ItemDef(ic.kind).material);
	ev.surface = uint8_t(surface);
	return ev;
}

bool MissionSimulation::Impl::Suffer(uint16_t itemId, float before, float db) {
	const ItemC &ic = *Of<ItemC>(items, itemId);
	if (ic.integrity <= 0.f) {
		Break(itemId);
		return true;
	}
	for (const float step : {60.f, 25.f})
		if (before >= step && ic.integrity < step) {
			const FVector3 at = BodyOf(items, itemId)->center;
			Contact(SimEvent::Type::Crack, itemId, at, db, SurfaceMaterial::Concrete).value = before - ic.integrity;
			break;
		}
	return false;
}

void MissionSimulation::Impl::Break(uint16_t itemId) {
	ItemC &ic = *Of<ItemC>(items, itemId);
	physics::Body &body = *BodyOf(items, itemId);
	ReleaseItem(itemId);
	ic.integrity = 0.f;
	ic.state = net::kItemBroken;
	ic.container = -1;
	ic.wasAirborne = false;
	if (ic.wheelchair >= 0) {
		if (auto it = wheelchairs.find(uint16_t(ic.wheelchair)); it != wheelchairs.end() && it->second.cargo == itemId)
			it->second.cargo = 0;
		ic.wheelchair = -1;
	}
	body.enabled = false;
	Spill(itemId, body.center);
	const ItemDefinition &def = ItemDef(ic.kind);
	++mission.brokenItems;
	mission.brokenValue += def.baseValue;
	if (PlayerC *p = Of<PlayerC>(players, ic.lastHolder))
		p->tally.brokenValue += def.baseValue;
	const float db = std::min(92.f, SurfaceBaseDb(def.material) + 8.f);
	MakeNoise(audio::NoiseSourceKind::Impact, body.center, db, 0.7f, 9000.f, ic.lastHolder);
	SimEvent &ev = Emit(SimEvent::Type::Break, body.center, db);
	ev.player = ic.lastHolder;
	ev.subject = itemId;
	ev.kind = uint8_t(ic.kind);
	ev.detail = uint8_t(def.material);
	ev.value = float(def.baseValue);
}

void MissionSimulation::Impl::Extract(uint16_t itemId) {
	ItemC &ic = *Of<ItemC>(items, itemId);
	physics::Body &body = *BodyOf(items, itemId);
	const uint32_t value = CurrentValue(ItemDef(ic.kind), ic.integrity);
	ReleaseItem(itemId);
	ic.state = net::kItemExtracted;
	ic.container = -1;
	ic.wasAirborne = false;
	if (ic.wheelchair >= 0) {
		if (auto it = wheelchairs.find(uint16_t(ic.wheelchair)); it != wheelchairs.end() && it->second.cargo == itemId)
			it->second.cargo = 0;
		ic.wheelchair = -1;
	}
	body.enabled = false;
	Spill(itemId, body.center); // les outils ne se vendent pas : ils restent sur la plateforme
	mission.collected += value;
	++mission.extractedItems;
	if (PlayerC *p = Of<PlayerC>(players, ic.lastHolder)) {
		p->tally.collectedValue += value;
		++p->tally.items;
	}
	SimEvent &ev = Emit(SimEvent::Type::Extract, body.center, 50.f);
	ev.player = ic.lastHolder;
	ev.subject = itemId;
	ev.kind = uint8_t(ic.kind);
	ev.value = float(value);
}

void MissionSimulation::Impl::UpdateItemSleep(float dt) {
	if (Client() || players.empty())
		return;
	constexpr float kWake = 6.5f, kSleep = 9.5f;
	std::vector<FVector3> near;
	near.reserve(players.size());
	for (const auto &[id, entity] : players) {
		const physics::Body *body = BodyOf(players, id);
		near.push_back(body ? body->center : Of<TransformC>(players, id)->position);
	}
	for (const auto &[id, entity] : items) {
		ItemC &ic = *ecs.Get<ItemC>(entity);
		physics::Body &body = physics.GetBody(ecs.Get<BodyC>(entity)->id);
		const bool free = ic.state == net::kItemWorld && ic.carriers.empty() && ic.riding < 0 && ic.container < 0 && ic.wheelchair < 0;
		if (!free) {
			if (ic.dormant) {
				ic.dormant = false;
				ic.restTime = 0.f;
				body.enabled = true;
			}
			continue;
		}
		float best = 1e9f;
		for (const FVector3 &p : near)
			best = std::min(best, body.center.DistanceSq(p));
		if (ic.dormant) {
			if (best <= kWake * kWake) {
				ic.dormant = false;
				ic.restTime = 0.f;
				body.enabled = true;
			}
			continue;
		}
		if (body.grounded && body.velocity.LengthSq() < 0.02f)
			ic.restTime += dt;
		else
			ic.restTime = 0.f;
		if (ic.restTime >= 0.35f && best > kSleep * kSleep) {
			ic.dormant = true;
			ic.restTime = 0.f;
			body.enabled = false;
			body.velocity = {};
			body.impact = 0.f;
			body.touching.clear();
		}
	}
}

void MissionSimulation::Impl::UpdateItems(float dt) {
	for (const auto &[id, entity] : items) {
		ItemC &ic = *ecs.Get<ItemC>(entity);
		if (ic.state == net::kItemBroken || ic.state == net::kItemExtracted || ic.state == net::kItemStored || ic.state == net::kItemPocket || ic.state == net::kItemPacked ||
			ic.state == net::kItemMounted)
			continue;
		physics::Body &body = physics.GetBody(ecs.Get<BodyC>(entity)->id);
		if (ic.dormant) {
			ecs.Get<TransformC>(entity)->position = body.center;
			continue;
		}
		if (body.center.y < -8.f && !level.playerSpawns.empty()) { // hors du monde : on le retrouve au camion
			body.center = level.extractionCenter + FVector3{0.f, body.half.y + 0.1f, 0.f};
			body.velocity = {};
		}
		ecs.Get<TransformC>(entity)->position = body.center;
		if (ic.riding >= 0)
			continue; // il suit le meuble (`SettleFurniture`)
		if (ic.state == net::kItemHidden) {
			FollowContainer(ic, body); // inerte, il suit son tiroir
			ic.rotation = FQuaternion::AxisAngle({0.f, 1.f, 0.f}, ic.yaw);
			ecs.Get<TransformC>(entity)->position = body.center;
			continue;
		}
		if (const PlayerC *holder = Of<PlayerC>(players, ic.heldBy); holder && ic.state == net::kItemHeld) {
			if (!ic.oriented) {
				ic.yaw = holder->input.yaw;
				ic.rotation = FQuaternion::AxisAngle({0.f, 1.f, 0.f}, ic.yaw);
			}
		}
		const ItemDefinition &def = ItemDef(ic.kind);
		ic.cooldown = std::max(0.f, ic.cooldown - dt);
		ic.slideClock = std::max(0.f, ic.slideClock - dt);
		ic.emerging = std::max(0.f, ic.emerging - dt);
		// Les premiers instants, les objets se posent : on ne casse rien.
		float speed = mission.elapsedSeconds > 0.5f ? body.impact : 0.f;
		if (ic.heldBy == 0 && body.ignoreUser == kCartUser) {
			if (!physics.GetBody(cart.body).Bounds().Intersects(body.Bounds()))
				body.ignoreUser = physics::kWorld;
		} else if (ic.heldBy == 0 && body.ignoreUser != physics::kWorld) {
			// Lâché, il ne redevient solide pour son porteur qu'une fois sorti de son corps.
			const physics::Body *holder = BodyOf(players, uint16_t(body.ignoreUser - kPlayerUser));
			if (!holder || !holder->Bounds().Intersects(body.Bounds()))
				body.ignoreUser = physics::kWorld;
		}
		if (ic.gentle > 0.f) {
			ic.gentle = body.grounded ? 0.f : ic.gentle - dt;
			body.velocity.y = std::max(body.velocity.y, -0.95f);
		}
		if (ic.state == net::kItemHeld) {
			speed *= 0.55f; // tenu, il est amorti
		}
		// Une créature le bouscule : ce bruit ne trahit pas celui qui l'a posé là.
		const bool kicked = std::ranges::any_of(body.touching, [](physics::UserId u) { return u >= kMonsterUser && u < kDoorUser; });
		const uint16_t author = kicked ? uint16_t(0) : ic.lastHolder;
		// Coincé, il tressaute sur place : un choc ne compte que si l'objet a bougé depuis le précédent.
		if (speed > 0.9f && ic.cooldown <= 0.f && body.center.Distance(ic.struck) > 0.12f) {
			ic.cooldown = 0.15f;
			ic.struck = body.center;
			const SurfaceMaterial surface = SurfaceAt(body);
			const float before = ic.integrity, db = ContactNoiseDb(speed, def.massKg, def.material, surface) - 14.f;
			if (ic.kind == ItemKind::BookPristine && speed > 3.2f) {
				MakeNoise(audio::NoiseSourceKind::Impact, body.center, std::min(db, 60.f), 0.25f, 3600.f, author);
				SpoilBook(id, body.center, db);
				ic.wasAirborne = false;
				continue;
			}
			ic.integrity = std::max(0.f, before - ContactDamage(speed, def.fragility, def.material, surface));
			MakeNoise(audio::NoiseSourceKind::Impact, body.center, db, 0.3f, ContactLowPassHz(def.material, surface), author);
			Contact(SimEvent::Type::Impact, id, body.center, db, surface).value = before - ic.integrity;
			ic.wasAirborne = false;
			if (Suffer(id, before, db))
				continue;
		}
		// Posé sans choc : on entend sa matière et celle du support, à peine si le robot est accroupi.
		if (ic.wasAirborne && ic.state == net::kItemWorld && ic.carriers.empty() && body.grounded) {
			ic.wasAirborne = false;
			if (mission.elapsedSeconds > 0.5f) {
				const SurfaceMaterial surface = SurfaceAt(body);
				const float db = std::max(24.f, ContactNoiseDb(std::max(0.45f, speed + 0.35f), def.massKg, def.material, surface) - (ic.soft ? 38.f : 22.f));
				MakeNoise(audio::NoiseSourceKind::Impact, body.center, db, 0.22f, ContactLowPassHz(def.material, surface), author);
				Contact(SimEvent::Type::Place, id, body.center, db, surface);
			}
		}
		// Glissé au sol, ou tenu et frotté contre un mur ou un meuble : le bruit vient des deux matières.
		const bool held = ic.state == net::kItemHeld, scrapes = held ? RubsScenery(body) : ic.carriers.empty() && body.grounded;
		if (scrapes && ic.slideClock <= 0.f && mission.elapsedSeconds > 0.5f) {
			const float slip = std::hypot(body.velocity.x, body.velocity.z);
			if (slip > (held ? 0.8f : 0.5f)) {
				ic.slideClock = 0.26f;
				const SurfaceMaterial surface = SurfaceAt(body);
				const float db = ContactNoiseDb(slip, def.massKg, def.material, surface, true) - (held ? 16.f : 10.f);
				MakeNoise(audio::NoiseSourceKind::Impact, body.center, db, 0.28f, ContactLowPassHz(def.material, surface), author);
				Contact(SimEvent::Type::Slide, id, body.center, db, surface);
			}
		}
		// Lâché au-dessus du chariot : il tombe dedans.
		if (ic.state == net::kItemWorld && ic.carriers.empty() && mission.elapsedSeconds > 0.5f && body.center.y > cart.position.y + 0.5f &&
			std::find(body.touching.begin(), body.touching.end(), kCartUser) != body.touching.end() && !IsTool(ic.kind) && MassOf(ic) + cart.weight <= rules[Rule::CartLoad] && Store(id, 0))
			continue;
	}
}

} // namespace mute
