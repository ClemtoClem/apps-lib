#pragma once
/**
 * @file surface.hpp
 * @brief Surface de triangles interrogeable : point le plus proche, intérieur, recouvrement de deux formes,
 *        pose sur une surface et habillage d'une surface qui se déforme.
 *
 * Les triangles sont rangés dans un arbre de boîtes. L'intérieur vient du nombre d'enroulement : il reste juste
 * pour une forme faite de plusieurs volumes qui se recouvrent, ou percée de petits trous (ce que la parité des
 * triangles traversés ne permet pas). Les faces sont tournées vers l'extérieur, en sens antihoraire.
 */
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <math/math.hpp>

namespace physics {

class Surface {
public:
	struct Nearest {
		math::FVector3 point;
		math::FVector3 normal; ///< de la face, unitaire
		float distance = 0.f;
		uint32_t triangle = 0;
		std::array<float, 3> weights{}; ///< coordonnées barycentriques de `point`
	};
	struct RayHit {
		math::FVector3 point, normal;
		float distance = 0.f;
		uint32_t triangle = 0;
	};

	Surface() = default;
	/// Trois indices par triangle ; les triangles plats ou d'indices hors limites sont ignorés par les recherches.
	Surface(std::vector<math::FVector3> vertices, std::vector<uint32_t> indices);

	[[nodiscard]] bool Empty() const noexcept { return m_nodes.empty(); }
	[[nodiscard]] const math::FAABB &Bounds() const noexcept { return m_bounds; }
	[[nodiscard]] std::span<const math::FVector3> Vertices() const noexcept { return m_vertices; }
	[[nodiscard]] std::span<const uint32_t> Indices() const noexcept { return m_indices; }
	[[nodiscard]] size_t TriangleCount() const noexcept { return m_indices.size() / 3; }

	[[nodiscard]] std::optional<Nearest> Closest(const math::FVector3 &p, float maxDistance = 1e9f) const;
	/// Nombre d'enroulement : 0 dehors, 1 dans un volume, 2 dans deux volumes qui se recouvrent.
	[[nodiscard]] float Winding(const math::FVector3 &p) const;
	[[nodiscard]] bool Contains(const math::FVector3 &p) const;
	/// Distance à la surface, négative à l'intérieur ; `limit` au plus.
	[[nodiscard]] float SignedDistance(const math::FVector3 &p, float limit = 1e9f) const;
	/// Première face touchée ; `twoSided` faux : ignore celles vues de dos.
	[[nodiscard]] std::optional<RayHit> Raycast(const math::FRay &ray, float maxDistance = 1e9f, bool twoSided = true) const;
	/// Triangles dont la boîte recouvre `box`.
	void Query(const math::FAABB &box, std::vector<uint32_t> &out) const;

private:
	struct Node {
		math::FAABB box;
		math::FVector3 center;	 ///< barycentre pondéré par l'aire
		math::FVector3 area;	 ///< somme des normales × aire
		float radius = 0.f;
		uint32_t first = 0;		 ///< premier triangle (feuille) ou premier enfant
		uint32_t count = 0;		 ///< 0 : nœud, ses enfants sont `first` et `first + 1`
	};
	void Build(uint32_t node, uint32_t first, uint32_t count);
	[[nodiscard]] std::array<math::FVector3, 3> Corners(uint32_t triangle) const noexcept;

	std::vector<math::FVector3> m_vertices;
	std::vector<uint32_t> m_indices;
	std::vector<uint32_t> m_order; ///< triangles valides, groupés par feuille
	std::vector<Node> m_nodes;
	math::FAABB m_bounds{};
};

/// Partie commune de deux formes.
struct SurfaceOverlap {
	std::vector<uint32_t> a, b; ///< triangles de chaque forme pris dans l'autre, triés
	float depth = 0.f;			///< enfoncement le plus grand relevé
	math::FVector3 at{};		///< où il a été relevé
	[[nodiscard]] bool Any() const noexcept { return !a.empty() || !b.empty(); }
};
/// Deux formes qui se touchent, ou s'enfoncent de moins de `tolerance`, ne se recouvrent pas. L'une des deux au
/// moins doit être fermée : deux nappes sans épaisseur n'ont pas d'intérieur.
[[nodiscard]] SurfaceOverlap Overlap(const Surface &a, const Surface &b, float tolerance = 1e-3f);

/// Déplacement qui sort `moving` de `fixed` (nul : rien à faire ; vide : introuvable en `maxDistance`).
[[nodiscard]] std::optional<math::FVector3> Separation(const Surface &moving, const Surface &fixed, float tolerance = 1e-3f, float maxDistance = 1.f);

/// Éloigne de la surface les points à moins de `margin` ou enfoncés ; rend le nombre de points déplacés.
size_t PushOut(std::span<math::FVector3> points, const Surface &fixed, float margin);

// ── Pose sur une surface ─────────────────────────────────────────────────────

/// Repère posé sur une surface : `up` en est la normale.
struct SurfaceFrame {
	math::FVector3 point, right, up, forward;
	/// Point d'un objet dont l'origine est posée là, y vers le haut.
	[[nodiscard]] math::FVector3 Place(const math::FVector3 &p) const noexcept { return point + right * p.x + up * p.y + forward * p.z; }
};
/// Aimant : la place la plus proche de `p` à moins de `reach` ; `forward` : direction à garder au mieux.
[[nodiscard]] std::optional<SurfaceFrame> SnapTo(const Surface &surface, const math::FVector3 &p, float reach, const math::FVector3 &forward = {0.f, 0.f, 1.f});

// ── Habillage ────────────────────────────────────────────────────────────────

/// Lien d'un point à la surface qu'il recouvre : il en suit les déformations.
struct SurfaceBinding {
	std::array<uint32_t, 3> vertices{};
	std::array<float, 3> weights{};
	float offset = 0.f;		 ///< hauteur au-dessus de la face
	math::FVector2 slide{}; ///< écart le long de la face (premier côté, puis sa perpendiculaire)
};
[[nodiscard]] std::vector<SurfaceBinding> BindTo(std::span<const math::FVector3> points, const Surface &surface);
/// Places des points liés quand les sommets de la surface sont en `vertices` (même ordre qu'à la liaison).
void FollowSurface(std::span<const SurfaceBinding> bindings, std::span<const math::FVector3> vertices, std::span<math::FVector3> out);

} // namespace physics
