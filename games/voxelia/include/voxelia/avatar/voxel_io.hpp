#pragma once
/// Outils et formats de voxels personnalisés : édition de grille (miroirs, remplissage,
/// formes, extrusion), compression RLE, import/export MagicaVoxel `.vox` et Qubicle `.qb`,
/// OBJ/glTF voxélisés et relief d'un skin 2D.
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <sdl3/core/structs.hpp>

#include "voxelia/avatar/appearance.hpp"

namespace voxelia::avatar {

struct SliceCoord {
	int u = 0, v = 0;
};
/// Convertit (axe, tranche, u, v) en coordonnées de grille ; faux si hors bornes.
[[nodiscard]] bool SliceToCell(const CustomVoxelGrid &g, int axis, int slice, int u, int v, int &x, int &y, int &z) noexcept;

void SetVoxel(CustomVoxelGrid &g, int x, int y, int z, const Voxel &v, bool mirrorX = false, bool mirrorY = false, bool mirrorZ = false);
void FloodFillSlice(CustomVoxelGrid &g, int axis, int slice, int u, int v, const Voxel &fill, bool mirrorX = false, bool mirrorY = false,
					bool mirrorZ = false);
void DrawLineSlice(CustomVoxelGrid &g, int axis, int slice, int u0, int v0, int u1, int v1, const Voxel &v, bool mirrorX = false,
				   bool mirrorY = false, bool mirrorZ = false);
void DrawSphere(CustomVoxelGrid &g, int cx, int cy, int cz, int radius, const Voxel &v, bool mirrorX = false, bool mirrorY = false,
				bool mirrorZ = false);
void DrawCylinder(CustomVoxelGrid &g, int cx, int cy, int cz, int radius, int height, int axis, const Voxel &v, bool mirrorX = false,
				  bool mirrorY = false, bool mirrorZ = false);
/// Extrude la tranche `fromSlice` vers `toSlice` (recopie les voxels de la tranche source).
void ExtrudeSlice(CustomVoxelGrid &g, int axis, int fromSlice, int toSlice, const Voxel &v, bool mirrorX = false, bool mirrorY = false,
				  bool mirrorZ = false);

// ── Outils dans la vue 3D ───────────────────────────────────────────────────

/// Repeint les voxels de même couleur reliés par leurs faces.
void FloodFill(CustomVoxelGrid &g, int x, int y, int z, const Voxel &fill, bool mirrorX = false, bool mirrorY = false, bool mirrorZ = false);
void DrawLine(CustomVoxelGrid &g, const std::array<int, 3> &from, const std::array<int, 3> &to, const Voxel &v, bool mirrorX = false, bool mirrorY = false,
			  bool mirrorZ = false);
/// Pousse d'un cran la face plane qui contient ce voxel, dans la direction `dir` (un seul axe non nul).
/// `inward` : la creuse au lieu de l'épaissir.
void ExtrudeFace(CustomVoxelGrid &g, const std::array<int, 3> &cell, const std::array<int, 3> &dir, bool inward = false);

/// Grille en texte : plages de voxels identiques, compressées puis en base64 (version 2, `VXA`).
/// `DecodeGridRle` relit aussi la version 1, non compressée.
[[nodiscard]] std::string EncodeGridRle(const CustomVoxelGrid &g);
bool DecodeGridRle(std::string_view text, CustomVoxelGrid &g);

// ── Fichiers ────────────────────────────────────────────────────────────────
//
// Les importateurs dimensionnent la grille au modèle (32 voxels de côté au plus ; un modèle plus
// grand est réduit) et tournent son avant vers −Z, celui du personnage. L'ancre, le décalage et la
// finesse de la grille sont conservés. Faux si le fichier est illisible ou vide.

bool LoadVoxFile(const std::string &path, CustomVoxelGrid &g);
bool SaveVoxFile(const std::string &path, const CustomVoxelGrid &g);
bool LoadQbFile(const std::string &path, CustomVoxelGrid &g);
bool SaveQbFile(const std::string &path, const CustomVoxelGrid &g);
/// Triangles convertis en voxels, `dim` voxels sur le plus grand côté ; couleurs des matériaux
/// et des textures. `color` sert aux modèles qui n'en ont pas.
bool LoadObjVoxelized(const std::string &path, CustomVoxelGrid &g, sdl3::Color color, int dim = 16);
bool LoadGltfVoxelized(const std::string &path, CustomVoxelGrid &g, sdl3::Color color, int dim = 16);

/// Choisit le format d'après l'extension. Rend une clé i18n d'erreur, vide si tout va bien.
[[nodiscard]] std::string ImportVoxelFile(const std::string &path, CustomVoxelGrid &g, sdl3::Color color, int dim = 16);
[[nodiscard]] std::string ExportVoxelFile(const std::string &path, const CustomVoxelGrid &g);

/// Skin ramené au format 64×64 RGBA : images haute définition réduites, membres gauches du format
/// 64×32 recopiés depuis les droits. Vide si l'image n'a pas les proportions d'un skin.
[[nodiscard]] std::vector<uint8_t> NormalizeSkin(std::span<const uint8_t> rgba, int width, int height);

/// Skin 2D (64×64 ou 64×32) en relief : un calque de voxels par partie du corps, où la seconde
/// couche du skin (chapeau, veste, manches) dépasse d'un voxel. `solid` ajoute la première couche.
[[nodiscard]] std::vector<CustomVoxelLayer> SkinRelief(std::span<const uint8_t> rgba, int width, int height, bool solid);

} // namespace voxelia::avatar
