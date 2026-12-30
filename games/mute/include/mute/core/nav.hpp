#pragma once
/**
 * @file nav.hpp
 * @brief Grille de navigation à étages (A*) des créatures : cellules de 0,5 m par étage, chacune
 *        avec sa hauteur de sol. Un escalier est une suite de cellules dont la hauteur monte ; deux
 *        cellules voisines communiquent si leur dénivelé reste franchissable, y compris d'un
 *        étage à l'autre. Les gravats ferment des cellules tant qu'ils ne sont pas dégagés.
 */
#include <cstdint>
#include <optional>
#include <vector>

#include <math/math.hpp>

namespace mute {

class NavGrid {
public:
	static constexpr float kCell = 0.5f;
	static constexpr float kMaxStep = 0.45f; ///< dénivelé franchissable entre deux cellules

	struct Cell {
		float height = 0.f;	  ///< altitude du sol
		bool walkable = false;
		uint16_t door = 0;	  ///< porte à franchir (0 : aucune), coût supplémentaire
		uint16_t rubble = 0;  ///< gravats qui bouchent la cellule tant qu'ils ne sont pas dégagés
	};
	struct Ref {
		int storey = 0, x = 0, z = 0;
		bool operator==(const Ref &) const = default;
	};

	void Resize(float minX, float minZ, float maxX, float maxZ, int storeys);
	[[nodiscard]] int Width() const noexcept { return m_width; }
	[[nodiscard]] int Depth() const noexcept { return m_depth; }
	[[nodiscard]] int Storeys() const noexcept { return m_storeys; }
	[[nodiscard]] float MinX() const noexcept { return m_minX; }
	[[nodiscard]] float MinZ() const noexcept { return m_minZ; }
	[[nodiscard]] Cell *At(const Ref &r) noexcept { return Inside(r) ? &m_cells[Index(r)] : nullptr; }
	[[nodiscard]] const Cell *At(const Ref &r) const noexcept { return Inside(r) ? &m_cells[Index(r)] : nullptr; }
	[[nodiscard]] math::FVector3 Center(const Ref &r) const noexcept;

	/// Cellule franchissable sous `p` : l'étage dont le sol est le plus proche de `p.y`.
	[[nodiscard]] std::optional<Ref> Locate(const math::FVector3 &p) const noexcept;
	[[nodiscard]] bool Walkable(const math::FVector3 &p) const noexcept { return Locate(p).has_value(); }
	/// Point franchissable le plus proche (`p` lui-même s'il l'est, ou si rien ne l'est à la ronde).
	[[nodiscard]] math::FVector3 Nearest(const math::FVector3 &p, float radius = 4.f) const;
	/// Points de passage du départ à l'arrivée, lissés ; vide si l'arrivée est hors d'atteinte.
	[[nodiscard]] std::vector<math::FVector3> FindPath(const math::FVector3 &from, const math::FVector3 &to) const;
	/// Longueur du chemin (m), négative s'il n'existe pas.
	[[nodiscard]] float PathLength(const math::FVector3 &from, const math::FVector3 &to) const;
	/// Ferme toutes les cellules qu'on ne peut pas atteindre depuis `from` (gravats compris comme
	/// passages) et rend le nombre de cellules restantes.
	int KeepReachable(const math::FVector3 &from);
	/// Rouvre les cellules que des gravats bouchaient.
	void ClearRubble(uint16_t rubble) noexcept;

private:
	[[nodiscard]] bool Inside(const Ref &r) const noexcept {
		return r.storey >= 0 && r.storey < m_storeys && r.x >= 0 && r.x < m_width && r.z >= 0 && r.z < m_depth;
	}
	[[nodiscard]] size_t Index(const Ref &r) const noexcept { return (size_t(r.storey) * size_t(m_depth) + size_t(r.z)) * size_t(m_width) + size_t(r.x); }
	[[nodiscard]] Ref FromIndex(size_t i) const noexcept;
	/// Appelle `fn(voisine, coût)` pour chaque cellule voisine accessible ; `throughRubble` : gravats ignorés.
	template <typename Fn> void ForNeighbours(const Ref &r, bool throughRubble, Fn &&fn) const;
	/// Ligne droite entièrement franchissable, sans porte ni marche (lissage des chemins).
	[[nodiscard]] bool Straight(const Ref &a, const Ref &b) const;
	[[nodiscard]] bool Open(const Cell &c) const noexcept { return c.walkable && c.rubble == 0; }

	float m_minX = 0.f, m_minZ = 0.f;
	int m_width = 0, m_depth = 0, m_storeys = 0;
	std::vector<Cell> m_cells;
};

} // namespace mute
