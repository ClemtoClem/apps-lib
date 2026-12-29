// Voxelia — créatures : apparition d'après la définition JSON, répartition des
// comportements, dégâts, mort, butin et objets au sol.
//
// Le moteur ne code que deux comportements de base, des mécanismes : « wander » (errance,
// simulée en parallèle par voxel::World) et « float » (flottabilité, dans la physique).
// Tous les autres (poursuite, fuite, tir, explosion…) sont écrits par les plugins avec
// `voxel.behavior(nom, fn(e, params, dt))` et appelés ici, dans l'ordre de la définition :
// un comportement qui rend `true` prend la main (les suivants attendent ce tick).
#include <voxelia/plugins/value.hpp>
#include <algorithm>
#include <cmath>
#include <format>

#include <diagnostics/trace.hpp>

#include "voxelia/avatar/npc.hpp"
#include "voxelia/game/game.hpp"

namespace voxelia {

namespace {

constexpr std::string_view kItemKind = "voxel:item";

bool NativeBehavior(std::string_view id) noexcept { return id == "wander" || id == "float" || id == "voxel:wander" || id == "voxel:float"; }

std::string_view PluginOfKind(std::string_view kind) noexcept {
	const size_t colon = kind.find(':');
	return colon == std::string_view::npos ? std::string_view("vanilla") : kind.substr(0, colon);
}

} // namespace

const Game::CreaturePlan &Game::PlanOf(std::string_view kind) const {
	if (const auto it = m_creaturePlans.find(kind); it != m_creaturePlans.end())
		return it->second;
	CreaturePlan plan;
	if (const auto it = m_content.contentDefs.find(std::format("entity:{}", kind)); it != m_content.contentDefs.end() && it->second) {
		const dataio::NodePtr &def = it->second;
		plan.known = true;
		const std::string_view plugin = PluginOfKind(kind);
		if (const auto tags = def->Get("tags"); tags && tags->IsArray())
			for (const auto &t : tags->AsArray())
				if (t && t->IsString())
					plan.tags.emplace_back(t->AsString());
		if (const auto ph = def->Get("physics"); ph && ph->IsObject()) {
			plan.flies = (*ph)["flies"]->AsBool(false);
			plan.swims = (*ph)["swims"]->AsBool(false);
			plan.speed = float((*ph)["maxSpeed"]->AsNumber(1.5));
			plan.jumpSpeed = float((*ph)["jumpSpeed"]->AsNumber(7));
		}
		plan.bird = std::ranges::find(plan.tags, "bird") != plan.tags.end() || std::ranges::find(plan.tags, "flying") != plan.tags.end() ||
					std::string_view(kind).find(":parrot") != std::string_view::npos || std::string_view(kind).find(":chicken") != std::string_view::npos ||
					std::string_view(kind).find(":owl") != std::string_view::npos;
		if (const auto bs = def->Get("behaviors"); bs && bs->IsArray())
			for (const auto &b : bs->AsArray()) {
				BehaviorStep step;
				std::string_view id;
				if (b && b->IsString())
					id = b->AsString();
				else if (b && b->IsObject()) {
					id = (*b)["id"]->AsString();
					step.params = ValueFromJson(b);
				}
				if (id.empty())
					continue;
				step.id = NativeBehavior(id) ? std::string(id) : voxel::BlockRegistry::Qualify(std::string(id), std::string(plugin));
				if (step.params.IsNil())
					step.params = Value(Map{});
				plan.steps.push_back(std::move(step));
			}
	}
	return m_creaturePlans.emplace(std::string(kind), std::move(plan)).first->second;
}

std::optional<math::FVector3> Game::HalfExtentsOf(std::string_view kind) const {
	const auto it = m_content.contentDefs.find(std::format("entity:{}", kind));
	if (it == m_content.contentDefs.end() || !it->second)
		return std::nullopt;
	const dataio::NodePtr &def = it->second;
	const dataio::NodePtr colNode = (*def)["collision"];
	const dataio::NodePtr colSize = colNode && colNode->IsObject() ? (*colNode)["size"] : nullptr;
	const dataio::NodePtr size = colSize && colSize->IsObject() ? colSize : (*def)["size"];
	if (!size || !size->IsObject())
		return std::nullopt;
	return math::FVector3{std::max(0.05f, (*size)["x"]->AsFloat(0.6f) * 0.5f), std::max(0.05f, (*size)["y"]->AsFloat(1.8f) * 0.5f),
						  std::max(0.05f, (*size)["z"]->AsFloat(0.6f) * 0.5f)};
}

ecs::Entity Game::SpawnCreature(std::string_view kind, const math::FVector3 &at, bool wander) {
	voxel::EntityRecord r;
	r.kind = std::string(kind);
	r.position = at;
	const CreaturePlan &plan = PlanOf(kind);
	bool projectile = false;
	const dataio::NodePtr *defPtr = nullptr;
	if (const auto it = m_content.contentDefs.find(std::format("entity:{}", kind)); it != m_content.contentDefs.end() && it->second) {
		const dataio::NodePtr &def = it->second;
		defPtr = &def;
		if (const auto half = HalfExtentsOf(kind))
			r.halfExtents = *half;
		const bool hostile = std::ranges::find(plan.tags, "hostile") != plan.tags.end();
		projectile = std::ranges::find(plan.tags, "projectile") != plan.tags.end();
		r.maxHealth = std::max(1.f, (*def)["health"]->AsFloat(20.f) * (hostile ? DifficultyHealthScale() : 1.f));
		r.health = r.maxHealth;
		r.wander = wander && std::ranges::any_of(plan.steps, [](const BehaviorStep &s) { return s.id == "wander"; });
		if (const dataio::NodePtr props = (*def)["properties"]; props && props->IsObject() && props->Size() > 0)
			r.props = std::string(dataio::WriteJson(props, -1));
	} else {
		r.wander = wander;
	}
	// Position donnée aux pieds (sol + 1) : le centre de la boîte est relevé d'une demi-hauteur.
	if (!projectile)
		r.position.y += r.halfExtents.y;
	const ecs::Entity e = m_world->SpawnEntity(r);
	if (const EntityRig *rig = m_content.FindEntityRig(kind); rig && (rig->skins.size() > 1 || rig->variants > 1)) {
		const uint64_t draw = (e.Bits() ^ uint64_t(std::llround(at.x * 16.f + at.z * 256.f))) * 0x9E3779B97F4A7C15ull;
		const std::string skin = rig->skins.empty() ? std::string() : rig->skins[size_t(draw >> 32) % rig->skins.size()];
		m_ecs.Add(e, voxel::Skin{rig->variants > 1 ? avatar::JoinLook(skin, int((draw >> 16 & 0xFFFF) % uint64_t(rig->variants))) : skin});
	}
	if (auto *w = m_ecs.Get<voxel::Wander>(e))
		w->speed = std::clamp(plan.speed * 0.6f, 0.4f, 3.f);
	if (auto *b = m_ecs.Get<voxel::Body>(e)) {
		if (plan.flies)
			b->gravity = 0.f;
		else if (!projectile)
			b->jumpSpeed = std::max(8.8f, plan.jumpSpeed); // franchise fiable d'une marche d'un bloc
	}
	if (defPtr) {
		const dataio::NodePtr def = *defPtr;
		if (const dataio::NodePtr light = (*def)["light"]; light && light->IsObject()) {
			voxel::LightEmitter le;
			auto vec = [](const dataio::NodePtr &n, math::FVector3 defv) {
				if (n && n->IsArray() && n->Size() >= 3)
					return math::FVector3{(*n)[size_t(0)]->AsFloat(defv.x), (*n)[size_t(1)]->AsFloat(defv.y), (*n)[size_t(2)]->AsFloat(defv.z)};
				return defv;
			};
			le.color = vec((*light)["color"], le.color);
			le.intensity = (*light)["intensity"]->AsFloat(1.f);
			le.range = (*light)["range"]->AsFloat(8.f);
			le.offset = vec((*light)["offset"], {});
			le.enabled = (*light)["enabled"]->AsBool(true);
			const std::string_view type = (*light)["type"]->AsString("point");
			le.type = type == "spot" ? 1 : (type == "directional" || type == "direction") ? 2 : 0;
			le.direction = vec((*light)["direction"], le.direction);
			le.coneAngle = (*light)["coneAngle"]->AsFloat(30.f);
			m_ecs.Add(e, le);
		}
	}
	Emit("entity_spawned", Value(Map{{"entity", Value(double(e.Bits()))}, {"kind", Value(std::string(kind))}}));
	return e;
}

std::vector<std::string> Game::EntityTags(ecs::Entity e) {
	if (IsPlayer(e))
		return {"player"};
	const auto *k = m_ecs.Get<voxel::Kind>(e);
	if (!k)
		return {};
	if (k->id == kItemKind)
		return {"item"};
	return PlanOf(k->id).tags;
}

bool Game::EntityMatches(ecs::Entity e, std::string_view filter) {
	if (filter.empty() || filter == "*")
		return true;
	if (filter == "player")
		return IsPlayer(e);
	const auto *k = m_ecs.Get<voxel::Kind>(e);
	if (!k)
		return false;
	if (filter == "item")
		return k->id == kItemKind;
	if (filter == "creature") {
		if (IsPlayer(e) || k->id == kItemKind)
			return false;
		const CreaturePlan &plan = PlanOf(k->id);
		return std::ranges::find(plan.tags, "projectile") == plan.tags.end();
	}
	if (filter.starts_with('#')) { // étiquette : « #hostile »
		const CreaturePlan &plan = PlanOf(k->id);
		return std::ranges::find(plan.tags, filter.substr(1)) != plan.tags.end();
	}
	return k->id == filter;
}

std::string Game::BiomeAt(int x, int z) const {
	if (const std::string &gen = m_world->Terrain().Settings().script; !gen.empty() && m_pluginHost)
		if (std::string b = m_pluginHost->GeneratorBiome(gen, x, z, m_world->Config().seed); !b.empty())
			return b;
	return m_content.biomes.Find(m_world->Terrain().Sample(x, z), m_world->Terrain().SeaLevel());
}

// ── Comportements (20 Hz) ─────────────────────────────────────────────────
void Game::TickCreatures(float dt) {
	DIAG_ZONE("Game::TickCreatures");
	if (!m_pluginHost || !FeatureOn("vanilla:creature_ai"))
		return;
	const std::vector<math::FVector3> foci = FocusPoints();
	if (foci.empty())
		return;
	static thread_local std::vector<ecs::Entity> near;
	near.clear();
	const int radius = std::clamp(int(m_content.features.Number("vanilla:creature_ai", "radius", 3)), 1, 8);
	for (const math::FVector3 &f : foci)
		m_world->ForEachEntityNear(f, radius, [&](ecs::Entity e) {
			if (!IsPlayer(e))
				near.push_back(e);
		});
	if (foci.size() > 1) { // zones communes : chaque créature une seule fois
		std::ranges::sort(near, {}, [](ecs::Entity e) { return e.Bits(); });
		near.erase(std::unique(near.begin(), near.end()), near.end());
	}
	const size_t budget = size_t(std::max(1.0, m_content.features.Number("vanilla:creature_ai", "maxPerTick", 256)));
	size_t done = 0;
	for (ecs::Entity e : near) {
		if (done >= budget)
			break;
		if (!m_ecs.IsAlive(e))
			continue;
		const auto *k = m_ecs.Get<voxel::Kind>(e);
		if (!k || k->id == kItemKind)
			continue;
		const CreaturePlan &plan = PlanOf(k->id);
		if (plan.steps.empty())
			continue;
		++done;
		bool taken = false;
		for (const BehaviorStep &step : plan.steps) {
			if (NativeBehavior(step.id))
				continue; // errance et flottabilité : simulées par voxel::World
			const std::optional<bool> r = m_pluginHost->RunBehavior(step.id, e, step.params, dt);
			if (!m_ecs.IsAlive(e))
				break;
			if (r && *r) {
				taken = true;
				break;
			}
		}
		// Un comportement actif suspend l'errance (sinon elle écraserait sa vitesse).
		if (taken)
			if (auto *w = m_ecs.Get<voxel::Wander>(e))
				w->timer = std::max(w->timer, 0.75f);
	}
	TickItems();
	if (!m_players.empty())
		for (const ecs::Entity e : PlayerEntities())
			WithPlayer(e, [&] { TickItems(); });
}

// ── Ticks aléatoires de blocs (20 Hz) ──────────────────────────────────────
// Comme les jeux du genre : quelques cellules tirées au hasard par chunk autour du joueur ;
// celles dont le bloc a un gestionnaire `voxel.block_tick` l'appellent. Le coût ne dépend
// que du nombre de tirages, pas de la quantité de blocs concernés.
bool Game::EnsureBlockTickTable() {
	if (!m_pluginHost || m_pluginHost->BlockTicks().empty())
		return false;
	const auto &handlers = m_pluginHost->BlockTicks();
	// Table bloc → gestionnaires, refaite quand les gestionnaires ou les blocs changent.
	if (m_blockTickHandlers != handlers.size() || m_blockTickBlocks != m_content.blocks.Count()) {
		m_blockTickHandlers = handlers.size();
		m_blockTickBlocks = m_content.blocks.Count();
		m_blockTickTable.assign(m_blockTickBlocks, {});
		for (size_t b = 1; b < m_blockTickBlocks; ++b) {
			const voxel::BlockDef &def = m_content.blocks.Get(voxel::BlockId(b));
			for (size_t h = 0; h < handlers.size(); ++h) {
				const std::string &t = handlers[h].target;
				if (t.starts_with('#') ? def.HasTag(std::string_view(t).substr(1)) : def.name == t)
					m_blockTickTable[b].push_back(uint16_t(h));
			}
		}
	}
	return true;
}

void Game::ScheduleBlockTick(const math::IVec3 &pos, float seconds) {
	if (m_scheduledTicks.size() >= 200'000) // garde-fou : une règle qui s'emballe
		return;
	const int64_t due = m_tickCount + std::max<int64_t>(1, int64_t(std::lround(double(seconds) * 20.0)));
	m_scheduledTicks.push_back({due, pos});
	std::ranges::push_heap(m_scheduledTicks, std::greater<>{});
}

void Game::RunScheduledTicks() {
	if (m_scheduledTicks.empty() || !FeatureOn("vanilla:block_ticks") || !EnsureBlockTickTable())
		return;
	for (int budget = 1024; budget > 0 && !m_scheduledTicks.empty() && m_scheduledTicks.front().due <= m_tickCount; --budget) {
		std::ranges::pop_heap(m_scheduledTicks, std::greater<>{});
		const math::IVec3 p = m_scheduledTicks.back().pos;
		m_scheduledTicks.pop_back();
		if (!m_world->IsLoaded(p.x, p.y, p.z))
			continue; // chunk déchargé : les ticks aléatoires reprendront le bloc plus tard
		const voxel::BlockId id = m_world->GetBlock(p.x, p.y, p.z);
		if (id >= m_blockTickTable.size())
			continue;
		const std::string &name = m_content.blocks.Get(id).name;
		for (uint16_t handler : m_blockTickTable[id])
			m_pluginHost->RunBlockTick(handler, p.x, p.y, p.z, name);
	}
}

void Game::RandomBlockTicks() {
	if (!FeatureOn("vanilla:block_ticks") || !EnsureBlockTickTable())
		return;
	for (const math::FVector3 &f : FocusPoints())
		RandomBlockTicksAt(f);
}

void Game::RandomBlockTicksAt(const math::FVector3 &center) {
	const int radius = std::clamp(int(m_content.features.Number("vanilla:block_ticks", "radius", 2)), 0, 6);
	const int perChunk = std::clamp(int(m_content.features.Number("vanilla:block_ticks", "perChunk", 24)), 1, 512);
	const int span = (2 * radius + 1) * voxel::kChunkSize;
	const int vertical = std::min(span, 3 * voxel::kChunkSize);
	const int samples = (2 * radius + 1) * (2 * radius + 1) * 3 * perChunk;
	const math::IVec3 base = math::FloorToInt(center) - math::IVec3{span / 2, vertical / 2, span / 2};
	auto next = [this] { // xorshift64*
		m_blockTickRng ^= m_blockTickRng >> 12;
		m_blockTickRng ^= m_blockTickRng << 25;
		m_blockTickRng ^= m_blockTickRng >> 27;
		return m_blockTickRng * 0x2545F4914F6CDD1DULL;
	};
	struct Hit {
		int x, y, z;
		voxel::BlockId id;
	};
	std::vector<Hit> hits; // collectés d'abord : les gestionnaires modifient le monde
	for (int i = 0; i < samples; ++i) {
		const uint64_t r = next();
		const int x = base.x + int(r % uint64_t(span)), y = base.y + int((r >> 21) % uint64_t(vertical)), z = base.z + int((r >> 42) % uint64_t(span));
		if (!m_world->IsLoaded(x, y, z))
			continue;
		const voxel::BlockId id = m_world->GetBlock(x, y, z);
		if (id < m_blockTickTable.size() && !m_blockTickTable[id].empty())
			hits.push_back({x, y, z, id});
	}
	for (const Hit &h : hits) {
		if (m_world->GetBlock(h.x, h.y, h.z) != h.id)
			continue; // déjà changé par un gestionnaire précédent
		const std::string &name = m_content.blocks.Get(h.id).name;
		for (uint16_t handler : m_blockTickTable[h.id])
			m_pluginHost->RunBlockTick(handler, h.x, h.y, h.z, name);
	}
}

// ── Dégâts et mort ────────────────────────────────────────────────────────
void Game::DamageEntity(ecs::Entity e, float amount, ecs::Entity source, std::string_view cause) {
	if (!m_ecs.IsAlive(e) || amount <= 0.f)
		return;
	const math::FVector3 *from = nullptr;
	if (const auto *st = m_ecs.Get<voxel::Transform>(source))
		from = &st->position;
	if (IsPlayer(e) && e != m_player) { // joueur d'un serveur : comme s'il était le joueur courant
		WithPlayer(e, [&] { DamageEntity(e, amount, source, cause); });
		return;
	}
	if (e == m_player) {
		// Cause par défaut : le genre de l'agresseur (« vanilla:zombie »), affiché à la mort.
		std::string why(cause);
		if (why.empty())
			if (const auto *k = m_ecs.Get<voxel::Kind>(source))
				why = k->id;
		m_damageSource = source;
		const bool hurt = DamagePlayer(amount, why.empty() ? std::string_view("generic") : std::string_view(why));
		m_damageSource = {};
		if (!hurt)
			return;
	} else {
		auto *h = m_ecs.Get<voxel::Health>(e);
		if (!h || DamageRefused(e, amount, source, cause) || !(h = m_ecs.Get<voxel::Health>(e))) // relu : un gestionnaire a pu créer des entités
			return;
		h->current -= amount;
		m_hurtTimes[e.Bits()] = m_entityAnimTime; // clignote en rouge
		if (const auto *k = m_ecs.Get<voxel::Kind>(e))
			if (const auto it = m_content.contentDefs.find(std::format("entity:{}", k->id)); it != m_content.contentDefs.end() && it->second)
				if (const auto hurt = (*(*it->second)["sounds"])["hurt"]; hurt && hurt->IsString())
					if (const auto *t = m_ecs.Get<voxel::Transform>(e))
						PlaySound(std::string(hurt->AsString()), t->position, 0.8f);
	}
	// Recul : à l'opposé de la source.
	if (from)
		if (auto *v = m_ecs.Get<voxel::Velocity>(e))
			if (const auto *t = m_ecs.Get<voxel::Transform>(e)) {
				math::FVector3 d = t->position - *from;
				d.y = 0.f;
				const float len = std::sqrt(d.x * d.x + d.z * d.z);
				if (len > 1e-3f)
					v->value += math::FVector3{d.x / len * 5.f, 4.f, d.z / len * 5.f};
			}
	const Value target(double(e.Bits()));
	Emit("entity_damaged", Value(Map{{"entity", target}, {"target", target}, {"amount", Value(amount)},
													 {"source", source ? Value(double(source.Bits())) : Value()},
													 {"cause", Value(std::string(cause))}}));
	if (!IsPlayer(e))
		if (const auto *h = m_ecs.Get<voxel::Health>(e); h && h->current <= 0.f)
			KillEntity(e, source);
}

void Game::KillEntity(ecs::Entity e, ecs::Entity killer) {
	if (!m_ecs.IsAlive(e) || IsPlayer(e))
		return;
	const auto *k = m_ecs.Get<voxel::Kind>(e);
	const std::string kind = k ? k->id : std::string();
	const auto *t = m_ecs.Get<voxel::Transform>(e);
	const math::FVector3 at = t ? t->position : math::FVector3{};
	const Value entity(double(e.Bits()));
	// L'évènement peut annuler le butin (`return false`), pas la mort.
	const bool cancelled = Emit("entity_died", Value(Map{{"entity", entity}, {"e", entity}, {"kind", Value(kind)},
																		 {"killer", killer ? Value(double(killer.Bits())) : Value()},
																		 {"x", Value(at.x)}, {"y", Value(at.y)}, {"z", Value(at.z)}}));
	if (const auto it = m_content.contentDefs.find(std::format("entity:{}", kind)); it != m_content.contentDefs.end() && it->second) {
		const dataio::NodePtr &def = it->second;
		if (const auto death = (*(*def)["sounds"])["death"]; death && death->IsString())
			PlaySound(std::string(death->AsString()), at, 0.9f);
		if (!cancelled && FeatureOn("vanilla:loot")) {
			// « drops » : [["vanilla:item", n], …] ou [{"item": …, "count": n, "chance": p}, …].
			if (const auto drops = def->Get("drops"); drops && drops->IsArray()) {
				math::Rng rng(e.Bits() ^ uint64_t(m_tickCount));
				for (const auto &d : drops->AsArray()) {
					std::string_view item;
					int count = 1;
					float chance = 1.f;
					if (d && d->IsArray() && d->GetSize() >= 1) {
						item = (*d)[size_t(0)]->AsString();
						count = int((*d)[size_t(1)]->AsInt(1));
					} else if (d && d->IsObject()) {
						item = (*d)["item"]->AsString();
						count = int((*d)["count"]->AsInt(1));
						chance = (*d)["chance"]->AsFloat(1.f);
					}
					if (item.empty() || rng.NextFloat() > chance)
						continue;
					count = std::max(1, int(std::round(float(count) * (0.5f + rng.NextFloat())))); // ±50 %
					if (const ItemId id = m_content.FindItem(item))
						DropItem(id, count, at);
				}
			}
			if (const auto xp = def->Get("xp"); xp && xp->IsNumber())
				WithPlayer(killer, [&] { AddXp(int(xp->AsNumber())); });
		}
	}
	// Le cadavre reste affiché le temps de l'animation de mort (l'entité, elle, disparaît tout de suite).
	const auto *skin = m_ecs.Get<voxel::Skin>(e);
	if (t)
		if (const auto *body = m_ecs.Get<voxel::Body>(e))
			m_corpseAnims.push_back({kind, skin ? skin->id : std::string(), t->position, body->halfExtents, t->yaw, m_entityAnimTime, e.Bits()});
	m_entityEffects.erase(e.Bits());
	m_world->DespawnEntity(e);
}

// ── Objets au sol ─────────────────────────────────────────────────────────
ecs::Entity Game::DropItem(ItemId item, int count, const math::FVector3 &at) {
	if (item == 0 || count <= 0)
		return {};
	voxel::EntityRecord r;
	r.kind = std::string(kItemKind);
	r.position = at;
	r.halfExtents = {0.15f, 0.15f, 0.15f};
	r.health = r.maxHealth = 1.f;
	math::Rng rng(uint64_t(m_tickCount) * 2654435761u + item);
	r.velocity = {(rng.NextFloat() - 0.5f) * 3.f, 3.f + rng.NextFloat() * 2.f, (rng.NextFloat() - 0.5f) * 3.f};
	r.props = std::format(R"({{"item":"{}","count":{}}})", m_content.ItemName(item), count);
	return m_world->SpawnEntity(r);
}

void Game::TickItems() {
	if (!FeatureOn("vanilla:item_pickup"))
		return;
	const auto *pt = m_ecs.Get<voxel::Transform>(m_player);
	if (!pt || Dead() || Visitor() || !AllowedAction("action.pickup"))
		return;
	const float radius = float(m_content.features.Number("vanilla:item_pickup", "radius", 1.6));
	const float lifetime = float(m_content.features.Number("vanilla:item_pickup", "lifetime", 300));
	const float delay = float(m_content.features.Number("vanilla:item_pickup", "pickupDelay", 0.6));
	const float magnet = float(m_content.features.Number("vanilla:item_pickup", "magnet", 2.6));
	std::vector<ecs::Entity> items;
	m_world->ForEachEntityNear(pt->position, 1, [&](ecs::Entity e) {
		if (const auto *k = m_ecs.Get<voxel::Kind>(e); k && k->id == kItemKind)
			items.push_back(e);
	});
	for (ecs::Entity e : items) {
		const float now = float(m_tickCount) / 20.f;
		const float age = now - m_itemAges.try_emplace(e.Bits(), now).first->second;
		if (lifetime > 0.f && age > lifetime) {
			m_itemAges.erase(e.Bits());
			m_world->DespawnEntity(e);
			continue;
		}
		const auto *t = m_ecs.Get<voxel::Transform>(e);
		const auto *p = m_ecs.Get<voxel::Props>(e);
		if (!t || !p || age < delay)
			continue;
		const math::FVector3 toPlayer = pt->position - t->position;
		if (toPlayer.LengthSq() > radius * radius) {
			if (toPlayer.LengthSq() < magnet * magnet) // aspiré vers le joueur
				if (auto *v = m_ecs.Get<voxel::Velocity>(e))
					v->value = toPlayer.Normalized() * 5.f + math::FVector3{0.f, 1.2f, 0.f};
			continue;
		}
		auto j = dataio::ParseJson(p->json);
		if (!j)
			continue;
		const ItemId id = m_content.FindItem((*j.Value())["item"]->AsString());
		const int count = int((*j.Value())["count"]->AsInt(1));
		if (id == 0 || count <= 0) {
			m_world->DespawnEntity(e);
			continue;
		}
		const int left = Give(id, count);
		if (left == count)
			continue; // inventaire plein
		PlaySound(m_content.SoundFor("pickup"), m_camera.position, 0.6f);
		Emit("item_picked", Value(Map{{"player", Value(double(m_player.Bits()))},
													  {"item", Value(m_content.ItemName(id))},
													  {"count", Value(double(count - left))}}));
		if (left <= 0) {
			m_itemAges.erase(e.Bits());
			m_world->DespawnEntity(e);
		} else {
			m_ecs.Add(e, voxel::Props{std::format(R"({{"item":"{}","count":{}}})", m_content.ItemName(id), left)});
		}
	}
	// Âges des objets disparus (déchargés avec leur chunk) : oubliés.
	if (m_tickCount % 200 == 0)
	{
		std::erase_if(m_droppedItems, [&](const auto &kv) { return !m_ecs.IsAlive(ecs::Entity::FromBits(kv.first)); });
		std::erase_if(m_entityMotion, [&](const auto &kv) { return !m_ecs.IsAlive(ecs::Entity::FromBits(kv.first)); });
		std::erase_if(m_hurtTimes, [&](const auto &kv) { return m_entityAnimTime - kv.second > 1.f; });
		std::erase_if(m_itemAges, [&](const auto &kv) { return !m_ecs.IsAlive(ecs::Entity::FromBits(kv.first)); });
	}
}

} // namespace voxelia
