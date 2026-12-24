#pragma once
/**
 * @file common.hpp
 * @brief Constantes, types partagés et localisation (six langues) d'« Ambre & Airain ».
 *
 * Univers original : sur l'archipel des Salines, Lio (agile, bâton de marche) et Borka
 * (forgeron colosse, marteau) repoussent la Légion d'Airain, une armée d'automates de
 * bronze venue de la Fonderie. Les éclats d'ambre rallument les phares de l'archipel.
 */
#include <array>
#include <cstdint>
#include <string_view>

#include <math/math.hpp>
#include <i18n/i18n.hpp>

namespace ambre {

using math::FMatrix4;
using math::FVector2;
using math::FVector3;
using math::FVector4;

inline constexpr std::string_view kGameName = "ambre-airain";
inline constexpr int kMaxHearts = 4;
inline constexpr float kPlayerHalfHeight = 0.85f;
inline constexpr float kGoalRadius = 2.2f;
inline constexpr float kPowerDuration = 12.f;

enum class Hero : uint8_t { Lio, Borka };

/// Clés des niveaux (catalogues i18n/*.json).
inline constexpr const char *kLevelNameKeys[] = {"level.0", "level.1", "level.2"};
inline constexpr int kLevelCountLocal = 3;

/// Nom du niveau `index` dans la langue courante (0 : Port des Salines, 1 : Bois des Cèdres,
/// 2 : Fonderie d'Airain).
[[nodiscard]] inline std::string_view LevelName(int index) noexcept {
	if (index < 0 || index >= kLevelCountLocal)
		return "?";
	return i18n::Tr(kLevelNameKeys[index]);
}

/// Nom d'un héros (identique dans toutes les langues).
[[nodiscard]] constexpr const char *HeroName(Hero hero) noexcept { return hero == Hero::Lio ? "Lio" : "Borka"; }

// Couleurs d'interface (sRGB 8 bits) : ambre chaud sur bronze sombre.
inline constexpr uint32_t kAmber = 0xF2A13A;
inline constexpr uint32_t kAmberLight = 0xFFD58A;
inline constexpr uint32_t kInk = 0x1C1712;
inline constexpr uint32_t kBronze = 0x2A211A;
inline constexpr uint32_t kSand = 0xF1E4CA;
inline constexpr uint32_t kTeal = 0x2E8C89;
inline constexpr uint32_t kRed = 0xC4412F;

} // namespace ambre
