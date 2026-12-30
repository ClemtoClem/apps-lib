#pragma once
/**
 * @file reverb.hpp
 * @brief Réverbération de Schroeder (Freeverb) : 8 filtres en peigne amortis + 4 passe-tout,
 *        en mono. Pure (aucun rendu) — porte de la réverbération de `fyrox-sound` (effets).
 *
 *   audio::Reverb reverb(48000.f);
 *   reverb.SetRoomSize(0.7f); reverb.SetDamping(0.5f); reverb.SetMix(0.3f);
 *   reverb.Process(samples, n); // entrée et sortie se recouvrent
 */
#include <algorithm>
#include <array>
#include <cstddef>
#include <vector>

namespace audio {

/// Réverbération de Schroeder (Freeverb) mono. Les lignes de retard sont accordées pour
/// 44 100 Hz et mises à l'échelle de la fréquence d'échantillonnage.
class Reverb {
public:
	/// `spread` : échantillons ajoutés à chaque retard (canal droit d'une paire stéréo : 23).
	explicit Reverb(float sampleRate = 48000.f, float spread = 0.f) : m_rate(sampleRate), m_spread(spread) { Rebuild(); }

	/// Humidité : part de signal réverbéré dans la sortie (0..1).
	void SetMix(float mix) noexcept { m_mix = std::clamp(mix, 0.f, 1.f); }
	/// Taille de la pièce (0..1) : règle le temps de décroissance. La queue en cours est gardée
	/// (réglable pendant la lecture, sans coupure ni allocation).
	void SetRoomSize(float size) noexcept {
		m_roomSize = std::clamp(size, 0.f, 1.f);
		m_feedback = Feedback(m_roomSize);
	}
	/// Amortissement des aigus (0..1).
	void SetDamping(float damping) noexcept { m_damping = std::clamp(damping, 0.f, 1.f); }
	/// Gain efficace (RMS) du signal réverbéré pour un bruit large bande, avec la taille et
	/// l'amortissement en cours. Les huit peignes s'additionnent : il dépasse largement 1 (de 15 à
	/// 30 environ). Diviser l'envoi, ou le retour, par cette valeur donne une queue de même niveau que
	/// l'entrée ; le mélange s'exprime alors en proportion réelle du son direct.
	[[nodiscard]] float WetGain() const noexcept;
	/// Taille de pièce (`SetRoomSize`) dont la queue perd 60 dB en `seconds` (bornée : 0,6 s à 10 s).
	[[nodiscard]] static float RoomSizeFor(float seconds) noexcept;
	/// Remet les lignes de retard à zéro.
	void Reset() noexcept;

	/// Traite `n` échantillons mono (les buffers d'entrée et de sortie se recouvrent).
	void Process(float *samples, size_t n) noexcept;

private:
	void Rebuild();
	/// Retour des peignes : 0.7 (petite pièce) à 0.98 (grande pièce).
	[[nodiscard]] static constexpr float Feedback(float roomSize) noexcept { return 0.7f + roomSize * 0.28f; }

	static constexpr size_t kCombs = 8, kAllpasses = 4;
	float m_rate = 48000.f, m_spread = 0.f;
	float m_mix = 0.5f, m_roomSize = 0.5f, m_damping = 0.5f, m_feedback = 0.84f;
	std::array<std::vector<float>, kCombs> m_comb;
	std::array<float, kCombs> m_combFilter{};
	std::array<size_t, kCombs> m_combIndex{};
	std::array<std::vector<float>, kAllpasses> m_allpass;
	std::array<size_t, kAllpasses> m_allpassIndex{};
};

} // namespace audio
