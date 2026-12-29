#pragma once
/**
 * @file piece.hpp
 * @brief Pièces modelées d'un personnage : placement sur le corps, ajustement, recouvrements et données.
 *
 * Une pièce est un maillage dans le repère de son ancre. Au repos, tous les os ont la même orientation : le
 * repère du corps (sans l'échelle globale) sert à tout ce qui suit. Pour chaque pièce, `PlacePieces` :
 *  1. adapte le maillage du corps où il a été modelé à celui qui le porte ;
 *  2. attache chaque sommet à un os, ou à deux autour d'une articulation ;
 *  3. sort les vêtements de la peau et des vêtements du dessous, en gardant leur épaisseur.
 *
 * Rien ici ne dépend du Studio : joueurs, PNJ et créatures passent par les mêmes fonctions.
 */
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <physics/surface.hpp>

#include "voxelia/avatar/geometry.hpp"

namespace voxelia::avatar {

/// Pièce prête à dessiner.
struct PlacedPiece {
	size_t piece = 0; ///< rang dans `Appearance::pieces`
	bool mirrored = false;
	std::vector<FVector3> rest;		  ///< sommets au repos, repère du corps
	std::vector<SkinnedPoint> points; ///< un par sommet du maillage
	std::vector<uint32_t> triangles;  ///< sens corrigé pour la copie symétrique
	std::vector<uint32_t> owners;	  ///< face d'origine de chaque triangle
	[[nodiscard]] physics::Surface Surface() const { return {rest, triangles}; }
};

/// Corps au repos, vu comme une surface.
class BodyShape {
public:
	explicit BodyShape(const Appearance &look);
	[[nodiscard]] const RigGeom &Rig() const noexcept { return m_rig; }
	[[nodiscard]] const physics::Surface &Skin() const noexcept { return m_skin; }
	/// Peau portée par un seul os.
	[[nodiscard]] const physics::Surface &Limb(uint8_t bone) const noexcept { return m_limbs[bone < m_limbs.size() ? bone : 0]; }
	/// Vêtements du catalogue portés par un os (vide : aucun).
	[[nodiscard]] const physics::Surface &Worn(uint8_t bone) const noexcept { return m_worn[bone < m_worn.size() ? bone : 0]; }
	/// Oreilles, cornes, cheveux et accessoires du catalogue.
	[[nodiscard]] const physics::Surface &Fixtures() const noexcept { return m_fixtures; }
	[[nodiscard]] FVector3 Pivot(uint8_t bone) const noexcept { return m_pivots[bone < m_pivots.size() ? bone : 0]; }
	[[nodiscard]] FVector3 FromAnchor(BodyAnchor anchor, const FVector3 &p) const { return p + Origin(anchor); }
	[[nodiscard]] FVector3 ToAnchor(BodyAnchor anchor, const FVector3 &p) const { return p - Origin(anchor); }
	[[nodiscard]] FVector3 Origin(BodyAnchor anchor) const;
	/// Ancre de la partie touchée par ce triangle de la peau.
	[[nodiscard]] BodyAnchor AnchorOf(uint32_t triangle) const noexcept;

private:
	RigGeom m_rig;
	physics::Surface m_skin, m_fixtures;
	std::vector<uint8_t> m_owner; ///< os de chaque triangle de la peau
	std::array<physics::Surface, 7> m_limbs, m_worn;
	std::array<FVector3, 7> m_pivots{};
};

/// Point d'un corps à l'autre : mêmes hauteurs, même écart à la peau.
[[nodiscard]] FVector3 WarpPoint(const RigGeom &from, const RigGeom &to, uint8_t bone, const FVector3 &local);

/// Repère d'une pièce sur le corps : `axes` portent rotation et échelle.
struct PieceFrame {
	FVector3 origin;
	std::array<FVector3, 3> axes{FVector3{1, 0, 0}, FVector3{0, 1, 0}, FVector3{0, 0, 1}};
	[[nodiscard]] FVector3 ToBody(const FVector3 &p) const noexcept { return origin + axes[0] * p.x + axes[1] * p.y + axes[2] * p.z; }
	/// Point du corps, ou direction (`direction` vrai), dans le repère du maillage.
	[[nodiscard]] FVector3 ToMesh(const FVector3 &p, bool direction = false) const noexcept {
		const FVector3 d = direction ? p : p - origin;
		const auto along = [&](const FVector3 &a) { return d.Dot(a) / std::max(a.LengthSq(), 1e-8f); };
		return {along(axes[0]), along(axes[1]), along(axes[2])};
	}
};
/// Avant l'ajustement au corps ; exact pour une pièce raide ou figée (`FreezePiece`).
[[nodiscard]] PieceFrame FrameOf(const MeshPiece &piece, const Appearance &look, const BodyShape &body);

[[nodiscard]] std::vector<PlacedPiece> PlacePieces(const Appearance &look, const BodyShape &body);
/// Quadrilatères d'une pièce placée, ajoutés à `g` (niveau de détail 0 à 2).
void EmitPiece(Geometry &g, const Appearance &look, const PlacedPiece &placed, int lod);
/// Bas des tuniques, robes et manteaux du catalogue : chaque sommet suit la cuisse voisine au lieu du seul buste.
void DrapeLayers(Geometry &g, const RigGeom &rig);
/// Membres suivis par une pièce placée (bits de `MeshPiece::limbs`).
[[nodiscard]] uint8_t LimbsUsed(const PlacedPiece &placed, const RigGeom &rig);
/// Fige la pièce telle qu'elle est portée : ses sommets deviennent ceux qu'on voit, prêts à être modifiés.
void FreezePiece(Appearance &look, size_t piece, const BodyShape &body);

/// Pièce qui en traverse une autre, ou le corps.
struct PieceOverlap {
	static constexpr size_t kBody = SIZE_MAX, kFixture = SIZE_MAX - 1;
	size_t piece = 0, other = kBody;
	bool mirrored = false;
	std::vector<uint32_t> faces; ///< faces du maillage prises dans l'autre, triées
	float depth = 0.f;
	FVector3 at{};
};
/// Enfoncement admis : un bijou, une corne ou des cheveux s'implantent toujours un peu dans la peau.
[[nodiscard]] float RootDepth(PieceKind kind) noexcept;
[[nodiscard]] std::vector<PieceOverlap> FindOverlaps(const Appearance &look, const BodyShape &body, const std::vector<PlacedPiece> &placed);
/// `only` : une seule pièce contre tout le reste.
[[nodiscard]] std::vector<PieceOverlap> FindOverlaps(const Appearance &look, const BodyShape &body, const std::vector<PlacedPiece> &placed, size_t only);
/// Pose l'origine de la pièce dans un repère de surface, y vers l'extérieur.
void PlaceOn(MeshPiece &piece, const BodyShape &body, BodyAnchor anchor, const physics::SurfaceFrame &frame);
/// Aimant : pose l'origine de la pièce sur la surface la plus proche de `target` (repère du corps), y vers l'extérieur.
bool SnapPiece(MeshPiece &piece, const BodyShape &body, const FVector3 &target, float reach = 0.25f);
/// Sort la pièce de tout ce qu'elle traverse ; faux si c'est impossible à moins de `reach`.
bool FreePiece(Appearance &look, size_t piece, const BodyShape &body, float reach = 0.3f);

// ── Modèles tirés du catalogue ───────────────────────────────────────────────

/// Partie du corps en maillage modifiable, qui remplace l'originale.
[[nodiscard]] std::optional<MeshPiece> PieceFromBody(const Appearance &look, BodyAnchor anchor);
/// Vêtement (`PartDef`) ou accessoire (`SocketDef`) du catalogue en maillage modifiable.
[[nodiscard]] std::optional<MeshPiece> PieceFromCatalog(const Appearance &look, std::string_view id);
/// Nouvelle pièce autour d'un maillage, avec un identifiant libre.
[[nodiscard]] std::string FreePieceId(const Appearance &look, std::string_view base);
void ShapeFor(MeshPiece &piece, const Appearance &look); ///< note le corps sur lequel elle est modelée

// ── Taille ───────────────────────────────────────────────────────────────────

/// Encombrement au repos, en mètres (échelle globale comprise).
[[nodiscard]] math::FAABB AvatarBounds(const Appearance &look);
[[nodiscard]] bool FitsWorld(const math::FAABB &bounds) noexcept;
/// Réduit l'échelle globale, puis les appendices, jusqu'à tenir dans `kMaxAvatarSize` ; faux si rien n'y fait.
bool FitToWorld(Appearance &look);

// ── Données ──────────────────────────────────────────────────────────────────

[[nodiscard]] std::string EncodeMesh(const polymesh::Mesh &mesh);
[[nodiscard]] std::optional<polymesh::Mesh> DecodeMesh(std::string_view text, const PieceLimits &limits = {});
[[nodiscard]] dataio::NodePtr PieceToNode(const MeshPiece &piece, bool withMesh = true);
[[nodiscard]] std::optional<MeshPiece> PieceFromNode(const dataio::NodePtr &node, const PieceLimits &limits = {});
[[nodiscard]] dataio::NodePtr ImageToNode(const PieceImage &image);
[[nodiscard]] std::optional<PieceImage> ImageFromNode(const dataio::NodePtr &node);
/// Ramène tout dans les bornes et retire ce qui est illisible ou en double.
void SanitizePieces(Appearance &look, const PieceLimits &limits = {});
[[nodiscard]] uint64_t PiecesHash(const Appearance &look) noexcept;

} // namespace voxelia::avatar
