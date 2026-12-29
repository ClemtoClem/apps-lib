#pragma once
/**
 * @file polymesh.hpp
 * @brief Maillage de polygones modifiable : sommets partagés, faces à trois côtés ou plus, une image dépliée par coin.
 *
 * Les opérations prennent des rangs de sommets ou de faces et rendent ce qu'elles ont créé, pour que l'outil
 * qui les appelle puisse le sélectionner. Les faces sont tournées vers l'extérieur en sens antihoraire. Aucune
 * opération n'échoue sur un rang invalide : il est ignoré.
 */
#include <array>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include <math/math.hpp>

namespace polymesh {

using math::FVector2;
using math::FVector3;
using Index = uint32_t;
using Edge = std::pair<Index, Index>; ///< plus petit rang d'abord

[[nodiscard]] constexpr Edge MakeEdge(Index a, Index b) noexcept { return a < b ? Edge{a, b} : Edge{b, a}; }

struct Face {
	std::vector<Index> points;
	std::vector<FVector2> uv; ///< un par coin, 0 à 1, origine en haut à gauche
	uint16_t material = 0;
	bool smooth = true;
	bool operator==(const Face &) const = default;
};

struct Mesh {
	std::vector<FVector3> points;
	std::vector<Face> faces;

	bool operator==(const Mesh &) const = default;
	[[nodiscard]] bool Empty() const noexcept { return faces.empty(); }
	[[nodiscard]] math::FAABB Bounds() const noexcept;
	[[nodiscard]] FVector3 FaceNormal(Index face) const noexcept; ///< unitaire, nulle si la face est plate
	[[nodiscard]] FVector3 FaceCenter(Index face) const noexcept;
	[[nodiscard]] size_t TriangleCount() const noexcept;
	[[nodiscard]] std::vector<Edge> Edges() const; ///< sans doublon, triées
	/// Arêtes d'une seule face : vide pour une forme fermée.
	[[nodiscard]] std::vector<Edge> OpenEdges() const;
	/// Normale de chaque coin de chaque face ; un angle de plus de `sharp` degrés reste une arête vive.
	[[nodiscard]] std::vector<std::vector<FVector3>> CornerNormals(float sharp = 50.f) const;
	/// Trois rangs de sommets par triangle ; `owner` : face d'origine de chaque triangle.
	[[nodiscard]] std::vector<Index> Triangles(std::vector<Index> *owner = nullptr) const;
};

/// Coins d'une face (rangs dans `Face::points`) réunis en triangles, faces creuses comprises.
[[nodiscard]] std::vector<std::array<uint16_t, 3>> TriangulateFace(const Mesh &mesh, Index face);

// ── Formes de départ (centrées, 1 unité de côté ou de diamètre) ──────────────

enum class Primitive : uint8_t { Box, Plane, Cylinder, Cone, Sphere, Capsule, Torus, Count };
struct PrimitiveOptions {
	int sides = 16; ///< autour
	int rings = 8;	///< le long
	float hole = 0.5f; ///< tore : rayon du trou, part du rayon extérieur
};
[[nodiscard]] Mesh MakePrimitive(Primitive kind, const PrimitiveOptions &options = {});

/// Section d'une forme profilée : superellipse d'exposant `power` (2 : ellipse, 4 et plus : carré arrondi).
struct Section {
	FVector3 center{};
	float x = 0.5f, z = 0.5f, power = 2.f;
};
/// Peau tendue de section en section, du bas vers le haut ; `capLow`, `capHigh` : fermée à ce bout.
[[nodiscard]] Mesh MakeLoft(std::span<const Section> sections, int sides, bool capLow = true, bool capHigh = true);
/// Tube le long d'une ligne ; `radii` : un rayon par point (le dernier sert aux suivants).
[[nodiscard]] Mesh MakeTube(std::span<const FVector3> path, std::span<const float> radii, int sides, bool caps = true);

// ── Sélection ────────────────────────────────────────────────────────────────

[[nodiscard]] std::vector<Index> FacesOfPoints(const Mesh &mesh, std::span<const Index> points); ///< faces dont tous les sommets sont choisis
[[nodiscard]] std::vector<Index> PointsOfFaces(const Mesh &mesh, std::span<const Index> faces);
[[nodiscard]] std::vector<Index> GrowPoints(const Mesh &mesh, std::span<const Index> points);
[[nodiscard]] std::vector<Index> LinkedPoints(const Mesh &mesh, std::span<const Index> points); ///< tout ce qui y tient
/// Boucle d'arêtes à travers des quadrilatères : celles que coupe `LoopCut`, dans l'ordre.
[[nodiscard]] std::vector<Edge> EdgeRing(const Mesh &mesh, Edge edge);

// ── Modification ─────────────────────────────────────────────────────────────

/// Ajoute `other` ; rend ses faces.
std::vector<Index> Append(Mesh &mesh, const Mesh &other);
void Translate(Mesh &mesh, std::span<const Index> points, const FVector3 &delta);
/// Rotation (matrice 3×3 en colonnes `axes`) et échelle autour de `pivot`.
void Transform(Mesh &mesh, std::span<const Index> points, const FVector3 &pivot, const std::array<FVector3, 3> &axes);
/// Tire les faces d'un bloc, reliées par des parois. `distance` le long de la normale moyenne (0 : à déplacer ensuite).
std::vector<Index> Extrude(Mesh &mesh, std::span<const Index> faces, float distance);
/// Rétrécit chaque face vers son centre, entourée d'une bordure ; `amount` : 0 à 1.
std::vector<Index> Inset(Mesh &mesh, std::span<const Index> faces, float amount);
/// Coupe chaque face en quatre (n quadrilatères pour n côtés), voisines raccordées.
std::vector<Index> Subdivide(Mesh &mesh, std::span<const Index> faces);
/// Subdivision de Catmull-Clark : toute la forme s'arrondit.
void Smooth(Mesh &mesh);
/// Nouvelle boucle à la fraction `at` de `EdgeRing(edge)` ; rend ses sommets.
std::vector<Index> LoopCut(Mesh &mesh, Edge edge, float at = 0.5f);
void DeleteFaces(Mesh &mesh, std::span<const Index> faces); ///< les sommets isolés partent aussi
void DeletePoints(Mesh &mesh, std::span<const Index> points);
void Flip(Mesh &mesh, std::span<const Index> faces);
/// Réunit les sommets à moins de `distance` (vide : tous) ; rend le nombre de sommets retirés.
size_t Weld(Mesh &mesh, std::span<const Index> points, float distance);
/// Réunit ces sommets en un seul, en leur milieu ; rend son rang (UINT32_MAX : rien à faire).
Index Merge(Mesh &mesh, std::span<const Index> points);
/// Ferme par une face chaque trou dont tous les sommets sont choisis (vide : tous les trous).
std::vector<Index> FillHoles(Mesh &mesh, std::span<const Index> points = {});
/// Relie deux faces de même nombre de côtés par un tunnel.
bool Bridge(Mesh &mesh, Index a, Index b);
/// Copie symétrique (axe 0 à 2), sommets du plan soudés ; ce qui dépasse déjà du mauvais côté est retiré.
void Mirror(Mesh &mesh, int axis, bool keepPositive = true, float weld = 1e-3f);
/// Copie les faces choisies à part.
[[nodiscard]] Mesh Extract(const Mesh &mesh, std::span<const Index> faces);
/// Épaissit une nappe : un envers à `thickness` sous la surface, bords fermés.
void Solidify(Mesh &mesh, float thickness);

// ── Sculpture ────────────────────────────────────────────────────────────────

enum class BrushKind : uint8_t { Grab, Draw, Inflate, Smooth, Flatten, Pinch, Count };
struct Brush {
	BrushKind kind = BrushKind::Draw;
	FVector3 center{};
	FVector3 normal{0.f, 1.f, 0.f}; ///< de la surface sous le pinceau
	FVector3 delta{};				///< `Grab` : déplacement
	float radius = 0.1f;
	float strength = 0.5f; ///< 0 à 1 ; négatif : creuse
};
/// Applique une touche ; `mask` : sommets permis (vide : tous). Rend le nombre de sommets déplacés.
size_t Sculpt(Mesh &mesh, const Brush &brush, std::span<const Index> mask = {});

// ── Dépliage ─────────────────────────────────────────────────────────────────

enum class Unwrap : uint8_t { Box, Planar, Cylinder, Sphere, Count };
/// Déplie les faces (vide : toutes) dans le carré [0, 1], îlots rangés avec une marge.
void UnwrapFaces(Mesh &mesh, Unwrap kind, std::span<const Index> faces = {}, float margin = 0.01f);

/// Retire rangs invalides, coins répétés, faces à moins de trois côtés, valeurs non finies et sommets inutiles.
void Clean(Mesh &mesh);

} // namespace polymesh
