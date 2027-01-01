// Outils : poches des robots, dons, chutes, usure, boîtes à outils et casiers du camion.
#include <algorithm>
#include <cmath>

#include "world_impl.hpp"

namespace mute {

namespace {

constexpr float kFirmGrip = 55.f, kGripSpread = 200.f; ///< impulsion que supporte la prise, puis étendue du risque (N·s)
constexpr float kRunInto = 3.4f;					   ///< vitesse de rapprochement à partir de laquelle deux robots se bousculent (m/s)
constexpr float kItemWallop = 6.f;					   ///< un objet reçu frappe en un point : il ébranle plus que sa masse

} // namespace

float MissionSimulation::Impl::MassOf(const ItemC &ic) const {
	float kg = ItemDef(ic.kind).massKg;
	for (const uint16_t id : ic.tools)
		if (const ItemC *tool = Of<ItemC>(items, id))
			kg += ItemDef(tool->kind).massKg;
	return kg;
}

ToolView MissionSimulation::Impl::ToolInfo(uint16_t itemId) const {
	const ItemC *ic = Of<ItemC>(items, itemId);
	if (!ic)
		return {};
	return {itemId, ic->kind, ic->integrity, int(std::lround(ic->integrity * 0.01f * float(ToolUses(ic->kind))))};
}

int MissionSimulation::Impl::ToolCount(const PlayerC &p) noexcept {
	int count = p.hand != 0 ? 1 : 0;
	for (const uint16_t id : p.tools)
		count += id != 0 ? 1 : 0;
	return count;
}

int MissionSimulation::Impl::FreePocket(const PlayerC &p) noexcept {
	if (ToolCount(p) >= int(kToolSlots))
		return -1;
	const auto it = std::ranges::find(p.tools, uint16_t(0));
	return it == p.tools.end() ? -1 : int(it - p.tools.begin());
}

void MissionSimulation::Impl::SelectToolSlot(PlayerC &p, size_t slot) noexcept {
	if (slot >= kToolSlots)
		return;
	std::swap(p.hand, p.tools[slot]);
	p.slot = uint8_t(slot);
}

bool MissionSimulation::Impl::RefuseTool(uint16_t playerId, ToolRefusal why, ItemKind kind) {
	SimEvent &ev = Emit(SimEvent::Type::ToolRefused, Of<TransformC>(players, playerId)->position + FVector3{0.f, 1.f, 0.f});
	ev.player = playerId;
	ev.detail = uint8_t(why);
	ev.kind = uint8_t(kind);
	return false;
}

uint16_t MissionSimulation::Impl::MakeTool(ItemKind kind, const FVector3 &at, float integrity) {
	LootSpawn spawn;
	spawn.id = nextTool++;
	spawn.kind = kind;
	spawn.half = ItemDef(kind).half;
	spawn.center = at;
	SpawnItem(spawn);
	Of<ItemC>(items, spawn.id)->integrity = integrity;
	return spawn.id;
}

// ── Poches ───────────────────────────────────────────────────────────────────

bool MissionSimulation::Impl::Pocket(uint16_t playerId, uint16_t itemId) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	ItemC *ic = Of<ItemC>(items, itemId);
	if (!p || !ic || !IsTool(ic->kind) || p->health <= 0.f || (ic->state != net::kItemWorld && ic->state != net::kItemHidden))
		return false;
	const int slot = FreePocket(*p);
	if (slot < 0)
		return RefuseTool(playerId, ToolRefusal::PocketsFull, ic->kind);
	if (ic->state == net::kItemHidden && !TakeOut(playerId, itemId))
		return false;
	if (ic->riding >= 0) {
		std::erase_if(moved.at(uint16_t(ic->riding)).cargo, [&](const auto &c) { return c.first == itemId; });
		ic->riding = -1;
	}
	physics::Body &body = *BodyOf(items, itemId);
	const FVector3 at = body.center;
	body.enabled = false;
	body.velocity = {};
	body.ignoreUser = physics::kWorld;
	ic->state = net::kItemPocket;
	ic->heldBy = ic->lastHolder = playerId;
	ic->wasAirborne = false;
	ic->gentle = 0.f;
	p->tools[size_t(slot)] = itemId;
	SimEvent &ev = Emit(SimEvent::Type::Grab, at, 34.f);
	ev.player = playerId;
	ev.subject = itemId;
	ev.kind = uint8_t(ic->kind);
	return true;
}

