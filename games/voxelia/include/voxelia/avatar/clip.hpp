#pragma once
/**
 * @file clip.hpp
 * @brief Animations et sons d'un personnage : clés de posture, lecture en jeu, modèles et données.
 *
 * Une clé ne règle que les parties qu'elle marque ; les autres gardent la posture du jeu (marche, nage…).
 * Un clip sert d'émote, ou remplace la posture d'un état. Les postures d'origine du jeu s'échantillonnent
 * elles aussi en clips (`MakeClip("state_walk")`) : tout ce qui bouge peut servir de point de départ.
 */
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <dataio/node.hpp>
#include <voxel/avatar.hpp>

#include "voxelia/studio/parameters.hpp"

namespace voxelia::avatar {

namespace parameters = studio::parameters; ///< valeurs par défaut, bornes et limites

struct Appearance;

/// `Emote` : lancée par le joueur ; les autres remplacent la posture d'un état du jeu.
enum class ClipUse : uint8_t { Emote, Stand, Walk, Crouch, Sit, Sleep, Swim, FreeFall, Fly, Climb, Ride, Attack, Count };
enum class KeyEase : uint8_t { Smooth, Linear, Hold, Count }; ///< passage à la clé suivante
[[nodiscard]] const char *ClipUseId(ClipUse u) noexcept;
[[nodiscard]] const char *KeyEaseId(KeyEase e) noexcept;

struct ClipKey {
	// Pistes : les six `AvatarPart`, le corps entier, puis les articulations : coudes droit et gauche, genoux droit et gauche.
	static constexpr size_t kWholeTrack = voxel::kAvatarParts, kHingeTrack = kWholeTrack + 1, kTracks = kHingeTrack + 4;
	[[nodiscard]] static constexpr uint16_t Bit(size_t track) noexcept { return uint16_t(1u << track); }
	static constexpr uint16_t kRoot = 1u << kWholeTrack; ///< bit du corps entier
	static constexpr uint16_t kAll = (1u << kTracks) - 1;
	float time = 0.f;
	KeyEase ease = KeyEase::Smooth;
	uint16_t parts = kAll; ///< un bit par piste
	std::array<std::array<float, 3>, voxel::kAvatarParts> rotation{}; ///< degrés
	std::array<float, 3> turn{};  ///< corps entier (degrés)
	std::array<float, 3> shift{}; ///< corps entier (blocs)
	std::array<float, 4> bend{};  ///< flexion (degrés) : coudes droit et gauche, genoux droit et gauche
	/// Angles d'une piste ; un coude ou un genou n'emploie que le premier.
	[[nodiscard]] std::array<float, 3> Angles(size_t track) const noexcept;
	void SetAngles(size_t track, const std::array<float, 3> &angles) noexcept;
};
/// Son lancé à un instant de l'animation.
struct ClipCue {
	float time = 0.f;
	std::string sound; ///< nom dans `Appearance::sounds`, ou son d'un plugin (« vanilla:step »)
};
struct AvatarClip {
	std::string id;
	std::string name;
	std::string source;
	ClipUse use = ClipUse::Emote;
	float duration = parameters::clip::kDuration.value;
	bool loop = false;
	std::vector<ClipKey> keys; ///< triées par temps
	std::vector<ClipCue> cues;
	void Sort();
};
/// Son embarqué : WAV ou Ogg, tel qu'il est dans le fichier d'origine.
struct AvatarSound {
	std::string name;
	std::shared_ptr<const std::vector<uint8_t>> data;
	uint64_t hash = 0;
	void SetData(std::vector<uint8_t> bytes);
	[[nodiscard]] const char *Extension() const noexcept; ///< « wav », « ogg » ; vide : format refusé
	[[nodiscard]] bool Valid() const noexcept;
};
struct ClipLimits {
	size_t clips = parameters::avatarLimits::kClips, keys = parameters::avatarLimits::kClipKeys, cues = parameters::avatarLimits::kClipCues, sounds = parameters::avatarLimits::kSounds;
	size_t soundBytes = parameters::avatarLimits::kSoundBytes, allSoundBytes = parameters::avatarLimits::kAllSoundBytes;
	float duration = parameters::clip::kDuration.max;
};

/// Posture `base` dont les parties animées prennent les valeurs du clip à l'instant `time`.
[[nodiscard]] voxel::AvatarPose SampleClip(const AvatarClip &clip, float time, const voxel::AvatarPose &base);
/// Mélange par le plus court chemin : un tour complet ne se rejoue pas à l'envers.
[[nodiscard]] voxel::AvatarPose BlendShortest(const voxel::AvatarPose &from, const voxel::AvatarPose &to, float t);
[[nodiscard]] const AvatarClip *ClipFor(std::span<const AvatarClip> clips, ClipUse use);
[[nodiscard]] ClipUse UseOf(voxel::AvatarState s) noexcept;

/// Lecture des clips d'un personnage dans le monde.
class ClipPlayer {
public:
	void Play(size_t clip) { m_emote = int(clip), m_time = 0.f, m_fresh = true; }
	void Stop() { m_emote = -1; }
	[[nodiscard]] bool Playing() const noexcept { return m_emote >= 0; }
	/// Avance de `dt` et applique les clips à la posture du jeu ; `cues` reçoit les sons franchis.
	[[nodiscard]] voxel::AvatarPose Update(const Appearance *look, const voxel::AvatarInput &in, const voxel::AvatarPose &base, float dt, std::vector<std::string> *cues = nullptr);

private:
	int m_emote = -1;
	float m_time = 0.f, m_state = 0.f;
	bool m_fresh = false;
	ClipUse m_use = ClipUse::Emote;
};

// ── Modèles ──────────────────────────────────────────────────────────────────

struct ClipTemplate {
	std::string id; ///< nom affiché : clé `ui.avatar.clip.<id>`
	ClipUse use = ClipUse::Emote;
};
[[nodiscard]] const std::vector<ClipTemplate> &ClipTemplates();
[[nodiscard]] std::optional<AvatarClip> MakeClip(const Appearance &look, std::string_view id);
[[nodiscard]] ClipKey KeyFromPose(const voxel::AvatarPose &pose, float time);
[[nodiscard]] std::string FreeClipId(const Appearance &look, std::string_view base);

// ── Données ──────────────────────────────────────────────────────────────────

[[nodiscard]] dataio::NodePtr ClipToNode(const AvatarClip &clip);
[[nodiscard]] std::optional<AvatarClip> ClipFromNode(const dataio::NodePtr &node, const ClipLimits &limits = {});
[[nodiscard]] dataio::NodePtr SoundToNode(const AvatarSound &sound);
[[nodiscard]] std::optional<AvatarSound> SoundFromNode(const dataio::NodePtr &node, const ClipLimits &limits = {});
void SanitizeClips(Appearance &look, const ClipLimits &limits = {});
[[nodiscard]] uint64_t ClipsHash(const Appearance &look) noexcept;

} // namespace voxelia::avatar
