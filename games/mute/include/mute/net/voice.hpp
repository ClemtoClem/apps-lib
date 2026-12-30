#pragma once
/**
 * @file voice.hpp
 * @brief Chaîne voix de MUTE : découpage 48 kHz → trames 16 kHz (20 ms) encodées ADPCM,
 *        réception par émetteur avec jitter buffer + PLC, conversion inverse 16 → 48 kHz
 *        pour le mixeur spatialisé.
 *
 * Le traitement micro (gain, gate, VU) reste dans `audio::CaptureProcessor` ; cette classe
 * ne s'occupe que du transport (paquetage, gigue, perte, activité) et est testable sans SDL.
 */
#include <cstdint>
#include <map>
#include <span>
#include <vector>

#include <net/audio_transport.hpp>

namespace mute {

struct VoicePacketOut {
	std::vector<uint8_t> bytes;
	bool radio = false;
	bool active = false;
	float rmsDb = -120.f;
};

/// Émetteur : accumule du mono 48 kHz, sous-échantillonne en 16 kHz et produit des paquets.
class VoiceSender {
public:
	VoiceSender() = default;
	void Configure(int sampleRate = 48000, size_t frameSamples16k = net::audio::kDefaultFrameSamples, net::audio::VoiceCodec codec = net::audio::VoiceCodec::AdpcmIma);
	[[nodiscard]] int SampleRate() const noexcept { return m_sampleRate; }
	[[nodiscard]] size_t FrameSamples16k() const noexcept { return m_frameSamples; }
	void SetSender(uint16_t id) { m_packetizer.SetSender(id); }
	void Reset();

	/// Ajoute `mono` (déjà traité par le gate/gain, 48 kHz) ; renvoie 0 ou plusieurs paquets
	/// selon `talkActive` (push-to-talk / détection) et le mode radio.
	void Push(std::span<const float> mono, bool talkActive, bool radio, uint64_t nowMs, std::vector<VoicePacketOut> &out);
	/// Force l'envoi immédiat d'une trame de confort (silence) si demandé.
	void PushComfort(uint64_t nowMs, bool radio, std::vector<VoicePacketOut> &out);

private:
	int m_sampleRate = 48000;
	size_t m_downsample = 3;
	size_t m_frameSamples = net::audio::kDefaultFrameSamples;
	net::audio::VoicePacketizer m_packetizer;
	std::vector<float> m_decimated; // tampon 16 kHz en attente de trame complète
	float m_downAccum = 0.f;
	int m_downCount = 0;
	uint32_t m_outSeq = 0;
};

struct VoicePlayback {
	uint16_t senderId = 0;
	bool radio = false;
	bool concealed = false;
	float rmsDb = -120.f;
	std::vector<float> samples; // mono 48 kHz
};

/// Récepteur : un jitter buffer par émetteur, sortie cadencée à 20 ms en 48 kHz.
class VoiceReceiver {
public:
	explicit VoiceReceiver(size_t jitterPackets = 2) : m_jitterPackets(jitterPackets > 0 ? jitterPackets : 1) {}
	void Configure(size_t jitterPackets, size_t maxConcealFrames = 3);
	void Push(uint16_t senderId, std::span<const uint8_t> packet, uint64_t nowMs);
	/// Produit les trames à jouer depuis le dernier appel (réelles ou masquées par PLC).
	void Poll(uint64_t nowMs, std::vector<VoicePlayback> &out);
	void RemoveSender(uint16_t senderId);
	[[nodiscard]] bool IsActive(uint16_t senderId, uint64_t nowMs, float *lastRms = nullptr) const noexcept;
	[[nodiscard]] size_t SenderCount() const noexcept { return m_streams.size(); }
	void Reset();

private:
	struct Stream {
		net::audio::JitterBuffer jitter;
		uint64_t nextPlayMs = 0;
		uint64_t lastSpeechMs = 0;
		float lastRmsDb = -120.f;
		bool radio = false;
		bool started = false;
	};
	std::map<uint16_t, Stream> m_streams;
	size_t m_jitterPackets = 2;
	size_t m_maxConceal = 3;

	static void Upsample(const std::vector<float> &in16k, std::vector<float> &out48k);
};

} // namespace mute
