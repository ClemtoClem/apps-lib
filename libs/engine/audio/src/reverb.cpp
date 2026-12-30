#include "audio/reverb.hpp"

#include <cmath>

namespace audio {

namespace {

/// Longueurs de retard (échantillons à 44 100 Hz), accordées par Schroeder.
constexpr float kCombTuning[8] = {1116.f, 1188.f, 1277.f, 1356.f, 1422.f, 1491.f, 1557.f, 1617.f};
constexpr float kAllpassTuning[4] = {556.f, 441.f, 341.f, 225.f};

} // namespace

void Reverb::Rebuild() {
	m_feedback = Feedback(m_roomSize);
	for (size_t i = 0; i < kCombs; ++i) {
		const size_t len = std::max<size_t>(2, size_t((kCombTuning[i] + m_spread) * m_rate / 44100.f));
		m_comb[i].assign(len, 0.f);
		m_combIndex[i] = 0;
		m_combFilter[i] = 0.f;
	}
	for (size_t i = 0; i < kAllpasses; ++i) {
		const size_t len = std::max<size_t>(2, size_t((kAllpassTuning[i] + m_spread) * m_rate / 44100.f));
		m_allpass[i].assign(len, 0.f);
		m_allpassIndex[i] = 0;
	}
}

float Reverb::WetGain() const noexcept {
	// Énergie d'un peigne moyennée sur la phase du retard : 1 / (1 − g²|H|²), H le passe-bas du retour,
	// dont la moyenne sur les fréquences a cette forme close.
	const float a = 1.f + m_damping * m_damping, b = 2.f * m_damping;
	const float c = m_feedback * m_feedback * (1.f - m_damping) * (1.f - m_damping);
	const float comb = 1.f + c / std::sqrt(std::max((a - c) * (a - c) - b * b, 1e-6f));
	// Passe-tout de Freeverb (−1, puis 1, 1/2, 1/4…) : énergie 1 + 1 / (1 − 1/4).
	constexpr float allpass = 7.f / 3.f;
	return std::sqrt(float(kCombs) * comb) * allpass * allpass;
}

float Reverb::RoomSizeFor(float seconds) noexcept {
	float mean = 0.f;
	for (const float t : kCombTuning)
		mean += t / 44100.f / float(kCombs);
	return std::clamp((std::pow(10.f, -3.f * mean / std::max(seconds, 0.01f)) - 0.7f) / 0.28f, 0.f, 1.f);
}

void Reverb::Reset() noexcept {
	for (auto &buf : m_comb)
		std::fill(buf.begin(), buf.end(), 0.f);
	for (auto &buf : m_allpass)
		std::fill(buf.begin(), buf.end(), 0.f);
	m_combFilter.fill(0.f);
}

void Reverb::Process(float *samples, size_t n) noexcept {
	const float damp1 = m_damping, damp2 = 1.f - m_damping;
	for (size_t s = 0; s < n; ++s) {
		const float input = samples[s];
		float wet = 0.f;
		// 8 filtres en peigne (retour filtré passe-bas).
		for (size_t i = 0; i < kCombs; ++i) {
			const size_t idx = m_combIndex[i];
			const float out = m_comb[i][idx];
			m_combFilter[i] = out * damp2 + m_combFilter[i] * damp1;
			m_comb[i][idx] = input + m_combFilter[i] * m_feedback;
			if (++m_combIndex[i] >= m_comb[i].size())
				m_combIndex[i] = 0;
			wet += out;
		}
		// 4 passe-tout (diffusion).
		for (size_t i = 0; i < kAllpasses; ++i) {
			const size_t idx = m_allpassIndex[i];
			const float bufout = m_allpass[i][idx];
			const float in = wet; // entrée du passe-tout
			wet = -in + bufout;
			m_allpass[i][idx] = in + bufout * 0.5f;
			if (++m_allpassIndex[i] >= m_allpass[i].size())
				m_allpassIndex[i] = 0;
		}
		samples[s] = input * (1.f - m_mix) + wet * m_mix;
	}
}

} // namespace audio
