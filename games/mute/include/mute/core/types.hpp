#pragma once
/**
 * @file types.hpp
 * @brief Types communs de MUTE : constantes de simulation, orientations, réglages persistés
 *        et fonctions utilitaires pures (angles, direction caméra, couleurs).
 */
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <math/math.hpp>

#include "mute/core/controls.hpp"

namespace mute {

using math::FQuaternion;
using math::FVector3;
using math::Rotate;

inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kSimHz = 60.f;
inline constexpr float kSimDt = 1.f / kSimHz;
inline constexpr float kGravity = 18.f;
inline constexpr float kEyeHeight = 1.62f;   ///< hauteur des yeux au-dessus des pieds (m)
inline constexpr float kPlayerHalfHeight = 0.9f;
inline constexpr float kRobotKg = 40.f;		///< poids d'un robot
inline constexpr float kCrouchHalfHeight = 0.34f; ///< robot replié : passe sous un bureau (dessous à 0,70 m)
inline constexpr float kCrouchEyeHeight = 0.56f;
inline constexpr float kDownedEyeHeight = 0.42f;
inline constexpr uint16_t kMaxSquad = 8;
inline constexpr float kTransitSeconds = 26.f; ///< trajet en camion jusqu'au lieu
inline constexpr float kInteractRange = 3.2f; ///< portée de saisie / utilisation (m)
inline constexpr float kHoldDistance = 1.55f; ///< distance de l'objet porté devant la caméra
inline constexpr float kAlarmThresholdDb = 58.f; ///< au-dessus, un bruit porte loin : jauge en alerte
inline constexpr float kLampRange = 15.f;		 ///< portée utile de la lampe d'un robot (m)

[[nodiscard]] inline float WrapAngle(float a) noexcept {
	a = std::fmod(a + kPi, 2.f * kPi);
	if (a < 0.f)
		a += 2.f * kPi;
	return a - kPi;
}

/// Vecteur unitaire regardé par une caméra de lacet `yaw` (0 = −Z) et de tangage `pitch`.
[[nodiscard]] inline FVector3 LookDirection(float yaw, float pitch) noexcept {
	const float cp = std::cos(pitch);
	return {-std::sin(yaw) * cp, std::sin(pitch), -std::cos(yaw) * cp};
}

/// Direction horizontale avant (plan XZ) pour un lacet donné.
[[nodiscard]] inline FVector3 ForwardXZ(float yaw) noexcept { return {-std::sin(yaw), 0.f, -std::cos(yaw)}; }
/// Direction horizontale droite pour un lacet donné.
[[nodiscard]] inline FVector3 RightXZ(float yaw) noexcept { return {std::cos(yaw), 0.f, -std::sin(yaw)}; }

[[nodiscard]] inline uint32_t ParseHexColor(std::string_view text, uint32_t fallback = 0x8a8f98u) noexcept {
	if (text.size() != 7 || text.front() != '#')
		return fallback;
	uint32_t out = 0;
	for (size_t i = 1; i < 7; ++i) {
		const char c = text[i];
		uint32_t v = 0;
		if (c >= '0' && c <= '9')
			v = uint32_t(c - '0');
		else if (c >= 'a' && c <= 'f')
			v = uint32_t(c - 'a' + 10);
		else if (c >= 'A' && c <= 'F')
			v = uint32_t(c - 'A' + 10);
		else
			return fallback;
		out = (out << 4) | v;
	}
	return out;
}

/// Lieux de mission. L'ordre est transmis sur le réseau : n'ajouter qu'à la fin.
enum class MapId : uint8_t { Facility, Mall, Apartments, Offices, Museum, PowerPlant, Research, WaterWorks, HauntedHouse, Castle, Farm, University, Crypt, Asylum, Count };
/// Taille d'un lieu : dimensions, étages, durée et présence de cabines téléphoniques.
/// L'ordre est transmis sur le réseau.
enum class MapSize : uint8_t { Small, Medium, Large, Count };
/// Difficulté choisie par l'hôte. `Custom` : règles écrites par un joueur (`rules.hpp`).
enum class Difficulty : uint8_t { Calm, Standard, Hard, Nightmare, Custom, Count };
inline constexpr int kPresets = int(Difficulty::Custom); ///< modes intégrés

/// Identifiant stable (« mall ») : ligne de commande, clés i18n `mute.map.<id>`.
[[nodiscard]] const char *MapName(MapId map) noexcept;
[[nodiscard]] MapId MapFromName(std::string_view name, MapId fallback = MapId::Facility) noexcept;
[[nodiscard]] const char *MapSizeName(MapSize size) noexcept;
[[nodiscard]] MapSize MapSizeFromName(std::string_view name, MapSize fallback = MapSize::Small) noexcept;
[[nodiscard]] const char *DifficultyName(Difficulty difficulty) noexcept;
[[nodiscard]] Difficulty DifficultyFromName(std::string_view name, Difficulty fallback = Difficulty::Standard) noexcept;

/// Hasard reproductible (SplitMix64) : la même graine donne le même niveau sur toutes les
/// machines, ce que ne garantissent pas les distributions de `<random>`.
class Dice {
public:
	explicit Dice(uint64_t seed) noexcept : m_state(seed) {}
	uint64_t Next() noexcept {
		uint64_t z = (m_state += 0x9e3779b97f4a7c15ull);
		z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
		z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
		return z ^ (z >> 31);
	}
	/// 0 (inclus) à 1 (exclu).
	float Unit() noexcept { return float(Next() >> 40) * (1.f / 16777216.f); }
	float Range(float lo, float hi) noexcept { return lo + (hi - lo) * Unit(); }
	/// Entier de `lo` à `hi`, bornes comprises.
	int Int(int lo, int hi) noexcept { return hi <= lo ? lo : lo + int(Next() % uint64_t(hi - lo + 1)); }
	bool Chance(float p) noexcept { return Unit() < p; }
	template <typename T> const T &Pick(const std::vector<T> &from) noexcept { return from[size_t(Next() % from.size())]; }

private:
	uint64_t m_state;
};

enum class GameMode : uint8_t { Solo, Host, Client, Dedicated };
enum class VoiceMode : uint8_t { PushToTalk, Continuous };

/// Réglages du joueur (sauvegardés en JSON dans le dossier de données de l'application).
struct Settings {
	std::string nickname = "Unite-07";
	std::string language = "fr";
	// Audio
	float masterVolume = 0.85f;
	float sfxVolume = 1.0f;
	float voiceVolume = 1.0f;
	float musicVolume = 0.65f;
	bool micEnabled = true;
	float micGain = 1.4f;
	float micGateDb = -44.f;
	int microphoneDevice = -1; ///< -1 : périphérique par défaut
	bool micLoopback = false;
	bool spatialAudio = true;
	VoiceMode voiceMode = VoiceMode::PushToTalk;
	// Réseau
	std::string serverAddress = "127.0.0.1";
	uint16_t tcpPort = 48700;
	uint16_t udpPort = 48701;
	int maxPlayers = 4;
	int voiceBitrateKbps = 64;
	int jitterPackets = 2;
	// Gameplay & UI
	float mouseSensitivity = 0.12f;
	float fov = 72.f;
	bool subtitles = true;
	bool accessibilityNoise = true;
	bool fullscreen = false;
	float brightness = 1.f;
	int quality = 1; // 0 basse, 1 moyenne, 2 haute
	// Commandes (clavier AZERTY/QWERTY, gestes et manette)
	ControlsConfig controls;

	/// Dossier de configuration (`$XDG_DATA_HOME/apps-lib/mute` ou `~/.local/share/...`).
	[[nodiscard]] static std::filesystem::path Folder();
	[[nodiscard]] static std::filesystem::path FilePath();
	[[nodiscard]] static Settings Load();
	bool Save() const;
};

/// Cherche un fichier d'assets de MUTE (`assets/...`) dans le dossier courant, l'exécutable et
/// leurs parents. Rend le premier chemin existant, ou le chemin relatif demandé.
[[nodiscard]] std::filesystem::path ResolveAsset(std::string_view relative);

} // namespace mute
