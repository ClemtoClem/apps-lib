#pragma once
/**
 * @file rules.hpp
 * @brief Règles d'une mission : ce qui distingue un mode de difficulté d'un autre.
 *
 * Trois familles, toutes modifiables dans un mode personnalisé :
 *  - `Rule` : ratios appliqués à toutes les créatures, voix, rythme de la mission ;
 *  - `RobotTrait` et `MonsterTrait` : graphiques en toile d'araignée, une note de 0 à 100 par axe.
 *
 * Une note se traduit en grandeur réelle par une échelle linéaire (`Scale`) : 50 en discrétion fait
 * 44 dB par pas. Les modes intégrés donnent à chaque espèce sa nature (`monsters.hpp`) et ne jouent
 * que sur les ratios. Des règles valides sont arrondies à leur pas (`Snap`) : elles survivent sans
 * changement au réseau et au fichier.
 */
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mute/core/monsters.hpp"

namespace mute {

enum class Rule : uint8_t {
	// Ratios de toutes les créatures (1 : la nature de l'espèce).
	Speed,		///< vitesse de déplacement
	Hearing,	///< ouïe : à 2, elles entendent deux fois plus loin ; à 0, sourdes
	Light,		///< portée à laquelle une lampe les attire ou les repousse, et trahit un robot
	Motion,		///< portée de vue ; un robot immobile se voit de moins loin
	Reaction,	///< vitesse à laquelle l'attention monte
	Damage,
	Voice,		///< volume de la voix, à leurs oreilles
	// Rythme.
	Start, Most, Hunters, ///< créatures au départ, au plus, en poursuite à la fois
	Grace,		///< aucune entrée au début (s)
	Interval,	///< entre deux entrées (s)
	Stalk,		///< part des rondes qui passent près des robots
	Quiet,		///< temps calme avant qu'une créature vienne rôder (s)
	Rest,		///< durée d'un répit (s)
	Finds,		///< probabilité qu'une fouille découvre une cachette
	Quota,		///< part de la valeur du lieu à extraire, à quatre
	Minutes,	///< durée de la mission
	Spares,		///< seul, redémarrages de secours
	Shelter,	///< 1 : les projecteurs du camion tiennent les créatures à distance
	// Charges.
	Carry,		///< poids qu'un robot soulève seul (kg) ; au-delà, il en faut plusieurs
	CartLoad,	///< charge utile du chariot (kg)
	Tools,		///< outils de rechange dans les casiers du camion, en plus de ceux qu'il faut
	Count
};

struct RuleSpec {
	const char *id;			  ///< fichiers, clés i18n `mute.rule.<id>`
	float low, high, step;
	/// Affichage : `scale` multiplie la valeur.
	float scale = 1.f;
	const char *suffix = "";
};
[[nodiscard]] const RuleSpec &SpecOf(Rule rule) noexcept;

/// Axes du graphique d'un robot.
enum class RobotTrait : uint8_t { Speed, Stealth, Endurance, Toughness, Strength, Lamp, Count };
/// Axes du graphique d'une créature.
enum class MonsterTrait : uint8_t { Speed, Hearing, Light, Motion, Reaction, Strength, Count };

/// Grandeur réelle aux notes 0 et 100.
struct Scale {
	const char *id; ///< clés i18n `mute.robot.<id>`, `mute.trait.<id>`
	float low, high;
	[[nodiscard]] float At(float score) const noexcept { return low + (high - low) * score * 0.01f; }
	[[nodiscard]] float Score(float value) const noexcept { return (value - low) / (high - low) * 100.f; }
};
/// Marche (m/s), pas (dB), course (s), encaissement (points), vitesse perdue par kg (%), lampe (m).
[[nodiscard]] const Scale &ScaleOf(RobotTrait trait) noexcept;
/// Poursuite (m/s), seuil d'audition (dB), lumière (m), vue (m), réactivité (×), coup (points).
[[nodiscard]] const Scale &ScaleOf(MonsterTrait trait) noexcept;

inline constexpr size_t kRules = size_t(Rule::Count), kRobotTraits = size_t(RobotTrait::Count), kMonsterTraits = size_t(MonsterTrait::Count), kSpecies = size_t(Species::Count);

using RobotChart = std::array<float, kRobotTraits>;
using MonsterChart = std::array<float, kMonsterTraits>;

/// Notes propres à une espèce, d'après sa fiche.
[[nodiscard]] const MonsterChart &NatureOf(Species species) noexcept;

struct Rules {
	std::array<float, kRules> values{};
	RobotChart robot{};
	std::array<MonsterChart, kSpecies> monsters{};

	/// Celles du mode normal.
	Rules() noexcept;

	[[nodiscard]] float operator[](Rule rule) const noexcept { return values[size_t(rule)]; }
	[[nodiscard]] float &operator[](Rule rule) noexcept { return values[size_t(rule)]; }
	[[nodiscard]] int Int(Rule rule) const noexcept { return int(values[size_t(rule)] + 0.5f); }
	/// Grandeur réelle d'un axe du robot.
	[[nodiscard]] float Of(RobotTrait trait) const noexcept { return ScaleOf(trait).At(robot[size_t(trait)]); }
	/// Notes d'une espèce une fois les ratios appliqués (tracé « en jeu » du graphique).
	[[nodiscard]] MonsterChart Effective(Species species) const noexcept;
	/// Fiche d'une espèce telle que la simulation l'emploie.
	[[nodiscard]] SpeciesDefinition Tuned(Species species) const noexcept;
	/// Bruit d'un pas (dB à 1 m), avant l'effet du sol.
	[[nodiscard]] float StepDb(bool crouched, bool sprinting) const noexcept;
	/// Applique la progression de campagne à des règles de base : quotas, menaces, rythme et logistique.
	void Campaign(uint8_t campaignLevel, uint8_t lunarPhase = 0) noexcept;

	/// Ramène chaque valeur dans ses bornes et à son pas.
	void Snap() noexcept;
	[[nodiscard]] bool operator==(const Rules &) const = default;
};

/// Mode du joueur : ses règles et le nom qu'il leur a donné.
struct CustomMode {
	std::string name;
	Rules rules;
	[[nodiscard]] bool operator==(const CustomMode &) const = default;
};
inline constexpr size_t kMaxModeName = 32; ///< octets
/// Sans caractère de contrôle ni espace aux bords, coupé sans casser un caractère UTF-8.
[[nodiscard]] std::string CleanModeName(std::string_view text);

/// Règles d'un mode intégré (celles du mode normal pour `Custom`).
[[nodiscard]] const Rules &RulesOf(Difficulty difficulty) noexcept;

/// Forme compacte pour le réseau. Les règles doivent être arrondies (`Snap`) pour être relues à l'identique.
[[nodiscard]] std::vector<uint8_t> PackMode(const CustomMode &mode);
/// Rien si la taille est fausse ; les valeurs reçues sont bornées.
[[nodiscard]] std::optional<CustomMode> UnpackMode(std::span<const uint8_t> bytes);

} // namespace mute
