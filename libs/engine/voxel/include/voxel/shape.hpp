// voxel/shape.hpp — boîte de collision, droite ou triangulaire.
//
// Une boîte triangulaire est une boîte dont on enlève une arête : le plan de coupe passe par les deux
// arêtes voisines. Les dimensions de la boîte donnent donc l'inclinaison (1 de long, 0,25 de haut : 14°).
// Deux arêtes enlevées font un coin de toit.
//
//   JSON : {"box": [x0, y0, z0, x1, y1, z1], "cut": "up north"}            pente qui monte vers le sud
//          {"box": [...], "cut": ["up north", "up west"]}                  angle extérieur
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include <math/math.hpp>

namespace voxel {

/// Arête enlevée : signes des deux faces qui s'y rencontrent, 0 sur l'axe de l'arête. Tout à 0 : aucune.
using BoxCut = std::array<int8_t, 3>;
using BoxCuts = std::array<BoxCut, 2>;

[[nodiscard]] constexpr bool HasCut(const BoxCuts &cuts) noexcept { return cuts[0] != BoxCut{} || cuts[1] != BoxCut{}; }
/// « up north » ↔ arête ; `nullopt` si le nom ne désigne pas deux faces voisines.
[[nodiscard]] std::optional<BoxCut> CutFromName(std::string_view name) noexcept;
[[nodiscard]] std::string CutName(const BoxCut &cut);
/// Arêtes tournées avec le bloc posé.
[[nodiscard]] BoxCuts RotateCuts(const BoxCuts &cuts, uint8_t orient) noexcept;

struct SolidBox {
	math::FVector3 min{}, max{};
	BoxCuts cuts{};

	[[nodiscard]] SolidBox Rotated(uint8_t orient) const noexcept;
	[[nodiscard]] SolidBox Moved(const math::FVector3 &by) const noexcept { return {min + by, max + by, cuts}; }
	/// La boîte droite `a` pénètre la forme (un simple contact ne compte pas).
	[[nodiscard]] bool Overlaps(const math::FAABB &a) const noexcept;
	[[nodiscard]] bool Contains(const math::FVector3 &p) const noexcept;

	struct Contact {
		float at = 0.f;		 // position de la face touchée sur l'axe
		bool sloped = false; // face inclinée
	};
	/// Face rencontrée par `a` quand elle avance sur `axis` dans le sens `dir` : sous une boîte qui tombe
	/// sur une pente, la hauteur de la pente là où la boîte la touche.
	[[nodiscard]] Contact Face(const math::FAABB &a, int axis, float dir) const noexcept;

	struct Hit {
		float distance = 0.f;
		math::IVec3 normal{}; // axe dominant de la face touchée
	};
	/// Entrée d'un rayon ; vide s'il manque la forme ou part de l'intérieur.
	[[nodiscard]] std::optional<Hit> Raycast(const math::FVector3 &origin, const math::FVector3 &dir) const noexcept;
};

} // namespace voxel
