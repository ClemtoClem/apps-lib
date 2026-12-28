#pragma once
/**
 * @file host.hpp
 * @brief Contrat binaire entre le jeu et un plugin compilé : table de fonctions du jeu et points d'entrée C.
 *
 * Un plugin ne se lie pas au jeu : celui-ci lui remet une `HostApi` à la création. Les fonctions courantes
 * (blocs, positions, terrain) sont des pointeurs directs ; toutes les autres passent par `resolve` (nom →
 * numéro, une seule fois) puis `call`.
 */
#include <cstddef>
#include <cstdint>

#include "voxelia/plugins/value.hpp"

namespace voxelia {

/// Version du contrat : change avec `Value` ou `HostApi`. Un plugin d'une autre version est refusé.
inline constexpr uint32_t kPluginAbi = 2;

using BlockId = uint16_t; ///< identifiant numérique d'un bloc (0 : air)

inline constexpr int kChunkSize = 32; ///< côté d'un morceau de monde

/// Morceau de monde neuf que le générateur d'un plugin remplit.
struct GenChunk {
	BlockId *voxels = nullptr; ///< kChunkSize³ blocs ; indice : x + z × 32 + y × 32²
	int x = 0, y = 0, z = 0;   ///< coin minimal, en blocs
	uint64_t seed = 0;
};

struct HostApi {
	uint32_t version = kPluginAbi;
	void *host = nullptr;

	int (*resolve)(void *host, const char *name) = nullptr;							///< « world.fill » → numéro ; lève PluginError si inconnue
	Value (*call)(void *host, int id, const Value *args, size_t count) = nullptr; ///< lève PluginError en cas d'erreur

	// ── Chemins rapides ──
	BlockId (*blockAt)(void *host, int x, int y, int z) = nullptr;
	uint8_t (*orientAt)(void *host, int x, int y, int z) = nullptr;
	bool (*setBlock)(void *host, int x, int y, int z, BlockId id, uint8_t orient) = nullptr;
	bool (*isLoaded)(void *host, int x, int y, int z) = nullptr;
	int (*findBlock)(void *host, std::string_view name) = nullptr; ///< −1 : inconnu
	std::string_view (*blockName)(void *host, BlockId id) = nullptr;
	bool (*entityPos)(void *host, uint64_t entity, double out[3]) = nullptr;
	bool (*entityVelocity)(void *host, uint64_t entity, double out[3]) = nullptr;
	void (*setVelocity)(void *host, uint64_t entity, double x, double y, double z) = nullptr;

	// ── Terrain (pendant l'appel d'un générateur) ──
	const GenChunk *(*chunk)(void *host) = nullptr;
	/// Bruit simplex 2D dans [−1, 1] ; octaves 0 : bruit simple, sinon somme de 1 à 8 octaves.
	double (*noise2)(void *host, double seed, float x, float z, int octaves) = nullptr;
	double (*noise3)(void *host, double seed, float x, float y, float z) = nullptr;
};

} // namespace voxelia
