#include "worldgen.hpp"

namespace vanilla::worldgen {

namespace {

// ── Lecture des définitions ─────────────────────────────────────────────────

MaybeBlock ReadBlock(const Value &name, std::string_view plugin) { return name ? std::optional(world::Id(Qualify(name.AsString(), plugin))) : std::nullopt; }
Range ReadRange(const Value &v) { return {v[0].AsNumber(), v[1].AsNumber()}; }

Feature ReadFeature(const Value &d) {
	const std::string name = d.Str("feature");
	if (name == "spire")
		return Feature::Spire;
	if (name == "giant_tree")
		return Feature::GiantTree;
	if (name == "cluster")
		return Feature::Cluster;
	if (name == "patch")
		return Feature::Patch;
	return d["structure"] ? Feature::Structure : Feature::Block;
}

/// Plus grand débordement permis : au-delà, les colonnes voisines ne sont pas connues (biomes.cpp).
constexpr int kMaxReach = 16;

/// Débordement d'une structure : la plus grande distance entre son ancre et ses bords.
int ReachOf(const std::string &structure) {
	const Value def = content::Get("structure", structure), anchor = def["anchor"];
	const auto at = anchor.Items();
	const int ax = at.size() == 3 ? at[0].AsInt() : 0, az = at.size() == 3 ? at[2].AsInt() : 0;
	int reach = std::max(ax, az);
	for (const Value &layer : def["layers"].Items()) {
		const auto rows = layer.Items();
		reach = std::max(reach, int(rows.size()) - 1 - az);
		for (const Value &row : rows)
			reach = std::max(reach, int(row.AsString().size()) - 1 - ax);
	}
	return std::min(reach, kMaxReach);
}

/// Débordement d'un décor sur les morceaux voisins.
int ReachOf(const Decoration &d) {
	switch (d.feature) {
	case Feature::GiantTree: return 13;
	case Feature::Spire:
	case Feature::Patch: return 5;
	case Feature::Structure: return ReachOf(d.structure);
	case Feature::Cluster: return 1;
	case Feature::Block: break;
	}
	return 0;
}

Decoration ReadDecoration(const Value &d, std::string_view plugin, int salt) {
	Decoration c;
	c.feature = ReadFeature(d);
	c.salt = salt;
	c.depth = d.Int("depth", 1);
	c.chance = d.Num("chance");
	c.ruined = d.Num("ruined");
	c.sapChance = d.Num("sapChance");
	c.height = ReadRange(d["height"]);
	c.radius = ReadRange(d["radius"]);
	c.size = ReadRange(d["size"]);
	c.square = d.Flag("square");
	c.hollow = d.Flag("hollow");
	c.taper = d.Flag("taper", true);
	c.ceiling = d.Str("where") == "ceiling";
	c.anywhere = !d["on"];
	for (const Value &on : d["on"].Items())
		c.on.push_back(world::Id(Qualify(on.AsString(), plugin)));
	c.structure = Qualify(d.Str("structure"), plugin);
	c.block = ReadBlock(d["block"], plugin);
	c.accent = ReadBlock(d["accent"], plugin);
	c.crown = ReadBlock(d["crown"], plugin);
	c.tip = ReadBlock(d["tip"], plugin);
	c.trunk = ReadBlock(d["trunk"], plugin);
	c.leaves = ReadBlock(d["leaves"], plugin);
	c.sap = ReadBlock(d["sap"], plugin);
	c.fruit = ReadBlock(d["fruit"], plugin);
	c.floor = ReadBlock(d["floor"], plugin);
	c.climb = ReadBlock(d["climb"], plugin);
	c.core = ReadBlock(d["core"], plugin);
	c.reach = ReachOf(c);
	return c;
}

struct Isle {
	double base = 0, spread = 0, threshold = 0, height = 0, thickness = 0, frequency = 0;
	int salt = 0;
};
Isle ReadIsle(const Value &v, int salt) { return {v.Num("base"), v.Num("spread"), v.Num("threshold"), v.Num("height"), v.Num("thickness"), v.Num("frequency"), salt}; }

struct Fragments {
	double frequency = 0, density = 0;
	int minY = 0, maxY = 0;
	BlockId block = kAir;
};
struct Caverns {
	int floor = 0, roof = 0, lavaLevel = 0;
	double frequency = 0, threshold = 0, verticalScale = 1;
	BlockId lava = kAir, roofBlock = kAir;
};

enum class Kind : uint8_t { Noise, Islands, Caverns };

class Generator {
public:
	Generator(std::string_view id, Kind kind) : m_kind(kind) {
		const std::string plugin = PluginOf(id);
		const Value def = content::Get("generator", id);
		m_frequency = def.Num("frequency", 0.006);
		m_octaves = def.Int("octaves", 4);
		m_terrain.sea = def.Int("seaLevel", -1000);
		m_bedrockLevel = def.Int("bedrockLevel", -30);
		m_caves = def.Num("caves");
		for (const Value &b : def["biomes"].Items())
			m_terrain.biomes.push_back(LoadBiome(b.AsString(), plugin));
		if (m_terrain.biomes.empty())
			Fail(std::format("{} : aucun biome", id));
		m_filler = m_terrain.biomes.front()->filler;
		for (const Value &b : def["mirror"]["biomes"].Items())
			m_ceilingBiomes.push_back(LoadBiome(b.AsString(), plugin));
		for (const Value &o : def["ores"].Items())
			m_ores.push_back({*ReadBlock(o["block"], plugin), *ReadBlock(o["in"], plugin), o.Num("chance"), o.Int("minY", -1000000), o.Int("maxY", 1000000)});
		m_bedrock = ReadBlock(def["bedrock"], plugin).value_or(kAir);
		m_fluid = world::Id(Qualify(def.Str("fluid", "water"), plugin));
		m_isle = ReadIsle(def["islands"], 21);
		if (def["mirror"])
			m_mirror = ReadIsle(def["mirror"], 51);
		if (const Value &f = def["fragments"])
			m_fragments = Fragments{f.Num("frequency"), f.Num("density"), f.Int("minY"), f.Int("maxY"), *ReadBlock(f["block"], plugin)};
		if (const Value &c = def["caverns"])
			m_caverns = {c.Int("floor"), c.Int("roof"), c.Int("lavaLevel"), c.Num("frequency"), c.Num("threshold"), c.Num("verticalScale", 1), *ReadBlock(c["lava"], plugin), *ReadBlock(c["roofBlock"], plugin)};
		m_terrain.biomeAt = [this](int x, int z) -> const Biome & { return BiomeAt(x, z); };
		m_terrain.groundAt = [this](int x, int z) { return GroundAt(x, z); };
	}
	Generator(const Generator &) = delete; // m_terrain garde l'adresse du générateur
	Generator &operator=(const Generator &) = delete;

