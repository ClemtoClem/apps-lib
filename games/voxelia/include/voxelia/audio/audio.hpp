#pragma once
// Voxelia — audio : musique (fondu enchaîné), sons d'interface et sons spatialisés des entités.
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <math/math.hpp>
#include <sdl3/input/mixer.hpp>
#include <voxel/voxel.hpp>

#include "voxelia/common.hpp"

namespace voxelia {

/// Son émis par une entité (`SoundEmitter`) cette image.
struct SoundSource {
	uint64_t key = 0; // entité (bits ECS)
	std::string sound;
	math::FVector3 position;
	float volume = 1.f, range = 16.f;
	bool loop = true;
	bool music = false; // réglé par le volume de la musique
	std::shared_ptr<const std::vector<uint8_t>> data{}; // fichier en mémoire (son d'un personnage) ; `sound` le nomme
};

// ── Audio : musique (lecture en continu, fondu enchaîné) et sons d'interface ──
class AudioSystem {
public:
	/// Index des sons des plugins (`sounds/` : `{type: sound, id, path|paths}`).
	void IndexSounds(const voxel::PluginManager &plugins);
	/// Fichier d'un son : identifiant qualifié (« vanilla:step ») ou chemin « plugin:sounds/x.ogg ».
	[[nodiscard]] std::optional<fs::path> ResolveSound(std::string_view id) const;
	[[nodiscard]] const std::vector<std::string> &SoundIds() const noexcept { return m_soundIds; }
	/// Émetteurs des entités : pistes en boucle démarrées/arrêtées, gain selon la distance,
	/// position 3D dans le repère de l'auditeur (x à droite, y en haut, z vers l'arrière).
	void UpdateEmitters(std::span<const SoundSource> sources, const math::FVector3 &listener, float yaw);
	bool Init(const fs::path &musicDir, const fs::path &uiSoundDir);
	void SetVolumes(float master, float music, float effects);
	void SetShuffle(bool shuffle) noexcept { m_shuffle = shuffle; }
	/// Ambiance de menu (piste « main ») ou playlist de jeu.
	void PlayMenu();
	void PlayGame();
	void Stop();
	/// Fait taire la playlist (en fondu, puis en pause) tant qu'un plugin joue sa propre musique.
	void HoldPlaylist(bool hold) noexcept { m_held = hold; }
	/// Sons ponctuels arrivés au bout à la dernière mise à jour.
	[[nodiscard]] const std::vector<uint64_t> &Finished() const noexcept { return m_finished; }
	void Next();
	void Click();
	/// Écoute immédiate d'un son de plugin, ou d'un fichier en mémoire (Studio).
	void Audition(std::string_view sound, std::shared_ptr<const std::vector<uint8_t>> data = {});
	void Update(float dt);
	/// Volume actuel de la playlist (0 : muette, 1 : pleine), avant les réglages.
	[[nodiscard]] float PlaylistGain() const noexcept { return std::max(m_voices[0].gain, m_voices[1].gain); }
	[[nodiscard]] bool Ready() const noexcept { return m_mixer.has_value(); }
	[[nodiscard]] std::string CurrentTrack() const;
	[[nodiscard]] const std::vector<fs::path> &Tracks() const noexcept { return m_tracks; }

private:
	struct Voice {
		std::optional<sdl3::MixTrack> track;
		std::optional<sdl3::MixAudio> audio;
		float gain = 0, target = 0;
		bool paused = false;
		fs::path path;
	};
	void Start(const fs::path &file, bool loop);
	/// Son décodé, gardé en mémoire ; nul s'il est introuvable ou illisible.
	[[nodiscard]] sdl3::MixAudio *Load(std::string_view sound, const std::vector<uint8_t> *data);

	std::optional<sdl3::MixerContext> m_context;
	std::optional<sdl3::Mixer> m_mixer;
	Voice m_voices[2];
	int m_current = 0;
	std::vector<fs::path> m_tracks;
	fs::path m_menuTrack;
	std::optional<sdl3::MixAudio> m_click;
	std::optional<sdl3::MixTrack> m_clickTrack, m_auditionTrack;
	float m_master = 0.8f, m_music = 0.5f, m_effects = 0.8f;
	bool m_shuffle = true, m_inGame = false, m_held = false;
	size_t m_next = 0;
	uint64_t m_rng = 0x9e3779b97f4a7c15ULL;
	std::map<std::string, fs::path> m_sounds;
	std::vector<std::string> m_soundIds;
	struct Emitter {
		std::string sound;
		std::optional<sdl3::MixTrack> track;
		bool seen = false;
	};
	std::map<uint64_t, Emitter> m_emitters;
	std::vector<uint64_t> m_finished;
	std::map<fs::path, sdl3::MixAudio> m_audioCache;
};

} // namespace voxelia