uint16_t MissionSimulation::Impl::EmptyPocket(uint16_t playerId, size_t slot, const FVector3 &velocity, bool rolls) {
	PlayerC &p = *Of<PlayerC>(players, playerId);
	const uint16_t itemId = std::exchange(p.tools[slot], uint16_t(0));
	ItemC *ic = Of<ItemC>(items, itemId);
	if (!ic)
		return 0;
	const TransformC &t = *Of<TransformC>(players, playerId);
	physics::Body &body = *BodyOf(items, itemId);
	const FVector3 chest = t.position + FVector3{0.f, 0.6f * EyeHeight(p), 0.f}, ahead = chest + ForwardXZ(t.yaw) * 0.42f;
	body.center = ClearSight(chest, ahead) ? ahead : chest;
	body.enabled = true;
	body.velocity = velocity;
	body.gravityScale = 1.f;
	body.friction = rolls ? dice.Range(0.05f, 0.3f) : 0.7f; // tombé de travers, il roule avant de s'arrêter
	body.bounce = rolls ? 0.25f : 0.06f;
	body.ignoreUser = kPlayerUser + playerId;
	ic->state = net::kItemWorld;
	ic->heldBy = 0;
	ic->yaw = t.yaw + (rolls ? dice.Range(-1.5f, 1.5f) : 0.f);
	ic->wasAirborne = true;
	ic->soft = p.crouching && !rolls;
	ic->struck = {0.f, -1e3f, 0.f};
	ic->cooldown = 0.f;
	TransformC &at = *Of<TransformC>(items, itemId);
	at.position = at.visual = body.center;
	return itemId;
}

uint16_t MissionSimulation::Impl::EmptyHand(uint16_t playerId, const FVector3 &velocity, bool rolls) {
	PlayerC &p = *Of<PlayerC>(players, playerId);
	const uint16_t itemId = std::exchange(p.hand, uint16_t(0));
	ItemC *ic = Of<ItemC>(items, itemId);
	if (!ic)
		return 0;
	const TransformC &t = *Of<TransformC>(players, playerId);
	physics::Body &body = *BodyOf(items, itemId);
	const FVector3 chest = t.position + FVector3{0.f, 0.6f * EyeHeight(p), 0.f}, ahead = chest + ForwardXZ(t.yaw) * 0.42f;
	body.center = ClearSight(chest, ahead) ? ahead : chest;
	body.enabled = true;
	body.velocity = velocity;
	body.gravityScale = 1.f;
	body.friction = rolls ? dice.Range(0.05f, 0.3f) : 0.7f;
	body.bounce = rolls ? 0.25f : 0.06f;
	body.ignoreUser = kPlayerUser + playerId;
	ic->state = net::kItemWorld;
	ic->heldBy = 0;
	ic->yaw = t.yaw + (rolls ? dice.Range(-1.5f, 1.5f) : 0.f);
	ic->wasAirborne = true;
	ic->soft = p.crouching && !rolls;
	ic->struck = {0.f, -1e3f, 0.f};
	ic->cooldown = 0.f;
	TransformC &at = *Of<TransformC>(items, itemId);
	at.position = at.visual = body.center;
	return itemId;
}

bool MissionSimulation::Impl::DropTool(uint16_t playerId) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	if (!p || p->health <= 0.f)
		return false;
	const uint16_t id = EmptyHand(playerId, {}, false);
	if (id == 0)
		return RefuseTool(playerId, ToolRefusal::NothingHeld);
	Of<ItemC>(items, id)->gentle = 2.5f; // la main l'accompagne
	SimEvent &ev = Emit(SimEvent::Type::Drop, BodyOf(items, id)->center, 34.f);
	ev.player = playerId;
	ev.subject = id;
	ev.kind = uint8_t(Of<ItemC>(items, id)->kind);
	return true;
}

bool MissionSimulation::Impl::Give(uint16_t fromId, uint16_t toId) {
	PlayerC *from = Of<PlayerC>(players, fromId), *to = Of<PlayerC>(players, toId);
	if (!from || !to || fromId == toId || to->health <= 0.f)
		return false;
	ItemC *ic = Of<ItemC>(items, from->hand);
	if (!ic)
		return RefuseTool(fromId, ToolRefusal::NothingHeld);
	const int slot = FreePocket(*to);
	if (slot < 0)
		return RefuseTool(fromId, ToolRefusal::PartnerFull, ic->kind);
	to->tools[size_t(slot)] = std::exchange(from->hand, uint16_t(0));
	ic->heldBy = ic->lastHolder = toId;
	SimEvent &ev = Emit(SimEvent::Type::ToolGiven, Of<TransformC>(players, toId)->position + FVector3{0.f, 1.f, 0.f}, 34.f);
	ev.player = fromId;
	ev.subject = toId;
	ev.kind = uint8_t(ic->kind);
	return true;
}

