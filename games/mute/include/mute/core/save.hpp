#pragma once
/**
 * @file save.hpp
 * @brief Sauvegarde et reprise d'une mission (solo ou session serveur).
 *
 * Le fichier contient les paramètres de mission, le résumé de progression (manches, radar,
 * campagne) et un instantané complet de la simulation. Le niveau étant déterministe à partir
 * de la graine, la reprise reconstruit le même bâtiment puis réapplique l'instantané.
 */
#include <cstdint>
#include <filesystem>
#include <string>

#include <net/snapshot.hpp>

#include "mute/core/world.hpp"

namespace mute {

inline constexpr uint32_t kSaveVersion = 2;

struct SavedGameInfo {
	uint32_t version = kSaveVersion;
	bool multiplayer = false;
	MissionSetup setup{};
	uint8_t rounds = 1, round = 1, radar = 0, lunarPhase = 0, phase = 0;
	uint32_t totalObjects = 0, requiredObjects = 0, roundTarget = 0, roundValueTarget = 0;
	uint32_t quota = 0, collected = 0, extractedItems = 0;
	float elapsedSeconds = 0.f, timeLimitSeconds = 0.f;
	uint16_t playerCount = 0;
};

struct SavedGameData {
	SavedGameInfo info{};
	net::GameSnapshot snapshot{};
};

/// Emplacement par défaut d'une sauvegarde solo (`$XDG_DATA_HOME/apps-lib/mute/savegame.mute`).
[[nodiscard]] std::filesystem::path DefaultSavePath();
/// Enregistre l'état courant. `serverSession` marque une sauvegarde de session multijoueur.
bool SaveMission(const MissionSimulation &sim, const std::string &path, bool serverSession = false);
/// Relit l'en-tête et l'instantané sans reconstruire le niveau.
bool ReadSave(const std::string &path, SavedGameData &out);
/// Reconstruit le niveau et restaure l'état sauvegardé dans `sim`.
bool LoadMission(MissionSimulation &sim, const std::string &path, GameMode mode = GameMode::Solo, uint16_t localPlayer = 1);
[[nodiscard]] bool SaveExists(const std::string &path);

} // namespace mute
