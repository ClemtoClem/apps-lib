#pragma once
/**
 * @file meter.hpp
 * @brief Mesures de niveau stéréo lues sans verrou par l'interface : crête, RMS, écrêtage, et
 *        sonie LUFS simplifiée (pondération K, fenêtre de 400 ms, sans portes).
 */
#include <array>
#include <atomic>
#include <cstddef>

#include "audio/dsp.hpp"

namespace audio {

struct MeterReading {
	float peakLeft = 0.f, peakRight = 0.f; ///< crête avec retombée (≈ 20 dB/s), linéaire
	float rmsLeft = 0.f, rmsRight = 0.f;   ///< RMS (≈ 300 ms), linéaire
	bool clipped = false;				   ///< un échantillon a dépassé 0 dBFS depuis `ResetClip`
};

class StereoMeter {
public:
	explicit StereoMeter(float sampleRate = 48000.f) noexcept : m_rate(sampleRate) {}
	/// Thread audio.
	void Process(const float *left, const float *right, size_t n) noexcept;
	/// N'importe quel thread.
	[[nodiscard]] MeterReading Read() const noexcept;
	void ResetClip() noexcept { m_clipped.store(false, std::memory_order_relaxed); }

private:
	float m_rate;
	float m_peak[2]{}, m_square[2]{};
	std::atomic<float> m_outPeak[2]{}, m_outRms[2]{};
	std::atomic<bool> m_clipped{false};
};

/// Sonie momentanée (ITU-R BS.1770 sans portes) : pondération K puis moyenne quadratique sur 400 ms.
class LoudnessMeter {
public:
	explicit LoudnessMeter(float sampleRate = 48000.f) noexcept;
	void Process(const float *left, const float *right, size_t n) noexcept;
	/// LUFS, borné à −70 (silence).
	[[nodiscard]] float Lufs() const noexcept { return m_lufs.load(std::memory_order_relaxed); }

private:
	static constexpr size_t kSlots = 4; ///< quatre tranches de 100 ms
	std::array<BiQuad, 2> m_shelf, m_highpass;
	size_t m_slotLength, m_filled = 0, m_slot = 0;
	double m_sum = 0.0;
	std::array<double, kSlots> m_slots{};
	std::atomic<float> m_lufs{-70.f};
};

} // namespace audio