// ── Bousculades ──────────────────────────────────────────────────────────────

void MissionSimulation::Impl::Jolt(uint16_t playerId, float push, const FVector3 &way) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	if (!p || Client() || p->bumped > 0.f)
		return;
	const float risk = std::clamp((push - kFirmGrip) / kGripSpread, 0.f, 0.85f);
	std::vector<size_t> full;
	for (size_t i = 0; i < p->tools.size(); ++i)
		if (p->tools[i] != 0)
			full.push_back(i);
	if (p->hand != 0)
		full.push_back(kToolSlots); // la main
	if (risk <= 0.f || full.empty())
		return;
	p->bumped = 0.8f; // un même choc ne se compte qu'une fois
	if (!dice.Chance(risk))
		return;
	const float len = std::hypot(way.x, way.z);
	const FVector3 dir = len > 0.01f ? FVector3{way.x / len, 0.f, way.z / len} : ForwardXZ(dice.Range(-kPi, kPi));
	const size_t chosen = dice.Pick(full);
	const FVector3 kick = dir * dice.Range(1.2f, 2.6f) + FVector3{dice.Range(-0.6f, 0.6f), 1.4f, dice.Range(-0.6f, 0.6f)};
	const uint16_t id = chosen == kToolSlots ? EmptyHand(playerId, kick, true) : EmptyPocket(playerId, chosen, kick, true);
	if (id == 0)
		return;
	SimEvent &ev = Emit(SimEvent::Type::ToolLost, BodyOf(items, id)->center, 46.f);
	ev.player = playerId;
	ev.subject = id;
	ev.kind = uint8_t(Of<ItemC>(items, id)->kind);
}

void MissionSimulation::Impl::Scatter(uint16_t playerId) {
	const PlayerC *p = Of<PlayerC>(players, playerId);
	if (!p)
		return;
	for (size_t i = 0; i <= p->tools.size(); ++i)
		if (i == p->tools.size() ? p->hand != 0 : p->tools[i] != 0) {
			const float a = dice.Range(-kPi, kPi);
			const FVector3 push{std::cos(a) * 1.1f, 0.8f, std::sin(a) * 1.1f};
			(void)(i == p->tools.size() ? EmptyHand(playerId, push, true) : EmptyPocket(playerId, i, push, true));
		}
}

void MissionSimulation::Impl::Collide(float dt) {
	Each<PlayerC>(players, [&](uint16_t id, TransformC &t, physics::Body &body, PlayerC &p) {
		p.bumped = std::max(0.f, p.bumped - dt);
		if (!body.enabled || p.health <= 0.f)
			return;
		for (const physics::UserId user : std::vector<physics::UserId>(body.touching)) {
			if (user >= kPlayerUser && user < kMonsterUser) {
				const uint16_t other = uint16_t(user - kPlayerUser);
				const PlayerC *o = Of<PlayerC>(players, other);
				if (!o)
					continue;
				FVector3 to = Of<TransformC>(players, other)->position - t.position;
				to.y = 0.f;
				const float d = to.Length(), closing = d > 0.01f ? (p.momentum - o->momentum).Dot(to / d) : 0.f;
				if (closing > kRunInto)
					Jolt(id, kRobotKg * 0.5f * closing, to * -1.f);
			} else if (user >= kItemUser && user < kCartUser) {
				const uint16_t itemId = uint16_t(user - kItemUser);
				const ItemC *ic = Of<ItemC>(items, itemId);
				const physics::Body *thrown = BodyOf(items, itemId);
				if (ic && thrown && ic->state == net::kItemWorld && ic->lastHolder != id && ic->wasAirborne && thrown->impact > 1.8f)
					Jolt(id, MassOf(*ic) * thrown->impact * kItemWallop, t.position - thrown->center);
			}
		}
	});
}

// ── Boîtes à outils ──────────────────────────────────────────────────────────

uint16_t MissionSimulation::Impl::BoxAtHand(uint16_t playerId, const Aim &aim) const {
	const PlayerC *p = Of<PlayerC>(players, playerId);
	const auto box = [&](uint16_t id) {
		const ItemC *ic = Of<ItemC>(items, id);
		return ic && IsToolBox(ic->kind) && ic->state != net::kItemBroken && ic->state != net::kItemExtracted;
	};
	if (p && box(p->heldItem))
		return p->heldItem;
	return aim.kind == Aim::Kind::Item && box(aim.id) ? aim.id : uint16_t(0);
}

