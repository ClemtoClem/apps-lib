#pragma once
/**
 * @file convolution.hpp
 * @brief FFT en place sans allocation, convolution partitionnée et suréchantillonnage : briques des
 *        réverbérations à réponse impulsionnelle, égaliseurs à phase linéaire et saturations propres.
 *        Tout est alloué à la construction ; le traitement convient au thread audio.
 */
#include <array>
#include <cstddef>
#include <span>
#include <utility>
#include <vector>

#include "audio/dsp.hpp"

namespace audio {

/// Tables d'une FFT complexe de taille fixe (puissance de 2, arrondie au-dessus sinon).
class FftPlan {
public:
	explicit FftPlan(size_t size);
	[[nodiscard]] size_t Size() const noexcept { return m_size; }
	/// `data` : exactement `Size()` valeurs, transformées en place. L'inverse est normalisée (÷ taille).
	void Forward(std::span<Complex> data) const noexcept { Run(data, false); }
	void Inverse(std::span<Complex> data) const noexcept { Run(data, true); }

private:
	void Run(std::span<Complex> data, bool inverse) const noexcept;
	size_t m_size;
	std::vector<Complex> m_twiddles;
	std::vector<uint32_t> m_swaps;
};

/// Convolution d'un signal par une longue réponse, par tranches de `Partition()` échantillons. Le
/// calcul est étalé sur la tranche : pas de pic de charge. Latence : une tranche.
class Convolver {
public:
	/// `partition` : puissance de 2 ; `maxLength` : plus longue réponse que `SetResponse` acceptera
	/// (0 : celle de `response`).
	explicit Convolver(std::span<const float> response = {}, size_t partition = 512, size_t maxLength = 0);

	[[nodiscard]] size_t Partition() const noexcept { return m_partition; }
	[[nodiscard]] size_t Latency() const noexcept { return m_partition; }
	/// Remplace la réponse sans allouer (tronquée à `maxLength`) : l'ancienne et la nouvelle se fondent
	/// sur une tranche, sans clic.
	void SetResponse(std::span<const float> response) noexcept;
	/// Gain de la tranche `slice` de la réponse : enveloppe modifiable en cours de jeu (décroissance).
	void SetGain(size_t slice, float gain) noexcept {
		if (slice < m_gains.size())
			m_gains[slice] = gain;
	}
	[[nodiscard]] size_t Slices() const noexcept { return m_slices; }
	/// Remplace `samples` par le signal traité, en retard de `Latency()`.
	void Process(std::span<float> samples) noexcept;
	void Clear() noexcept;

private:
	/// Par tranche : `m_partition` parties réelles, puis autant d'imaginaires (séparées : le produit se
	/// vectorise). La fréquence de Nyquist, réelle, occupe la partie imaginaire de la fréquence nulle.
	using Spectrum = std::vector<float>;
	void Transform(std::span<const float> samples, float *out) noexcept;
	void Accumulate(size_t from, size_t to) noexcept;
	void Turn() noexcept;
	void Finish(std::span<float> out) noexcept;

	size_t m_partition, m_stride, m_slices; ///< `m_stride` : valeurs par spectre
	FftPlan m_plan;
	Spectrum m_response, m_upcoming, m_history, m_sum;
	std::vector<Complex> m_work;
	std::vector<float> m_input, m_output, m_fade, m_gains;
	size_t m_newest = 0, m_fill = 0, m_done = 1, m_used = 1, m_nextUsed = 1;
	bool m_changed = false;
};

/// Suréchantillonnage ×2 (deux étages : ×4) par filtres demi-bande à phase linéaire : une saturation
/// appliquée entre les deux ne replie pas. `Latency()` en échantillons d'origine.
class Oversampler {
public:
	/// `stages` : 1 (×2) ou 2 (×4).
	explicit Oversampler(size_t stages = 2);
	[[nodiscard]] size_t Factor() const noexcept { return size_t{1} << m_stages; }
	[[nodiscard]] size_t Latency() const noexcept;
	/// Applique `shape` (float → float) au signal suréchantillonné, en place.
	template <typename Shape> [[nodiscard]] float Process(float x, Shape &&shape) noexcept {
		std::array<float, 2> two = m_up[0].Up(x);
		if (m_stages == 1) {
			for (float &v : two)
				v = shape(v);
			return m_down[0].Down(two);
		}
		for (float &v : two) {
			std::array<float, 2> four = m_up[1].Up(v);
			for (float &w : four)
				w = shape(w);
			v = std::exchange(m_align, m_down[1].Down(four)); // l'étage interne retarde d'un nombre pair
		}
		return m_down[0].Down(two);
	}
	void Clear() noexcept;

private:
	static constexpr size_t kTaps = 12; ///< coefficients non nuls d'un côté du centre : 47 au total
	class HalfBand {
	public:
		[[nodiscard]] std::array<float, 2> Up(float x) noexcept;
		[[nodiscard]] float Down(const std::array<float, 2> &x) noexcept;
		void Clear() noexcept;

	private:
		[[nodiscard]] float Convolve(std::array<float, 2 * kTaps> &line, size_t &at, float x) noexcept;
		std::array<float, 2 * kTaps> m_line{};
		std::array<float, kTaps> m_center{};
		size_t m_at = 0, m_centerAt = 0;
	};
	size_t m_stages;
	std::array<HalfBand, 2> m_up{}, m_down{};
	float m_align = 0.f;
};

} // namespace audio
