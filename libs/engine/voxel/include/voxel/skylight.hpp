#pragma once
/**
 * @file skylight.hpp
 * @brief Lumière du ciel dans une grille cubique : pleine (15) sous le ciel, elle descend sans
 *        perte dans l'air, s'affaiblit dans les feuilles et l'eau, puis se répand de côté en
 *        perdant 1 par bloc. Les blocs opaques l'arrêtent : les grottes sont sombres.
 */
#include <cstdint>
#include <span>

#include "types.hpp"

namespace voxel {

inline constexpr int kLightPad = 8;								  ///< marge de la grille autour d'un chunk
inline constexpr int kLightSize = kChunkSize + 2 * kLightPad;	  // 48
inline constexpr size_t kLightCells = size_t(kLightSize) * kLightSize * kLightSize;
/// Indice d'une cellule de la grille, en coordonnées du chunk (−kLightPad .. kChunkSize + kLightPad − 1).
[[nodiscard]] constexpr size_t LightIndex(int x, int y, int z) noexcept {
	return (size_t(y + kLightPad) * kLightSize + size_t(z + kLightPad)) * kLightSize + size_t(x + kLightPad);
}
inline constexpr uint8_t kLightOpaque = 255;

/// Grille `size`³ rangée y, z, x. `cost` : perte de chaque cellule (0 air, `kLightOpaque` : mur).
/// `open` (size², rangé z, x) : colonne à ciel ouvert au-dessus de la grille. `out` : 0..15.
void SpreadSkyLight(std::span<const uint8_t> cost, int size, std::span<const uint8_t> open, std::span<uint8_t> out);

} // namespace voxel