void MissionSimulation::Impl::Pack(uint16_t boxId, uint16_t toolId) {
	ItemC &box = *Of<ItemC>(items, boxId), &tool = *Of<ItemC>(items, toolId);
	box.tools.push_back(toolId);
	tool.state = net::kItemPacked;
	tool.heldBy = boxId;
	tool.container = -1;
	tool.wasAirborne = false;
	physics::Body &body = *BodyOf(items, toolId);
	body.enabled = false;
	body.velocity = {};
	body.center = BodyOf(items, boxId)->center;
	BodyOf(items, boxId)->mass = MassOf(box);
	if (box.state == net::kItemStored)
		WeighCart();
}

/// L'outil n'est plus nulle part : à l'appelant de lui trouver une place.
void MissionSimulation::Impl::Unpack(uint16_t boxId, uint16_t toolId) {
	ItemC &box = *Of<ItemC>(items, boxId), &tool = *Of<ItemC>(items, toolId);
	std::erase(box.tools, toolId);
	tool.state = net::kItemWorld;
	tool.heldBy = 0;
	BodyOf(items, toolId)->center = BodyOf(items, boxId)->center;
	BodyOf(items, boxId)->mass = MassOf(box);
	if (box.state == net::kItemStored)
		WeighCart();
}

bool MissionSimulation::Impl::UseToolbox(uint16_t playerId, uint16_t boxId) {
	PlayerC &p = *Of<PlayerC>(players, playerId);
	ItemC &box = *Of<ItemC>(items, boxId);
	uint16_t &hand = p.hand;
	uint16_t moved_ = hand;
	const bool into = hand != 0;
	if (into) {
		if (box.tools.size() >= BoxSlots(box.kind))
			return RefuseTool(playerId, ToolRefusal::BoxFull);
		hand = 0;
		Pack(boxId, moved_);
	} else {
		if (box.tools.empty())
			return RefuseTool(playerId, ToolRefusal::BoxEmpty);
		// Le plus utile d'abord : celui qu'attend une panne et qu'il n'a pas déjà, sinon le dernier rangé.
		const auto useful = [&](uint16_t id) {
			const ItemC &tool = *Of<ItemC>(items, id);
			if (tool.integrity <= 0.f || std::ranges::any_of(p.tools, [&](uint16_t own) { const ItemC *ic = Of<ItemC>(items, own); return ic && ic->kind == tool.kind && ic->integrity > 0.f; }))
				return false;
			for (size_t i = 0; i < systems.size(); ++i)
				if (!systems[i].repaired && std::ranges::contains(level.systems[i].tools, tool.kind))
					return true;
			return false;
		};
		const auto best = std::ranges::find_if(box.tools, useful);
		moved_ = best != box.tools.end() ? *best : box.tools.back();
		Unpack(boxId, moved_);
		ItemC &tool = *Of<ItemC>(items, moved_);
		tool.state = net::kItemPocket;
		tool.heldBy = tool.lastHolder = playerId;
		hand = moved_;
	}
	const ItemDefinition &def = ItemDef(Of<ItemC>(items, moved_)->kind);
	const FVector3 at = BodyOf(items, boxId)->center;
	const float db = std::clamp(ContactNoiseDb(0.6f, def.massKg, def.material, SurfaceMaterial::Metal) - (p.crouching ? 34.f : 20.f), 26.f, 60.f);
	MakeNoise(audio::NoiseSourceKind::Impact, at, db, 0.25f, ContactLowPassHz(def.material, SurfaceMaterial::Metal), playerId);
	SimEvent &ev = Emit(SimEvent::Type::ToolPacked, at, db);
	ev.player = playerId;
	ev.subject = boxId;
	ev.kind = uint8_t(def.kind);
	ev.detail = uint8_t(def.material);
	ev.surface = uint8_t(SurfaceMaterial::Metal);
	ev.value = into ? 1.f : 0.f;
	return true;
}

