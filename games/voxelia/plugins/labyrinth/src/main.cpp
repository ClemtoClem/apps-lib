// Labyrinthe : partir du centre d'un dédale suspendu dans le vide, trouver le bord et sauter.
//
// Chaque partie a sa parcelle du monde : la ligne dit le décor et la taille, la colonne le numéro de la
// partie. Le dédale se déduit de la graine et de la parcelle, il n'y a donc rien à enregistrer.
#include <algorithm>
#include <format>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <math/math.hpp>
#include <voxelia/plugins/gen.hpp>
#include <voxelia/plugins/sdk.hpp>

using namespace voxelia::sdk;

namespace {

constexpr int kSpacing = 512, kFloor = 40;
constexpr std::string_view kPanel = "labyrinth", kForm = "labyrinth:menu", kRuns = "labyrinth:runs", kBest = "labyrinth:best", kChannel = "labyrinth";

enum class Look { Classic, Grassy, Glass, Cave, Club, Room };
struct Style {
	std::string_view id;
	Look look;
	int cell;	 ///< largeur d'un couloir
	int ceiling; ///< hauteur du plafond ; 0 : à ciel ouvert
};
constexpr Style kStyles[] = {{"classic", Look::Classic, 1, 0}, {"grassy", Look::Grassy, 1, 0}, {"glass", Look::Glass, 1, 0}, {"cave", Look::Cave, 3, 5}, {"club", Look::Club, 2, 10}, {"room", Look::Room, 2, 4}};
struct Size {
	std::string_view id;
	int cells;
};
constexpr Size kSizes[] = {{"easy", 41}, {"medium", 71}, {"hard", 121}};

struct Plot {
	int run = 0, style = 0, size = 0;
	friend auto operator<=>(const Plot &, const Plot &) = default;

	[[nodiscard]] const Style &Look() const { return kStyles[style]; }
	/// Les couloirs larges ont moins de cases, pour des dédales d'étendue comparable.
	[[nodiscard]] int Cells() const { return kSizes[size].cells / (Look().cell == 3 ? 2 : 1) | 1; }
	[[nodiscard]] int Span() const { return Cells() * Look().cell; }
	[[nodiscard]] Cell Corner() const { return {run * kSpacing, kFloor, (style * int(std::size(kSizes)) + size) * kSpacing}; }
	/// Case de départ : la case de couloir la plus proche du centre.
	[[nodiscard]] Vec3 Start() const {
		const double at = ((Cells() / 2 & ~1) + 0.5) * Look().cell;
		const Cell c = Corner();
		return {c.x + at, c.y + 1.0, c.z + at};
	}
};

/// Vrai : couloir. Les cases paires sont des salles, reliées par l'algorithme de Wilson : tous les
/// dédales possibles ont la même chance de sortir.
class Maze {
public:
	Maze(int cells, uint64_t seed) : m_cells(cells), m_open(size_t(cells) * size_t(cells)), m_random(seed) {
		const int rooms = cells / 2 + 1;
		std::vector<int> way(size_t(rooms) * size_t(rooms), -1);
		m_open[0] = true;
		for (int start = 1; start < rooms * rooms; ++start) {
			// Marche au hasard jusqu'au dédale ; repasser au même endroit efface la boucle.
			for (int at = start; !Room(at, rooms); at = Next(at, way[size_t(at)], rooms))
				do
					way[size_t(at)] = int(m_random() % 4);
				while (Next(at, way[size_t(at)], rooms) < 0);
			for (int at = start; !Room(at, rooms); at = Next(at, way[size_t(at)], rooms)) {
				const int x = at % rooms * 2, z = at / rooms * 2, d = way[size_t(at)];
				Dig(x, z);
				Dig(x + kDx[d], z + kDz[d]);
			}
		}
	}
	[[nodiscard]] bool Open(int x, int z) const { return x >= 0 && z >= 0 && x < m_cells && z < m_cells && m_open[size_t(z) * size_t(m_cells) + size_t(x)]; }

private:
	static constexpr int kDx[] = {1, -1, 0, 0}, kDz[] = {0, 0, 1, -1};

	[[nodiscard]] bool Room(int room, int rooms) const { return Open(room % rooms * 2, room / rooms * 2); }
	/// Salle voisine ; −1 hors du dédale.
	static int Next(int room, int way, int rooms) {
		const int x = room % rooms + kDx[way], z = room / rooms + kDz[way];
		return x < 0 || z < 0 || x >= rooms || z >= rooms ? -1 : z * rooms + x;
	}
	void Dig(int x, int z) { m_open[size_t(z) * size_t(m_cells) + size_t(x)] = true; }

