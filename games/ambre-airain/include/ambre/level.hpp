#pragma once
/**
 * @file level.hpp
 * @brief Données des niveaux d'Ambre & Airain : décor solide, plateformes, caisses,
 *        automates, collectibles, points de contrôle, liquide (mer ou métal en fusion)
 *        et ambiance lumineuse.
 *
 * Le jeu se déroule sur un plan latéral (déplacement selon X, saut selon Y) ; la
 * profondeur Z sert au décor et à la caméra 3D. Toutes les unités sont des mètres.
 */
#include <cstdint>
#include <string>
#include <vector>

#include <math/math.hpp>
#include <sdl3/render/mesh3d.hpp>

namespace ambre {

/// Matière d'une boîte de terrain (texture procédurale associée).
enum class Surface : uint8_t { Grass, Dirt, Sand, Plank, Stone, StoneDark, Moss, Metal, Count };

/// Boîte solide (physique + rendu).
struct Solid {
	math::FVector3 center{};
	math::FVector3 size{1.f, 1.f, 1.f};
	Surface surface = Surface::Grass;
};

/// Élément de décor purement visuel (modèle .obj).
struct Decor {
	std::string model;
	math::FVector3 position{};
	float yaw = 0.f;
	float scale = 1.f;
};

enum class EnemyKind : uint8_t {
	Soldier,  ///< automate de base : 2 points de vie, lance
	Guard,	  ///< gardien à bouclier : 4 points de vie, frappe plus lente mais plus large
	Colossus, ///< boss de la Fonderie : 16 points de vie, onde de choc au sol
};

struct EnemySpawn {
	EnemyKind kind = EnemyKind::Soldier;
	float x = 0.f;
	float minX = 0.f, maxX = 0.f; ///< zone de patrouille et de poursuite
	float speed = 1.2f;
};

enum class PickupType : uint8_t {
	Amber, ///< éclat d'ambre (objectif du niveau)
	Ember, ///< braise ardente (force décuplée pendant kPowerDuration)
	Bread, ///< miche de pain (+1 cœur)
};

struct PickupSpawn {
	math::FVector3 position{}; ///< base du modèle
	PickupType type = PickupType::Amber;
};

/// Caisse destructible et solide ; les caisses renforcées ne cèdent qu'à Borka (ou sous braise).
struct CrateSpawn {
	float x = 0.f;
	float baseY = 0.f;
	bool heavy = false;
	PickupType drop = PickupType::Amber;
};

enum class Liquid : uint8_t { Water, Lava };

/// Couche de terrain fusionnée par surface (un seul appel de dessin).
struct TerrainLayer {
	sdl3::MeshData mesh;
	Surface surface = Surface::Grass;
};

inline constexpr float kCrateSize = 1.0f;

struct Level {
	int index = 0;
	std::string name;
	float minX = -10.f, maxX = 120.f;
	math::FVector3 start{0.f, 0.f, 0.f};
	math::FVector3 goal{110.f, 0.f, 0.f}; ///< phare à rallumer
	int required = 7;					  ///< éclats d'ambre nécessaires
	bool boss = false;					  ///< le phare reste verrouillé tant que le Colosse vit

	std::vector<Solid> solids;
	std::vector<Decor> decorations;
	std::vector<Decor> backdrop; ///< décor lointain (hors physique)
	std::vector<EnemySpawn> enemies;
	std::vector<PickupSpawn> pickups;
	std::vector<CrateSpawn> crates;
	std::vector<math::FVector3> lanterns; ///< sources de lumière ponctuelles (lanternes, braseros)
	std::vector<float> checkpoints;
	std::vector<math::FVector2> liquidSpans; ///< intervalles X des fossés (mer ou métal en fusion)

	Liquid liquid = Liquid::Water;
	float liquidY = -1.4f;
	Surface backdropSurface = Surface::Grass;

	// Ambiance (soleil, ciel, brouillard, exposition).
	math::FVector3 sunDirection{-0.35f, -1.f, -0.25f};
	math::FVector3 sunColor{1.f, 0.93f, 0.80f};
	float sunIntensity = 2.7f;
	math::FVector3 skyZenith{0.19f, 0.42f, 0.72f};
	math::FVector3 skyHorizon{0.74f, 0.83f, 0.90f};
	math::FVector3 groundColor{0.24f, 0.30f, 0.18f};
	math::FVector3 fogColor{0.74f, 0.83f, 0.90f};
	float fogDensity = 0.006f;
	float ambient = 0.5f;
	float exposure = 1.05f;
	float shadowExtent = 22.f;
	uint32_t lanternColor = 0xFFB05A;
};

inline constexpr int kLevelCount = 3;

/// Construit le niveau `index` (0 : port, 1 : forêt de cèdres, 2 : fonderie).
[[nodiscard]] Level MakeLevel(int index);

/// Fusionne le terrain par surface, avec des coordonnées de texture en unités du monde.
[[nodiscard]] std::vector<TerrainLayer> BuildTerrainLayers(const Level &level);

/// Triangles (repère du monde) de toutes les boîtes solides, pour la physique.
[[nodiscard]] std::vector<math::FVector3> BuildCollisionTriangles(const Level &level);

/// Triangles d'une boîte centrée sur l'origine (caisses : maillages cinématiques).
[[nodiscard]] std::vector<math::FVector3> BoxTriangles(const math::FVector3 &half);

/// Boîte englobante d'un niveau (utile à la caméra).
[[nodiscard]] math::FAABB LevelBounds(const Level &level);

} // namespace ambre