void MissionSimulation::Impl::Spill(uint16_t boxId, const FVector3 &at) {
	const std::vector<uint16_t> tools = Of<ItemC>(items, boxId)->tools;
	if (tools.empty())
		return;
	physics::RayFilter solid;
	solid.bodies = false;
	const auto ground = physics.Raycast({at, {0.f, -1.f, 0.f}}, 4.f, solid);
	const FVector3 foot = ground ? ground->point : at;
	int step = 0;
	for (size_t i = 0; i < tools.size(); ++i) {
		Unpack(boxId, tools[i]);
		physics::Body &body = *BodyOf(items, tools[i]);
		body.velocity = {};
		body.enabled = true;
		body.friction = 0.7f;
		body.ignoreUser = physics::kWorld;
		const physics::BodyId self = Of<BodyC>(items, tools[i])->id;
		// Chacun à sa place, en spirale autour de la boîte : empilés, ils se repousseraient à travers le sol.
		for (const int last = step + 60; step < last; ++step) {
			const float a = float(step) * 2.39996f, r = 0.13f * std::sqrt(float(step) + 0.5f);
			body.center = foot + FVector3{std::cos(a) * r, body.half.y + 0.03f, std::sin(a) * r};
			if (!physics.Blocked(body, self) && ClearSight(foot + FVector3{0.f, 0.1f, 0.f}, body.center + FVector3{0.f, 0.05f, 0.f}))
				break;
		}
		++step;
		ItemC &tool = *Of<ItemC>(items, tools[i]);
		tool.wasAirborne = true;
		tool.soft = i > 1; // on n'entend que les premiers tomber
		TransformC &t = *Of<TransformC>(items, tools[i]);
		t.position = t.visual = body.center;
	}
}

void MissionSimulation::Impl::CarryTools() {
	Each<PlayerC>(players, [&](uint16_t, const TransformC &t, const physics::Body &, const PlayerC &p) {
		const auto carry = [&](uint16_t id) {
			if (physics::Body *body = BodyOf(items, id)) {
				body->center = t.position + FVector3{0.f, 0.9f, 0.f};
				Of<TransformC>(items, id)->position = body->center;
			}
		};
		carry(p.hand);
		for (const uint16_t id : p.tools)
			carry(id);
	});
	Each<ItemC>(items, [&](uint16_t, const TransformC &t, const physics::Body &, const ItemC &box) {
		for (const uint16_t id : box.tools)
			if (physics::Body *body = BodyOf(items, id))
				body->center = Of<TransformC>(items, id)->position = t.position;
	});
}

// ── Mise en place ────────────────────────────────────────────────────────────

void MissionSimulation::Impl::StockTools() {
	if (stocked || Client())
		return;
	stocked = true;
	Dice lot(uint64_t(setup.seed) * 6364136223ull + uint64_t(level.map) * 911ull + 29ull); // dés à part : le reste n'en dépend pas
	// De quoi tout réparer une fois, au moins : les outils servent plusieurs fois, les pièces non.
	std::vector<ItemKind> kit, useful;
	std::array<int, size_t(ItemKind::Count)> uses{};
	for (const RepairSystem &s : level.systems)
		for (const ItemKind kind : s.tools) {
			if (uses[size_t(kind)] == 0) {
				kit.push_back(kind);
				if (!std::ranges::contains(useful, kind))
					useful.push_back(kind);
				uses[size_t(kind)] = ToolUses(kind);
			}
			--uses[size_t(kind)];
		}
	if (!useful.empty())
		for (int spare = rules.Int(Rule::Tools) + std::max(0, int(players.size()) - 1); spare > 0; --spare)
			kit.push_back(lot.Pick(useful));
	// Les casiers à outils d'abord, puis les autres rangements du quai, puis l'établi.
	std::vector<int> places;
	const int bay = level.RoomAt(level.extractionCenter + FVector3{0.f, 0.1f, 0.f});
	for (const bool lockers : {true, false}) {
		std::vector<int> some;
		for (size_t c = 0; c < containers.size(); ++c)
			if (const PropSpawn &p = Furniture(c); p.room == bay && (p.kind == PropKind::ToolLocker) == lockers && Occupant(c) == 0)
				some.push_back(int(c));
		for (size_t i = some.size(); i > 1; --i)
			std::swap(some[i - 1], some[size_t(lot.Int(0, int(i) - 1))]);
		places.insert(places.end(), some.begin(), some.end());
	}
	size_t place = 0, onBench = 0;
	const PropSpawn *bench = nullptr;
	for (const PropSpawn &p : level.props)
		if (p.room == bay && p.kind == PropKind::Workbench)
			bench = &p;
	for (const ItemKind kind : kit) {
		const uint16_t id = MakeTool(kind, level.extractionCenter + FVector3{0.f, 0.3f, 0.f});
		while (place < places.size() && !FitsIn(Shape(size_t(places[place])), ItemDef(kind).half))
			++place;
		if (place < places.size()) {
			PutInside(size_t(places[place++]), id);
		} else {
			const FVector3 at = bench ? bench->Point({-0.7f + 0.35f * float(onBench % 5), PropDef(bench->kind).surface + 0.08f, onBench < 5 ? -0.1f : 0.2f}) : level.playerSpawns.front() + FVector3{0.f, 0.3f, 0.4f * float(onBench)};
			BodyOf(items, id)->center = at;
			++onBench;
		}
		TransformC &t = *Of<TransformC>(items, id);
		t.position = t.visual = BodyOf(items, id)->center;
	}
	// Une boîte trouvée sur place contient toujours quelque chose.
	std::vector<uint16_t> boxes;
	Each<ItemC>(items, [&](uint16_t id, const TransformC &, const physics::Body &, const ItemC &ic) {
		// Les caisses portatives et les boîtes de dépannage (premiers objets du niveau) arrivent garnies ;
		// une boîte isolée dans un bâtiment généré reste à remplir par l'escouade.
		if (IsToolBox(ic.kind) && (ic.kind == ItemKind::ToolChest || id <= 2))
			boxes.push_back(id);
	});
	for (const uint16_t box : boxes)
		for (int n = lot.Int(1, 4); n > 0; --n) {
			const ItemKind kind = !useful.empty() && lot.Chance(0.6f) ? lot.Pick(useful) : ItemKind(lot.Int(kTreasureKinds, int(ItemKind::Count) - 1));
			const int most = ToolUses(kind);
			Pack(box, MakeTool(kind, BodyOf(items, box)->center, 100.f * float(lot.Int(1, most)) / float(most)));
		}
	CarryTools();
}

