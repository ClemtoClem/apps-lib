// Arènes (config.json, « bomber.arenas ») : choix, pose des blocs, lecture des cases, menu.
#include "bomber.hpp"

namespace bomber {

namespace {

constexpr int kReach = 21, kGallery = kFloor + 12;
constexpr std::string_view kForm = "bomber:menu";

/// Ce que vaut chaque bloc : lu une fois, les cases sont interrogées des milliers de fois par seconde.
struct Legend {
	std::map<BlockId, Tile> tiles;
	std::map<BlockId, Power> prizes;
	std::map<BlockId, Ground> grounds;
	std::vector<Spot> floors;
};
const Legend &Read() {
	Legend &l = State<Legend>();
	if (!l.tiles.empty())
		return l;
	for (const std::string &id : content::Ids("block", "bomber")) {
		const BlockId b = world::Id(id);
		const auto tag = [&](std::string_view t) { return content::BlockHasTag(id, t); };
		l.tiles[b] = tag("bomber_power") ? Tile::Prize : tag("bomber_blast") ? Tile::Flame : tag("bomber_barrier") ? Tile::Barrier : tag("bomber_crate") ? Tile::Crate : tag("bomber_breakable") ? Tile::Breakable : Tile::Solid;
		if (tag("bomber_floor"))
			l.grounds[b] = tag("bomber_arrow") ? Ground::Arrow : tag("bomber_mortar") ? Ground::Mortar : Ground::Plain;
	}
	for (size_t p = 0; p < kPowers; ++p)
		l.prizes[world::Id(PowerBlock(Power(p)))] = Power(p);
	return l;
}

struct Piece {
	std::string block;
	int turn = 0;
};
Piece PieceOf(char c, bool forest) {
	const std::string p = forest ? "bomber:forest_" : "bomber:";
	switch (c) {
	case '.': return {p + "floor"};
	case '#': return {p + "wall"};
	case 'b': return {p + "brick"};
	case 'c': return {p + "crate"};
	case '~': return {p + "ice"};
	case 'm': return {p + "mortar"};
	case '^': return {p + "arrow", 0};
	case '>': return {p + "arrow", 1};
	case 'v': return {p + "arrow", 2};
	case '<': return {p + "arrow", 3};
	default: return {"vanilla:air"};
	}
}

std::string TitleOf(const Value &arena) { return i18n::Text(arena.Str("name")); }

/// Arène demandée, sinon tirée au sort parmi celles qui ont assez de places.
Value Pick(int players, int fighters) {
	Match &m = Now();
	const Value all = content::Config("bomber.arenas");
	const std::string wanted = std::exchange(m.choice.arena, {});
	std::vector<Value> large, fair;
	for (const Value &a : all.Items()) {
		if (a.Str("id") == wanted)
			return a;
		const int places = int(a["spawns"].Items().size());
		if (places < players || a.Str("id") == m.arena.id)
			continue;
		large.push_back(a);
		if (places >= fighters && places <= std::max(4, fighters * 2)) // ni trop peu de places, ni trop vide
			fair.push_back(a);
	}
	return !fair.empty() ? RandomOf(fair) : !large.empty() ? RandomOf(large) : all[0];
}

} // namespace

bool Active() { return world::Generator() == "bomber:arenas" && world::Dimension() == world::DefaultDimension(); }

Tile TileAt(Spot s) {
	const BlockId b = world::At(s.x, kStand, s.z);
	if (b == kAir)
		return Tile::Empty;
	const auto &tiles = Read().tiles;
	const auto it = tiles.find(b);
	return it != tiles.end() ? it->second : Tile::Solid;
}

std::optional<Power> PrizeAt(Spot s) {
	const auto &prizes = Read().prizes;
	const auto it = prizes.find(world::At(s.x, kStand, s.z));
	return it != prizes.end() ? std::optional(it->second) : std::nullopt;
}

Ground GroundAt(Spot s) {
	const BlockId b = world::At(s.x, kFloor, s.z);
	if (b == kAir)
		return Ground::None;
	const auto &grounds = Read().grounds;
	const auto it = grounds.find(b);
	return it != grounds.end() ? it->second : Ground::Plain;
}

int ArrowAt(Spot s) { return world::Param(s.x, kFloor, s.z) & 3; }

std::vector<Spot> Floors() { return Read().floors; }

void SetTile(Spot s, std::string_view block) { (void)world::Set(s.Up(), block); }

bool Ready() {
	for (const int x : {-kReach, 0, kReach})
		for (const int z : {-kReach, 0, kReach})
			if (!world::Loaded(x, kFloor, z) || !world::Loaded(x, kGallery + 4, z))
				return false;
	return true;
}

Vec3 Gallery() { return {0.5 + Random() * 3 - 1.5, kGallery + 1.95, 0.5 + Random() * 3 - 1.5}; }

void Build(int players, int fighters) {
	Match &m = Now();
	const Value a = Pick(players, fighters);
	const std::string theme = std::exchange(m.choice.theme, {});
	const bool forest = theme.empty() ? voxel::Setting("forest").Truthy() && m.round % 2 == 1 : theme == "forest";
	const Value layers = a["layers"];
	std::array<std::vector<std::string>, 2> rows;
	for (size_t y = 0; y < rows.size(); ++y)
		rows[y] = Strings(layers[y]);
	m.arena = {.id = a.Str("id"), .title = TitleOf(a), .author = a.Str("author")};
	m.arena.size = {rows[0].empty() ? 0 : int(rows[0][0].size()), int(rows[0].size())};
	m.arena.corner = {-m.arena.size.x / 2, -m.arena.size.z / 2};
	for (const Value &s : a["spawns"].Items())
		m.arena.starts.push_back(m.arena.corner + Spot{s[0].AsInt(), s[2].AsInt()});

	(void)Read();
	auto &floors = State<Legend>().floors;
	floors.clear();
	std::map<char, std::pair<BlockId, int>> pieces;
	const auto piece = [&](char c) {
		const auto it = pieces.find(c);
		if (it != pieces.end())
			return it->second;
		const Piece p = PieceOf(c, forest);
		return pieces.emplace(c, std::pair{world::Id(p.block), p.turn}).first->second;
	};
	for (int z = -kReach; z <= kReach; ++z)
		for (int x = -kReach; x <= kReach; ++x)
			for (int y = 0; y < 2; ++y) {
				const int row = z - m.arena.corner.z, column = x - m.arena.corner.x;
				const auto &layer = rows[size_t(y)];
				const char c = row >= 0 && row < int(layer.size()) && column >= 0 && column < int(layer[size_t(row)].size()) ? layer[size_t(row)][size_t(column)] : ' ';
				const auto [block, turn] = piece(c);
				if (world::At(x, kFloor + y, z) != block || world::Param(x, kFloor + y, z) != turn)
					(void)world::Set(x, kFloor + y, z, block, turn);
				if (y == 0 && c != ' ')
					floors.push_back({x, z});
			}
	(void)world::Fill({-4, kGallery, -4}, {4, kGallery + 4, 4}, "bomber:barrier", "hollow");
	// Ce qu'un arrêt brutal de la partie précédente aurait laissé.
	for (const Entity e : world::Near({0.5, kFloor, 0.5}, 64, "#bomber"))
		entity::Remove(e);
}

std::string ArenaList() {
	std::string out;
	const Value all = content::Config("bomber.arenas");
	for (const Value &a : all.Items())
		out += (out.empty() ? "" : ", ") + a.Str("id");
	return out;
}

void OpenMenu(Entity p) {
	const auto choice = [](std::string_view id, std::string_view label, List options, List labels, Value value) {
		return Map{{"id", id}, {"type", "choice"}, {"label", i18n::Msg("plugin.bomber.form." + std::string(label))}, {"options", std::move(options)}, {"labels", std::move(labels)}, {"default", std::move(value)}};
	};
	List arenas{""}, titles{i18n::Msg("plugin.bomber.form.random")}, counts, countNames, skills, skillNames;
	const Value all = content::Config("bomber.arenas");
	for (const Value &a : all.Items())
		arenas.emplace_back(a.Str("id")), titles.emplace_back(TitleOf(a));
	for (int i = 0; i <= 11; ++i)
		counts.emplace_back(std::to_string(i)), countNames.emplace_back(std::to_string(i));
	for (int i = 1; i <= 3; ++i)
		skills.emplace_back(std::to_string(i)), skillNames.emplace_back(i18n::Msg("plugin.bomber.skill." + std::to_string(i)));
	const Choice &now = Now().choice;
	game::OpenUi(p, "form", {{"id", kForm}, {"title", i18n::Msg("plugin.bomber.form.title")}, {"description", i18n::Msg("plugin.bomber.form.help")}, {"submit", i18n::Msg("plugin.bomber.form.play")},
							 {"fields", List{choice("arena", "arena", std::move(arenas), std::move(titles), ""),
											 choice("theme", "theme", List{"", "classic", "forest"}, List{i18n::Msg("plugin.bomber.form.random"), i18n::Msg("plugin.bomber.theme.classic"), i18n::Msg("plugin.bomber.theme.forest")}, ""),
											 choice("rivals", "rivals", std::move(counts), std::move(countNames), std::to_string(now.rivals.value_or(voxel::Setting("rivals").AsInt(3)))),
											 choice("skill", "skill", std::move(skills), std::move(skillNames), std::to_string(Skill()))}}});
}

void RegisterArena() {
	voxel::Generator("arenas", [] {}, {.spawn = [] { return Cell{0, kGallery + 1, 0}; }, .biome = [](int, int) { return std::optional<std::string>("vanilla:plains"); }});
}

} // namespace bomber
