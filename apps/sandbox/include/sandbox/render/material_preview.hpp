#pragma once
/**
 * @file material_preview.hpp
 * @brief Vignette d'un matériau : une sphère éclairée, calculée sans carte graphique.
 */
#include <filesystem>

#include "sandbox/render/image_render.hpp"

namespace sandbox {

/// Image carrée de `size` pixels, fond transparent. `folder` : dossier des images de matériaux.
[[nodiscard]] Picture MaterialPreview(const modeling::Material &material, const std::filesystem::path &folder, int size = 96);

} // namespace sandbox