// ── Vues et scénarios ────────────────────────────────────────────────────────

std::vector<ToolView> MissionSimulation::ToolsIn(uint16_t boxId) const {
	std::vector<ToolView> out;
	if (const ItemC *box = m_impl->Of<ItemC>(m_impl->items, boxId))
		for (const uint16_t id : box->tools)
			out.push_back(m_impl->ToolInfo(id));
	return out;
}

uint16_t MissionSimulation::GiveTool(uint16_t playerId, ItemKind kind, float integrity) {
	Impl &im = *m_impl;
	PlayerC *p = im.Of<PlayerC>(im.players, playerId);
	const int slot = p ? Impl::FreePocket(*p) : -1;
	if (slot < 0 || !IsTool(kind))
		return 0;
	const uint16_t id = im.MakeTool(kind, im.Of<TransformC>(im.players, playerId)->position + FVector3{0.f, 0.9f, 0.f}, integrity);
	ItemC &ic = *im.Of<ItemC>(im.items, id);
	ic.state = net::kItemPocket;
	ic.heldBy = ic.lastHolder = playerId;
	im.BodyOf(im.items, id)->enabled = false;
	p->tools[size_t(slot)] = id;
	return id;
}

bool MissionSimulation::PackTool(uint16_t boxId, ItemKind kind) {
	Impl &im = *m_impl;
	const ItemC *box = im.Of<ItemC>(im.items, boxId);
	if (!box || !IsToolBox(box->kind) || box->tools.size() >= BoxSlots(box->kind) || !IsTool(kind))
		return false;
	im.Pack(boxId, im.MakeTool(kind, im.BodyOf(im.items, boxId)->center));
	return true;
}

// ── Menus et emplacements d'outils ───────────────────────────────────────────

std::array<ToolView, 4> MissionSimulation::CabinetTools(uint16_t prop) const {
	std::array<ToolView, 4> out{};
	if (size_t(prop) >= m_impl->level.props.size() || !IsToolCabinet(m_impl->level.props[prop].kind))
		return out;
	for (size_t k = 0; k < 4; ++k) {
		const int index = m_impl->ContainerAt(int(prop), int(k));
		if (index < 0)
			continue;
		if (const uint16_t id = m_impl->Occupant(size_t(index)); id != 0) {
			const ItemC &ic = *m_impl->Of<ItemC>(m_impl->items, id);
			if (IsTool(ic.kind))
				out[k] = m_impl->ToolInfo(id);
		}
	}
	return out;
}

