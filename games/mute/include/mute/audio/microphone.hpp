#pragma once
/**
 * @file microphone.hpp
 * @brief Micro du joueur : ouverture, gain, seuil, vumètre, et découpe en paquets de voix.
 *
 * Dans MUTE la voix compte deux fois : l'escouade l'entend, et les créatures aussi. `Level()` est
 * donc transmis à la simulation autant qu'au vumètre.
 */
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include <audio/capture.hpp>

#include "mute/core/types.hpp"
#include "mute/net/voice.hpp"

namespace sdl3 {
class AudioStream;
}

namespace mute {

class Microphone {
public:
	Microphone();
	~Microphone();
	Microphone(const Microphone &) = delete;
	Microphone &operator=(const Microphone &) = delete;

	/// Ouvre le périphérique choisi dans les réglages. Faux : message dans `Error()`.
	bool Open(const Settings &settings);
	void Close();
	[[nodiscard]] bool IsOpen() const noexcept { return m_stream != nullptr; }
	[[nodiscard]] const std::string &Error() const noexcept { return m_error; }
	/// Périphériques d'enregistrement, dans l'ordre de `Settings::microphoneDevice`.
	[[nodiscard]] static std::vector<std::string> Devices();

	/// Lit ce qui est arrivé depuis l'image précédente. `talk` : touche tenue ou micro ouvert.
	/// Les paquets prêts pour le réseau vont dans `packets`.
	void Poll(const Settings &settings, VoiceSender &sender, bool talk, bool radio, uint64_t nowMs, std::vector<VoicePacketOut> &packets);
	/// Son traité pendant le dernier `Poll` (retour casque).
	[[nodiscard]] std::span<const float> Heard() const noexcept { return m_heard; }
	/// Le seuil est franchi et l'on parle.
	[[nodiscard]] bool Speaking() const noexcept { return m_speaking; }
	/// Le seuil est franchi, que l'on transmette ou non (réglages).
	[[nodiscard]] bool GateOpen() const noexcept { return m_frame.voiceActive; }
	[[nodiscard]] float LevelDb() const noexcept { return m_frame.rmsDb; }
	[[nodiscard]] float PeakDb() const noexcept { return m_frame.peakDb; }

private:
	std::unique_ptr<sdl3::AudioStream> m_stream;
	audio::CaptureProcessor m_capture;
	audio::CaptureFrame m_frame;
	std::vector<float> m_heard;
	std::string m_error;
	bool m_speaking = false;
};

} // namespace mute
