#pragma once
/**
 * @file bevel.hpp
 * @brief Congés (arrondis) et chanfreins sur les arêtes d'un solide à faces planes.
 *
 * L'opération est TOPOLOGIQUE, pas booléenne : les faces voisines reculent, une bande de facettes
 * planes les relie, les sommets sont raccordés. Le solide reste fermé et ses cotes exactes.
 *
 *  - congé : bande tangente aux deux faces, de rayon `size` (cylindre approché par `segments`) ;
 *  - chanfrein : facette plane à `size` de l'arête, mesuré sur chacune des deux faces ;
 *  - arête saillante (matière retirée) ou rentrante (matière ajoutée) ;
 *  - sommet où UNE arête s'arrête : la bande est coupée par la troisième face ;
 *  - DEUX arêtes qui se suivent (contour d'un dessus) : onglet ;
 *  - TROIS arêtes (coin d'une boîte) : portion de sphère, ou triangle pour un chanfrein.
 *
 * Limites, toujours signalées par une erreur et jamais par un maillage faux : sommets de plus de
 * trois arêtes, coins de congé mêlant arêtes saillantes et rentrantes, onglet entre des faces
 * d'inclinaisons différentes, rayon trop grand pour les faces voisines.
 */
#include <span>
#include <vector>

#include <sandbox/modeling/model.hpp>

namespace modeling {

struct BevelOptions {
	float size = 0.01f; ///< rayon du congé, ou recul du chanfrein (mètres)
	bool round = true;	///< congé ; faux : chanfrein
	int segments = 8;	///< facettes d'un quart de tour de congé (1 à 32)
	uint32_t feature = 0; ///< feature qui nomme les faces créées (0 : faces sans nom)
};

struct BevelResult {
	size_t edges = 0;		   ///< arêtes traitées (chaînes tangentes comprises)
	std::vector<FaceId> faces; ///< faces créées
};

/// Arêtes données, prolongées à leurs voisines tangentes (tour d'un cercle, contour déjà
/// arrondi) comme dans un logiciel de CAO. Sans doublon.
[[nodiscard]] std::vector<EdgeId> TangentChain(const Model &model, std::span<const EdgeId> edges);

/// Arêtes vives du modèle : entre deux faces dont l'angle dépasse `minAngle` (radians).
[[nodiscard]] std::vector<EdgeId> SharpEdges(const Model &model, float minAngle = 0.45f);

/// Arrondit ou chanfreine les arêtes (et leurs chaînes tangentes). En cas d'erreur, le modèle est
/// inchangé et le message dit quoi corriger.
Result<BevelResult, String> BevelEdges(Model &model, std::span<const EdgeId> edges, const BevelOptions &options);

/// Plus grand `size` accepté par `BevelEdges` pour ces arêtes (0 si aucun ne convient).
[[nodiscard]] float MaxBevelSize(const Model &model, std::span<const EdgeId> edges, BevelOptions options);

} // namespace modeling
