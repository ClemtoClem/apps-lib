#pragma once
/**
 * @file gen.hpp
 * @brief Outils des générateurs de terrain : écriture directe dans le morceau de monde en cours.
 *
 * Coordonnées du monde ; hors du morceau, l'écriture est ignorée. Le résultat doit dépendre seulement de la
 * position et de la graine : un morceau que personne n'a modifié est refait à l'identique.
 */
#include <core/hash.hpp>
#include <math/noise.hpp>

#include "voxelia/plugins/sdk.hpp"

namespace voxelia::sdk::gen {

inline constexpr int kSize = kChunkSize;
inline constexpr size_t kColumns = size_t(kSize) * kSize;

/// Une valeur par colonne du morceau (z puis x) ; vide : colonne ignorée.
using Heights = std::array<std::optional<int>, kColumns>;

[[nodiscard]] inline const GenChunk &Chunk() { return *sdk::detail::Api().chunk(sdk::detail::Api().host); }

[[nodiscard]] inline BlockId *Voxel(const GenChunk &c, int x, int y, int z) noexcept {
	const int lx = x - c.x, ly = y - c.y, lz = z - c.z;
	if (!c.voxels || lx < 0 || ly < 0 || lz < 0 || lx >= kSize || ly >= kSize || lz >= kSize)
		return nullptr;
	return c.voxels + (lx + lz * kSize + ly * kSize * kSize);
}
inline void Set(int x, int y, int z, BlockId b) {
	if (BlockId *v = Voxel(Chunk(), x, y, z))
		*v = b;
}
/// Bloc du morceau ; vide hors du morceau.
[[nodiscard]] inline std::optional<BlockId> Get(int x, int y, int z) {
	const BlockId *v = Voxel(Chunk(), x, y, z);
	return v ? std::optional(*v) : std::nullopt;
}
/// Pavé [a, b], découpé au morceau.
inline void Fill(Cell a, Cell b, BlockId block) {
	const GenChunk &c = Chunk();
	const int x0 = std::max(std::min(a.x, b.x), c.x), x1 = std::min(std::max(a.x, b.x), c.x + kSize - 1);
	const int y0 = std::max(std::min(a.y, b.y), c.y), y1 = std::min(std::max(a.y, b.y), c.y + kSize - 1);
	const int z0 = std::max(std::min(a.z, b.z), c.z), z1 = std::min(std::max(a.z, b.z), c.z + kSize - 1);
	if (x0 > x1)
		return;
	for (int y = y0; y <= y1; ++y)
		for (int z = z0; z <= z1; ++z)
			std::fill_n(Voxel(c, x0, y, z), x1 - x0 + 1, block);
}

/// Bruits simplex dans [−1, 1].
[[nodiscard]] inline double Noise(double x, double z, double scale, double seed = 0) {
	const HostApi &api = sdk::detail::Api();
	return api.noise2(api.host, seed, static_cast<float>(x * scale), static_cast<float>(z * scale), 0);
}
[[nodiscard]] inline double Fbm(double x, double z, double scale, int octaves, double seed = 0) {
	const HostApi &api = sdk::detail::Api();
	return api.noise2(api.host, seed, static_cast<float>(x * scale), static_cast<float>(z * scale), octaves);
}
[[nodiscard]] inline double Noise3(double x, double y, double z, double scale, double seed = 0) {
	const HostApi &api = sdk::detail::Api();
	return api.noise3(api.host, seed, static_cast<float>(x * scale), static_cast<float>(y * scale), static_cast<float>(z * scale));
}
/// Nombre de [0, 1) propre à une position et à un usage (`salt`).
[[nodiscard]] inline double Random(int x, int y, int z, int salt = 0) {
	uint64_t h = Chunk().seed;
	for (const int v : {x, y, z, salt})
		h = core::Mix64(h ^ static_cast<uint64_t>(static_cast<int64_t>(v)) * uint64_t{0x9E3779B97F4A7C15});
	return static_cast<double>(h >> 11) * 0x1.0p-53;
}

/// Remplit chaque colonne de `low` à `high` compris (colonnes vides ignorées).
template <typename Low, typename High> void Columns(Low low, High high, BlockId block) {
	const GenChunk &c = Chunk();
	for (int z = 0; z < kSize; ++z)
		for (int x = 0; x < kSize; ++x) {
			const size_t i = size_t(z) * kSize + size_t(x);
			const std::optional<int> a = low(i), b = high(i);
			if (a && b && *a <= *b)
				Fill({c.x + x, *a, c.z + z}, {c.x + x, *b, c.z + z}, block);
		}
}

struct CarveOptions {
	double scale = 0.02, scaleY = 0.02, threshold = 0.5, seed = 0;
	int y0 = -1000000, y1 = 1000000;
	BlockId block = kAir;
	std::optional<BlockId> replace = {}; ///< seulement à la place de ce bloc
};
/// Met `block` là où le bruit 3D dépasse le seuil.
inline void Carve(const CarveOptions &o) {
	const GenChunk &c = Chunk();
	const HostApi &api = sdk::detail::Api();
	for (int y = std::max(o.y0, c.y); y <= std::min(o.y1, c.y + kSize - 1); ++y)
		for (int z = c.z; z < c.z + kSize; ++z) {
			BlockId *row = Voxel(c, c.x, y, z);
			for (int x = 0; x < kSize; ++x) {
				if (o.replace ? row[x] != *o.replace : row[x] == o.block)
					continue;
				if (o.threshold < -1 || api.noise3(api.host, o.seed, static_cast<float>((c.x + x) * o.scale), static_cast<float>(y * o.scaleY), static_cast<float>(z * o.scale)) > o.threshold)
					row[x] = o.block;
			}
		}
}

/// Sols à l'air libre du morceau : `top(i)` remplace le bloc `replace` découvert de la colonne i, `under(i)`
/// les `depth` blocs qui sont dessous.
template <typename Top, typename Under> void Surface(BlockId replace, Top top, Under under, int depth = 3) {
	const GenChunk &c = Chunk();
	for (int z = 0; z < kSize; ++z)
		for (int x = 0; x < kSize; ++x) {
			const size_t i = size_t(z) * kSize + size_t(x);
			for (int y = kSize - 2; y >= 0; --y) {
				auto at = [&](int k) -> BlockId & { return *Voxel(c, c.x + x, c.y + k, c.z + z); };
				if (at(y) != replace || at(y + 1) != kAir)
					continue;
				at(y) = top(i);
				for (int k = 1; k <= depth && y - k >= 0 && at(y - k) == replace; ++k)
					at(y - k) = under(i);
			}
		}
}

struct Ore {
	BlockId block = kAir, in = kAir;
	double chance = 0;
	int minY = -1000000, maxY = 1000000;
};
/// Sème des blocs au hasard, toujours aux mêmes endroits.
inline void Ores(std::span<const Ore> ores) {
	const GenChunk &c = Chunk();
	uint64_t salt = 0;
	for (const Ore &o : ores) {
		++salt;
		for (int y = std::max(o.minY, c.y); y <= std::min(o.maxY, c.y + kSize - 1); ++y)
			for (int z = c.z; z < c.z + kSize; ++z) {
				BlockId *row = Voxel(c, c.x, y, z);
				for (int x = 0; x < kSize; ++x)
					if (row[x] == o.in && static_cast<double>(math::Hash01(c.x + x, y, z, c.seed ^ (salt * 0x9E3779B97F4A7C15ULL))) < o.chance)
						row[x] = o.block;
			}
	}
}

struct Spot {
	int x = 0, z = 0;
};
/// Colonnes tirées au sort ; `margin` : aussi autour du morceau (un arbre né chez le voisin déborde ici).
[[nodiscard]] inline std::vector<Spot> Spots(double chance, int salt, int margin) {
	const GenChunk &c = Chunk();
	const uint64_t seed = c.seed ^ core::Mix64(static_cast<uint64_t>(static_cast<int64_t>(salt)));
	std::vector<Spot> out;
	for (int z = c.z - margin; z < c.z + kSize + margin; ++z)
		for (int x = c.x - margin; x < c.x + kSize + margin; ++x)
			if (static_cast<double>(math::Hash01(x, 0, z, seed)) < chance)
				out.push_back({x, z});
	return out;
}

/// Structure d'un plugin, ancre en (x, y, z), découpée au morceau.
inline void Structure(std::string_view id, int x, int y, int z) { (void)Invoke<"gen.structure">(id, x, y, z); }

} // namespace voxelia::sdk::gen
