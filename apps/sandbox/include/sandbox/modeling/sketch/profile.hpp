#pragma once
/**
 * @file profile.hpp
 * @brief Détection des profils fermés d'une esquisse : régions bordées par les lignes, cercles
 *        et arcs, avec leurs trous, pour alimenter les features d'extrusion, révolution, etc.
 *
 * Algorithme :
 *  - les lignes non constructives sont découpées à leurs intersections, les segments
 *    pendants (degré 1) sont retirés, puis les demi-arêtes sont parcourues en choisissant
 *    l'arête immédiatement à droite du demi-tour : chaque cycle d'aire positive est une face
 *    élémentaire du graphe planaire (comme les faces d'un dessin SketchUp) ;
 *  - un cercle complet est une boucle fermée à lui seul (approximé en polygone pour le
 *    profil ; le noyau gardera le cercle analytique via `sources`) ;
 *  - une boucle strictement contenue dans une autre, sans partager d'arête (autre composante
 *    connexe), devient un trou de la plus petite boucle qui la contient — et reste elle-même
 *    un profil extrudable (l'anneau et le disque intérieur sont deux faces distinctes).
 *
 * Limite documentée : les intersections ligne/cercle et cercle/cercle ne sont pas encore
 * découpées ; les arcs ne forment pas de profil à eux seuls.
 */
#include <vector>

#include "sketch.hpp"

namespace modeling::sketch {

struct ProfileLoop {
	/// Contour fermé, sans répéter le premier point. Extérieur en sens trigonométrique (CCW),
	/// trou en sens horaire (CW).
	std::vector<Vec2d> points;
	std::vector<CurveId> sources;
	/// Courbe d'où vient chaque côté : `edgeSources[i]` pour le côté points[i] → points[i + 1].
	std::vector<CurveId> edgeSources;
	[[nodiscard]] double SignedArea() const noexcept;
	[[nodiscard]] double Area() const noexcept;
};

struct Profile {
	ProfileLoop outer;
	std::vector<ProfileLoop> holes;
	/// Courbes contribuant au contour extérieur et aux trous (dédoublonnées).
	std::vector<CurveId> sources;
	/// Aire nette (extérieur moins trous), toujours positive.
	double area = 0.0;
};

struct ProfileSet {
	std::vector<Profile> profiles;
	/// Courbes non constructives qui ne bordent aucune région fermée (lignes ouvertes, arcs…).
	std::vector<CurveId> openCurves;
};

/// Détecte les régions fermées ; `tolerance` sert à souder les nœuds et à écarter les aires
/// dégénérées (mètres).
[[nodiscard]] ProfileSet FindProfiles(const Sketch &sketch, double tolerance = 1e-7);

} // namespace modeling::sketch
