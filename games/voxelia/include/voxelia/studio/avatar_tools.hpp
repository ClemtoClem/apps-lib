#pragma once
/**
 * @file avatar_tools.hpp
 * @brief Outils de l'atelier du personnage, sans interface : sélection et opérations de maillage, symétrie,
 *        peinture d'une image à travers son dépliage, orientation et modèles enregistrés par le joueur.
 */
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <polymesh/polymesh.hpp>

#include "voxelia/avatar/appearance.hpp"
#include "voxelia/avatar/clip.hpp"
#include "voxelia/avatar/piece.hpp"

namespace voxelia::studio {

using math::FVector2;
using math::FVector3;

// ── Sélection et maillage ────────────────────────────────────────────────────

enum class MeshPick : uint8_t { Points, Edges, Faces, Count };
struct MeshSelection {
	MeshPick pick = MeshPick::Faces;
	std::vector<polymesh::Index> points; ///< triés
	std::vector<polymesh::Edge> edges;	 ///< triées
	std::vector<polymesh::Index> faces;	 ///< triées

	[[nodiscard]] bool Empty() const noexcept;
	void Clear();
	/// Sommets touchés par la sélection, quel que soit son type.
	[[nodiscard]] std::vector<polymesh::Index> Points(const polymesh::Mesh &mesh) const;
	[[nodiscard]] std::vector<polymesh::Index> Faces(const polymesh::Mesh &mesh) const;
	/// Garde la sélection en changeant de type (faces → arêtes → sommets).
	void Switch(const polymesh::Mesh &mesh, MeshPick to);
	void SelectAll(const polymesh::Mesh &mesh);
	void SelectPoints(const polymesh::Mesh &mesh, std::vector<polymesh::Index> chosen);
	void SelectFaces(const polymesh::Mesh &mesh, std::vector<polymesh::Index> chosen);
	void Invert(const polymesh::Mesh &mesh);
	/// Oublie les rangs qui n'existent plus.
	void Fit(const polymesh::Mesh &mesh);
};

enum class MeshTool : uint8_t { Extrude, Inset, Subdivide, Smooth, LoopCut, Fill, Bridge, Merge, Weld, Flip, MirrorX, Solidify, Duplicate, Delete, Count };
[[nodiscard]] const char *MeshToolId(MeshTool t) noexcept;
/// Applique un outil et sélectionne ce qu'il a créé ; faux si la sélection ne s'y prête pas. `amount` 0 : valeur d'usage.
bool ApplyMeshTool(polymesh::Mesh &mesh, MeshSelection &selection, MeshTool tool, float amount = 0.f);

/// Sommet symétrique de chaque sommet (x → −x), ou UINT32_MAX.
[[nodiscard]] std::vector<polymesh::Index> MirrorTwins(const polymesh::Mesh &mesh, float reach = 2e-3f);

// ── Orientation ──────────────────────────────────────────────────────────────

/// Angles (degrés) d'une pièce dont les axes sont `axes` (unitaires, orthogonaux).
[[nodiscard]] std::array<float, 3> AnglesOf(const std::array<FVector3, 3> &axes);
[[nodiscard]] std::array<FVector3, 3> AxesOf(const std::array<float, 3> &degrees);
[[nodiscard]] FVector3 Turn(const FVector3 &v, const FVector3 &axis, float radians);

// ── Peinture ─────────────────────────────────────────────────────────────────

/// Place du dépliage sous un point d'un triangle de `Mesh::Triangles`.
class UvMap {
public:
	UvMap() = default;
	explicit UvMap(const polymesh::Mesh &mesh);
	[[nodiscard]] std::optional<FVector2> At(const polymesh::Mesh &mesh, uint32_t triangle, const std::array<float, 3> &weights) const;
	[[nodiscard]] uint32_t FaceOf(uint32_t triangle) const { return triangle < m_owner.size() ? m_owner[triangle] : UINT32_MAX; }

private:
	std::vector<std::array<uint16_t, 3>> m_corners;
	std::vector<uint32_t> m_owner;
};

/// Donne à une matière une image à peindre (dépliage compris) ; rang dans `Appearance::images`, −1 si la limite est atteinte.
int MakePaintable(avatar::Appearance &look, size_t piece, uint16_t material, int side = 128);
struct PaintTouch {
	FVector2 uv{};
	float radius = 2.f; ///< texels
	sdl3::Color color{255, 255, 255, 255};
	float strength = 1.f;
	bool erase = false; ///< troue l'image
	bool soft = false;
};
/// Une touche de pinceau ; faux si rien n'a changé.
bool PaintImage(avatar::PieceImage &image, std::span<const PaintTouch> touches);
/// Remplit la place d'une face dans l'image.
bool FillFace(avatar::PieceImage &image, const polymesh::Face &face, sdl3::Color color);
[[nodiscard]] sdl3::Color PickTexel(const avatar::PieceImage &image, const FVector2 &uv);

// ── Modèles du joueur ────────────────────────────────────────────────────────

/// Pièce ou animation que le joueur garde pour ses autres personnages (un fichier JSON chacune).
struct SavedTemplate {
	std::filesystem::path file;
	std::string name;
	std::optional<avatar::MeshPiece> piece;
	std::vector<avatar::PieceImage> images; ///< employées par la pièce
	std::optional<avatar::AvatarClip> clip;
	std::vector<avatar::AvatarSound> sounds; ///< employés par l'animation
};
bool SaveTemplate(const std::filesystem::path &folder, const avatar::Appearance &look, const avatar::MeshPiece &piece);
bool SaveTemplate(const std::filesystem::path &folder, const avatar::Appearance &look, const avatar::AvatarClip &clip);
[[nodiscard]] std::vector<SavedTemplate> LoadTemplates(const std::filesystem::path &folder);
/// Ajoute le modèle à une apparence ; identifiant de la pièce ou de l'animation, vide si une limite est atteinte.
std::string AddTemplate(avatar::Appearance &look, const SavedTemplate &saved);

} // namespace voxelia::studio
