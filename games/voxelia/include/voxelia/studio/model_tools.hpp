#pragma once
// Voxelia Studio — primitives d'édition géométrique des modèles voxel : modèles de
// collision prêts à l'emploi (pente en 4 boîtes…) et opérations sur les boîtes
// (extrusion de surface, panneau en relief, push/pull, division, miroir, réseau).
#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include <voxel/model.hpp>

namespace voxelia::studio {

/// Modèles de boîtes de collision proposés dans l'atelier. Les coordonnées sont exprimées
/// en unités de bloc, relatives au centre du bloc (comme `physics.collision.fixed`).
enum class CollisionTemplate : uint8_t {
	FullCube,
	Slab,
	SlopePosZ, // pente montante vers +Z
	SlopeNegZ, // pente montante vers -Z
	SlopePosX, // pente montante vers +X
	SlopeNegX, // pente montante vers -X
	SlopeHalf,	  // pente douce : un demi-bloc de haut
	SlopeQuarter, // un quart de bloc
	SlopeCorner,  // coin de toit : deux arêtes enlevées
	Pillar,
	Count
};

struct CollisionTemplateInfo {
	CollisionTemplate id;
	std::string_view nameKey;		 // clé i18n du libellé (affichée via ui::Tr)
	std::string_view descriptionKey; // clé i18n de la description
};

/// Catalogue ordonné des modèles de collision.
[[nodiscard]] std::span<const CollisionTemplateInfo> CollisionTemplates() noexcept;

/// Boîtes de collision d'un modèle (vide si le modèle n'a pas d'unité valide).
[[nodiscard]] std::vector<voxel::ModelBox> MakeCollisionTemplate(CollisionTemplate t, const voxel::Model &model);
/// Arêtes que l'on peut enlever à une boîte (la première : aucune), dans l'ordre du menu.
[[nodiscard]] std::span<const voxel::BoxCut> CutChoices() noexcept;
/// Inclinaison du pan coupé (degrés).
[[nodiscard]] float CutAngle(const voxel::ModelBox &box, const voxel::BoxCut &cut) noexcept;
void MirrorCuts(voxel::BoxCuts &cuts, int axis) noexcept;

/// Collision tirée de la forme (boîtes tournées et maillages compris) : au plus `maxBoxes` boîtes, d'autant plus
/// grossières que la limite est basse ; elles couvrent toujours toute la forme.
[[nodiscard]] std::vector<voxel::ModelBox> AutoCollision(const voxel::Model &model, int maxBoxes = 12);

/// Copie une boîte d'affichage en boîte de collision (mêmes coordonnées et dimensions).
[[nodiscard]] voxel::ModelBox CollisionFromBox(const voxel::ModelBox &box);

/// Extrude la face `face` de la boîte `box` de la partie `part` : ajoute une boîte adjacente
/// d'épaisseur `thickness` (unités du modèle) sur toute la section de la face.
bool ExtrudeFace(voxel::Model &model, int part, int box, voxel::BoxFace face, float thickness, int *outPart = nullptr, int *outBox = nullptr);

/// Extrude une face plus petite que la face source (marge `margin` sur chaque bord) : crée
/// un panneau en relief / une marche sur la surface.
bool InsetExtrudeFace(voxel::Model &model, int part, int box, voxel::BoxFace face, float margin, float thickness, int *outPart = nullptr,
					  int *outBox = nullptr);

/// Push/pull : `distance` > 0 extrude une nouvelle boîte, < 0 enfonce la face dans la boîte.
bool PushPullFace(voxel::Model &model, int part, int box, voxel::BoxFace face, float distance, int *outPart = nullptr, int *outBox = nullptr);

/// Divise la boîte en deux le long de l'axe `axis` (0 X, 1 Y, 2 Z), à la fraction `ratio`.
bool SplitBox(voxel::Model &model, int part, int box, int axis, float ratio = 0.5f, int *outSecondPart = nullptr, int *outSecondBox = nullptr);

/// Symétrie par rapport au plan de coordonnée 0 (axe `axis`, 0 X, 1 Y, 2 Z).
/// `duplicate` : ajoute la copie miroir ; sinon la boîte est retournée sur place.
bool MirrorBox(voxel::Model &model, int part, int box, int axis, bool duplicate = true, int *outPart = nullptr, int *outBox = nullptr);

// ── Dessin dans la vue 3D ───────────────────────────────────────────────────
/// Passe d'un point du monde (blocs) au repère d'une partie au repos (unités du modèle), et retour.
[[nodiscard]] math::FVector3 ToPartSpace(const voxel::Model &model, int part, const math::FVector3 &world);
[[nodiscard]] math::FVector3 FromPartSpace(const voxel::Model &model, int part, const math::FVector3 &local);

enum class SnapKind : uint8_t { Free, Grid, Edge, Middle, Guide };
struct SnapLine {
	float value = 0;
	SnapKind kind = SnapKind::Edge;
};
/// Alignements d'un axe : bords et milieux des boîtes de la partie, puis repères (points, repère de la partie).
[[nodiscard]] std::vector<SnapLine> SnapLines(const voxel::Model &model, int part, int axis, std::span<const math::FVector3> guides);
/// Accroche `value` à l'alignement le plus proche à moins de `reach`, sinon à la grille (`grid` ≤ 0 : libre).
[[nodiscard]] SnapLine SnapValue(float value, float grid, float reach, std::span<const SnapLine> lines);

/// `box` moins le volume [lo, hi] : au plus six morceaux (la boîte elle-même si rien n'est retiré).
[[nodiscard]] std::vector<voxel::ModelBox> SubtractBox(const voxel::ModelBox &box, const math::FVector3 &lo, const math::FVector3 &hi);
struct Volume {
	math::FVector3 lo, hi;
};
enum class SketchShape : uint8_t { Box, Cylinder, Ramp, Sphere };
/// Forme inscrite dans [lo, hi], faite de boîtes alignées sur une grille d'environ `step` (16 cases par côté au plus).
/// `axis` : axe du cylindre et hauteur de la pente ; `fromTop` : la pente s'appuie sur `hi` ; elle s'élève le long de
/// `slope`, vers les coordonnées croissantes si `rising`.
[[nodiscard]] std::vector<Volume> ShapeVolumes(SketchShape shape, const math::FVector3 &lo, const math::FVector3 &hi, int axis, float step,
											   bool fromTop = false, int slope = 0, bool rising = true);
/// Réunit les boîtes de même aspect qui, accolées, forment une boîte.
void MergeBoxes(std::vector<voxel::ModelBox> &boxes);
/// Perce toutes les boîtes d'une partie, morceaux réunis au mieux ; faux si rien n'est touché.
bool CutVolumes(voxel::Model &model, int part, std::span<const Volume> volumes);
/// Ajoute `count` copies décalées de `delta`, 2 `delta`… d'une boîte, d'une partie (`box` −1) ou d'une boîte de
/// collision (`part` −1) ; rend le rang de la première copie dans sa liste, −1 si l'élément n'existe pas.
int CopyShifted(voxel::Model &model, int part, int box, const math::FVector3 &delta, int count);
/// Boîte désignée par sa partie et son rang.
struct BoxRef {
	int part = 0, box = 0;
	auto operator<=>(const BoxRef &) const = default;
};
/// Vecteur du repère de la partie `from` exprimé dans celui de la partie `to` (parties tournées).
[[nodiscard]] math::FVector3 TurnBetweenParts(const voxel::Model &model, int from, int to, const math::FVector3 &vector);
/// Déplace des boîtes, de parties différentes au besoin, de `delta` (repère de la partie `frame`).
void MoveBoxes(voxel::Model &model, std::span<const BoxRef> boxes, int frame, const math::FVector3 &delta);
void EraseBoxes(voxel::Model &model, std::span<const BoxRef> boxes);
/// Comme `CopyShifted` pour un groupe ; rend la dernière copie de chaque boîte, dans l'ordre de `boxes`.
std::vector<BoxRef> CopyBoxes(voxel::Model &model, std::span<const BoxRef> boxes, int frame, const math::FVector3 &delta, int count);
/// `CutVolumes` pour un seul volume.
bool CutVolume(voxel::Model &model, int part, const math::FVector3 &lo, const math::FVector3 &hi);
/// Ajoute une boîte (dépliage repris de `like`, −1 : aucun) ; rend son rang, −1 si elle est plate.
int AddVolume(voxel::Model &model, int part, const math::FVector3 &lo, const math::FVector3 &hi, int like = -1);

/// Déplace l'image d'une face (`corner` < 0), ou tire un de ses coins (bit 0 : droite, bit 1 : bas) : au moins
/// un texel de côté, dans la texture ; le retournement est gardé.
[[nodiscard]] voxel::FaceUv MoveFaceUv(voxel::FaceUv face, int corner, float dx, float dy, float textureWidth, float textureHeight);

/// Réseau rectangulaire : `counts` exemplaires au total par axe (l'original compris), espacés
/// de `spacing` unités du modèle. Retourne le nombre de copies ajoutées.
int PatternBox(voxel::Model &model, int part, int box, const std::array<int, 3> &counts, const std::array<float, 3> &spacing,
			   std::vector<std::pair<int, int>> *out = nullptr);

} // namespace voxelia::studio
