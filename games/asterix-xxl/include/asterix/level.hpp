#pragma once
/**
 * @file level.hpp
 * @brief Données des niveaux du remake : décor solide, plateformes, ennemis,
 *        collectibles, points de contrôle et ambiance.
 *
 * Le monde de jeu est un plan latéral (déplacement selon X, saut selon Y) ; la
 * profondeur Z sert au décor et à la caméra 3D. Toutes les unités sont des mètres.
 */
#include <cstdint>
#include <string>
#include <vector>

#include <math/math.hpp>
#include <sdl3/render/mesh3d.hpp>

namespace asterix {

enum class ColorKey : uint8_t { Grass, Dirt, Stone, StoneDark, Wood, Sand, Rock, Roof, Snow, Marble, Sandstone, Count };

/// Boîte solide (physique + rendu).
struct Solid {
	math::FVector3 center{};
	math::FVector3 size{1.f, 1.f, 1.f};
	ColorKey color = ColorKey::Grass;
};

/// Élément de décor purement visuel (modèle .obj).
struct Decor {
	std::string model;
	math::FVector3 position{};
	float yaw = 0.f;
	float scale = 1.f;
};

struct EnemySpawn {
	math::FVector3 position{};
	float minX = 0.f, maxX = 0.f;
	float speed = 1.2f;
};

enum class PickupType : uint8_t { Helmet, Potion, Ham };

struct PickupSpawn {
	math::FVector3 position{}; ///< base du modèle (pieds)
	PickupType type = PickupType::Helmet;
};

/// Couche de terrain fusionnée par couleur (un seul appel de dessin).
struct TerrainLayer {
	sdl3::MeshData mesh;
	ColorKey color = ColorKey::Grass;
};

struct Level {
	int index = 0;
	int region = 0; ///< 0 Gaule, 1 Normandie, 2 Grèce, 3 Helvétie, 4 Égypte, 5 Rome
	std::string name;
	float minX = -10.f, maxX = 120.f;
	math::FVector3 start{0.f, 0.f, 0.f};
	math::FVector3 goal{110.f, 0.f, 0.f};

	std::vector<Solid> solids;
	std::vector<Decor> decorations;
	std::vector<EnemySpawn> enemies;
	std::vector<PickupSpawn> pickups;
	std::vector<math::FVector3> torches;
	std::vector<float> checkpoints;
	std::vector<Decor> backdrop; ///< décor lointain (hors physique)
	std::vector<math::FVector2> waterSpans; ///< intervalles X des fossés en eau
	ColorKey backdropColor = ColorKey::Grass; ///< teinte de la prairie lointaine

	float waterY = -1.4f;
	bool water = true;

	// Ambiance (soleil, ciel, brouillard, exposition).
	math::FVector3 sunDirection{-0.35f, -1.f, -0.25f};
	math::FVector3 sunColor{1.f, 0.93f, 0.80f};
	float sunIntensity = 2.7f;
	math::FVector3 skyZenith{0.19f, 0.42f, 0.72f};
	math::FVector3 skyHorizon{0.74f, 0.83f, 0.90f};
	math::FVector3 groundColor{0.24f, 0.30f, 0.18f};
	math::FVector3 fogColor{0.74f, 0.83f, 0.90f};
	float fogDensity = 0.006f;
	float exposure = 1.05f;
	float shadowExtent = 22.f;
};

/// Construit le niveau `index` (0 : village, 1 : forêt, 2 : camp romain).
[[nodiscard]] Level MakeLevel(int index);

/// Fusionne le terrain par couleur, avec des coordonnées de texture en unités du
/// monde (1 répétition par mètre) pour les textures procédurales.
[[nodiscard]] std::vector<TerrainLayer> BuildTerrainLayers(const Level &level);

/// Triangles (repère du monde) de toutes les boîtes solides, pour la physique.
[[nodiscard]] std::vector<math::FVector3> BuildCollisionTriangles(const Level &level);

/// Boîte englobante d'un niveau (utile à la caméra).
[[nodiscard]] math::FAABB LevelBounds(const Level &level);

inline constexpr int kLevelCount = 12;

} // namespace asterix
