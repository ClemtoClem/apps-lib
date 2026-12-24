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
	SlopePosZ, // pente montante vers +Z (4 boîtes en escalier)
	SlopeNegZ, // pente montante vers -Z
	SlopePosX, // pente montante vers +X
	SlopeNegX, // pente montante vers -X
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

/// Réseau rectangulaire : `counts` exemplaires au total par axe (l'original compris), espacés
/// de `spacing` unités du modèle. Retourne le nombre de copies ajoutées.
int PatternBox(voxel::Model &model, int part, int box, const std::array<int, 3> &counts, const std::array<float, 3> &spacing,
			   std::vector<std::pair<int, int>> *out = nullptr);

} // namespace voxelia::studio