bool MissionSimulation::Impl::OpenChest(uint16_t playerId, uint16_t boxId) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	ItemC *box = Of<ItemC>(items, boxId);
	if (!p || !box || !IsToolBox(box->kind) || box->state == net::kItemBroken || box->state == net::kItemExtracted)
		return false;
	const FVector3 at = BodyOf(items, boxId)->center;
	const TransformC &t = *Of<TransformC>(players, playerId);
	if (boxId != p->heldItem && at.Distance(t.position + FVector3{0.f, EyeHeight(*p), 0.f}) > kInteractRange + 1.f)
		return false;
	if (p->openChest == boxId)
		return true;
	if (p->openChest != 0)
		CloseChest(playerId);
	p->openChest = boxId;
	const float db = std::clamp(ContactNoiseDb(0.55f, 8.f, SurfaceMaterial::Metal, SurfaceMaterial::Metal) - (p->crouching ? 44.f : 30.f), 24.f, 48.f);
	MakeNoise(audio::NoiseSourceKind::Impact, at, db, 0.18f, 4500.f, playerId);
	SimEvent &ev = Emit(SimEvent::Type::ChestOpen, at, db);
	ev.player = playerId;
	ev.subject = boxId;
	ev.kind = uint8_t(box->kind);
	ev.detail = ev.surface = uint8_t(SurfaceMaterial::Metal);
	return true;
}

void MissionSimulation::Impl::CloseChest(uint16_t playerId) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	if (!p || p->openChest == 0)
		return;
	const uint16_t boxId = std::exchange(p->openChest, uint16_t(0));
	const ItemC *box = Of<ItemC>(items, boxId);
	if (!box)
		return;
	const FVector3 at = BodyOf(items, boxId)->center;
	const float db = std::clamp(ContactNoiseDb(0.45f, 8.f, SurfaceMaterial::Metal, SurfaceMaterial::Metal) - (p->crouching ? 46.f : 32.f), 22.f, 44.f);
	MakeNoise(audio::NoiseSourceKind::Impact, at, db, 0.15f, 4000.f, playerId);
	SimEvent &ev = Emit(SimEvent::Type::ChestClose, at, db);
	ev.player = playerId;
	ev.subject = boxId;
	ev.kind = uint8_t(box->kind);
	ev.detail = ev.surface = uint8_t(SurfaceMaterial::Metal);
}

bool MissionSimulation::Impl::ChestTake(uint16_t playerId, uint16_t boxId, uint16_t toolId) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	ItemC *box = Of<ItemC>(items, boxId);
	ItemC *tool = Of<ItemC>(items, toolId);
	if (!p || !box || !tool || !IsToolBox(box->kind) || tool->state != net::kItemPacked || tool->heldBy != boxId)
		return false;
	if (!std::ranges::contains(box->tools, toolId))
		return false;
	if (ToolCount(*p) >= int(kToolSlots))
		return RefuseTool(playerId, ToolRefusal::PocketsFull, tool->kind);
	Unpack(boxId, toolId);
	tool->state = net::kItemPocket;
	tool->heldBy = tool->lastHolder = playerId;
	if (p->hand == 0)
		p->hand = toolId;
	else {
		const int slot = FreePocket(*p);
		if (slot < 0)
			return RefuseTool(playerId, ToolRefusal::PocketsFull, tool->kind);
		p->tools[size_t(slot)] = toolId;
	}
	const FVector3 at = BodyOf(items, boxId)->center;
	const ItemDefinition &def = ItemDef(tool->kind);
	const float db = std::clamp(ContactNoiseDb(0.6f, def.massKg, def.material, SurfaceMaterial::Metal) - (p->crouching ? 44.f : 32.f), 24.f, 48.f);
	MakeNoise(audio::NoiseSourceKind::Impact, at, db, 0.22f, ContactLowPassHz(def.material, SurfaceMaterial::Metal), playerId);
	SimEvent &ev = Emit(SimEvent::Type::ToolPacked, at, db);
	ev.player = playerId;
	ev.subject = boxId;
	ev.kind = uint8_t(def.kind);
	ev.detail = uint8_t(def.material);
	ev.surface = uint8_t(SurfaceMaterial::Metal);
	ev.value = 0.f;
	return true;
}

