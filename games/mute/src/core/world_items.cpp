// Objets fragiles : prise, transport, chocs, casse et extraction.
#include <algorithm>
#include <cmath>

#include "world_impl.hpp"

namespace mute {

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
	items[spawn.id] = ecs.Spawn(TransformC{spawn.center, spawn.center, 0.f, 0.f}, BodyC{physics.AddBody(body)}, item);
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
		ItemKind best = ItemKind::Jewels;
		float gap = 1e9f;
		for (size_t k = 0; k < size_t(ItemKind::Count); ++k) {
			const ItemDefinition &def = ItemDef(ItemKind(k));
			const float d = std::abs(float(def.baseValue) - float(was.baseValue));
			if (Needed(def.kind) <= squad && std::max(def.half.x, def.half.z) <= std::max(was.half.x, was.half.z) + 0.06f && d < gap) {
				gap = d;
				best = def.kind;
			}
		}
		SetKind(spawn.id, best);
		spawn.kind = best;
		spawn.half = Of<ItemC>(items, spawn.id)->half;
		spawn.center = BodyOf(items, spawn.id)->center;
	}
}

bool MissionSimulation::Impl::Grab(uint16_t playerId, uint16_t itemId) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	ItemC *ic = Of<ItemC>(items, itemId);
	if (!Active() || !p || !ic || p->health <= 0.f || Busy(*p))
		return false;
	const int needed = Needed(ic->kind);
	const bool joins = ic->state == net::kItemHeld && needed > 1 && ic->carriers.size() < 4;
	const bool stored = ic->state == net::kItemStored && needed == 1; // à plusieurs, on ne ressort rien du bac
	if (ic->state != net::kItemWorld && !joins && !stored)
		return false;
	physics::Body &body = *BodyOf(items, itemId);
	const FVector3 eye = Of<TransformC>(players, playerId)->position + FVector3{0.f, EyeHeight(*p), 0.f};
	if (body.center.Distance(eye) > kInteractRange + body.half.Length())
		return false;
	if (stored)
		Unload(itemId);
	ic->gentle = ic->strain = 0.f;
	ic->carriers.push_back(playerId);
	ic->heldBy = ic->carriers.front();
	ic->lastHolder = playerId;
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
	const TransformC &t = *Of<TransformC>(players, playerId);
	if (throwIt && Needed(ic->kind) == 1) {
		body.velocity = LookDirection(t.yaw, t.pitch) * (5.5f / std::max(1.f, ItemDef(ic->kind).massKg * 0.12f)) + FVector3{0.f, 1.2f, 0.f};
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
	if (ic.state == net::kItemHeld)
		ic.state = net::kItemWorld;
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
		const float heavy = std::clamp(ItemDef(ic.kind).massKg / float(ic.carriers.size()) / 45.f, 0.f, 1.f);
		FVector3 wish = delta * (12.f - 6.f * heavy);
		if (const float len = wish.Length(), top = 8.f - 3.f * heavy; len > top)
			wish *= top / len;
		body.velocity += (wish - body.velocity) * std::min(1.f, dt * (18.f - 8.f * heavy));
	}
}

void MissionSimulation::Impl::Break(uint16_t itemId) {
	ItemC &ic = *Of<ItemC>(items, itemId);
	physics::Body &body = *BodyOf(items, itemId);
	ReleaseItem(itemId);
	ic.integrity = 0.f;
	ic.state = net::kItemBroken;
	body.enabled = false;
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
	body.enabled = false;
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

void MissionSimulation::Impl::UpdateItems(float dt) {
	for (const auto &[id, entity] : items) {
		ItemC &ic = *ecs.Get<ItemC>(entity);
		if (ic.state == net::kItemBroken || ic.state == net::kItemExtracted || ic.state == net::kItemStored)
			continue;
		physics::Body &body = physics.GetBody(ecs.Get<BodyC>(entity)->id);
		ecs.Get<TransformC>(entity)->position = body.center;
		if (const PlayerC *holder = Of<PlayerC>(players, ic.heldBy); holder && ic.state == net::kItemHeld)
			ic.yaw = holder->input.yaw;
		const ItemDefinition &def = ItemDef(ic.kind);
		ic.cooldown = std::max(0.f, ic.cooldown - dt);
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
		if (speed > 0.9f && ic.cooldown <= 0.f) {
			ic.cooldown = 0.15f;
			const uint16_t author = ic.lastHolder;
			const float before = ic.integrity, db = ImpactNoiseDb(speed, def.massKg, def.material) - 14.f;
			ic.integrity = std::max(0.f, before - ImpactDamage(speed, def.fragility, def.material));
			MakeNoise(audio::NoiseSourceKind::Impact, body.center, db, 0.3f, SurfaceLowPassHz(def.material), author);
			const auto tell = [&](SimEvent::Type type) {
				SimEvent &ev = Emit(type, body.center, db);
				ev.player = author;
				ev.subject = id;
				ev.kind = uint8_t(ic.kind);
				ev.detail = uint8_t(def.material);
				ev.value = before - ic.integrity;
			};
			tell(SimEvent::Type::Impact);
			if (ic.integrity <= 0.f) {
				Break(id);
				continue;
			}
			if ((before >= 60.f && ic.integrity < 60.f) || (before >= 25.f && ic.integrity < 25.f))
				tell(SimEvent::Type::Crack);
		}
		// Lâché au-dessus du chariot : il tombe dedans.
		if (ic.state == net::kItemWorld && ic.carriers.empty() && mission.elapsedSeconds > 0.5f && body.center.y > cart.position.y + 0.5f &&
			std::find(body.touching.begin(), body.touching.end(), kCartUser) != body.touching.end() && ItemDef(ic.kind).massKg + cart.weight <= rules[Rule::CartLoad] && Store(id, 0))
			continue;
		// Posé dans la zone du camion : il est embarqué.
		const bool resting = ic.state == net::kItemWorld && ic.carriers.empty() && level.InExtraction(body.center) && body.velocity.Length() < 0.6f;
		ic.settle = resting ? ic.settle + dt : 0.f;
		if (ic.settle > 0.4f)
			Extract(id);
	}
}

} // namespace mute
