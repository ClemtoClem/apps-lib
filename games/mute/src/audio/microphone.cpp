// Définitions de mute/audio/microphone.hpp
#include "mute/audio/microphone.hpp"

#include <array>

#include <sdl3/input/audio.hpp>

namespace mute {

namespace {
constexpr int kRate = 48000;
constexpr size_t kChunk = 480; ///< 10 ms : durée d'une décision du seuil

audio::CaptureConfig ConfigOf(const Settings &s) { return {.sampleRate = kRate, .gain = s.micGain, .gateThresholdDb = s.micGateDb}; }
} // namespace

Microphone::Microphone() = default;
Microphone::~Microphone() = default;

std::vector<std::string> Microphone::Devices() {
	std::vector<std::string> names;
	for (const sdl3::AudioDeviceInfo &d : sdl3::EnumerateRecordingDevices())
		names.emplace_back(d.name.View());
	return names;
}

bool Microphone::Open(const Settings &settings) {
	Close();
	m_error.clear();
	SDL_AudioDeviceID device = SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
	if (settings.microphoneDevice >= 0)
		if (const auto devices = sdl3::EnumerateRecordingDevices(); size_t(settings.microphoneDevice) < devices.size())
			device = devices[size_t(settings.microphoneDevice)].id;
	auto stream = sdl3::AudioStream::OpenRecording({sdl3::AudioFormat::F32, 1, kRate}, device);
	if (stream.IsError()) {
		m_error = std::string(stream.Error().GetData(), stream.Error().GetSize());
		return false;
	}
	m_stream = std::make_unique<sdl3::AudioStream>(std::move(stream.Value()));
	return m_stream->Resume();
}

void Microphone::Close() {
	m_stream.reset();
	m_capture.Reset();
	m_frame = {};
	m_heard.clear();
	m_speaking = false;
}

void Microphone::Poll(const Settings &settings, VoiceSender &sender, bool talk, bool radio, uint64_t nowMs, std::vector<VoicePacketOut> &packets) {
	m_heard.clear();
	if (!m_stream) {
		m_speaking = false;
		return;
	}
	m_capture.Configure(ConfigOf(settings));
	std::array<float, 1024> raw{};
	for (int bytes = 0; (bytes = m_stream->GetData(std::span<float>(raw))) > 0;)
		m_capture.PushMono(std::span<const float>(raw.data(), size_t(bytes) / sizeof(float)));
	std::array<float, kChunk> chunk{};
	while (m_capture.Available() >= kChunk) {
		const std::span<float> samples(chunk.data(), m_capture.Pop(chunk));
		m_frame = m_capture.ProcessMono(samples);
		m_speaking = talk && m_frame.voiceActive;
		sender.Push(samples, m_speaking, radio, nowMs, packets);
		m_heard.insert(m_heard.end(), samples.begin(), samples.end());
	}
	if (!talk)
		m_speaking = false;
}

} // namespace mute
