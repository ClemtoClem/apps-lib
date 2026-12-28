#pragma once
/**
 * @file structures.hpp
 * @brief Structures de blocs manipulées par les plugins (module Script `structure.*`).
 *
 * Une `Clip` est une boîte de cellules (bloc + orientation), avec une **ancre** : la cellule
 * posée au point de collage. Une cellule « vide » (`kVoidBlock`) ne modifie rien au collage
 * (contrairement à l'air, qui efface). Les opérations sont pures (sans monde) : copie et
 * collage passent par des fonctions d'accès fournies par l'appelant, ce qui les rend testables.
 *
 * Formats de fichiers :
 *  - `.vxs.json` : natif (palette + cellules RLE, ancre, orientations) ;
 *  - `.json` : structure de plugin (`palette` de caractères, `layers` du haut vers le bas) ;
 *  - `.we` : WorldEdit de Minetest (version 5, table Lua `return {{x=…, y=…, z=…, name=…}}`).
 */
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <core/result.hpp>
#include <math/math.hpp>
#include <voxel/types.hpp>

namespace voxelia {

inline constexpr voxel::BlockId kVoidBlock = 0xFFFF; ///< cellule vide : ne modifie rien au collage

struct Clip {
	math::IVec3 size{0, 0, 0};
	math::IVec3 anchor{0, 0, 0}; ///< cellule posée au point de collage
	std::vector<voxel::BlockId> cells; ///< x + z·sx + y·sx·sz
	std::vector<uint8_t> orient;

	/// Boîte vide (toutes les cellules `fill`).
	void Resize(const math::IVec3 &s, voxel::BlockId fill = kVoidBlock);
	[[nodiscard]] bool Empty() const noexcept { return cells.empty(); }
	[[nodiscard]] bool Contains(int x, int y, int z) const noexcept {
		return x >= 0 && y >= 0 && z >= 0 && x < size.x && y < size.y && z < size.z;
	}
	[[nodiscard]] size_t Index(int x, int y, int z) const noexcept {
		return size_t(x) + size_t(z) * size_t(size.x) + size_t(y) * size_t(size.x) * size_t(size.z);
	}
	[[nodiscard]] voxel::BlockId At(int x, int y, int z) const noexcept { return Contains(x, y, z) ? cells[Index(x, y, z)] : kVoidBlock; }
	void Set(int x, int y, int z, voxel::BlockId id, uint8_t o = 0) noexcept {
		if (Contains(x, y, z)) {
			cells[Index(x, y, z)] = id;
			orient[Index(x, y, z)] = o;
		}
	}
	/// Cellules pleines (ni vides ni air).
	[[nodiscard]] size_t Blocks() const noexcept;
	/// Quart(s) de tour autour de Y (sens horaire vu du dessus) ; l'ancre suit.
	void RotateY(int quarters);
	/// Miroir selon l'axe 0 (x), 1 (y) ou 2 (z) ; l'ancre suit.
	void Mirror(int axis);
	/// Ne garde que l'enveloppe : une cellule dont les voisines (6, ou 4 dans le plan si
	/// `ignoreAxis` vaut 0, 1 ou 2) sont toutes pleines devient vide.
	void Hollow(int ignoreAxis = -1);
	/// Recadre sur les cellules non vides (l'ancre garde sa position dans le monde).
	void Trim();
};

/// Copie d'une boîte du monde (`get(x, y, z)` → bloc + orientation).
using BlockReader = std::function<std::pair<voxel::BlockId, uint8_t>(int, int, int)>;
[[nodiscard]] Clip CopyBox(const math::IVec3 &min, const math::IVec3 &max, const BlockReader &get);
/// Collage : `set(x, y, z, bloc, orientation)` rend vrai si le monde a changé ; `keepAir` faux :
/// l'air de la structure ne remplace rien. Rend le nombre de blocs modifiés.
using BlockWriter = std::function<bool(int, int, int, voxel::BlockId, uint8_t)>;
size_t PasteClip(const Clip &clip, const math::IVec3 &at, bool keepAir, const BlockWriter &set);

// ── Tracés de formules (à la manière de « mathplot ») ─────────────────────
struct PlotSpec {
	std::string kind = "implicit"; ///< implicit, curve, surface, solid
	std::string expression;		   ///< implicit : relation (solide) ou f(x, y, z) (surface f = 0)
	std::string x, y, z;		   ///< paramétrés : coordonnées en fonction de u, v, w (ou t)
	int box[6] = {-8, -8, -8, 8, 8, 8}; ///< implicit : xmin, ymin, zmin, xmax, ymax, zmax (unités de la formule)
	double range[3][3] = {{0, 1, 32}, {0, 1, 32}, {0, 1, 8}}; ///< u, v, w : début, fin, échantillons
	bool hollow = false;	 ///< relation : seulement l'enveloppe
	bool zUp = false;		 ///< z de la formule vers le haut (convention mathplot)
	double scale = 1;		 ///< blocs par unité de formule
	math::IVec3 maxSize{256, 256, 256};
	double timeLimit = 10; ///< secondes
};
/// Construit la structure du tracé (`block` dans les cellules retenues) ; ancre = origine de
/// la formule. Erreur si la formule est invalide, trop grande ou trop longue à calculer.
Result<Clip, std::string> Plot(const PlotSpec &spec, voxel::BlockId block);

// ── Fichiers ──────────────────────────────────────────────────────────────
using BlockNamer = std::function<std::string(voxel::BlockId)>;
/// Nom → bloc ; vide si inconnu (le nom est alors ajouté à `unknown`).
using BlockResolver = std::function<std::optional<voxel::BlockId>(std::string_view)>;
/// Format déduit de l'extension : « vxs », « json », « we », « mts » (vide : inconnu).
[[nodiscard]] std::string StructureFormat(std::string_view file);
Result<std::string, std::string> WriteStructure(const Clip &clip, std::string_view format, const BlockNamer &name);
Result<Clip, std::string> ReadStructure(std::string_view text, std::string_view format, const BlockResolver &resolve,
										std::vector<std::string> &unknown);

} // namespace voxelia
