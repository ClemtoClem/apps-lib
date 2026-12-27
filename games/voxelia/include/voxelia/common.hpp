#pragma once
// Voxelia — constantes et choix partagés par les modules (version, formulaires, langues).
#include <cmath>
#include <filesystem>
#include <string_view>

#include <ui/i18n.hpp>

namespace voxelia {

namespace fs = std::filesystem;

inline constexpr std::string_view kVersion = "1.1.0";

// ── Choix partagés par les formulaires (menus + écrans retenus) ────────────
inline constexpr std::string_view kGameModes[] = {"game.mode.survival", "game.mode.creative"};
inline constexpr std::string_view kDifficulties[] = {"world.difficulty.peaceful", "world.difficulty.normal", "world.difficulty.hard"};
inline constexpr std::string_view kGenerators[] = {"world.generator.normal", "world.generator.flat", "world.generator.amplified", "world.generator.archipelago", "world.generator.empty"};
inline constexpr std::string_view kDayLengths[] = {"world.day_length.minutes_5", "world.day_length.minutes_10", "world.day_length.minutes_20", "world.day_length.minutes_40"};
inline constexpr int kDayLengthValues[] = {5, 10, 20, 40};
inline constexpr std::string_view kStartTimes[] = {"world.start_time.dawn", "world.start_time.noon", "world.start_time.dusk", "world.start_time.night"};
inline constexpr float kStartTimeValues[] = {0.27f, 0.5f, 0.75f, 0.0f};

/// Index de `v` dans `values` (taille `n`), repli sur 1.
[[nodiscard]] inline int IndexOf(const int *values, int n, int v) {
	for (int i = 0; i < n; ++i)
		if (values[i] == v)
			return i;
	return 1;
}

/// Index de l'heure de départ la plus proche de `t`.
[[nodiscard]] inline int StartTimeIndex(float t) {
	for (int i = 0; i < 4; ++i)
		if (std::fabs(kStartTimeValues[i] - t) < 0.01f)
			return i;
	return 0;
}

} // namespace voxelia
