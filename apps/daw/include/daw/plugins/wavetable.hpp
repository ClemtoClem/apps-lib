#pragma once
/**
 * @file wavetable.hpp
 * @brief Tables d'ondes sans repliement : une suite de cycles décrits par leur spectre, chacun décliné
 *        par octave. Se construit hors du thread audio (`Prepare`, ou un `static` partagé), se lit sans allouer.
 *
 *   WaveBank bank;
 *   bank.Build(1, [](size_t, std::span<audio::Complex> bins) { for (size_t h = 1; h <= 64; ++h) bins[h] = {0.f, -1.f / float(h)}; });
 *   const float *wave = bank.Table(0, WaveBank::Mip(step));
 *   out = WaveBank::Read(wave, phase);              // phase en tours, dans [0, 1)
 */
#include <vector>

#include "daw/plugins/voice.hpp"

namespace daw::plugin {

class WaveBank {
public:
	static constexpr size_t kSize = 2048, kHarmonics = kSize / 4, kMips = 9; ///< niveau m : 512 >> m harmoniques

	/// `spectrum(frame, bins)` remplit les raies 1…`kHarmonics` du cycle `frame`. Chaque cycle est ramené à une crête de 1.
	template <typename F> void Build(size_t frames, F &&spectrum) {
		m_data.assign(frames * kMips * (kSize + 1), 0.f);
		const audio::FftPlan plan(kSize);
		std::vector<audio::Complex> bins(kSize / 2), work(kSize);
		for (size_t f = 0; f < frames; ++f) {
			std::ranges::fill(bins, audio::Complex{});
			spectrum(f, std::span(bins));
			float peak = 1e-6f;
			for (size_t m = 0; m < kMips; ++m) {
				std::ranges::fill(work, audio::Complex{});
				for (size_t h = 1; h <= kHarmonics >> m; ++h) {
					work[h] = bins[h];
					work[kSize - h] = std::conj(bins[h]);
				}
				plan.Inverse(work);
				float *out = m_data.data() + (f * kMips + m) * (kSize + 1);
				for (size_t i = 0; i < kSize; ++i) {
					out[i] = work[i].real();
					if (m == 0)
						peak = std::max(peak, std::fabs(out[i]));
				}
				for (size_t i = 0; i < kSize; ++i)
					out[i] /= peak;
				out[kSize] = out[0];
			}
		}
	}
	[[nodiscard]] bool Ready() const noexcept { return !m_data.empty(); }
	[[nodiscard]] const float *Table(size_t frame, size_t mip) const noexcept { return m_data.data() + (frame * kMips + mip) * (kSize + 1); }
	/// Niveau dont la plus haute harmonique reste sous la moitié de la cadence, pour un pas en tours par échantillon.
	[[nodiscard]] static size_t Mip(float step) noexcept {
		size_t mip = 0;
		while (mip + 1 < kMips && float(kHarmonics >> mip) * step > 0.5f)
			++mip;
		return mip;
	}
	[[nodiscard]] static float Read(const float *table, float phase) noexcept {
		const float x = phase * float(kSize);
		const auto k = std::min(size_t(x), kSize - 1);
		return table[k] + (table[k + 1] - table[k]) * (x - float(k));
	}

private:
	std::vector<float> m_data;
};

} // namespace daw::plugin
