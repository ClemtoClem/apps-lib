#pragma once
/**
 * @file sound_engine.hpp
 * @brief Mixeur de MUTE : musiques et ambiances composées dans DAW (`assets/music`), effets et
 *        voix placés dans l'espace, réverbération de la pièce, limiteur.
 *
 * Le son est produit sur le thread audio de SDL : un chargement ne le coupe jamais. Le jeu dépose
 * ses demandes dans une boîte que le mixeur relève à chaque bloc ; le verrou ne protège que cet
 * échange. Sans périphérique, tout fonctionne en silence, et `Render` sert aux tests.
 */
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>

#include <audio/spatial.hpp>

#include "mute/audio/sound_bank.hpp"
#include "mute/core/types.hpp"

namespace mute {

/// Fond musical. `Lobby` : l'escouade se réunit. `Transit` : en route dans le camion. `Mission` : ambiance du lieu, puis tension et poursuite selon le danger.
enum class Scene : uint8_t { Silent, Menu, Lobby, Transit, Mission, Won, Lost };
enum class Stinger : uint8_t { Quota, Spotted, Join, Launch };

struct PlayOptions {
	float volume = 1.f;
	float pitch = 1.f;
	float occlusion = 0.f;	 ///< 0 dégagé … 1 mur plein
	float reverb = 0.25f;	 ///< niveau de la queue, en proportion du son direct (0,25 : −12 dB)
	float reference = 1.5f;	 ///< pleine intensité en deçà (m)
	float reach = 45.f;		 ///< silence au-delà (m)
	float lowPassHz = 20000.f;
};

/// Son continu, désigné par `key` d'un appel de `SetLoops` au suivant.
struct LoopSource {
	uint32_t key = 0;
	SoundId sound = SoundId::Machine;
	FVector3 position{};
	PlayOptions options;
};

class SoundEngine {
public:
	/// `music` : dossier des musiques (vide : `assets/music`).
	explicit SoundEngine(std::filesystem::path music = {});
	~SoundEngine();
	SoundEngine(const SoundEngine &) = delete;
	SoundEngine &operator=(const SoundEngine &) = delete;

	/// Ouvre la sortie stéréo et charge les musiques en arrière-plan. Faux : pas de périphérique.
	bool Open();
	void Close();
	[[nodiscard]] bool IsOpen() const noexcept;
	void ApplySettings(const Settings &settings);

	void SetScene(Scene scene, MapId map = MapId::Facility);
	/// `tension` 0..1 : une créature rôde ; `chase` : l'une d'elles poursuit le joueur.
	void SetThreat(float tension, bool chase);
	void PlayStinger(Stinger stinger);
	/// Réverbération : volume de la pièce (m³) et matières molles (0 carrelage … 1 moquette, étoffes).
	void SetRoom(float volume, float softness);
	void SetListener(const audio::ListenerPose &pose);

	void Play(SoundId id, const FVector3 &position, const PlayOptions &options = {});
	/// Son de l'interface ou de sa propre machine, sans position.
	void PlayLocal(SoundId id, float volume = 1.f, float pitch = 1.f);
	/// Remplace la liste des sons continus ; ceux qui en sortent s'éteignent en douceur.
	void SetLoops(std::span<const LoopSource> loops);
	/// Voix reçue (mono 48 kHz), jouée en flux continu. `radio` : centrée, bande étroite.
	void PushVoice(uint16_t sender, std::span<const float> samples, bool radio);
	void SetVoiceSource(uint16_t sender, const FVector3 &position, float occlusion);

	/// Mixe la suite du flux dans `stereo` (entrelacé). Appelé par le périphérique, ou par un test
	/// quand il n'est pas ouvert.
	void Render(std::span<float> stereo);
	[[nodiscard]] size_t ActiveSounds() const noexcept;
	/// Crête récente de la sortie, 0..1.
	[[nodiscard]] float Peak() const noexcept;
	/// Musiques chargées (l'attente est bornée à `seconds`).
	[[nodiscard]] bool WaitForMusic(float seconds) const;

private:
	struct Impl;
	std::unique_ptr<Impl> m_impl;
};

} // namespace mute
