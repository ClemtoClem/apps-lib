#include "maze.hpp"

#include <map>

#include <voxelia/plugins/gen.hpp>

namespace backrooms {

namespace {

using MaybeBlock = std::optional<BlockId>;

/// Usages du hasard d'une cellule : chacun a son propre tirage.
enum Dice : int { kWall = 1, kDoor = 3, kDoorPlace = 5, kStairs = 9, kPool = 12, kVent = 13, kExit = 20 };

/// Matériaux et habillage d'un étage (« levels »).
struct Level {
	std::string biome;
	int lightEvery = 4;
	double dark = 0, half = 0, automatic = 0, ventChance = 0, wallChance = 0.5, waterChance = 0;
	bool open = false, hanging = false;
	BlockId floor = kAir, wall = kAir, ceiling = kAir, light = kAir;
	MaybeBlock lightOff, lightHalf, lightAuto, vent, pillar, trim, water;
	std::vector<gen::Ore> wear;
};

struct Shaft {
	std::string id;
	int cx = 0, cz = 0, first = 0, last = 0, pit = 0, overrun = 0;
	BlockId wall = kAir, motor = kAir, door = kAir, doorTop = kAir, frame = kAir, call = kAir, display = kAir, arrow = kAir;
};

BlockId ReadBlock(const Value &name, std::string_view plugin) { return world::Id(Qualify(name.AsString(), plugin)); }
MaybeBlock ReadOptional(const Value &name, std::string_view plugin) { return name ? std::optional(ReadBlock(name, plugin)) : std::nullopt; }

/// Nombre, ou {"setting": id, "fallback": …} : réglage du plugin (0 : la valeur de repli).
int ReadNumber(const Value &v) {
	if (!v["setting"])
		return v.AsInt();
	const int setting = voxel::Setting(v.Str("setting")).AsInt();
	return setting > 0 ? setting : ReadNumber(v["fallback"]);
}

int FloorDiv(int a, int b) noexcept { return (a - Mod(a, b)) / b; }

class Maze {
public:
	explicit Maze(std::string_view id);
	void Generate() const;
	[[nodiscard]] Cell Spawn() const noexcept { return {3, m_base + 2, 3}; }
	[[nodiscard]] const std::string &Biome() const noexcept { return m_floors.front()->biome; }
	[[nodiscard]] std::optional<ShaftSpan> Find(std::string_view shaft) const {
		for (const Shaft &s : m_shafts)
			if (shaft.empty() || s.id == shaft)
				return SpanOf(s);
		return std::nullopt;
	}

private:
	[[nodiscard]] static double Roll(int cx, int k, int cz, int what) { return gen::Random(cx, k * 31 + what, cz, 5); }
	[[nodiscard]] int FloorCount() const noexcept { return static_cast<int>(m_floors.size()); }
	[[nodiscard]] int FloorY(int k) const noexcept { return m_base + k * m_step; }

	[[nodiscard]] bool HasShaft(int cx, int cz, int k) const {
		return std::ranges::any_of(m_shafts, [&](const Shaft &s) { return s.cx == cx && s.cz == cz && k >= s.first && k <= s.last; });
	}
	/// Gaine, ou palier devant elle (au sud).
	[[nodiscard]] bool Reserved(int cx, int cz, int k) const { return HasShaft(cx, cz, k) || HasShaft(cx, cz - 1, k); }
	[[nodiscard]] static bool Origin(int cx, int cz) noexcept { return cx == 0 && cz == 0; }
	[[nodiscard]] bool HasStairs(int cx, int cz, int k) const {
		if (!m_stairs || k < 0 || k >= FloorCount() - 1 || Origin(cx, cz) || Reserved(cx, cz, k))
			return false;
		// Au moins un escalier tout près de l'arrivée, à chaque étage.
		return (cx == -1 && cz == 1 + k % 2) || Roll(cx, k, cz, kStairs) < m_stairsChance;
	}
	[[nodiscard]] ShaftSpan SpanOf(const Shaft &s) const noexcept {
		return {s.cx * m_cell + 3, FloorY(s.last) + s.overrun + 4, s.cz * m_cell + 3, FloorY(s.first) - s.pit};
	}

	void BuildShaft(const Shaft &s) const;
	void BuildWall(const Level &l, int cx, int cz, int k, bool north) const;
	void BuildRoom(const Level &l, int cx, int cz, int k) const;
	void BuildLamps(const Level &l, int x, int z, int k) const;
	void BuildStairs(const Level &l, int x, int z, int y) const;

