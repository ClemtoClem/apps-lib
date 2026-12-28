// « Biomes variés » (vanilla:biomes) : complète le terrain du moteur (base « normal »).
//
// Le moteur fait le relief, la mer et les cavernes. Ce générateur y met ce que décrit world/biomes/ : le
// sol, les arbres et les fleurs de chaque biome. Il ajoute aussi les biomes rares, absents des règles de
// climat : un bruit lent les place à l'intérieur d'un biome ordinaire.
#include <set>

#include "worldgen.hpp"

namespace vanilla {

namespace {

struct Rare {
	std::string_view inside, biome;
	double above; ///< bruit minimal
	int seed;
};
constexpr Rare kRare[] = {
	{"vanilla:forest", "vanilla:flower_forest", 0.3, 501},	 {"vanilla:forest", "vanilla:autumn_forest", 0.3, 502},
	{"vanilla:birch_forest", "vanilla:autumn_forest", 0.25, 502}, {"vanilla:dark_forest", "vanilla:enchanted_forest", 0.25, 503},
	{"vanilla:jungle", "vanilla:bamboo_jungle", 0.2, 504},	 {"vanilla:taiga", "vanilla:redwood_forest", 0.25, 505},
	{"vanilla:desert", "vanilla:volcanic", 0.4, 506},			 {"vanilla:savanna", "vanilla:wasteland", 0.3, 507},
	{"vanilla:plains", "vanilla:mushroom_island", 0.55, 508},	 {"vanilla:plains", "vanilla:wasteland", 0.5, 507},
};

std::string RareOf(const std::string &id, int x, int z) {
	for (const Rare &r : kRare)
		if (r.inside == id && gen::Fbm(x, z, 0.0022, 2, r.seed) > r.above)
			return std::string(r.biome);
	return id;
}

struct BiomeState {
	std::map<std::string, std::shared_ptr<const worldgen::Biome>, std::less<>> biomes;
	bool asking = false; ///< world.climate demande aussi son avis à ce générateur : ne rien répondre alors
};

const std::shared_ptr<const worldgen::Biome> &BiomeOf(const std::string &id) {
	auto &b = State<BiomeState>().biomes[id];
	if (!b)
		b = worldgen::LoadBiome(id, "vanilla");
	return b;
}

struct Column {
	int height = 0;
	std::string biome;
};
Column ColumnAt(int x, int z) {
	State<BiomeState>().asking = true;
	const Value c = world::Climate(x, z);
	State<BiomeState>().asking = false;
	return {c.Int("height"), RareOf(c.Str("biome"), x, z)};
}

/// Colonnes du morceau et de ses abords, calculées une fois.
class ColumnCache {
public:
	ColumnCache(int ox, int oz) : m_x(ox - kMargin), m_z(oz - kMargin), m_cells(size_t(kSide) * kSide) {}
	const Column &At(int x, int z) {
		auto &cell = m_cells[size_t(z - m_z) * kSide + size_t(x - m_x)];
		if (!cell)
			cell = ColumnAt(x, z);
		return *cell;
	}

private:
	static constexpr int kMargin = 16, kSide = gen::kSize + 2 * kMargin; // plus que le débordement d'un décor
	int m_x, m_z;
	std::vector<std::optional<Column>> m_cells;
};

void Generate() {
	const auto &chunk = gen::Chunk();
	const int ox = chunk.x, oy = chunk.y, oz = chunk.z, size = gen::kSize;
	ColumnCache columns(ox, oz);

	// Tous les 4 blocs, et 16 autour : un arbre né chez le voisin doit être vu ici aussi.
	int low = 100000, high = -100000;
	std::set<std::string> seen;
	for (int gx = -16; gx < size + 16; gx += 4)
		for (int gz = -16; gz < size + 16; gz += 4) {
			const Column &c = columns.At(ox + gx, oz + gz);
			low = std::min(low, c.height);
			high = std::max(high, c.height);
			seen.insert(c.biome);
		}
	if (oy + size < low - 24 || oy > high + 48) // loin du sol : rien à faire
		return;

	// Les arbres du moteur laissent la place à ceux des biomes.
	std::vector<gen::Ore> clear;
	for (const char *tree : {"vanilla:oak_log", "vanilla:oak_leaves", "vanilla:spruce_log", "vanilla:spruce_leaves", "vanilla:cactus"})
		clear.push_back({.block = kAir, .in = world::Id(tree), .chance = 2});
	gen::Ores(clear);

	// Sol : les blocs du moteur remplacés par ceux du biome.
	const BlockId ground[] = {world::Id("vanilla:grass"), world::Id("vanilla:sand"), world::Id("vanilla:snowy_grass")};
	const BlockId dirt = world::Id("vanilla:dirt"), sand = ground[1];
	auto ordinary = [&](BlockId b) { return std::ranges::find(ground, b) != std::end(ground); };
	const bool custom = std::ranges::any_of(seen, [&](const std::string &id) { return BiomeOf(id)->hasGround && !ordinary(BiomeOf(id)->surface); });
	if (custom && oy <= high + 12 && oy + size >= low - 12)
		for (int x = ox; x < ox + size; ++x)
			for (int z = oz; z < oz + size; ++z) {
				const Column &c = columns.At(x, z);
				const auto top = gen::Get(x, c.height, z);
				const worldgen::Biome &b = *BiomeOf(c.biome);
				if (!top || !b.hasGround || !ordinary(*top))
					continue;
				gen::Set(x, c.height, z, c.height < 0 ? b.underwater : b.surface);
				for (int k = 1; k <= b.depth; ++k)
					if (const auto under = gen::Get(x, c.height - k, z); under == dirt || under == sand)
						gen::Set(x, c.height - k, z, b.subsurface);
			}

	// Arbres, fleurs, rochers, maisons : ceux des biomes présents ici.
	const BlockId water = world::Id("vanilla:water");
	worldgen::Terrain here;
	here.sea = 0;
	for (const std::string &id : seen)
		here.biomes.push_back(BiomeOf(id));
	here.biomeAt = [&](int x, int z) -> const worldgen::Biome & { return *BiomeOf(columns.At(x, z).biome); };
	here.groundAt = [&](int x, int z) -> std::optional<int> {
		const int h = columns.At(x, z).height;
		// Une caverne peut avoir percé le sol : on ne plante pas dans le vide.
		const auto top = gen::Get(x, h, z);
		return top == kAir || top == water ? std::nullopt : std::optional(h);
	};
	worldgen::Decorate(here);
}

} // namespace

void RegisterBiomes() {
	voxel::Generator("biomes", Generate, {.biome = [](int x, int z) -> std::optional<std::string> {
						 if (State<BiomeState>().asking)
							 return std::nullopt;
						 return ColumnAt(x, z).biome;
					 }});
}

} // namespace vanilla