	void Generate() const {
		switch (m_kind) {
		case Kind::Noise: return GenerateNoise();
		case Kind::Islands: return GenerateIslands();
		case Kind::Caverns: return GenerateCaverns();
		}
	}
	[[nodiscard]] Cell Spawn() const { return m_kind == Kind::Caverns ? SpawnInCaverns() : SpawnOnGround(); }

	// Biomes : bandes d'un bruit lent ; le relief passe de l'un à l'autre en douceur.
	[[nodiscard]] const Biome &BiomeAt(int x, int z) const { return *m_terrain.biomes[static_cast<size_t>(std::clamp(Floor(BiomeValue(x, z) + 0.5), 0, LastBiome()))]; }

private:
	[[nodiscard]] int LastBiome() const noexcept { return static_cast<int>(m_terrain.biomes.size()) - 1; }
	[[nodiscard]] double BiomeValue(int x, int z) const {
		if (LastBiome() == 0)
			return 0;
		return std::clamp(gen::Fbm(x, z, 0.0035, 2, 71) * 0.75 + 0.5, 0.0, 1.0) * (LastBiome() + 0.999) - 0.5;
	}

	// ── Relief ──
	[[nodiscard]] int NoiseHeight(int x, int z) const {
		const double v = std::clamp(BiomeValue(x, z), 0.0, static_cast<double>(LastBiome()));
		const int band = Floor(v);
		const Biome &a = *m_terrain.biomes[static_cast<size_t>(band)], &b = *m_terrain.biomes[static_cast<size_t>(std::min(LastBiome(), band + 1))];
		const double t = v - band;
		return Floor(std::lerp(a.height, b.height, t) + gen::Fbm(x, z, m_frequency, m_octaves, 11) * std::lerp(a.variation, b.variation, t) * 1.8);
	}
	struct Slab {
		int top = 0, bottom = 0;
	};
	[[nodiscard]] static std::optional<Slab> IslandColumn(const Isle &isle, int x, int z) {
		const double n = gen::Fbm(x, z, isle.frequency, 3, isle.salt) * 0.5 + 0.5;
		if (n <= isle.threshold)
			return std::nullopt;
		const double t = (n - isle.threshold) / (1 - isle.threshold);
		const double base = isle.base + gen::Noise(x, z, 0.0045, isle.salt + 1) * isle.spread;
		return Slab{Floor(base + t * isle.height), Floor(base - 1 - std::sqrt(t) * isle.thickness)};
	}
	[[nodiscard]] std::optional<int> GroundAt(int x, int z) const {
		if (m_kind == Kind::Noise)
			return NoiseHeight(x, z);
		if (m_kind == Kind::Islands)
			if (const auto c = IslandColumn(m_isle, x, z))
				return c->top;
		return std::nullopt;
	}

