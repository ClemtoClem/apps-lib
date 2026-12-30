#include "audio/meter.hpp"

#include <algorithm>
#include <cmath>

namespace audio {

void StereoMeter::Process(const float *left, const float *right, size_t n) noexcept {
	if (n == 0)
		return;
	const float *in[2] = {left, right};
	const float seconds = float(n) / m_rate;
	const float fall = std::pow(10.f, -seconds), smooth = 1.f - std::exp(-seconds / 0.3f); // −20 dB/s ; 300 ms
	for (size_t ch = 0; ch < 2; ++ch) {
		float peak = 0.f, sum = 0.f;
		for (size_t i = 0; i < n; ++i) {
			peak = std::max(peak, std::abs(in[ch][i]));
			sum += in[ch][i] * in[ch][i];
		}
		m_peak[ch] = std::max(peak, m_peak[ch] * fall);
		if (m_peak[ch] < 1e-6f)
			m_peak[ch] = 0.f;
		m_square[ch] += (sum / float(n) - m_square[ch]) * smooth;
		if (m_square[ch] < 1e-12f)
			m_square[ch] = 0.f;
		m_outPeak[ch].store(m_peak[ch], std::memory_order_relaxed);
		m_outRms[ch].store(std::sqrt(m_square[ch]), std::memory_order_relaxed);
		if (peak > 1.f)
			m_clipped.store(true, std::memory_order_relaxed);
	}
}

MeterReading StereoMeter::Read() const noexcept {
	return {m_outPeak[0].load(std::memory_order_relaxed), m_outPeak[1].load(std::memory_order_relaxed), m_outRms[0].load(std::memory_order_relaxed),
			m_outRms[1].load(std::memory_order_relaxed), m_clipped.load(std::memory_order_relaxed)};
}

LoudnessMeter::LoudnessMeter(float sampleRate) noexcept : m_slotLength(std::max<size_t>(1, size_t(sampleRate * 0.1f))) {
	for (size_t ch = 0; ch < 2; ++ch) {
		m_shelf[ch].Design(BiQuadKind::HighShelf, sampleRate, 1681.97f, 0.7072f, 4.f); // effet de la tête
		m_highpass[ch].Design(BiQuadKind::HighPass, sampleRate, 38.13f, 0.5003f);	   // courbe RLB
	}
}

void LoudnessMeter::Process(const float *left, const float *right, size_t n) noexcept {
	for (size_t i = 0; i < n; ++i) {
		const float l = m_highpass[0].Step(m_shelf[0].Step(left[i])), r = m_highpass[1].Step(m_shelf[1].Step(right[i]));
		m_sum += double(l) * double(l) + double(r) * double(r);
		if (++m_filled < m_slotLength)
			continue;
		m_slots[m_slot] = m_sum / double(m_slotLength);
		m_slot = (m_slot + 1) % kSlots;
		m_sum = 0.0;
		m_filled = 0;
		double mean = 0.0;
		for (const double s : m_slots)
			mean += s;
		mean /= double(kSlots);
		m_lufs.store(mean > 1e-9 ? float(std::max(-70.0, -0.691 + 10.0 * std::log10(mean))) : -70.f, std::memory_order_relaxed);
	}
}

} // namespace audio