	int m_cells;
	std::vector<bool> m_open;
	std::mt19937_64 m_random;
};

struct Mazes {
	std::map<Plot, Maze> byPlot;
};
const Maze &MazeOf(const Plot &plot, uint64_t seed) {
	auto &all = State<Mazes>().byPlot;
	if (const auto it = all.find(plot); it != all.end())
		return it->second;
	if (all.size() > 16)
		all.clear();
	uint64_t h = seed;
	for (const int v : {plot.run, plot.style, plot.size})
		h = core::Mix64(h ^ static_cast<uint64_t>(v + 1));
	return all.emplace(plot, Maze(plot.Cells(), h)).first->second;
}

BlockId Mine(std::string_view name) { return world::Id("labyrinth:" + std::string(name)); }

// ── Terrain ─────────────────────────────────────────────────────────────────

/// Une colonne du dédale. `open` : couloir ; (x, z) : position dans le monde.
void Column(const Style &style, const Maze &maze, int x, int z, int cx, int cz, bool centre) {
	const bool open = maze.Open(cx, cz);
	const auto up = [&](int from, int to, BlockId b) { gen::Fill({x, kFloor + from, z}, {x, kFloor + to, z}, b); };
	switch (style.look) {
	case Look::Classic: return open ? up(0, 0, Mine("classic_ground")) : up(0, 4, Mine("classic_wall"));
	case Look::Grassy: return open ? up(0, 0, Mine("grassy_grass")) : (up(0, 0, Mine("grassy_dirt")), up(1, 3, Mine("grassy_hedge")));
	case Look::Glass: return up(0, open ? 0 : 4, Mine("glass"));
	case Look::Cave: {
		const BlockId stone = Mine("cave_stone");
		if (!open)
			return up(0, style.ceiling, stone);
		up(0, 0, stone);
		up(style.ceiling, style.ceiling, stone);
		const double r = gen::Random(x, 0, z);
		if (!centre && r < 0.16) // le milieu du couloir reste libre
			up(1, 1, Mine(r < 0.08 ? "cave_rock" : "cave_rubble"));
		else if (!centre && r > 0.86)
			up(1, 1, world::Id("vanilla:torch"));
		return;
	}
	case Look::Club:
		up(0, 0, Mine(open ? "club_walkway" : "club_ground"));
		if (!open)
			up(1, 1, Mine("club_wall"));
		return up(style.ceiling, style.ceiling, Mine((x & 1) == 0 && (z & 1) == 0 ? "club_light" : "club_ceiling"));
	case Look::Room: {
		up(0, 0, Mine("room_wood"));
		const bool lamp = cx % 4 == 0 && cz % 4 == 0;
		up(style.ceiling, style.ceiling, Mine(!lamp ? "room_ceiling" : gen::Random(cx, 1, cz) < 0.75 ? "room_light" : "room_light_off"));
		if (!open) {
			up(1, 1, Mine("room_wall_down"));
			const int paper = gen::Random(cx, 2, cz) > 0.7 ? 1 + int(gen::Random(cx, 3, cz) * 7) : 1;
			up(2, 3, Mine("room_wall_" + std::to_string(paper)));
		}
		return;
	}
	}
}

void Generate() {
	const GenChunk &c = gen::Chunk();
	if (c.y > kFloor + 12 || c.y + gen::kSize <= kFloor)
		return;
	const Plot plot{math::FloorDiv(c.x, kSpacing), math::FloorDiv(c.z, kSpacing) / int(std::size(kSizes)), math::FloorDiv(c.z, kSpacing) % int(std::size(kSizes))};
	if (c.x < 0 || c.z < 0 || plot.style >= int(std::size(kStyles)))
		return;
	const Style &style = plot.Look();
	const Maze &maze = MazeOf(plot, c.seed);
	const Cell corner = plot.Corner();
	const int span = plot.Span();
	for (int z = std::max(c.z, corner.z); z < std::min(c.z + gen::kSize, corner.z + span); ++z)
		for (int x = std::max(c.x, corner.x); x < std::min(c.x + gen::kSize, corner.x + span); ++x) {
			const int dx = x - corner.x, dz = z - corner.z;
			Column(style, maze, x, z, dx / style.cell, dz / style.cell, style.cell == 3 && (dx % 3 == 1 || dz % 3 == 1));
			// Le club est fermé par un rideau que l'on traverse.
			if (style.look == Look::Club && (dx == 0 || dz == 0 || dx == span - 1 || dz == span - 1)) {
				gen::Fill({x, kFloor + 3, z}, {x, kFloor + style.ceiling - 1, z}, Mine("club_ceiling"));
				if (maze.Open(dx / style.cell, dz / style.cell))
					gen::Fill({x, kFloor + 1, z}, {x, kFloor + 2, z}, Mine("club_edge"));
			}
		}
}

// ── Partie ──────────────────────────────────────────────────────────────────

struct Run {
	Plot plot;
	int64_t since = 0;
	bool playing = false;
};
struct Game {
	std::map<std::string, Run> runs; ///< par joueur
};

bool Active() { return world::Generator() == "labyrinth:maze" && world::Dimension() == world::DefaultDimension(); }
std::string Key(const Plot &p) { return std::format("{}.{}", kStyles[p.style].id, kSizes[p.size].id); }
std::string StyleName(int i) { return i18n::Msg("plugin.labyrinth.style." + std::string(kStyles[i].id)); }
std::string SizeName(int i) { return i18n::Msg("plugin.labyrinth.size." + std::string(kSizes[i].id)); }
std::string Clock(double seconds) { return std::format("{}:{:04.1f}", int(seconds) / 60, seconds - 60 * (int(seconds) / 60)); }
std::string Minutes(double seconds) { return std::format("{}:{:02}", int(seconds) / 60, int(seconds) % 60); }
double Seconds(const Run &r) { return double(game::Tick() - r.since) / 20; }

void Music(std::string_view name) { game::Ambient("labyrinth:" + std::string(name), 0.5, {.channel = std::string(kChannel), .loop = true, .music = true}); }

void Menu(Entity p) {
	List styles, styleNames, sizes, sizeNames;
	for (int i = 0; i < int(std::size(kStyles)); ++i)
		styles.emplace_back(kStyles[i].id), styleNames.emplace_back(StyleName(i));
	for (int i = 0; i < int(std::size(kSizes)); ++i)
		sizes.emplace_back(kSizes[i].id), sizeNames.emplace_back(SizeName(i));
	const Plot last = State<Game>().runs[entity::PlayerName(p)].plot;
	game::OpenUi(p, "form", {{"id", kForm}, {"title", i18n::Msg("plugin.labyrinth.form.title")}, {"description", i18n::Msg("plugin.labyrinth.form.help")}, {"submit", i18n::Msg("plugin.labyrinth.form.play")},
							 {"fields", List{Map{{"id", "style"}, {"type", "choice"}, {"label", i18n::Msg("plugin.labyrinth.form.style")}, {"options", std::move(styles)}, {"labels", std::move(styleNames)}, {"default", kStyles[last.style].id}},
											 Map{{"id", "size"}, {"type", "choice"}, {"label", i18n::Msg("plugin.labyrinth.form.size")}, {"options", std::move(sizes)}, {"labels", std::move(sizeNames)}, {"default", kSizes[last.size].id}}}}});
}

void Place(Entity p, const Plot &plot) {
	entity::SetVelocity(p, {});
	entity::SetPos(p, plot.Start());
	player::SetSpawn(plot.Start());
}

bool Begin(Entity p, std::string_view style, std::string_view size) {
	const auto s = std::ranges::find(kStyles, style, &Style::id);
	const auto z = std::ranges::find(kSizes, size, &Size::id);
	if (s == std::end(kStyles) || z == std::end(kSizes))
		return false;
	const int run = world::Data(kRuns).AsInt() + 1;
	world::SetData(kRuns, run);
	Run &r = State<Game>().runs[entity::PlayerName(p)];
	r = {{run, int(s - kStyles), int(z - kSizes)}, game::Tick(), true};
	player::SetMode("survival"); // voler serait tricher
	player::SetHunger(20);
	Place(p, r.plot);
	Music(style);
	game::Title(p, StyleName(r.plot.style), i18n::Msg("plugin.labyrinth.msg.start"), 3);
	return true;
}

void Win(Entity p, Run &r) {
	r.playing = false;
	const double time = Seconds(r);
	const std::string key = std::string(kBest) + "." + Key(r.plot);
	const double best = world::Data(key).AsNumber();
	const bool record = best <= 0 || time < best;
	if (record)
		world::SetData(key, time);
	game::Sound("labyrinth:win", entity::Pos(p));
	game::Title(p, i18n::Msg("plugin.labyrinth.msg.won"), i18n::Msg(record ? "plugin.labyrinth.msg.record" : "plugin.labyrinth.msg.time", Clock(time)), 4);
	Place(p, r.plot);
	Music("main");
	(void)voxel::After(2.5, [p] {
		if (entity::Exists(p))
			Menu(p);
	});
}

void Watch(double) {
	if (!Active())
		return;
	for (const Entity p : entity::Players()) {
		Run &r = State<Game>().runs[entity::PlayerName(p)];
		if (entity::Pos(p).y > kFloor - 12)
			continue;
		if (r.playing)
			Win(p, r);
		else
			Place(p, r.plot);
	}
}

void Tick() {
	if (!Active())
		return;
	for (const Entity p : entity::Players()) {
		const Run &r = State<Game>().runs[entity::PlayerName(p)];
		if (!r.playing)
			continue;
		const double best = world::Data(std::string(kBest) + "." + Key(r.plot)).AsNumber();
		game::Board(p, kPanel, StyleName(r.plot.style),
					{{i18n::Msg("plugin.labyrinth.board.size"), SizeName(r.plot.size)}, {i18n::Msg("plugin.labyrinth.board.time"), Minutes(Seconds(r))}, {i18n::Msg("plugin.labyrinth.board.best"), best > 0 ? Clock(best) : "—"}});
		// Dans la demeure, les lampes grillent de temps en temps près du joueur.
		if (r.plot.Look().look != Look::Room || Random() > 0.08)
			continue;
		const Vec3 at = entity::Pos(p);
		const Cell lamp{Floor(at.x) + RandomInt(17) - 8, kFloor + r.plot.Look().ceiling, Floor(at.z) + RandomInt(17) - 8};
		if (world::Loaded(lamp) && world::Get(lamp) == "labyrinth:room_light") {
			world::Set(lamp, "labyrinth:room_light_off");
			game::Sound("labyrinth:lamp_breaks", lamp.Center(), 0.3);
		}
	}
}

/// Le dédale ne se casse pas : on en sort par le bord.
bool Untouched(const Event &) { return !Active() || game::Creative(); }

void Init() {
	voxel::Generator("maze", Generate, {.spawn = [] {
											const Vec3 at = Plot{}.Start();
											return Cell{Floor(at.x), Floor(at.y), Floor(at.z)};
										},
										.biome = [](int, int) { return std::optional<std::string>("vanilla:plains"); }});
	voxel::On("player_join", [](const Event &ev) {
		if (!Active())
			return;
		const Entity p = ev.Ent("player");
		Place(p, State<Game>().runs[entity::PlayerName(p)].plot);
		Music("main");
		(void)voxel::After(1.5, [p] {
			if (entity::Exists(p) && !State<Game>().runs[entity::PlayerName(p)].playing)
				Menu(p);
		});
	});
	voxel::On("form_submit", [](const Event &ev) {
		if (ev.Str("form") == kForm)
			(void)Begin(ev.Ent("player"), ev["v"].Str("style"), ev["v"].Str("size"));
	});
	voxel::On("block_break", Untouched);
	voxel::On("block_place", Untouched);
	voxel::On("entity_damage", [](const Event &ev) { return !Active() || ev.Str("cause") != "fall"; });
	voxel::System("labyrinth", Watch, {.perPlayer = true});
	(void)voxel::Every(0.5, Tick);
	voxel::Command("maze", i18n::Msg("plugin.labyrinth.command.maze.usage"), i18n::Msg("plugin.labyrinth.command.maze.description"), {}, [](Entity p, const Args &args) {
		if (!Active())
			return i18n::Msg("plugin.labyrinth.msg.other_world");
		if (args.empty()) {
			Menu(p);
			return std::string();
		}
		if (Begin(p, args[0], args.size() > 1 ? args[1] : "easy"))
			return std::string();
		std::string all;
		for (const Style &s : kStyles)
			all += (all.empty() ? "" : ", ") + std::string(s.id);
		return i18n::Msg("plugin.labyrinth.msg.unknown", all);
	});
}

} // namespace

VOXELIA_PLUGIN(Init)
