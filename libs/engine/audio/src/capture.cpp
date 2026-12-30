// Définitions de audio/capture.hpp
#include "audio/capture.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "audio/dsp.hpp"

namespace audio {

namespace {
constexpr float kFloorDb = -120.f;

float ClampDbFloor(float amplitude) { return amplitude > 1e-6f ? ToDb(amplitude, kFloorDb) : kFloorDb; }
} // namespace

bool GateShouldOpen(float blockRmsDb, float thresholdDb, bool wasOpen, float hysteresisDb) noexcept {
	const float closeThreshold = thresholdDb - std::max(0.f, hysteresisDb);
	return wasOpen ? blockRmsDb >= closeThreshold : blockRmsDb >= thresholdDb;
}

CaptureProcessor::CaptureProcessor(CaptureConfig config, size_t ringCapacity) : m_config(config) {
	size_t capacity = 1024;
	while (capacity < ringCapacity)
		capacity <<= 1;
	m_ring.assign(capacity, 0.f);
	m_mask = capacity - 1;
	Configure(config);
	Reset();
}

void CaptureProcessor::Configure(const CaptureConfig &config) noexcept {
	m_config = config;
	m_config.gain = std::clamp(m_config.gain, 0.f, 8.f);
	m_config.gateThresholdDb = std::clamp(m_config.gateThresholdDb, -90.f, 0.f);
	m_config.gateHysteresisDb = std::clamp(m_config.gateHysteresisDb, 0.f, 24.f);
	m_config.gateAttackSeconds = std::clamp(m_config.gateAttackSeconds, 0.0005f, 0.5f);
	m_config.gateReleaseSeconds = std::clamp(m_config.gateReleaseSeconds, 0.001f, 2.f);
	m_config.limiterThreshold = std::clamp(m_config.limiterThreshold, 0.05f, 1.f);
	m_config.highPassHz = std::clamp(m_config.highPassHz, 0.f, 400.f);
	m_config.sampleRate = std::clamp(m_config.sampleRate, 8000, 192000);
	if (m_config.highPassHz > 0.f) {
		const float rc = 1.f / (2.f * std::numbers::pi_v<float> * m_config.highPassHz);
		const float dt = 1.f / float(m_config.sampleRate);
		m_hpCoeff = rc / (rc + dt);
	} else {
		m_hpCoeff = 0.f;
	}
}

void CaptureProcessor::PushInterleaved(std::span<const float> interleaved, int channels) noexcept {
	if (channels <= 0 || interleaved.empty())
		return;
	const size_t ch = size_t(channels);
	const size_t frames = interleaved.size() / ch;
	size_t head = m_head.load(std::memory_order_relaxed);
	const size_t tail = m_tail.load(std::memory_order_acquire);
	const size_t capacity = m_ring.size();
	size_t dropped = 0;
	for (size_t i = 0; i < frames; ++i) {
		if (head - tail >= capacity) {
			dropped += frames - i;
			break;
		}
		float sum = 0.f;
		const float *frame = interleaved.data() + i * ch;
		for (size_t c = 0; c < ch; ++c)
			sum += frame[c];
		m_ring[head & m_mask] = sum / float(ch);
		++head;
	}
	m_head.store(head, std::memory_order_release);
	if (dropped > 0)
		m_dropped.fetch_add(dropped, std::memory_order_relaxed);
}

void CaptureProcessor::PushMono(std::span<const float> monos) noexcept {
	size_t head = m_head.load(std::memory_order_relaxed);
	const size_t tail = m_tail.load(std::memory_order_acquire);
	const size_t capacity = m_ring.size();
	size_t dropped = 0;
	for (size_t i = 0; i < monos.size(); ++i) {
		if (head - tail >= capacity) {
			dropped = monos.size() - i;
			break;
		}
		m_ring[head & m_mask] = monos[i];
		++head;
	}
	m_head.store(head, std::memory_order_release);
	if (dropped > 0)
		m_dropped.fetch_add(dropped, std::memory_order_relaxed);
}

size_t CaptureProcessor::Pop(std::span<float> out) noexcept {
	size_t tail = m_tail.load(std::memory_order_relaxed);
	const size_t head = m_head.load(std::memory_order_acquire);
	const size_t available = head - tail;
	const size_t n = std::min(out.size(), available);
	for (size_t i = 0; i < n; ++i)
		out[i] = m_ring[(tail + i) & m_mask];
	tail += n;
	m_tail.store(tail, std::memory_order_release);
	return n;
}

size_t CaptureProcessor::Available() const noexcept {
	return m_head.load(std::memory_order_acquire) - m_tail.load(std::memory_order_acquire);
}

CaptureFrame CaptureProcessor::ProcessMono(std::span<float> io) noexcept {
	CaptureFrame frame;
	frame.samples = io.size();
	if (io.empty()) {
		frame.gateGain = m_gateGain;
		frame.voiceActive = m_gateOpen && m_gateGain > 0.01f;
		m_outGate.store(m_gateGain, std::memory_order_relaxed);
		return frame;
	}
	// 1) gain, passe-haut, mesure d'entrée.
	double sumIn = 0.0;
	float peakIn = 0.f;
	const float a = m_hpCoeff;
	for (float &s : io) {
		float x = s * m_config.gain;
		if (a > 0.f) {
			const float y = a * (m_hpPrevOut + x - m_hpPrevIn);
			m_hpPrevIn = x;
			m_hpPrevOut = y;
			x = y;
		}
		s = x;
		sumIn += double(x) * double(x);
		peakIn = std::max(peakIn, std::abs(x));
	}
	const float rmsIn = float(std::sqrt(sumIn / double(io.size())));
	frame.rmsDb = ClampDbFloor(rmsIn);
	frame.peakDb = ClampDbFloor(peakIn);

	// 2) gate à hystérésis, lissé par blocs (attaque / relâchement).
	const bool open = GateShouldOpen(frame.rmsDb, m_config.gateThresholdDb, m_gateOpen, m_config.gateHysteresisDb);
	m_gateOpen = open;
	m_gateOpenFlag.store(open, std::memory_order_relaxed);
	const float blockSeconds = float(io.size()) / float(m_config.sampleRate);
	const float tau = open ? m_config.gateAttackSeconds : m_config.gateReleaseSeconds;
	const float target = open ? 1.f : 0.f;
	const float k = tau > 0.f ? 1.f - std::exp(-blockSeconds / tau) : 1.f;
	m_gateGain += (target - m_gateGain) * k;
	if (std::abs(m_gateGain - target) < 1e-4f)
		m_gateGain = target;
	frame.gateGain = m_gateGain;
	frame.voiceActive = open && m_gateGain > 0.01f;

	// 3) application du gate et limiteur doux.
	double sumOut = 0.0;
	bool clipped = false;
	const float limit = m_config.limiterThreshold;
	for (float &s : io) {
		float x = s * m_gateGain;
		if (std::abs(x) > limit) {
			clipped = true;
			x = std::tanh(x / limit) * limit;
		}
		s = x;
		sumOut += double(x) * double(x);
	}
	frame.outputDb = ClampDbFloor(float(std::sqrt(sumOut / double(io.size()))));
	m_processed.fetch_add(io.size(), std::memory_order_relaxed);
	m_rmsDb.store(frame.rmsDb, std::memory_order_relaxed);
	m_peakDb.store(frame.peakDb, std::memory_order_relaxed);
	m_outputDb.store(frame.outputDb, std::memory_order_relaxed);
	m_outGate.store(m_gateGain, std::memory_order_relaxed);
	if (clipped)
		m_clip.store(true, std::memory_order_relaxed);
	return frame;
}

size_t CaptureProcessor::Read(std::span<float> out, CaptureFrame *frame) noexcept {
	const size_t got = Pop(out);
	const CaptureFrame result = ProcessMono(out.first(got));
	if (frame)
		*frame = result;
	return got;
}

CaptureMetrics CaptureProcessor::Metrics() const noexcept {
	CaptureMetrics m;
	m.rmsDb = m_rmsDb.load(std::memory_order_relaxed);
	m.peakDb = m_peakDb.load(std::memory_order_relaxed);
	m.outputDb = m_outputDb.load(std::memory_order_relaxed);
	m.gateGain = m_outGate.load(std::memory_order_relaxed);
	m.processedSamples = m_processed.load(std::memory_order_relaxed);
	m.droppedSamples = m_dropped.load(std::memory_order_relaxed);
	m.gateOpen = m_gateOpenFlag.load(std::memory_order_relaxed);
	m.clip = m_clip.load(std::memory_order_relaxed);
	return m;
}

void CaptureProcessor::ResetDsp() noexcept {
	m_gateGain = 0.f;
	m_gateOpen = false;
	m_gateOpenFlag.store(false, std::memory_order_relaxed);
	m_env = 0.f;
	m_hpPrevIn = m_hpPrevOut = 0.f;
}

void CaptureProcessor::Reset() noexcept {
	m_head.store(0, std::memory_order_relaxed);
	m_tail.store(0, std::memory_order_relaxed);
	m_dropped.store(0, std::memory_order_relaxed);
	m_processed.store(0, std::memory_order_relaxed);
	ResetDsp();
	m_rmsDb.store(-120.f, std::memory_order_relaxed);
	m_peakDb.store(-120.f, std::memory_order_relaxed);
	m_outputDb.store(-120.f, std::memory_order_relaxed);
	m_outGate.store(0.f, std::memory_order_relaxed);
	m_clip.store(false, std::memory_order_relaxed);
}

} // namespace audio