bool MissionSimulation::Impl::ChestDeposit(uint16_t playerId, uint16_t boxId) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	ItemC *box = Of<ItemC>(items, boxId);
	if (!p || !box || !IsToolBox(box->kind))
		return false;
	const uint16_t toolId = p->hand;
	const ItemC *tool = Of<ItemC>(items, toolId);
	if (!tool)
		return RefuseTool(playerId, ToolRefusal::NothingHeld);
	if (box->tools.size() >= BoxSlots(box->kind))
		return RefuseTool(playerId, ToolRefusal::BoxFull, tool->kind);
	p->hand = 0;
	Pack(boxId, toolId);
	const FVector3 at = BodyOf(items, boxId)->center;
	const ItemDefinition &def = ItemDef(tool->kind);
	const float db = std::clamp(ContactNoiseDb(0.6f, def.massKg, def.material, SurfaceMaterial::Metal) - (p->crouching ? 44.f : 32.f), 24.f, 48.f);
	MakeNoise(audio::NoiseSourceKind::Impact, at, db, 0.22f, ContactLowPassHz(def.material, SurfaceMaterial::Metal), playerId);
	SimEvent &ev = Emit(SimEvent::Type::ToolPacked, at, db);
	ev.player = playerId;
	ev.subject = boxId;
	ev.kind = uint8_t(def.kind);
	ev.detail = uint8_t(def.material);
	ev.surface = uint8_t(SurfaceMaterial::Metal);
	ev.value = 1.f;
	return true;
}

bool MissionSimulation::Impl::StoreToolInCabinet(uint16_t playerId, uint16_t prop, int compartment) {
	PlayerC *p = Of<PlayerC>(players, playerId);
	if (!p || prop >= level.props.size() || !IsToolCabinet(level.props[prop].kind))
		return false;
	const uint16_t toolId = p->hand;
	ItemC *tool = Of<ItemC>(items, toolId);
	if (!tool)
		return RefuseTool(playerId, ToolRefusal::NothingHeld);
	const auto storeAt = [&](size_t k, size_t index) {
		p->hand = 0;
		tool->lastHolder = playerId;
		tool->heldBy = 0;
		tool->carriers.clear();
		tool->wasAirborne = false;
		PutInside(index, toolId);
		const FVector3 at = BodyOf(items, toolId)->center;
		const ItemDefinition &def = ItemDef(tool->kind);
		const float db = std::clamp(ContactNoiseDb(0.5f, def.massKg, def.material, SurfaceMaterial::Metal) - (p->crouching ? 48.f : 36.f), 22.f, 46.f);
		MakeNoise(audio::NoiseSourceKind::Impact, at, db, 0.22f, ContactLowPassHz(def.material, SurfaceMaterial::Metal), playerId);
		SimEvent &ev = Emit(SimEvent::Type::ToolStored, at, db);
		ev.player = playerId;
		ev.subject = toolId;
		ev.kind = uint8_t(tool->kind);
		ev.detail = uint8_t(k);
		ev.surface = uint8_t(SurfaceMaterial::Metal);
	};
	const size_t count = CompartmentsOf(level.props[prop].kind).size();
	if (compartment >= 0) {
		if (size_t(compartment) >= count)
			return RefuseTool(playerId, ToolRefusal::BoxFull, tool->kind);
		const int index = ContainerAt(int(prop), compartment);
		if (index < 0 || Occupant(size_t(index)) != 0 || !FitsIn(Shape(size_t(index)), ItemDef(tool->kind).half))
			return RefuseTool(playerId, ToolRefusal::BoxFull, tool->kind);
		storeAt(size_t(compartment), size_t(index));
		return true;
	}
	for (size_t k = 0; k < count; ++k) {
		const int index = ContainerAt(int(prop), int(k));
		if (index < 0 || Occupant(size_t(index)) != 0 || !FitsIn(Shape(size_t(index)), ItemDef(tool->kind).half))
			continue;
		storeAt(k, size_t(index));
		return true;
	}
	return RefuseTool(playerId, ToolRefusal::BoxFull, tool->kind);
}

bool MissionSimulation::OpenChest(uint16_t playerId, uint16_t boxId) { return m_impl->OpenChest(playerId, boxId); }
void MissionSimulation::CloseChest(uint16_t playerId) { m_impl->CloseChest(playerId); }
bool MissionSimulation::ChestTake(uint16_t playerId, uint16_t boxId, uint16_t toolId) { return m_impl->ChestTake(playerId, boxId, toolId); }
bool MissionSimulation::ChestDeposit(uint16_t playerId, uint16_t boxId) { return m_impl->ChestDeposit(playerId, boxId); }
bool MissionSimulation::StoreToolInCabinet(uint16_t playerId, uint16_t prop, int compartment) { return m_impl->StoreToolInCabinet(playerId, prop, compartment); }

} // namespace mute
