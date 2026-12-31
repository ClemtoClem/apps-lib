#pragma once
/**
 * @file tool_icons.hpp
 * @brief Pictogrammes des outils, tracés au trait dans la barre et le panneau de réparation.
 */
#include <sdl3/render/canvas.hpp>

#include "mute/core/items.hpp"

namespace mute {

/// Dessine l'outil `kind` au centre de `r`.
void DrawToolIcon(sdl3::Canvas &canvas, const sdl3::FRect &r, ItemKind kind, sdl3::Color color);

} // namespace mute
