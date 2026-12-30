#pragma once
/**
 * @file timeline.hpp
 * @brief Timeline de features : corps paramétrique persistant.
 *
 * Un `Body` possède une chronologie de features typées et un cache d'évaluation (dernier
 * modèle valide, préfixe valide, erreur éventuelle) :
 *  - `ExtrudeFeature`, `RevolveFeature` : un profil fermé d'une esquisse du document, balayé ;
 *  - `EdgeFeature` : congé ou chanfrein sur des arêtes désignées par leur nom persistant
 *    (`EdgeName`), qui survivent donc aux changements de cotes en amont.
 *
 * Les dimensions sont des paramètres de la table d'une esquisse : une profondeur ou un rayon peut
 * être une expression des cotes (`2 * largeur_1`). L'évaluateur est dans le document.
 */
#include <cstdint>
#include <variant>
#include <vector>

#include <sandbox/modeling/features/topology.hpp>
#include <sandbox/modeling/model.hpp>
#include <sandbox/modeling/parametric/parameter.hpp>

namespace modeling::features {

using FeatureId = uint32_t;

/// Comment une feature se combine au corps construit par les features précédentes.
enum class FeatureMode : uint8_t {
	NewBody,  ///< remplace le corps (base)
	Add,      ///< union avec le corps courant
	Cut,      ///< soustraction : l'extrusion part de la face d'esquisse vers l'intérieur
	Intersect ///< intersection avec le corps courant
};

struct ExtrudeFeature {
	uint64_t sketch = 0; ///< identifiant d'esquisse du document
	size_t profile = 0;	 ///< rang du profil fermé dans `ProfileSet::profiles`
	parametric::ParameterId depth = parametric::kNoParameter; ///< paramètre dans la table de l'esquisse
	FeatureMode mode = FeatureMode::NewBody;
};

/// Révolution complète du contour extérieur du profil autour de l'axe local `v` (u = 0) du plan
/// de l'esquisse ; `segments` ne règle que la finesse du maillage de révolution.
struct RevolveFeature {
	uint64_t sketch = 0;
	size_t profile = 0;
	int segments = 48;
	/// Angle balayé (paramètre d'angle dans la table de l'esquisse) ; `kNoParameter` = 360°.
	parametric::ParameterId angle = parametric::kNoParameter;
	FeatureMode mode = FeatureMode::NewBody;
};

/// Congé (arrondi) ou chanfrein d'arêtes du corps courant (cf. modeling/bevel.hpp).
struct EdgeFeature {
	bool round = true;	 ///< congé ; faux : chanfrein
	uint64_t sketch = 0; ///< esquisse dont la table contient `size`
	parametric::ParameterId size = parametric::kNoParameter; ///< rayon, ou recul du chanfrein
	int segments = 8;	 ///< facettes par quart de tour (congé)
	std::vector<EdgeName> edges; ///< une référence par chaîne d'arêtes tangentes
};

using FeatureData = std::variant<ExtrudeFeature, RevolveFeature, EdgeFeature>;

struct Feature {
	FeatureId id = 0;
	String name;
	FeatureData data;
	bool suppressed = false;
};

struct Body {
	uint64_t id = 0;
	String name;
	std::vector<Feature> timeline;
	FeatureId nextFeature = 1;

	// Cache d'évaluation du corps : `cache[i]` est le modèle après les i+1 premières features
	// (les features supprimées y recopient l'état précédent). `model` est le dernier modèle
	// valide (jamais effacé par un échec de reconstruction), `validPrefix` le nombre de features
	// valides consécutives (taille du cache) et `error` la dernière erreur.
	Model model;
	std::vector<Model> cache;
	size_t validPrefix = 0;
	String error;

	/// Matériau peint sur chaque face, par nom de face : la peinture survit aux reconstructions.
	std::vector<std::pair<uint64_t, uint32_t>> paint;
};

} // namespace modeling::features
