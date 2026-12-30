#pragma once
#include <audio/reverb.hpp>

#include <daw/plugins/dsp.hpp>
#include <daw/plugins/voice.hpp>

using namespace daw::plugin;

namespace {

/// Petite caisse ou pièce ajoutée à la fin d'un instrument.
class Room {
public:
	void Prepare(float rate) { m_side = {audio::Reverb(rate), audio::Reverb(rate, 23.f)}; }
	void Reset() noexcept {
		for (audio::Reverb &r : m_side)
			r.Reset();
	}
	/// Ajoute à `out` la réponse de la pièce à `in`.
	void Add(const float *inLeft, const float *inRight, float *left, float *right, size_t n, float amount, float size, float damping) noexcept {
		std::array<std::array<float, kBlock>, 2> wet;
		std::copy_n(inLeft, n, wet[0].begin());
		std::copy_n(inRight, n, wet[1].begin());
		for (size_t c = 0; c < 2; ++c) {
			m_side[c].SetMix(1.f);
			m_side[c].SetRoomSize(size);
			m_side[c].SetDamping(damping);
			m_side[c].Process(wet[c].data(), n);
		}
		for (size_t i = 0; i < n; ++i) {
			left[i] += inLeft[i] + wet[0][i] * amount;
			right[i] += inRight[i] + wet[1][i] * amount;
		}
	}

private:
	std::array<audio::Reverb, 2> m_side;
};

} // namespace