	int m_base = 0, m_height = 5, m_cell = 7, m_step = 6, m_door = 2;
	BlockId m_outer = kAir, m_sign = kAir, m_exit = kAir;
	double m_exitChance = 0, m_stairsChance = 0;
	MaybeBlock m_stairs;
	std::map<std::string, Level, std::less<>> m_levels;
	std::vector<const Level *> m_floors;
	std::vector<Shaft> m_shafts;
};

Level ReadLevel(const Value &d, std::string_view plugin) {
	Level l;
	l.biome = Qualify(d.Str("biome"), plugin);
	l.lightEvery = std::max(1, d.Int("lightEvery", 4));
	l.dark = d.Num("darkChance");
	l.half = d.Num("halfChance");
	l.automatic = d.Num("autoChance");
	l.ventChance = d.Num("ventChance");
	l.wallChance = d.Num("wallChance", 0.5);
	l.waterChance = d.Num("waterChance");
	l.open = d.Flag("open");
	l.hanging = d.Flag("lightHanging");
	l.floor = ReadBlock(d["floor"], plugin);
	l.wall = ReadBlock(d["wall"], plugin);
	l.ceiling = ReadBlock(d["ceiling"], plugin);
	l.light = ReadBlock(d["light"], plugin);
	l.lightOff = ReadOptional(d["lightOff"], plugin);
	l.lightHalf = ReadOptional(d["lightHalf"], plugin);
	l.lightAuto = ReadOptional(d["lightAuto"], plugin);
	l.vent = ReadOptional(d["vent"], plugin);
	l.pillar = ReadOptional(d["pillar"], plugin);
	l.trim = ReadOptional(d["trim"], plugin);
	l.water = ReadOptional(d["water"], plugin);
	for (const Value &w : d["wear"].Items())
		l.wear.push_back({.block = ReadBlock(w["block"], plugin), .in = ReadBlock(w["in"], plugin), .chance = w.Num("chance")});
	return l;
}

Shaft ReadShaft(const Value &d, std::string_view plugin, int floors) {
	const std::string served = d.Str("floors");
	const Value &b = d["blocks"];
	Shaft s;
	s.id = d.Str("id", "main");
	s.cx = d["cell"][0].AsInt();
	s.cz = d["cell"][1].AsInt();
	s.first = served == "last" ? floors - 1 : 0;
	s.last = served == "first" ? 0 : floors - 1;
	s.pit = d.Int("pit");
	s.overrun = d.Int("overrun");
	s.wall = ReadBlock(b["wall"], plugin);
	s.motor = ReadBlock(b["motor"], plugin);
	s.door = ReadBlock(b["door"], plugin);
	s.doorTop = ReadBlock(b["doorTop"], plugin);
	s.frame = ReadBlock(b["frame"], plugin);
	s.call = ReadBlock(b["call"], plugin);
	s.display = ReadBlock(b["display"], plugin);
	s.arrow = ReadBlock(b["arrow"], plugin);
	return s;
}

Maze::Maze(std::string_view id) {
	const std::string plugin = PluginOf(id);
	const Value def = content::Get("generator", id);
	const Value &maze = def["maze"];
	m_base = maze.Int("floor");
	m_height = maze.Int("height", 5);
	m_cell = maze.Int("cell", 7);
	m_step = m_height + 1;
	m_door = maze.Int("doorWidth", 2);
	m_outer = ReadBlock(maze["outer"], plugin);
	m_sign = ReadBlock(maze["exit"]["sign"], plugin);
	m_exit = world::Id("backrooms:passage_surface");
	m_exitChance = maze["exit"].Num("chance") * 4;
	if (const Value &stairs = maze["stairs"]) {
		m_stairs = ReadBlock(stairs["fill"], plugin);
		m_stairsChance = stairs.Num("chance");
	}
	for (const Value &l : def["levels"].Items())
		m_levels.emplace(l.Str("id"), ReadLevel(l, plugin));
	const auto names = maze["floors"]["levels"].Items();
	const int count = std::clamp(ReadNumber(maze["floors"]["count"]), 1, 16);
	for (int k = 0; k < count && !names.empty(); ++k)
		if (const auto it = m_levels.find(names[static_cast<size_t>(k) % names.size()].AsString()); it != m_levels.end())
			m_floors.push_back(&it->second);
	if (m_floors.empty())
		Fail(std::format("{} : aucun étage", id));
	if (maze["elevator"])
		m_shafts.push_back(ReadShaft(maze["elevator"], plugin, FloorCount()));
	for (const Value &e : maze["elevators"].Items())
		m_shafts.push_back(ReadShaft(e, plugin, FloorCount()));
}

/// Gaine 7 × 7 : murs, vide, moteur ; à chaque étage, porte palière au sud, afficheur, sens et bouton.
void Maze::BuildShaft(const Shaft &s) const {
	const ShaftSpan p = SpanOf(s);
	gen::Fill({p.x - 3, p.bottom, p.z - 3}, {p.x + 3, p.y, p.z + 3}, s.wall);
	gen::Fill({p.x - 2, p.bottom + 1, p.z - 2}, {p.x + 2, p.y - 1, p.z + 2}, kAir);
	gen::Set(p.x, p.y, p.z, s.motor);
	for (int k = s.first; k <= s.last; ++k) {
		const int y = FloorY(k) + 1, z = p.z + 3;
		gen::Fill({p.x - 1, y, z}, {p.x + 1, y + 2, z}, s.frame);
		gen::Set(p.x, y, z, s.door);
		gen::Set(p.x, y + 1, z, s.doorTop);
		gen::Set(p.x, y + 2, z, s.display);
		gen::Set(p.x + 1, y + 2, z, s.arrow);
		gen::Set(p.x - 1, y + 1, z, s.call);
		gen::Fill({p.x - 2, y, z + 1}, {p.x + 2, y + 2, z + 4}, kAir); // palier dégagé devant la porte
		gen::Set(p.x, y + 3, z + 1, m_sign);
	}
}

/// Mur d'une cellule, à l'ouest ou au nord, avec ou sans passage.
void Maze::BuildWall(const Level &l, int cx, int cz, int k, bool north) const {
	if (l.open)
		return;
	const int x = cx * m_cell, z = cz * m_cell, y0 = FloorY(k) + 1, y1 = FloorY(k) + m_height - 1, axis = north ? 1 : 0;
	if (Roll(cx, k, cz, kWall + axis) >= l.wallChance) // un pilier d'angle
		return gen::Fill({x, y0, z}, {x, y1, z}, l.wall);
	const int dx = north ? 1 : 0, dz = 1 - dx, end = m_cell - 1;
	gen::Fill({x, y0, z}, {x + dx * end, y1, z + dz * end}, l.wall);
	if (l.trim)
		gen::Fill({x, y0, z}, {x + dx * end, y0, z + dz * end}, *l.trim);
	if (Roll(cx, k, cz, kDoor + axis) < 0.75) { // ouverture : trois murs sur quatre
		const int from = 1 + Floor(Roll(cx, k, cz, kDoorPlace + axis) * (m_cell - m_door - 1)), to = from + m_door - 1;
		gen::Fill({x + dx * from, y0, z + dz * from}, {x + dx * to, y0 + 2, z + dz * to}, kAir);
	}
}

/// Lampes : une grille régulière, dans le plafond ou juste dessous.
void Maze::BuildLamps(const Level &l, int x, int z, int k) const {
	const int y = FloorY(k) + (l.hanging ? m_height - 1 : m_height);
	for (int lx = x; lx < x + m_cell; ++lx)
		for (int lz = z; lz < z + m_cell; ++lz) {
			if (Mod(lx - 3, l.lightEvery) != 0 || Mod(lz - 3, l.lightEvery) != 0) // milieu de la cellule
				continue;
			if (l.hanging && (lx == x || lz == z)) // pas dans un mur
				continue;
			const double r = gen::Random(lx, k * 7 + 3, lz, 6);
			BlockId lamp = l.light;
			if (r < l.dark)
				lamp = l.lightOff.value_or(l.light);
			else if (r < l.dark + l.half && l.lightHalf)
				lamp = *l.lightHalf;
			else if (r < l.dark + l.half + l.automatic && l.lightAuto)
				lamp = *l.lightAuto;
			gen::Set(lx, y, lz, lamp);
		}
}

/// Escalier : une marche par bloc vers +x, trémie au-dessus.
void Maze::BuildStairs(const Level &l, int x, int z, int y) const {
	const int end = x + m_cell - 1, top = y + m_step;
	gen::Fill({x + 1, y + m_height, z + 2}, {end, top, z + 4}, kAir);
	for (int s = 0; s < m_cell - 1; ++s)
		gen::Fill({x + 1 + s, y + 1, z + 2}, {x + 1 + s, std::min(y + 1 + s, top), z + 4}, *m_stairs);
	gen::Fill({x + 1, y + 1, z}, {end, y + m_height - 1, z}, l.wall);
	gen::Fill({end, top, z + 2}, {end, top, z + 4}, l.floor);
}

void Maze::BuildRoom(const Level &l, int cx, int cz, int k) const {
	const int x = cx * m_cell, z = cz * m_cell, y = FloorY(k), floor = y + 1, top = y + m_height - 1;
	const bool free = !Origin(cx, cz) && !Reserved(cx, cz, k);
	if (l.open && l.pillar && Mod(cx + cz, 2) == 0)
		gen::Fill({x, floor, z}, {x + 1, top, z + 1}, *l.pillar);
	if (l.water && k == 0 && free && Roll(cx, k, cz, kPool) < l.waterChance)
		gen::Fill({x + 2, y, z + 2}, {x + m_cell - 2, y, z + m_cell - 2}, *l.water);
	if (l.vent && Roll(cx, k, cz, kVent) < l.ventChance)
		gen::Set(x + 3, y + m_height, z + 5, *l.vent);
	BuildLamps(l, x, z, k);
	if (HasStairs(cx, cz, k))
		BuildStairs(l, x, z, y);
	if (free && Roll(cx, k, cz, kExit) < m_exitChance) { // rare porte EXIT : elle ramène à la surface
		gen::Fill({x + 2, floor, z + 3}, {x + 4, top, z + 3}, l.wall);
		gen::Fill({x + 3, floor, z + 3}, {x + 3, floor + 1, z + 3}, m_exit);
		gen::Set(x + 3, floor + 2, z + 4, m_sign);
	}
}

void Maze::Generate() const {
	const auto &c = gen::Chunk();
	const int x1 = c.x + gen::kSize - 1, y1 = c.y + gen::kSize - 1, z1 = c.z + gen::kSize - 1;
	const int bottom = m_base, top = FloorY(FloorCount());
	if (c.y > top + 12 || y1 < bottom - 8)
		return;
	// Le néant autour des étages : on ne passe pas.
	gen::Fill({c.x, bottom - 8, c.z}, {x1, bottom - 1, z1}, m_outer);
	gen::Fill({c.x, top, c.z}, {x1, top + 12, z1}, m_outer);

	auto eachCell = [&](auto fn) {
		for (int cx = FloorDiv(c.x, m_cell) - 1; cx <= FloorDiv(x1, m_cell); ++cx)
			for (int cz = FloorDiv(c.z, m_cell) - 1; cz <= FloorDiv(z1, m_cell); ++cz)
				fn(cx, cz);
	};
	for (int k = 0; k < FloorCount(); ++k) {
		const int y = FloorY(k);
		if (y > y1 || y + m_step <= c.y)
			continue;
		const Level &l = *m_floors[static_cast<size_t>(k)];
		gen::Fill({c.x, y, c.z}, {x1, y, z1}, l.floor);
		gen::Fill({c.x, y + m_height, c.z}, {x1, y + m_height, z1}, l.ceiling);
		eachCell([&](int cx, int cz) {
			BuildWall(l, cx, cz, k, false);
			BuildWall(l, cx, cz, k, true);
		});
		// Usure : taches, papier décollé, moquette humide (avant les pièces : les lampes restent).
		gen::Ores(l.wear);
		eachCell([&](int cx, int cz) { BuildRoom(l, cx, cz, k); });
	}
	// Trémies des escaliers dans le sol de l'étage au-dessus : percées en dernier.
	for (int k = 0; k < FloorCount() - 1; ++k)
		if (const int y = FloorY(k + 1); y >= c.y && y <= y1)
			eachCell([&](int cx, int cz) {
				if (HasStairs(cx, cz, k))
					gen::Fill({cx * m_cell + 1, y, cz * m_cell + 2}, {cx * m_cell + m_cell - 2, y, cz * m_cell + 4}, kAir);
			});
	for (const Shaft &s : m_shafts)
		if (const ShaftSpan p = SpanOf(s); p.x + 3 >= c.x && p.x - 3 <= x1 && p.z + 8 >= c.z && p.z - 3 <= z1)
			BuildShaft(s);
}

struct Mazes {
	std::map<std::string, std::unique_ptr<const Maze>, std::less<>> loaded;
};
const Maze &Load(const std::string &id) {
	auto &m = State<Mazes>().loaded[id];
	if (!m)
		m = std::make_unique<const Maze>(id);
	return *m;
}

} // namespace

void RegisterMaze(std::string_view name) {
	const std::string id(name);
	voxel::Generator(id, [id] { Load(id).Generate(); }, {.spawn = [id] { return Load(id).Spawn(); }, .biome = [id](int, int) { return std::optional(Load(id).Biome()); }});
}

std::optional<ShaftSpan> FindShaft(const std::string &generator, std::string_view shaft) {
	return content::Get("generator", generator) ? Load(generator).Find(shaft) : std::nullopt;
}

} // namespace backrooms
