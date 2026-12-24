#pragma once
/**
 * @file common.hpp
 * @brief Constantes, types partagés et localisation (six langues) du remake
 *        « Astérix & Obélix XXL ».
 */
#include <array>
#include <cstdint>
#include <string_view>

#include <math/math.hpp>
#include <i18n/i18n.hpp>

namespace asterix {

using math::FVector2;
using math::FVector3;
using math::FVector4;
using math::FMatrix4;

inline constexpr std::string_view kGameName = "asterix-xxl";
inline constexpr int kMaxHearts = 3;
inline constexpr float kPlayerHalfHeight = 0.85f;
inline constexpr float kGoalRadius = 2.2f;

/// Clés des niveaux (catalogues i18n/*.json).
inline constexpr const char *kLevelKeys[] = {
	"level.0", "level.1", "level.2", "level.3", "level.4", "level.5",
	"level.6", "level.7", "level.8", "level.9", "level.10", "level.11",
};

/// Nom localisé d'un niveau (extrait de la table de la ROM), dans la langue courante.
[[nodiscard]] inline std::string_view LevelName(int index) noexcept {
	if (index < 0 || index >= 12)
		return "?";
	return i18n::Tr(kLevelKeys[index]);
}

/// Couleur d'interface (sRGB 8 bits) → couleur d'écran SDL.
inline constexpr uint32_t kGold = 0xE9C46A;
inline constexpr uint32_t kInk = 0x211A14;
inline constexpr uint32_t kParchment = 0xF3E7C9;
inline constexpr uint32_t kRed = 0xB63226;
inline constexpr uint32_t kGreen = 0x4F8A3D;

} // namespace asterix
