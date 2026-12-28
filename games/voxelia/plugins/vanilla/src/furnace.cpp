// Établi et four.
//
// Établi (config « crafting.tableStation ») : clic droit, l'inventaire et la fabrication s'ouvrent.
//
// Four : tout bloc dont la définition porte « furnace » :
//
//   "furnace": {"title": "Four", "off": "vanilla:furnace", "lit": "vanilla:furnace_lit", "speed": 1}
//
// Trois cases : à cuire, combustible, résultat. Il cuit aussi fenêtre fermée, tant que sa zone est chargée ;
// contenu et avancement sont gardés avec le monde. Les cuissons sont les recettes « smelting » ; la durée d'un
// combustible est « burnTime » (secondes) dans sa définition, sinon elle dépend de ses étiquettes.
#include <set>
#include <utility>

#include "vanilla.hpp"

namespace vanilla {

namespace {

constexpr double kStep = 0.25, kSaveEvery = 5; // secondes
constexpr double kReach = 8;				   // plus loin, la fenêtre se ferme

struct Stack {
	std::string item;
	int count = 0;
	[[nodiscard]] bool Empty() const noexcept { return count <= 0; }
};
struct Furnace {
	Cell at;
	Stack input, fuel, output;
	double fire = 0, fireTotal = 0, progress = 0; ///< secondes de feu restantes, du combustible, de cuisson
};
struct Viewer {
	std::string key, shown;
	Entity player;
};
struct Furnaces {
	std::map<std::string, Furnace> loaded;
	std::optional<std::set<std::string>> active; ///< allumés ou prêts à cuire
	std::map<std::string, Viewer> viewers;		 ///< par nom de joueur
	std::optional<std::map<std::string, std::string, std::less<>>> smelts;
	std::map<std::string, double, std::less<>> burnTimes;
	double clock = 0, sinceSave = 0;
};

Value FurnaceDef(Cell c) { return BlockDef(world::Get(c))["furnace"]; }
std::string KeyOf(Cell c) { return std::format("furnace:{},{},{}", c.x, c.y, c.z); }
bool IsFurnaceKey(std::string_view id) { return id.starts_with("furnace:"); }
Cell CellOfKey(std::string_view key) {
	const Args p = Split(key.substr(key.find(':') + 1), ',');
	auto at = [&](size_t i) { return i < p.size() ? static_cast<int>(ToNumber(p[i]).value_or(0)) : 0; };
	return {at(0), at(1), at(2)};
}

// ── Recettes et combustibles ────────────────────────────────────────────────

Value ItemDef(std::string_view item) {
	const Value def = content::Get("item", item);
	return def ? def : BlockDef(item);
}
/// Résultat de la cuisson ; vide : l'objet ne se cuit pas.
std::string ResultOf(std::string_view item) {
	auto &smelts = State<Furnaces>().smelts;
	if (!smelts) {
		smelts.emplace();
		for (const std::string &id : content::Ids("recipe"))
			if (const Value r = content::Get("recipe", id); r.Str("type") == "smelting")
				smelts->insert_or_assign(r.Str("input"), r.Str("result"));
	}
	const auto it = smelts->find(item);
	return it == smelts->end() ? std::string() : it->second;
}
double BurnTime(const std::string &item) {
	const auto [it, added] = State<Furnaces>().burnTimes.try_emplace(item, 0.0);
	if (added) {
		const Value def = ItemDef(item);
		it->second = def["burnTime"] ? def.Num("burnTime") : !def["tags"].Contains("fuel") ? 0 : def["tags"].Contains("wool") ? 5 : 15;
	}
	return it->second;
}
double CookSeconds(const Value &def) { return features::Num("vanilla:furnace", "cookTime", 10) / def.Num("speed", 1); }

// ── État ────────────────────────────────────────────────────────────────────

void SetItems(Furnace &f, const Value &items) {
	f.input = f.fuel = f.output = {};
	Stack *slots[] = {&f.input, &f.fuel, &f.output};
	for (const Value &it : items.Items())
		if (const int slot = it[0].AsInt(-1); slot >= 0 && slot < 3)
			*slots[slot] = {std::string(it[1].AsString()), it[2].AsInt()};
}
Value ItemsOf(const Furnace &f) {
	List out;
	int slot = 0;
	for (const Stack *s : {&f.input, &f.fuel, &f.output}) {
		if (!s->Empty())
			out.push_back(List{slot, s->item, s->count});
		++slot;
	}
	return out;
}

Furnace &At(const std::string &key) {
	const auto [it, added] = State<Furnaces>().loaded.try_emplace(key);
	Furnace &f = it->second;
	if (added) {
		f.at = CellOfKey(key);
		const Value d = world::Data(key);
		SetItems(f, d["items"]);
		f.fire = d.Num("fuel");
		f.fireTotal = d.Num("total");
		f.progress = d.Num("progress");
	}
	return f;
}
void Save(const std::string &key, const Furnace &f) {
	world::SetData(key, Map{{"x", f.at.x}, {"y", f.at.y}, {"z", f.at.z}, {"items", ItemsOf(f)}, {"fuel", f.fire}, {"total", f.fireTotal}, {"progress", f.progress}});
}

std::set<std::string> &Active() {
	auto &active = State<Furnaces>().active;
	if (!active) {
		const auto saved = Strings(world::Data("furnaces"));
		active.emplace(saved.begin(), saved.end());
	}
	return *active;
}
void SaveActive() { world::SetData("furnaces", List(Active().begin(), Active().end())); }
void Wake(const std::string &key) {
	if (Active().insert(key).second)
		SaveActive();
}

// ── Cuisson ─────────────────────────────────────────────────────────────────

bool CanCook(const Furnace &f) {
	if (f.input.Empty())
		return false;
	const std::string result = ResultOf(f.input.item);
	return !result.empty() && (f.output.Empty() || (f.output.item == result && f.output.count < ItemDef(result).Int("maxStack", 64)));
}

/// Un pas de cuisson. Rend vrai tant que le four a quelque chose à faire.
bool Step(Furnace &f, double dt, double cookTime) {
	const bool ready = CanCook(f);
	if (f.fire <= 0 && ready && !f.fuel.Empty() && BurnTime(f.fuel.item) > 0) {
		f.fire = f.fireTotal = BurnTime(f.fuel.item);
		const std::string left = ItemDef(f.fuel.item).Str("emptiesTo"); // seau de lave → seau vide
		if (--f.fuel.count <= 0)
			f.fuel = left.empty() ? Stack{} : Stack{left, 1};
	}
	if (f.fire <= 0) {
		f.progress = 0;
		return false;
	}
	f.fire = std::max(0.0, f.fire - dt);
	if (!ready) {
		f.progress = 0;
		return true;
	}
	f.progress += dt;
	if (f.progress >= cookTime) {
		f.progress = 0;
		f.output = {ResultOf(f.input.item), f.output.Empty() ? 1 : f.output.count + 1};
		if (--f.input.count <= 0)
			f.input = {};
		game::Sound("cook", f.at.Center(), 0.5);
	}
	return true;
}

// ── Fenêtre ─────────────────────────────────────────────────────────────────

std::string TitleOf(const Furnace &f, const Value &def) {
	const std::string name = TitleMessage(def["off"].AsString(), def["title"].AsString());
	const bool cooking = CanCook(f);
	const int fire = static_cast<int>(std::ceil(f.fire));
	if (f.fire > 0 && cooking)
		return i18n::Msg("plugin.vanilla.msg.furnace.cooking", name, Floor(100 * f.progress / CookSeconds(def)), fire);
	if (f.fire > 0)
		return i18n::Msg("plugin.vanilla.msg.furnace.burning", name, fire);
	if (!f.input.Empty() && ResultOf(f.input.item).empty())
		return i18n::Msg("plugin.vanilla.msg.furnace.not_cookable", name);
	if (cooking && (f.fuel.Empty() || BurnTime(f.fuel.item) == 0))
		return i18n::Msg("plugin.vanilla.msg.furnace.no_fuel", name);
	return name;
}

/// Rouverte seulement quand son titre ou son contenu a changé.
void Show(Entity player, const std::string &key, const Furnace &f, const Value &def) {
	const std::string title = TitleOf(f, def);
	const Value items = ItemsOf(f);
	std::string now = title + items.ToString();
	Viewer &w = State<Furnaces>().viewers[entity::PlayerName(player)];
	if (w.key == key && w.shown == now)
		return;
	w = {key, std::move(now), player};
	game::OpenUi(player, "slots", {{"id", key}, {"title", title}, {"columns", 3}, {"slots", 3}, {"items", items},
								   {"labels", List{i18n::Msg("plugin.vanilla.msg.furnace.slot.input"), i18n::Msg("plugin.vanilla.msg.furnace.slot.fuel"), i18n::Msg("plugin.vanilla.msg.furnace.slot.output")}}});
}

/// Contenu changé par un joueur.
void Store(const std::string &key, const Value &items) {
	auto &loaded = State<Furnaces>().loaded;
	const auto it = loaded.find(key);
	if (it == loaded.end())
		return;
	Furnace &f = it->second;
	const std::string before = f.input.item;
	SetItems(f, items);
	if (f.input.Empty() || f.input.item != before) // autre objet à cuire : la cuisson recommence
		f.progress = 0;
	// Combustible rangé d'un Maj+clic : il va dans sa case, en échange de ce qui s'y trouvait par erreur.
	const bool misplaced = !f.input.Empty() && ResultOf(f.input.item).empty() && BurnTime(f.input.item) > 0;
	if (misplaced && (f.fuel.Empty() || (BurnTime(f.fuel.item) == 0 && !ResultOf(f.fuel.item).empty())))
		std::swap(f.input, f.fuel);
	Save(key, f);
	Wake(key);
}

void SetLit(const Furnace &f, const Value &def, bool lit) {
	const std::string want = def.Str(lit ? "lit" : "off");
	if (!want.empty() && world::Get(f.at) != want)
		world::Set(f.at, want, world::Param(f.at));
}

void CookAll(double elapsed, bool saveNow) {
	const bool enabled = features::Enabled("vanilla:furnace");
	const size_t before = Active().size();
	const std::vector<std::string> keys(Active().begin(), Active().end());
	for (const std::string &key : keys) {
		const Cell at = CellOfKey(key);
		if (!world::Loaded(at))
			continue;
		const Value def = FurnaceDef(at);
		if (!def) { // four détruit
			Active().erase(key);
			continue;
		}
		Furnace &f = At(key);
		const bool on = enabled && Step(f, elapsed, CookSeconds(def));
		SetLit(f, def, on && f.fire > 0);
		if (!on)
			Active().erase(key);
		if (saveNow || !on)
			Save(key, f);
	}
	if (Active().size() != before)
		SaveActive();
}

/// Fenêtres ouvertes : tenues à jour ; four détruit ou joueur parti, elles se ferment.
void UpdateViewers() {
	const auto viewers = State<Furnaces>().viewers;
	for (const auto &[name, w] : viewers) {
		if (!entity::Exists(w.player)) {
			State<Furnaces>().viewers.erase(name);
			continue;
		}
		const Furnace &f = At(w.key);
		const Value def = FurnaceDef(f.at);
		if (def && DistanceSq(entity::Pos(w.player), f.at.Center()) <= kReach * kReach) {
			Show(w.player, w.key, f, def);
			continue;
		}
		State<Furnaces>().viewers.erase(name);
		game::CloseUi(w.player);
	}
}

} // namespace

void RegisterFurnace() {
	voxel::On("block_use", [](const Event &ev) {
		const Entity actor = ev.Ent("actor");
		if (entity::Sneaking(actor))
			return true;
		if (ev.Str("block") == content::Config("crafting.tableStation").AsString() && features::Enabled("vanilla:crafting_table")) {
			player::Inventory();
			return false;
		}
		const Value def = FurnaceDef(ev.Root());
		if (!def || !features::Enabled("vanilla:furnace"))
			return true;
		const std::string key = KeyOf(ev.Root());
		State<Furnaces>().viewers.erase(entity::PlayerName(actor));
		Wake(key);
		Show(actor, key, At(key), def);
		return false;
	});

	voxel::On("slots_changed", [](const Event &ev) {
		if (!IsFurnaceKey(ev.Str("id")))
			return;
		Store(ev.Str("id"), ev["items"]);
		UpdateViewers(); // cases rangées autrement : la fenêtre le montre tout de suite
	});
	voxel::On("slots_closed", [](const Event &ev) {
		if (!IsFurnaceKey(ev.Str("id")))
			return;
		Store(ev.Str("id"), ev["items"]);
		State<Furnaces>().viewers.erase(entity::PlayerName(ev.Ent("player")));
	});

	voxel::System("furnaces", [](double dt) {
		Furnaces &s = State<Furnaces>();
		s.clock += dt;
		if (s.clock < kStep)
			return;
		const double elapsed = std::exchange(s.clock, 0.0);
		s.sinceSave += elapsed;
		const bool saveNow = s.sinceSave >= kSaveEvery;
		if (saveNow)
			s.sinceSave = 0;
		CookAll(elapsed, saveNow);
		UpdateViewers();
	});

	// Cassé : le contenu tombe, même en créatif. Posé : le four est vide.
	voxel::On("block_broken", [](const Event &ev) {
		if (!BlockDef(ev.Str("block"))["furnace"])
			return;
		const std::string key = KeyOf(ev.At());
		const Furnace f = At(key);
		// Vidé avant de fermer les fenêtres : leur fermeture enregistre leur contenu.
		Furnaces &s = State<Furnaces>();
		s.loaded.erase(key);
		std::vector<Entity> close;
		std::erase_if(s.viewers, [&](const auto &entry) {
			const bool here = entry.second.key == key;
			if (here)
				close.push_back(entry.second.player);
			return here;
		});
		std::ranges::for_each(close, game::CloseUi);
		for (const Stack *stack : {&f.input, &f.fuel, &f.output})
			if (!stack->Empty())
				world::Drop(stack->item, stack->count, ev.At().Center() - Vec3{0, 0.1, 0});
		world::SetData(key, {});
	});
	voxel::On("block_placed", [](const Event &ev) {
		if (!BlockDef(ev.Str("block"))["furnace"])
			return;
		State<Furnaces>().loaded.erase(KeyOf(ev.At()));
		world::SetData(KeyOf(ev.At()), {});
	});

	// Chaque dimension a ses propres fours.
	voxel::On("dimension_changed", [](const Event &) {
		Furnaces &s = State<Furnaces>();
		s.loaded.clear();
		s.active.reset();
		s.viewers.clear();
	});
}

} // namespace vanilla
