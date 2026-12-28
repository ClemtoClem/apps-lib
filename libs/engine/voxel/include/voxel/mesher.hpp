#pragma once
/**
 * @file mesher.hpp
 * @brief Maillage glouton (« greedy meshing ») avec occlusion ambiante par sommet.
 *
 * - Entrée : volume **rembourré** 34³ (le chunk + une couche de chaque voisin),
 *   copié sur le thread principal → le maillage s'exécute ensuite sans verrou
 *   sur le pool de threads.
 * - Faces cachées supprimées, faces coplanaires de même texture et de même AO
 *   fusionnées en un seul quad (typiquement 10 à 30× moins de sommets).
 * - Diagonale du quad choisie selon l'AO (pas d'artefact d'anisotropie).
 * - Deux maillages : opaque/découpé (alpha testé) et translucide (eau, verre).
 * - Sommet compact de 12 octets ; index implicites (quad i → sommets 4i..4i+3).
 * - Formes détaillées (nodebox, maillages .obj/.b3d, connectivité) : troisième maillage
 *   en flottants (`DetailVertex`, 24 octets), mêmes index implicites ; les triangles
 *   sont des quads dégénérés (sommet 3 = sommet 2).
 */
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "blocks.hpp"
#include "types.hpp"

namespace voxel {

inline constexpr int kPadded = kChunkSize + 2; // 34
inline constexpr int kPaddedVolume = kPadded * kPadded * kPadded;
[[nodiscard]] constexpr int PaddedIndex(int x, int y, int z) noexcept { return (x + 1) + (z + 1) * kPadded + (y + 1) * kPadded * kPadded; }

struct ChunkVertex {
	uint8_t x, y, z, face; // position locale (0..32), face (0..5, 6 = végétation en croix)
	uint8_t u, v, ao, light; // light : lumière émise | lumière du ciel << 4
	uint16_t layer, pad; // pad : réflectance | décalage vertical signé (1/16) << 8
};
static_assert(sizeof(ChunkVertex) == 12);

/// Sommet d'une forme détaillée (position locale au chunk en flottants, UV en unités bloc).
struct DetailVertex {
	float x, y, z, u, v;
	uint16_t layer;
	uint16_t faceLight; // face (0..6) | lumière émise << 8 | lumière du ciel << 12
};
static_assert(sizeof(DetailVertex) == 24);

/// Textures unifiées (`BlockDef::connectedFrame`). Un côté de l'image touche un bloc semblable : bit 0
/// gauche, 1 droite, 2 haut, 3 bas ; bits 4 à 7 : les coins haut-gauche, haut-droite, bas-gauche,
/// bas-droite, qui ne comptent qu'entre deux côtés unis. Il reste 47 images ; la première est celle du bloc seul.
inline constexpr int kConnectedTiles = 47;
[[nodiscard]] constexpr uint8_t ConnectedMask(uint8_t m) noexcept {
	const auto corner = [&m](int a, int b, int bit) {
		if (!((m >> a & 1) && (m >> b & 1)))
			m = uint8_t(m & ~(1 << bit));
	};
	corner(0, 2, 4), corner(1, 2, 5), corner(0, 3, 6), corner(1, 3, 7);
	return m;
}
struct ConnectedTable {
	std::array<uint8_t, 256> tile{};			 ///< masque → rang de l'image
	std::array<uint8_t, kConnectedTiles> mask{}; ///< rang → masque
};
inline constexpr ConnectedTable kConnected = [] {
	ConnectedTable t;
	int count = 0;
	for (int m = 0; m < 256; ++m)
		if (ConnectedMask(uint8_t(m)) == m) {
			t.mask[size_t(count)] = uint8_t(m);
			t.tile[size_t(m)] = uint8_t(count++);
		}
	for (int m = 0; m < 256; ++m)
		t.tile[size_t(m)] = t.tile[ConnectedMask(uint8_t(m))];
	return t;
}();
/// Image RGBA (size × size) sans son cadre du côté des blocs semblables : l'intérieur s'y prolonge en miroir.
void ConnectTile(std::span<const uint8_t> source, std::span<uint8_t> out, int size, int frame, uint8_t mask);

struct MeshData {
	std::vector<ChunkVertex> opaque;
	std::vector<ChunkVertex> translucent;
	std::vector<DetailVertex> detail; // formes nodebox / maillages (alpha testé)
	[[nodiscard]] bool Empty() const noexcept { return opaque.empty() && translucent.empty() && detail.empty(); }
};

/// Tables immuables dérivées du registre (partagées par les threads de maillage).
struct MeshContext {
	std::vector<uint8_t> opaque, visible, cross, light, detail; // detail : forme nodebox / maillage
	std::vector<Material> material;
	std::vector<std::array<uint16_t, 6>> layers;
	std::vector<uint8_t> connected;		   // 1 : texture unifiée avec les blocs semblables
	std::vector<std::array<uint16_t, 6>> connectedTiles; // images sans cadre (BlockDef::connectedTiles)
	std::vector<uint8_t> thickness;		   // épaisseur en 1/16 (16 : cube entier)
	std::vector<uint8_t> liquidRange;	   // portée d'étalement (0 : pas un liquide)
	std::vector<uint8_t> lightCost;	   // perte de lumière du ciel (0 air, 1 feuilles, 2 eau, 255 opaque)
	std::vector<uint8_t> reflectivity; // réflectance 0..255 (métaux, verre, glace)
	// Formes détaillées (vides pour les cubes) et connectivité précalculée.
	std::vector<std::vector<BlockBox>> boxes;
	std::vector<std::vector<BlockTriangle>> meshes;
	std::vector<ConnectRule> connect;
	std::vector<std::vector<uint8_t>> connectsTo; // [bloc][voisin] (vide : aucune règle)
	/// `connectedTextures` faux : chaque bloc garde son cadre.
	[[nodiscard]] static std::shared_ptr<const MeshContext> Build(const BlockRegistry &registry, bool connectedTextures = true);
};

/// Maille un volume rembourré (kPaddedVolume voxels, index `PaddedIndex`), orienté par
/// `orient` (kPaddedVolume, 0 = identité ; vide = aucune orientation).
/// `sky` : lumière du ciel (grille kLightSize³, cf. skylight.hpp) ; vide : plein ciel partout.
void BuildChunkMesh(std::span<const BlockId> padded, std::span<const uint8_t> orient, const MeshContext &ctx, MeshData &out,
					std::span<const uint8_t> sky = {});

/// Tampons d'un maillage, réutilisés d'un chunk à l'autre. Le thread du monde remplit `blocks`,
/// `orient` et `open` (copies de rangées) ; `MeshSnapshot` calcule le reste sur un thread du pool.
struct MeshJob {
	std::vector<BlockId> blocks;  ///< chunk et marge `kLightPad` (kLightSize³, rangé y, z, x)
	std::vector<uint8_t> orient;  ///< kPaddedVolume ; ignoré si `oriented` est faux
	std::vector<uint8_t> open;	  ///< colonnes à ciel ouvert (kLightSize²)
	bool oriented = false;
	std::vector<BlockId> padded;
	std::vector<uint8_t> cost, sky;
	MeshJob();
};
/// Lumière du ciel puis maillage du chunk copié dans `job`.
void MeshSnapshot(MeshJob &job, const MeshContext &ctx, MeshData &out);

/// Boîtes de la forme d'un bloc compte tenu de ses voisins (`neighbors` : un bloc par face,
/// ordre `Face`) — base + boîtes des faces connectées.
void ShapeBoxes(const MeshContext &ctx, BlockId block, const std::array<BlockId, 6> &neighbors, std::vector<BlockBox> &out);

} // namespace voxel
