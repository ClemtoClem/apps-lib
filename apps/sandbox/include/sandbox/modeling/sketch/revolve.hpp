#pragma once
/**
 * @file revolve.hpp
 * @brief Révolution d'un profil fermé d'esquisse autour de l'axe vertical local (u = 0) du plan.
 *
 * Le profil est exprimé dans le plan de l'esquisse : son abscisse `x` devient le rayon autour de
 * l'axe porté par `v` passant par l'origine du plan, son ordonnée `y` la position le long de
 * l'axe. Un profil entièrement du côté `x ≥ 0` engendre un solide de révolution fermé (un
 * rectangle touchant l'axe donne un cylindre, un profil détaché de l'axe un tore). Un angle
 * inférieur à 2π produit une portion de révolution fermée par deux faces planes (section de
 * départ et section d'arrivée). Les profils à trous ne sont pas pris en charge.
 */
#include <numbers>

#include <sandbox/modeling/model.hpp>
#include <sandbox/modeling/sketch/plane.hpp>
#include <sandbox/modeling/sketch/profile.hpp>

namespace modeling::sketch {

struct RevolveProfileOptions {
	int segments = 48;
	/// Angle balayé en radians, dans ]0 ; 2π] ; 2π (défaut) : révolution complète sans capuchons.
	double angle = 2.0 * std::numbers::pi;
	uint32_t material = INVALID_ID;
	uint32_t feature = 0; ///< feature qui nomme les faces (cf. features/topology.hpp) ; 0 : sans nom
};

/// Révolution du contour extérieur de `profile` autour de l'axe (origin, v), sur `angle` radians.
[[nodiscard]] Result<Model, String> RevolveProfile(const Profile &profile, const PlaneFrame &plane,
													const RevolveProfileOptions &options = {});

} // namespace modeling::sketch
