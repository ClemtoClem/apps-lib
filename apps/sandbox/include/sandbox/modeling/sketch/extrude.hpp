#pragma once
/**
 * @file extrude.hpp
 * @brief Extrusion d'un profil fermé d'esquisse en maillage éditable (`Model`).
 *
 * Le profil (contour extérieur et trous, déjà orientés dans le plan) est projeté dans le repère
 * du monde, puis une face libre est créée et poussée par `PushPull` : on obtient un solide fermé
 * (fond, dessus, flancs, y compris les parois des trous), éditable avec les outils SketchUp
 * existants. Avec `ExtrudeOptions::feature`, chaque face est nommée d'après la courbe d'esquisse
 * qui l'a balayée : les congés en aval la retrouvent après un changement de cote.
 */
#include <sandbox/modeling/model.hpp>
#include <sandbox/modeling/sketch/plane.hpp>
#include <sandbox/modeling/sketch/profile.hpp>

namespace modeling::sketch {

struct ExtrudeOptions {
	uint32_t material = INVALID_ID;
	uint32_t feature = 0; ///< feature qui nomme les faces (cf. features/topology.hpp) ; 0 : sans nom
};

/// Extrude `profile` le long de la normale de `plane` de `height` mètres (négatif : vers
/// l'arrière). Échoue si le profil est dégénéré ou si la face de base ne peut pas être créée.
[[nodiscard]] Result<Model, String> ExtrudeProfile(const Profile &profile, const PlaneFrame &plane, double height,
												   const ExtrudeOptions &options = {});

} // namespace modeling::sketch
