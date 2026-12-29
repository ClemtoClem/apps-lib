#pragma once
/**
 * @file obj.hpp
 * @brief Échange de maillages avec les autres logiciels de modélisation (Wavefront .obj).
 *
 * Polygones, dépliage, lissage par face et matières sont gardés dans les deux sens. Les matières portent les noms
 * donnés ; à la lecture, un nom inconnu prend le premier rang libre.
 */
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "polymesh/polymesh.hpp"

namespace polymesh {

struct ObjLimits {
	size_t points = 100000, faces = 100000, corners = 64; ///< `corners` : par face
};
/// `materials` : nom de chaque rang (« m0 », « m1 »… à défaut).
[[nodiscard]] std::string WriteObj(const Mesh &mesh, std::string_view name, std::span<const std::string> materials = {});
/// Vide si le texte ne contient aucune face ou dépasse `limits`. `materials` : noms connus, complétés par ceux du fichier.
[[nodiscard]] std::optional<Mesh> ReadObj(std::string_view text, std::vector<std::string> *materials = nullptr, const ObjLimits &limits = {});

} // namespace polymesh
