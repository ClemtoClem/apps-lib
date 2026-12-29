#pragma once
/**
 * @file tile.hpp
 * @brief Petites textures procédurales répétables (herbe, pierre, planches…).
 */
#include <cstdint>
#include <functional>
#include <vector>

namespace gamekit {

/// Hachage d'une case ; `CellHash01` : le même, de 0 à 1.
[[nodiscard]] uint32_t CellHash(int x, int y, uint32_t seed) noexcept;
[[nodiscard]] float CellHash01(int x, int y, uint32_t seed) noexcept;
/// Bruit de valeur, de 0 à 1. `period` : nombre de cases avant répétition (0 : sans répétition).
[[nodiscard]] float CellNoise(float x, float y, uint32_t seed, int period = 0) noexcept;

/// Pixels RGBA linéaires d'une image carrée : couleur `rgb` (sRGB) multipliée par `shade(x, y)`.
[[nodiscard]] std::vector<uint8_t> PaintTile(int size, uint32_t rgb, const std::function<float(int, int)> &shade);

} // namespace gamekit