	/// Une valeur par colonne du morceau, dans l'ordre de gen::Columns.
	template <typename F> [[nodiscard]] static auto PerColumn(F f) {
		std::array<std::invoke_result_t<F, int, int>, gen::kColumns> out{};
		const auto &c = gen::Chunk();
		for (int z = 0; z < gen::kSize; ++z)
			for (int x = 0; x < gen::kSize; ++x)
				out[size_t(z) * gen::kSize + size_t(x)] = f(c.x + x, c.z + z);
		return out;
	}
	[[nodiscard]] static auto Always(int y) {
		return [y](size_t) { return std::optional(y); };
	}

	void GenerateNoise() const;
	void GenerateIslands() const;
	void GenerateCaverns() const;
	void IslandLayer(const Isle &isle, const std::vector<std::shared_ptr<const Biome>> &biomes, bool upsideDown) const;
	void DecorateCaves() const;
	[[nodiscard]] Cell SpawnInCaverns() const;
	[[nodiscard]] Cell SpawnOnGround() const;

	Kind m_kind;
	Terrain m_terrain;
	std::vector<std::shared_ptr<const Biome>> m_ceilingBiomes;
	std::vector<gen::Ore> m_ores;
	double m_frequency = 0, m_caves = 0;
	int m_octaves = 4, m_bedrockLevel = -30;
	BlockId m_filler = kAir, m_bedrock = kAir, m_fluid = kAir;
	Isle m_isle;
	std::optional<Isle> m_mirror;
	std::optional<Fragments> m_fragments;
	Caverns m_caverns;
};

// ── Décors ──────────────────────────────────────────────────────────────────

/// Flèche, tour ou monolithe posé sur le sol.
void Spire(const Decoration &d, int x, int y, int z) {
	const auto &c = gen::Chunk();
	const int height = d.height.At(x, z, d.salt), radius = d.radius.At(x, z, d.salt + 1);
	for (int yy = std::max(y + 1, c.y); yy <= std::min(y + height, c.y + gen::kSize - 1); ++yy) {
		const double k = static_cast<double>(yy - y - 1) / height;
		const int r = d.taper ? Floor(radius * (1 - k) + 0.5) : radius;
		for (int dx = -r; dx <= r; ++dx)
			for (int dz = -r; dz <= r; ++dz) {
				bool edge = std::max(std::abs(dx), std::abs(dz)) == r;
				if (!d.square) {
					const int dist = dx * dx + dz * dz;
					if (dist > r * r + 0.5)
						continue;
					edge = dist > (r - 1) * (r - 1);
				}
				if (d.hollow && r > 1 && !edge)
					continue;
				// Ruine : il manque d'autant plus de blocs qu'on monte.
				if (d.ruined > 0 && gen::Random(x + dx, yy, z + dz, d.salt) < d.ruined * k * 1.6)
					continue;
				const bool accent = d.accent && gen::Random(x + dx, yy, z + dz, d.salt + 2) < 0.12;
				gen::Set(x + dx, yy, z + dz, accent ? *d.accent : d.block.value_or(kAir));
			}
	}
	if (d.crown)
		gen::Set(x, y + height + 1, z, *d.crown);
}

/// Amas de cristaux : petit tas au sol (`up` = 1) ou pendant du plafond (−1).
void Cluster(const Decoration &d, int x, int y, int z, int up) {
	const int size = d.size.At(x, z, d.salt);
	for (int dx = -1; dx <= 1; ++dx)
		for (int dz = -1; dz <= 1; ++dz)
			if (dx == 0 || dz == 0)
				for (int k = 1; k <= size - std::abs(dx) - std::abs(dz); ++k)
					gen::Set(x + dx, y + k * up, z + dz, d.block.value_or(kAir));
	if (d.tip)
		gen::Set(x, y + (size + 1) * up, z, *d.tip);
}

/// Arbre géant : tronc creux, planchers, sève, lianes, boule de feuilles et fruits.
void GiantTree(const Decoration &d, int x, int y, int z) {
	const auto &c = gen::Chunk();
	const int endX = c.x + gen::kSize - 1, endY = c.y + gen::kSize - 1, endZ = c.z + gen::kSize - 1;
	const int height = d.height.At(x, z, d.salt), radius = d.radius.At(x, z, d.salt + 1);
	const int crown = std::min(12, radius * 2 + 3), cy = y + height;
	if (cy + crown < c.y || y - 3 > endY + 1)
		return;
	const BlockId trunk = d.trunk.value_or(kAir);
	for (int yy = std::max(y - 2, c.y); yy <= std::min(cy, endY); ++yy)
		for (int dx = -radius; dx <= radius; ++dx)
			for (int dz = -radius; dz <= radius; ++dz) {
				const int dist = dx * dx + dz * dz;
				if (dist > radius * radius + 0.5)
					continue;
				BlockId block = kAir;
				if (dist > (radius - 1) * (radius - 1) || !d.hollow || yy <= y) {
					block = d.sap && gen::Random(x + dx, yy, z + dz, d.salt) < d.sapChance ? *d.sap : trunk;
					if (d.hollow && dz == radius && dx == 0 && yy > y && yy < y + 4) // entrée au pied de l'arbre
						block = kAir;
				} else {
					const bool ladder = dx == radius - 1 && dz == 0;
					if (ladder)
						block = d.climb.value_or(kAir);
					else if (d.floor && (yy - y) % 12 == 0)
						block = *d.floor;
				}
				gen::Set(x + dx, yy, z + dz, block);
			}
	if (d.core)
		gen::Set(x, y + 1, z, *d.core);
	for (int yy = std::max(cy - crown, c.y); yy <= std::min(cy + crown, endY); ++yy) {
		const double ky = (yy - cy) * 1.5;
		for (int xx = std::max(x - crown, c.x); xx <= std::min(x + crown, endX); ++xx)
			for (int zz = std::max(z - crown, c.z); zz <= std::min(z + crown, endZ); ++zz) {
				const double dist = (xx - x) * (xx - x) + (zz - z) * (zz - z) + ky * ky;
				if (dist > crown * crown)
					continue;
				const double h = gen::Random(xx, yy, zz, d.salt + 3);
				if ((dist > (crown - 2) * (crown - 2) && h < 0.35) || gen::Get(xx, yy, zz) != kAir)
					continue;
				gen::Set(xx, yy, zz, d.fruit && h > 0.995 ? *d.fruit : d.leaves.value_or(kAir));
			}
	}
}

/// Tache : le sol est remplacé sur un disque (sables mouvants…).
void Patch(const Decoration &d, int x, int y, int z) {
	const int r = d.radius.At(x, z, d.salt);
	for (int dx = -r; dx <= r; ++dx)
		for (int dz = -r; dz <= r; ++dz)
			if (dx * dx + dz * dz <= r * r)
				gen::Fill({x + dx, y - d.depth + 1, z + dz}, {x + dx, y, z + dz}, d.block.value_or(kAir));
}

/// Pose un décor sur le sol (x, y, z) ; `ground` : bloc de surface.
void Place(const Decoration &d, int x, int y, int z, BlockId ground) {
	if (!d.anywhere && std::ranges::find(d.on, ground) == d.on.end())
		return;
	switch (d.feature) {
	case Feature::Spire: return Spire(d, x, y, z);
	case Feature::GiantTree: return GiantTree(d, x, y, z);
	case Feature::Cluster: return Cluster(d, x, y, z, 1);
	case Feature::Patch: return Patch(d, x, y, z);
	case Feature::Structure: return gen::Structure(d.structure, x, y + 1, z);
	case Feature::Block:
		if (d.block)
			gen::Set(x, y + 1, z, *d.block);
	}
}

// ── Les trois sortes de terrain ─────────────────────────────────────────────

void Generator::GenerateNoise() const {
	const auto &c = gen::Chunk();
	const int low = m_bedrockLevel, sea = m_terrain.sea;
	if (c.y + gen::kSize <= low)
		return;
	const auto tops = PerColumn([this](int x, int z) { return NoiseHeight(x, z); });
	const int highest = std::ranges::max(tops);
	if (c.y <= std::max(highest, sea)) {
		gen::Columns(Always(low), [&](size_t i) { return std::optional(tops[i]); }, m_filler);
		if (m_caves > 0)
			gen::Carve({.scale = 0.022, .scaleY = 0.035, .threshold = 0.86 - m_caves * 0.4, .seed = 31, .y0 = low + 3, .y1 = sea - 14, .replace = m_filler});
		gen::Ores(m_ores);
		// Surface, en une passe : dessous du sol, puis sol (sec ou sous l'eau).
		const auto biomes = PerColumn([this](int x, int z) { return &BiomeAt(x, z); });
		for (int z = 0; z < gen::kSize; ++z)
			for (int x = 0; x < gen::kSize; ++x) {
				const size_t i = size_t(z) * gen::kSize + size_t(x);
				const Biome &b = *biomes[i];
				const int h = tops[i], wx = c.x + x, wz = c.z + z;
				if (b.depth > 0)
					gen::Fill({wx, h - b.depth, wz}, {wx, h - 1, wz}, b.subsurface);
				gen::Set(wx, h, wz, h >= sea ? b.surface : b.underwater);
			}
		gen::Columns([&](size_t i) { return std::optional(tops[i] + 1); }, Always(sea), m_fluid);
		gen::Columns(Always(low), Always(low), m_bedrock);
	}
	if (c.y <= highest + 90)
		Decorate(m_terrain);
}

void Generator::IslandLayer(const Isle &isle, const std::vector<std::shared_ptr<const Biome>> &biomes, bool upsideDown) const {
	const auto &c = gen::Chunk();
	if (c.y > isle.base + isle.spread + isle.height + 2 || c.y + gen::kSize < isle.base - isle.spread - isle.thickness - 2)
		return;
	const auto columns = PerColumn([&](int x, int z) {
		auto slab = IslandColumn(isle, x, z);
		if (slab && upsideDown) // à l'envers : le plat est en dessous, la pointe en haut
			slab = Slab{Floor(2 * isle.base) - slab->bottom, Floor(2 * isle.base) - slab->top};
		return slab;
	});
	const auto owners = PerColumn([&](int x, int z) { return biomes.size() > 1 ? &BiomeAt(x, z) : biomes.front().get(); });
	for (const auto &b : biomes) {
		auto column = [&](auto pick) {
			return [&, pick](size_t i) { return columns[i] && owners[i] == b.get() ? std::optional(pick(*columns[i])) : std::nullopt; };
		};
		const auto top = column([](const Slab &s) { return s.top; });
		const auto bottom = column([](const Slab &s) { return s.bottom; });
		const int depth = b->depth;
		gen::Columns(bottom, top, b->filler);
		gen::Ores(m_ores);
		if (upsideDown) {
			gen::Columns(column([](const Slab &s) { return s.bottom + 1; }), column([depth](const Slab &s) { return std::min(s.top, s.bottom + depth); }), b->subsurface);
			gen::Columns(bottom, bottom, b->surface);
		} else {
			gen::Columns(column([depth](const Slab &s) { return std::max(s.bottom, s.top - depth); }), column([](const Slab &s) { return s.top - 1; }), b->subsurface);
			gen::Columns(top, top, b->surface);
		}
	}
}

void Generator::GenerateIslands() const {
	if (m_fragments)
		gen::Carve({.scale = m_fragments->frequency, .scaleY = m_fragments->frequency, .threshold = 1 - m_fragments->density * 0.45, .seed = 41, .y0 = m_fragments->minY, .y1 = m_fragments->maxY, .block = m_fragments->block, .replace = kAir});
	IslandLayer(m_isle, m_terrain.biomes, false);
	if (m_mirror && !m_ceilingBiomes.empty())
		IslandLayer(*m_mirror, m_ceilingBiomes, true);
	Decorate(m_terrain);
}

void Generator::GenerateCaverns() const {
	const auto &c = gen::Chunk();
	const Caverns &v = m_caverns;
	const int x1 = c.x + gen::kSize - 1, z1 = c.z + gen::kSize - 1;
	if (c.y > v.roof || c.y + gen::kSize <= v.floor)
		return;
	gen::Fill({c.x, std::max(c.y, v.floor), c.z}, {x1, std::min(c.y + gen::kSize - 1, v.roof), z1}, m_filler);
	gen::Carve({.scale = v.frequency, .scaleY = v.frequency * v.verticalScale, .threshold = v.threshold, .seed = 61, .y0 = v.floor + 4, .y1 = v.roof - 8, .replace = m_filler});
	gen::Ores(m_ores);
	const auto biomes = PerColumn([this](int x, int z) { return &BiomeAt(x, z); });
	gen::Surface(m_filler, [&](size_t i) { return biomes[i]->surface; }, [&](size_t i) { return biomes[i]->subsurface; });
	// Mer de lave : tout ce qui est creux sous ce niveau.
	gen::Carve({.threshold = -2, .y0 = v.floor + 1, .y1 = v.lavaLevel, .block = v.lava, .replace = kAir});
	gen::Fill({c.x, v.roof - 3, c.z}, {x1, v.roof, z1}, v.roofBlock);
	gen::Fill({c.x, v.floor, c.z}, {x1, v.floor, z1}, m_bedrock);
	gen::Fill({c.x, v.roof, c.z}, {x1, v.roof, z1}, m_bedrock);
	DecorateCaves();
}

/// Décors des cavernes : le sol (ou le plafond) est cherché dans le morceau lui-même.
void Generator::DecorateCaves() const {
	const int oy = gen::Chunk().y, last = oy + gen::kSize - 1;
	const BlockId lava = m_caverns.lava;
	for (const auto &b : m_terrain.biomes)
		for (const Decoration &d : b->decorations)
			for (const gen::Spot s : gen::Spots(d.chance * 3, d.salt, 0)) {
				if (&BiomeAt(s.x, s.z) != b.get())
					continue;
				const int step = d.ceiling ? 1 : -1;
				for (int y = oy + Floor(gen::Random(s.x, oy, s.z, d.salt) * (gen::kSize - 3)) + 1; y > oy && y < last; y += step) {
					const BlockId here = *gen::Get(s.x, y, s.z);
					if (here == kAir || gen::Get(s.x, y + (d.ceiling ? -1 : 1), s.z) != kAir || (!d.ceiling && here == lava))
						continue;
					if (d.ceiling)
						Cluster(d, s.x, y, s.z, -1);
					else
						Place(d, s.x, y, s.z, here);
					break;
				}
			}
}

// ── Point d'arrivée : le sol le plus proche de l'origine ────────────────────

Cell Generator::SpawnInCaverns() const {
	const Caverns &c = m_caverns;
	for (int x = 0; x < 200 * 7; x += 7) {
		if (BiomeAt(x, 0).id.ends_with("dark_caves")) // jamais dans les cavernes sans lumière
			continue;
		for (int y = c.lavaLevel + 8; y < c.roof - 14; y += 2) {
			bool open = true;
			for (int k = 0; k < 5 && open; ++k)
				open = gen::Noise3(x, (y + k) * c.verticalScale, 0, c.frequency, 61) > c.threshold;
			if (open)
				return {x, y, 0};
		}
	}
	return {0, 20, 0};
}

Cell Generator::SpawnOnGround() const {
	for (int r = 0; r < 80; ++r)
		for (int k = 0; k <= 6 * r; ++k) {
			const double a = k / (6.0 * r + 1) * 6.2832;
			const int x = Floor(std::cos(a) * r * 6), z = Floor(std::sin(a) * r * 6);
			const auto y = GroundAt(x, z);
			if (y && *y >= m_terrain.sea && !BiomeAt(x, z).id.ends_with("erasure"))
				return {x, *y + 2, z};
		}
	return {0, 100, 0};
}

} // namespace

std::shared_ptr<const Biome> LoadBiome(std::string_view name, std::string_view plugin) {
	auto b = std::make_shared<Biome>();
	b->id = Qualify(name, plugin);
	const Value def = content::Get("biome", b->id);
	const Value &blocks = def["blocks"];
	if (!blocks)
		return b;
	const Value &filler = blocks["filler"], &surface = blocks["surface"];
	b->hasGround = true;
	b->surface = ReadBlock(surface, plugin).value_or(kAir);
	b->filler = ReadBlock(filler, plugin).value_or(kAir);
	b->subsurface = ReadBlock(blocks["subsurface"], plugin).value_or(b->filler);
	b->underwater = ReadBlock(blocks["underwater"], plugin).value_or(b->surface);
	b->depth = blocks.Int("subsurfaceDepth", 3);
	b->height = def["terrain"].Num("height", 64);
	b->variation = def["terrain"].Num("variation", 8);
	int salt = 100;
	for (const Value &d : def["decorations"].Items())
		b->decorations.push_back(ReadDecoration(d, plugin, salt += 13));
	return b;
}

void Decorate(const Terrain &terrain) {
	const int oy = gen::Chunk().y;
	for (const auto &b : terrain.biomes)
		for (const Decoration &d : b->decorations) {
			if (d.ceiling)
				continue;
			for (const gen::Spot s : gen::Spots(d.chance, d.salt, d.reach)) {
				const auto y = terrain.groundAt(s.x, s.z);
				if (!y || *y > oy + gen::kSize + d.reach || *y + 90 < oy || *y < terrain.sea || terrain.biomeAt(s.x, s.z).id != b->id)
					continue;
				Place(d, s.x, *y, s.z, b->surface);
			}
		}
}

void Register(std::string_view id) {
	const std::string name = content::Get("generator", id).Str("kind");
	if (name != "noise" && name != "islands" && name != "caverns")
		return game::Log(i18n::Msg("plugin.vanilla.msg.generator.unknown_kind", id, name));
	const auto g = std::make_shared<const Generator>(id, name == "noise" ? Kind::Noise : name == "islands" ? Kind::Islands : Kind::Caverns);
	voxel::Generator(id, [g] { g->Generate(); }, {.spawn = [g] { return g->Spawn(); }, .biome = [g](int x, int z) { return std::optional(g->BiomeAt(x, z).id); }});
}

} // namespace vanilla::worldgen

namespace vanilla {

/// Générateurs des dimensions du plugin (world/generators/).
void RegisterWorldgen() {
	for (const char *id : {"vanilla:inverted", "vanilla:living", "vanilla:fragmented", "vanilla:core", "vanilla:void"})
		worldgen::Register(id);
}

} // namespace vanilla
