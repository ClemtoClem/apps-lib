#pragma once
/// @file soundfont_player.hpp — Instrument qui joue un `SoundProgram` (interne au module).
#include <array>
#include <span>

#include "audio/dsp.hpp"
#include "audio/instrument.hpp"
#include "audio/reverb.hpp"
#include "audio/soundfont.hpp"
#include "audio/synth.hpp"

namespace audio {

/// Voix de la norme SoundFont 2 : lecture bouclée à interpolation cubique, deux enveloppes, deux
/// oscillateurs lents, passe-bas résonant, liens de modulation. Une touche lance autant de voix que de
/// régions ; un enregistrement stéréo en occupe deux. Une réverbération et un chorus communs reçoivent
/// chaque région selon l'envoi que lui donne la banque.
class SoundFontPlayer final : public Instrument {
public:
	SoundFontPlayer(float rate, SamplePtr sound);
	[[nodiscard]] static std::span<const ParamInfo> Infos() noexcept;
	void Reset() noexcept override;
	[[nodiscard]] size_t ActiveVoices() const noexcept override { return m_voices.ActiveCount(); }

protected:
	void Update(const Transport &transport) noexcept override;
	void Handle(const NoteEvent &event) noexcept override;
	void Render(float *left, float *right, size_t frames) noexcept override;

private:
	/// Délai, attaque, tenue, déclin, palier, relâchement, avancés d'une tranche de contrôle à l'autre.
	struct Envelope {
		enum class Stage : uint8_t { Delay, Attack, Hold, Decay, Sustain, Release, Done };
		Stage stage = Stage::Done;
		float delay = 0.f, attack = 0.f, hold = 0.f, decay = 0.f, release = 0.f; ///< secondes ; déclin et relâchement : pleine échelle
		float sustain = 1.f, value = 0.f, elapsed = 0.f;						 ///< `value` : 0…1, linéaire en attaque
		void Start() noexcept {
			stage = Stage::Delay;
			value = elapsed = 0.f;
		}
		void Advance(float seconds) noexcept;
	};
	struct Voice {
		const SoundRegion *region = nullptr;
		const SoundRecording *recording = nullptr;
		std::array<float, kSfGenerators> values{}; ///< générateurs, liens compris
		Envelope volume, modulation;
		BiQuad filter;
		double position = 0.0;
		size_t end = 0, loopStart = 0, loopEnd = 0;
		float left = 0.f, right = 0.f; ///< gains atteints à la fin de la tranche précédente
		float cutoff = -1.f;		   ///< centièmes, dernier calcul du filtre
		float age = 0.f, pan = 0.f;
		uint32_t id = 0, batch = 0;
		uint8_t key = 60, velocity = 127;
		bool active = false, fresh = false, filtered = false, choked = false;
		[[nodiscard]] bool Active() const noexcept { return active; }
		[[nodiscard]] bool Released() const noexcept { return volume.stage >= Envelope::Stage::Release; }
	};
	void Start(const SoundRegion &region, const NoteEvent &event, int key, int velocity) noexcept;
	void Modulate(Voice &v) const noexcept;
	void Release(Voice &v) noexcept;
	void RenderVoice(Voice &v, float *left, float *right, size_t frames) noexcept;
	void RenderSpace(float *left, float *right, size_t frames) noexcept;

	/// Effet commun aux voix : dosage qui glisse, somme des envois de la tranche.
	struct Send {
		float target = 0.f, amount = 0.f;
		bool on = false;
		std::array<float, 32> input{};
	};

	static constexpr size_t kParams = 18;
	SamplePtr m_sound; ///< garde le programme en vie
	const SoundProgram *m_program = nullptr;
	std::array<float, kParams> m_p{};
	std::array<float, 2> m_controls{-1.f, -1.f}; ///< molette et expression des derniers liens calculés
	uint32_t m_batch = 0;
	VoiceBank<Voice, 96> m_voices;
	float m_bend = 0.f; ///< molette de hauteur, en demi-tons, adoucie
	Send m_reverb, m_chorus;
	std::array<Reverb, 2> m_rooms;
	DelayLine m_chorusLine;
	float m_chorusPhase = 0.f;
};

} // namespace audio
