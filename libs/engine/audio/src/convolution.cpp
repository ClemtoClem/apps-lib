#include "audio/convolution.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

namespace audio {

// ── FFT ─────────────────────────────────────────────────────────────────────

namespace {
/// Produit complexe sans le traitement des infinis de `std::complex`, dix fois plus lent.
[[nodiscard]] inline Complex Times(Complex a, Complex b) noexcept { return {a.real() * b.real() - a.imag() * b.imag(), a.real() * b.imag() + a.imag() * b.real()}; }
} // namespace

FftPlan::FftPlan(size_t size) : m_size(std::bit_ceil(std::max<size_t>(size, 2))), m_twiddles(m_size / 2) {
	for (size_t i = 0; i < m_twiddles.size(); ++i) {
		const double angle = -2.0 * std::numbers::pi * double(i) / double(m_size);
		m_twiddles[i] = {float(std::cos(angle)), float(std::sin(angle))};
	}
	for (size_t i = 0, j = 0; i < m_size; ++i) { // paires à échanger (ordre des bits inversé)
		if (i < j) {
			m_swaps.push_back(uint32_t(i));
			m_swaps.push_back(uint32_t(j));
		}
		size_t bit = m_size >> 1;
		for (; j & bit; bit >>= 1)
			j ^= bit;
		j ^= bit;
	}
}

void FftPlan::Run(std::span<Complex> data, bool inverse) const noexcept {
	if (data.size() != m_size)
		return;
	for (size_t i = 0; i < m_swaps.size(); i += 2)
		std::swap(data[m_swaps[i]], data[m_swaps[i + 1]]);
	const float sign = inverse ? -1.f : 1.f;
	for (size_t base = 0; base < m_size; base += 2) { // premier étage : aucune rotation
		const Complex even = data[base], odd = data[base + 1];
		data[base] = even + odd;
		data[base + 1] = even - odd;
	}
	for (size_t half = 2; half < m_size; half *= 2) {
		const size_t stride = m_size / (half * 2);
		for (size_t base = 0; base < m_size; base += half * 2) {
			Complex *low = data.data() + base, *high = low + half;
			for (size_t k = 0; k < half; ++k) {
				const Complex w = m_twiddles[k * stride], odd = Times(high[k], {w.real(), w.imag() * sign}), even = low[k];
				low[k] = even + odd;
				high[k] = even - odd;
			}
		}
	}
	if (inverse)
		for (Complex &v : data)
			v *= 1.f / float(m_size);
}

// ── Convolution partitionnée ────────────────────────────────────────────────

Convolver::Convolver(std::span<const float> response, size_t partition, size_t maxLength)
	: m_partition(std::bit_ceil(std::max<size_t>(partition, 16))), m_stride(m_partition * 2),
	  m_slices(std::max<size_t>((std::max(maxLength, response.size()) + m_partition - 1) / m_partition, 1)), m_plan(m_partition * 2), m_response(m_stride * m_slices),
	  m_upcoming(maxLength > 0 ? m_stride * m_slices : 0), m_history(m_stride * m_slices), m_sum(m_stride), m_work(m_partition * 2), m_input(m_partition * 2),
	  m_output(m_partition), m_fade(m_partition), m_gains(m_slices, 1.f) {
	m_used = std::max<size_t>((response.size() + m_partition - 1) / m_partition, 1);
	for (size_t s = 0; s * m_partition < response.size(); ++s)
		Transform(response.subspan(s * m_partition, std::min(m_partition, response.size() - s * m_partition)), m_response.data() + s * m_stride);
}

void Convolver::Transform(std::span<const float> samples, float *out) noexcept {
	std::ranges::fill(m_work, Complex{});
	for (size_t i = 0; i < samples.size() && i < m_work.size(); ++i)
		m_work[i] = samples[i];
	m_plan.Forward(m_work);
	for (size_t k = 0; k < m_partition; ++k) {
		out[k] = m_work[k].real();
		out[m_partition + k] = m_work[k].imag();
	}
	out[m_partition] = m_work[m_partition].real();
}

void Convolver::SetResponse(std::span<const float> response) noexcept {
	if (m_upcoming.empty())
		return;
	response = response.first(std::min(response.size(), m_slices * m_partition));
	m_nextUsed = std::max<size_t>((response.size() + m_partition - 1) / m_partition, 1);
	std::fill_n(m_upcoming.begin(), m_stride * m_nextUsed, 0.f);
	for (size_t s = 0; s * m_partition < response.size(); ++s)
		Transform(response.subspan(s * m_partition, std::min(m_partition, response.size() - s * m_partition)), m_upcoming.data() + s * m_stride);
	m_changed = true;
}

namespace {
constexpr size_t kLanes = 16; // divise toute tranche admise

/// `sum += x · h · gain` sur un paquet de taille fixe : le compilateur vectorise même en -O2.
inline void MultiplyAdd(float *__restrict re, float *__restrict im, const float *__restrict a, const float *__restrict b, const float *__restrict c, const float *__restrict d, float gain) noexcept {
	for (size_t i = 0; i < kLanes; ++i)
		re[i] += (a[i] * c[i] - b[i] * d[i]) * gain;
	for (size_t i = 0; i < kLanes; ++i)
		im[i] += (a[i] * d[i] + b[i] * c[i]) * gain;
}
} // namespace

/// Ajoute à la somme les tranches `[from, to)` de la réponse, appliquées à l'entrée passée.
void Convolver::Accumulate(size_t from, size_t to) noexcept {
	const size_t n = m_partition;
	float *sum = m_sum.data();
	for (size_t s = from; s < to; ++s) { // la tranche `s` de la réponse attend l'entrée d'il y a `s` tours
		const float *x = m_history.data() + ((m_newest + m_slices - s) % m_slices) * m_stride, *h = m_response.data() + s * m_stride, gain = m_gains[s];
		const float zero = sum[0] + x[0] * h[0] * gain, nyquist = sum[n] + x[n] * h[n] * gain;
		for (size_t k = 0; k < n; k += kLanes)
			MultiplyAdd(sum + k, sum + n + k, x + k, x + n + k, h + k, h + n + k, gain);
		sum[0] = zero; // deux fréquences réelles rangées ensemble
		sum[n] = nyquist;
	}
}

/// Rend la somme au domaine temporel, puis la remet à zéro.
void Convolver::Finish(std::span<float> out) noexcept {
	m_work[0] = {m_sum[0], 0.f};
	m_work[m_partition] = {m_sum[m_partition], 0.f};
	for (size_t k = 1; k < m_partition; ++k) {
		m_work[k] = {m_sum[k], m_sum[m_partition + k]};
		m_work[2 * m_partition - k] = std::conj(m_work[k]);
	}
	m_plan.Inverse(m_work);
	for (size_t i = 0; i < m_partition; ++i) // recouvrement-sauvegarde : seule la seconde moitié est juste
		out[i] = m_work[m_partition + i].real();
	std::ranges::fill(m_sum, 0.f);
}

void Convolver::Turn() noexcept {
	Transform(m_input, m_history.data() + m_newest * m_stride);
	Accumulate(m_done, m_used);
	Accumulate(0, 1);
	Finish(m_changed ? m_fade : m_output);
	if (m_changed) { // la même tranche avec la nouvelle réponse, puis fondu de l'une à l'autre
		std::swap(m_response, m_upcoming);
		m_used = m_nextUsed;
		m_changed = false;
		Accumulate(0, m_used);
		Finish(m_output);
		for (size_t i = 0; i < m_partition; ++i) {
			const float t = (float(i) + 0.5f) / float(m_partition);
			m_output[i] = m_fade[i] + (m_output[i] - m_fade[i]) * t;
		}
	}
	std::copy_n(m_input.begin() + std::ptrdiff_t(m_partition), m_partition, m_input.begin());
	m_newest = (m_newest + 1) % m_slices;
	m_done = 1;
	m_fill = 0;
}

void Convolver::Process(std::span<float> samples) noexcept {
	for (size_t i = 0; i < samples.size();) {
		const size_t n = std::min(samples.size() - i, m_partition - m_fill);
		for (size_t k = 0; k < n; ++k, ++i) {
			m_input[m_partition + m_fill + k] = samples[i];
			samples[i] = m_output[m_fill + k];
		}
		m_fill += n;
		// Les tranches 1… ne dépendent que d'entrées déjà connues : calculées au fil de l'eau.
		if (m_used > 1) {
			const size_t due = 1 + (m_used - 1) * m_fill / m_partition;
			if (due > m_done) {
				Accumulate(m_done, due);
				m_done = due;
			}
		}
		if (m_fill == m_partition)
			Turn();
	}
}

void Convolver::Clear() noexcept {
	std::ranges::fill(m_history, 0.f);
	std::ranges::fill(m_sum, 0.f);
	std::ranges::fill(m_input, 0.f);
	std::ranges::fill(m_output, 0.f);
	m_fill = 0;
	m_done = 1;
	m_changed = false;
}

// ── Suréchantillonnage ──────────────────────────────────────────────────────

namespace {
constexpr size_t kSide = 12;
/// Moitié des coefficients impairs d'un demi-bande (sinc fenêtré par Kaiser, β = 8), somme = 1/2.
const std::array<float, kSide> &HalfBandTaps() noexcept {
	static const std::array<float, kSide> kTable = [] {
		const auto bessel = [](double x) {
			double sum = 1.0, term = 1.0;
			for (int k = 1; k < 30; ++k) {
				term *= (x / (2.0 * k)) * (x / (2.0 * k));
				sum += term;
			}
			return sum;
		};
		std::array<double, kSide> raw{};
		double total = 0.0;
		for (size_t i = 0; i < kSide; ++i) {
			const double n = double(2 * i + 1), edge = double(2 * kSide);
			raw[i] = std::sin(std::numbers::pi * n / 2.0) / (std::numbers::pi * n) * bessel(8.0 * std::sqrt(1.0 - (n / edge) * (n / edge))) / bessel(8.0);
			total += 2.0 * raw[i];
		}
		std::array<float, kSide> out{};
		for (size_t i = 0; i < kSide; ++i)
			out[i] = float(raw[i] * 0.5 / total);
		return out;
	}();
	return kTable;
}
} // namespace

Oversampler::Oversampler(size_t stages) : m_stages(std::clamp<size_t>(stages, 1, 2)) {
	static_assert(kSide == kTaps);
	(void)HalfBandTaps(); // table calculée hors du thread audio
}

float Oversampler::HalfBand::Convolve(std::array<float, 2 * kTaps> &line, size_t &at, float x) noexcept {
	line[at] = x;
	at = (at + 1) % line.size();
	const std::array<float, kSide> &taps = HalfBandTaps();
	float sum = 0.f;
	for (size_t i = 0; i < kTaps; ++i) // symétrique : les deux voisins du centre d'abord
		sum += taps[i] * (line[(at + kTaps - 1 - i) % line.size()] + line[(at + kTaps + i) % line.size()]);
	return sum;
}

std::array<float, 2> Oversampler::HalfBand::Up(float x) noexcept {
	const float between = 2.f * Convolve(m_line, m_at, x);
	const float center = m_center[m_centerAt]; // la branche paire n'est qu'un retard
	m_center[m_centerAt] = x;
	m_centerAt = (m_centerAt + 1) % m_center.size();
	return {center, between};
}

float Oversampler::HalfBand::Down(const std::array<float, 2> &x) noexcept {
	const float side = Convolve(m_line, m_at, x[1]);
	m_center[m_centerAt] = x[0]; // écrit d'abord : un retard d'un échantillon de moins qu'à la montée
	m_centerAt = (m_centerAt + 1) % m_center.size();
	const float center = m_center[m_centerAt];
	return 0.5f * center + side;
}

void Oversampler::HalfBand::Clear() noexcept {
	m_line.fill(0.f);
	m_center.fill(0.f);
}

size_t Oversampler::Latency() const noexcept { return m_stages == 1 ? 2 * kTaps - 1 : 3 * kTaps - 1; }

void Oversampler::Clear() noexcept {
	for (HalfBand &h : m_up)
		h.Clear();
	for (HalfBand &h : m_down)
		h.Clear();
	m_align = 0.f;
}

} // namespace audio
