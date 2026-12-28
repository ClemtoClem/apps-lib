// Générateur « Îles flottantes » (vanilla:islands), déclaré dans plugin.json :
// voxelia --new --world iles --generator vanilla:islands
#include <voxelia/plugins/gen.hpp>

#include "vanilla.hpp"

namespace vanilla {

namespace {

constexpr int kBottom = 40, kTop = 120; // altitudes entre lesquelles il peut y avoir une île

/// > 0 dans une île, plus grande au centre.
double Density(int x, int z) { return gen::Fbm(x, z, 0.012, 3, 1) - 0.18; }
/// Altitude du sommet (plateaux à des hauteurs variées).
int TopOf(int x, int z) { return 78 + Floor(gen::Noise(x, z, 0.006, 2) * 22 + gen::Noise(x, z, 0.05, 3) * 3); }

void Generate() {
	const auto &c = gen::Chunk();
	if (c.y + gen::kSize < kBottom || c.y > kTop)
		return;
	const BlockId stone = world::Id("vanilla:stone"), dirt = world::Id("vanilla:dirt"), grass = world::Id("vanilla:grass"), flower = world::Id("vanilla:flower_red");
	for (int x = c.x; x < c.x + gen::kSize; ++x)
		for (int z = c.z; z < c.z + gen::kSize; ++z) {
			const double d = Density(x, z);
			if (d <= 0)
				continue;
			// Dessous en pointe : plus l'île est dense, plus elle est épaisse.
			const int top = TopOf(x, z), bottom = top - 2 - Floor(d * 90);
			gen::Fill({x, bottom, z}, {x, top, z}, stone);
			gen::Fill({x, std::max(bottom, top - 3), z}, {x, top - 1, z}, dirt);
			gen::Set(x, top, z, grass);
			if (gen::Random(x, top, z) < 0.012)
				gen::Set(x, top + 1, z, flower);
		}
}

/// La terre ferme la plus proche de l'origine (spirale de 8 en 8 blocs).
Cell SpawnPoint() {
	for (int r = 0; r < 64; ++r)
		for (int k = 0; k <= 8 * r; ++k) {
			const double a = k / (8.0 * r + 1) * 6.2832;
			const int x = Floor(std::cos(a) * r * 8), z = Floor(std::sin(a) * r * 8);
			if (Density(x, z) > 0.05)
				return {x, TopOf(x, z) + 2, z};
		}
	return {0, 100, 0};
}

} // namespace

void RegisterIslands() { voxel::Generator("islands", Generate, {.spawn = SpawnPoint}); }

} // namespace vanilla
