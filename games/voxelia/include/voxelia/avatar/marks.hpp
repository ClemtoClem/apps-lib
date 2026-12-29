#pragma once
/// Marques peintes sur le visage : de la couleur seule, jamais de relief.
#include "voxelia/avatar/geometry.hpp"

namespace voxelia::avatar {

[[nodiscard]] bool HasMarks(const Face &f) noexcept;
/// Couleur du visage au point (`x`, `y`) du repère de la tête, marques posées sur `skin`. `texel` : côté d'un texel.
[[nodiscard]] sdl3::Color PaintMarks(const Face &f, const RigGeom &rg, float x, float y, float texel, sdl3::Color skin);

} // namespace voxelia::avatar
