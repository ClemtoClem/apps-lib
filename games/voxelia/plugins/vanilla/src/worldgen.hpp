#pragma once
/**
 * @file worldgen.hpp
 * @brief Générateurs de terrain décrits en JSON (world/generators/) : « islands », « noise », « caverns ».
 *
 * Un générateur nomme ses biomes ; chaque biome donne ses blocs et ses décors. Tout dépend de la position et de
 * la graine seulement : un morceau de monde refait est identique.
 */
#include <functional>
#include <memory>

#include <voxelia/plugins/gen.hpp>

#include "vanilla.hpp"

namespace vanilla::worldgen {

using MaybeBlock = std::optional<BlockId>;

struct Range {
	double min = 0, max = 0;
	/// Entier de la plage, tiré d'après la position.
	[[nodiscard]] int At(int x, int z, int salt) const { return Floor(min + gen::Random(x, salt, z, 7) * (max - min + 0.999)); }
};

enum class Feature : uint8_t { Block, Structure, Spire, GiantTree, Cluster, Patch };

/// Décor d'un biome (« decorations »).
struct Decoration {
	Feature feature = Feature::Block;
	int salt = 0, depth = 1;
	int reach = 0; ///< débordement sur les morceaux voisins, en blocs
	double chance = 0, ruined = 0, sapChance = 0;
	Range height, radius, size;
	bool square = false, hollow = false, taper = true, ceiling = false;
	bool anywhere = true;	 ///< faux : seulement sur les blocs de `on`
	std::vector<BlockId> on;
	std::string structure;
	MaybeBlock block, accent, crown, tip, trunk, leaves, sap, fruit, floor, climb, core;
};

struct Biome {
	std::string id;
	bool hasGround = false; ///< faux : biome sans blocs propres (océan)
	BlockId surface = kAir, filler = kAir, subsurface = kAir, underwater = kAir;
	int depth = 3;
	double height = 64, variation = 8;
	std::vector<Decoration> decorations;
};

[[nodiscard]] std::shared_ptr<const Biome> LoadBiome(std::string_view id, std::string_view plugin);

/// Ce dont les décors ont besoin : biomes présents, biome d'une colonne, altitude de son sol.
struct Terrain {
	std::vector<std::shared_ptr<const Biome>> biomes;
	int sea = -1000;
	std::function<const Biome &(int x, int z)> biomeAt;
	std::function<std::optional<int>(int x, int z)> groundAt;
};
/// Pose les décors des biomes sur le sol du morceau courant.
void Decorate(const Terrain &terrain);

/// Déclare le générateur `id` (« plugin:nom ») décrit dans world/.
void Register(std::string_view id);

} // namespace vanilla::worldgen
