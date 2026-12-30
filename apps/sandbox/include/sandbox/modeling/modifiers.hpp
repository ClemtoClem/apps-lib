#pragma once
/**
 * @file modifiers.hpp
 * @brief Modificateurs NON DESTRUCTIFS (comme ceux de Blender) : une pile d'opérations appliquée
 *        à un modèle de base que rien ne modifie.
 *
 * Chaque modificateur reçoit le résultat du précédent. On peut le régler, le désactiver, le
 * réordonner ou le retirer à tout moment ; « appliquer » consiste à remplacer la base par le
 * résultat. Un modificateur qui échoue est ignoré (le reste de la pile s'évalue) et son message
 * est rendu, jamais avalé.
 */
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <sandbox/modeling/model.hpp>

namespace modeling::modifiers {

using ModifierId = uint32_t;

/// Symétrie : la moitié modélisée et son reflet, soudés sur le plan.
struct Mirror {
	int axis = 0;		 ///< normale du plan : 0 X, 1 Y (hauteur), 2 Z
	float offset = 0.f;	 ///< position du plan le long de l'axe (repère du groupe, mètres)
	bool weld = true;	 ///< soude les deux moitiés et retire les faces posées sur le plan
	[[nodiscard]] bool operator==(const Mirror &) const = default;
};

/// Réseau linéaire (pas constant) ou circulaire (autour d'un axe).
struct Array {
	bool circular = false;
	int count = 3; ///< nombre d'exemplaires, l'original compris
	/// Linéaire : pas entre deux exemplaires. `relative` : en multiples de la taille du modèle.
	bool relative = true;
	Vec3 step{1.f, 0.f, 0.f};
	/// Circulaire : axe (0 X, 1 Y, 2 Z), centre et angle total (degrés ; 360 = tour complet).
	int axis = 1;
	Vec3 center{0.f, 0.f, 0.f};
	float angle = 360.f;
	bool weld = false; ///< soude les exemplaires qui se touchent
	[[nodiscard]] bool operator==(const Array &) const = default;
};

/// Subdivision de surface de Catmull-Clark : arrondit une forme simple.
struct Subdivide {
	int levels = 2; ///< 1 à 4 ; chaque niveau multiplie les faces par quatre
	/// Arêtes plus vives que cet angle (degrés) gardées vives ; 180 : tout est lissé.
	float crease = 180.f;
	[[nodiscard]] bool operator==(const Subdivide &) const = default;
};

/// Congé ou chanfrein de toutes les arêtes vives (cf. modeling/bevel.hpp).
struct Bevel {
	float size = 0.02f;
	bool round = true;
	int segments = 4;
	float angle = 30.f; ///< angle minimal (degrés) entre deux faces pour traiter leur arête
	[[nodiscard]] bool operator==(const Bevel &) const = default;
};

using ModifierData = std::variant<Mirror, Array, Subdivide, Bevel>;

struct Modifier {
	ModifierId id = 0;
	bool enabled = true;
	ModifierData data;
	[[nodiscard]] bool operator==(const Modifier &) const = default;
};
using Stack = std::vector<Modifier>;

/// Clé stable d'un type (fichiers, API) : « mirror », « array », « subdivide », « bevel ».
[[nodiscard]] std::string_view KindOf(const ModifierData &data) noexcept;
/// Modificateur par défaut d'un type ; NONE si la clé est inconnue.
[[nodiscard]] Option<ModifierData> MakeModifier(std::string_view kind);

struct Evaluation {
	Model model;
	std::vector<std::pair<ModifierId, String>> errors; ///< modificateurs ignorés et pourquoi
};

/// Résultat de la pile sur `base` (inchangée). Au-delà de `maxFaces` faces, un modificateur est
/// refusé plutôt que de figer l'application.
[[nodiscard]] Evaluation Evaluate(const Model &base, const Stack &stack, size_t maxFaces = 400'000);

} // namespace modeling::modifiers
