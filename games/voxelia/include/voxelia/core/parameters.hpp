#pragma once
/**
 * @file parameters.hpp
 * @brief Réglages bornés du jeu, d'un monde et d'un serveur : valeur par défaut, minimum, maximum et
 *        pas de chacun, en un seul endroit.
 *
 * Un réglage s'écrit `{défaut, minimum, maximum, pas, décimales, unité}`. `Settings`, `WorldSettings`
 * et `net::ServerConfig` y prennent leur valeur de départ ; la lecture des fichiers, la commande
 * `/property`, les écrans du jeu et la fenêtre des serveurs y prennent leurs bornes. Une ligne
 * incohérente ne compile pas. Les constantes du Studio sont dans `voxelia/studio/parameters.hpp`.
 */
#include <cstdint>

#include <math/parameter.hpp>

namespace voxelia::parameters {

using math::F32Parameter;
using math::I32Parameter;

// ── Réglages du jeu (settings.json) ─────────────────────────────────────────

/// Image.
namespace graphics {
inline constexpr I32Parameter kViewDistance{8, 2, 24, 1};	///< chunks
inline constexpr I32Parameter kVerticalDistance{3, 1, 6, 1}; ///< chunks
inline constexpr F32Parameter kFov{75.f, 50.f, 110.f, 1.f, 0, "°"};
inline constexpr F32Parameter kFogStart{0.55f, 0.1f, 0.95f, 0.01f}; ///< fraction de la distance de vue
inline constexpr F32Parameter kBrightness{1.f, 0.5f, 1.6f, 0.01f};
inline constexpr F32Parameter kTextureLodInterval{16.f, 2.f, 64.f, 1.f, 0}; ///< blocs entre deux niveaux de détail
inline constexpr F32Parameter kReflectionBounces{2.f, 0.f, 6.f, 0.1f, 1};
inline constexpr I32Parameter kEntityRenderRadius{3, 0, 6, 1}; ///< chunks
inline constexpr I32Parameter kMaxEntities{64, 8, 256, 1};
inline constexpr F32Parameter kUiScale{1.f, 0.75f, 1.75f, 0.05f, 2, "×"};
} // namespace graphics

/// Souris et vol.
namespace controls {
inline constexpr F32Parameter kSensitivity{2.5f, 0.5f, 8.f, 0.05f}; ///< milliradians par pixel
inline constexpr F32Parameter kFlySpeed{11.f, 4.f, 40.f, 1.f, 0};	///< blocs par seconde
inline constexpr F32Parameter kSprintFlySpeed{32.f, 10.f, 120.f, 1.f, 0};
} // namespace controls

namespace audio {
inline constexpr F32Parameter kMasterVolume{0.8f, 0.f, 1.f, 0.01f};
inline constexpr F32Parameter kMusicVolume{0.5f, 0.f, 1.f, 0.01f};
inline constexpr F32Parameter kEffectsVolume{0.8f, 0.f, 1.f, 0.01f};
} // namespace audio

/// Simulation et chargement du monde.
namespace performance {
inline constexpr I32Parameter kSimulationDistance{4, 1, 12, 1}; ///< chunks
inline constexpr I32Parameter kEntityQueryRadius{1, 0, 6, 1};	///< chunks
inline constexpr I32Parameter kMaxPendingLoads{48, 4, 256, 1};
inline constexpr I32Parameter kMaxPendingMeshes{24, 2, 128, 1};
inline constexpr I32Parameter kUploadBudget{16, 1, 128, 1}; ///< Mo par image
} // namespace performance

/// Jouabilité.
namespace gameplay {
inline constexpr I32Parameter kDifficulty{0, 0, 1, 1}; ///< 0 normale, 1 difficile
} // namespace gameplay

// ── Réglages d'un monde (world.json) ────────────────────────────────────────

namespace world {
inline constexpr I32Parameter kGameMode{1, 0, 1, 1};   ///< 0 survie, 1 créatif
inline constexpr I32Parameter kDifficulty{1, 0, 2, 1}; ///< 0 paisible, 1 normale, 2 difficile
inline constexpr I32Parameter kGenerator{0, 0, 4, 1};  ///< `voxel::GeneratorType`
inline constexpr F32Parameter kRelief{1.f, 0.f, 3.f, 0.01f, 2, "×"};
inline constexpr I32Parameter kDayLength{10, 1, 1440, 1}; ///< minutes réelles par jour
inline constexpr F32Parameter kStartTime{0.3f, 0.f, 1.f, 0.01f}; ///< 0 minuit, 0,5 midi
} // namespace world

// ── Réglages d'un serveur (server.json) ─────────────────────────────────────

namespace server {
inline constexpr I32Parameter kPort{25650, 1, 65535, 1};
inline constexpr I32Parameter kNewPort{0, 0, 65535, 1}; ///< serveur à créer ; 0 : le premier port libre
inline constexpr I32Parameter kMaxPlayers{10, 1, 200, 1};
inline constexpr I32Parameter kViewDistance{8, 2, 16, 1}; ///< chunks envoyés autour d'un joueur
inline constexpr I32Parameter kAutoSaveMinutes{5, 1, 120, 1};
inline constexpr I32Parameter kBackupHours{0, 0, 168, 1}; ///< 0 : jamais
inline constexpr I32Parameter kKeepBackups{10, 1, 100, 1};
inline constexpr I32Parameter kIdleStopMinutes{0, 0, 1440, 1}; ///< arrêt sans joueur ; 0 : jamais
} // namespace server

} // namespace voxelia::parameters
