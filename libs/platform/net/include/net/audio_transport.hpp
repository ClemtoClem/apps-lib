#pragma once
/**
 * @file audio_transport.hpp
 * @brief Transport de voix sur le réseau : trames horodatées, séquence, émetteur, niveau RMS,
 *        encodage ADPCM IMA 4 bits (ou PCM 16), jitter buffer avec réordonnancement, rejet
 *        des doublons/retards, masquage de perte (PLC) et routage serveur par proximité.
 *
 * Format d'une trame vocale (`VoiceFrame`) —
 *   magie « MV » (2), version (1), codec (1), flags (1 : bit0 radio, bit1 confort),
 *   senderId (2), sequence (4), timestampMs (8), frameSamples (2), rmsDb×10 (2, i16),
 *   payloadLength (2), payload (ADPCM : prédicteur i16 + index u8 + quartets, ou PCM16).
 *
 * Le jitter buffer est une machine à états pure : `Push` insère, `Next` produit la trame
 * suivante dans l'ordre (réelle ou synthétisée par PLC quand une séquence manque alors que
 * des trames ultérieures sont déjà arrivées). Toutes les tailles sont en échantillons.
 */
#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include <core/core.hpp>
#include <math/math.hpp>

namespace net::audio {

inline constexpr size_t kMaxVoicePayload = 1200;
inline constexpr size_t kDefaultFrameSamples = 320; ///< 20 ms à 16 kHz

enum class VoiceCodec : uint8_t { Pcm16 = 0, AdpcmIma = 1 };

enum VoiceFlags : uint8_t {
	kVoiceRadio = 1u << 0,
	kVoiceComfort = 1u << 1,
	kVoiceSpeech = 1u << 2,
};

struct VoiceFrame {
	uint16_t senderId = 0;
	uint32_t sequence = 0;
	uint64_t timestampMs = 0;
	uint16_t frameSamples = 0;
	VoiceCodec codec = VoiceCodec::AdpcmIma;
	uint8_t flags = 0;
	float rmsDb = -120.f;
	std::vector<int16_t> pcm;

	[[nodiscard]] bool Radio() const noexcept { return (flags & kVoiceRadio) != 0; }
	[[nodiscard]] bool Comfort() const noexcept { return (flags & kVoiceComfort) != 0; }
};

// ── ADPCM IMA (bloc autonome) ────────────────────────────────────────────────

/// Encode `pcm` en un bloc ADPCM autonome : prédicteur initial (i16), index (u8), quartets.
[[nodiscard]] std::vector<uint8_t> EncodeAdpcm(std::span<const int16_t> pcm);
/// Décode un bloc produit par `EncodeAdpcm` ; rend un vecteur vide si tronqué/invalide.
[[nodiscard]] std::vector<int16_t> DecodeAdpcm(std::span<const uint8_t> payload, size_t sampleCount);

// ── Paquet vocal ─────────────────────────────────────────────────────────────

/// Encode une trame vocale en octets prêts pour UDP.
[[nodiscard]] std::vector<uint8_t> EncodeVoicePacket(const VoiceFrame &frame);
/// Décode et valide une trame vocale ; NONE si magie/version/taille invalide.
[[nodiscard]] Option<VoiceFrame> DecodeVoicePacket(std::span<const uint8_t> bytes);
/// Vrai si `bytes` ressemble à une trame vocale (magie/version) sans la décoder entièrement.
[[nodiscard]] bool IsVoicePacket(std::span<const uint8_t> bytes) noexcept;

/// Vérifie qu'une trame décodée est cohérente (tailles, codec).
[[nodiscard]] bool ValidateVoiceFrame(const VoiceFrame &frame) noexcept;

// ── Paqueteur (côté émetteur) ────────────────────────────────────────────────

/// Découpe un flux mono flottant (16 kHz, 20 ms par trame) en trames vocales ADPCM.
class VoicePacketizer {
public:
	explicit VoicePacketizer(uint16_t senderId = 0, VoiceCodec codec = VoiceCodec::AdpcmIma, size_t frameSamples = kDefaultFrameSamples)
		: m_sender(senderId), m_codec(codec), m_frameSamples(frameSamples) {}

	void SetSender(uint16_t id) noexcept { m_sender = id; }
	[[nodiscard]] uint16_t Sender() const noexcept { return m_sender; }
	void SetCodec(VoiceCodec codec) noexcept { m_codec = codec; }
	[[nodiscard]] VoiceCodec Codec() const noexcept { return m_codec; }
	void SetFrameSamples(size_t samples) noexcept { m_frameSamples = samples > 0 ? samples : kDefaultFrameSamples; }
	[[nodiscard]] size_t FrameSamples() const noexcept { return m_frameSamples; }
	void Reset() noexcept { m_sequence = 0; }

	/// Encode un bloc de `frameSamples` échantillons flottants (−1 … 1) et avance la séquence.
	[[nodiscard]] VoiceFrame EncodeFrame(std::span<const float> samples, uint64_t timestampMs, bool radio = false) const;
	/// Trame de confort (silence) pour maintenir la continuité de séquence.
	[[nodiscard]] VoiceFrame EncodeComfort(uint64_t timestampMs, float floorDb = -90.f, bool radio = false) const;
	/// Encode puis sérialise en une trame réseau ; `sequence` est incrémentée.
	[[nodiscard]] std::vector<uint8_t> Packetize(std::span<const float> samples, uint64_t timestampMs, bool radio = false);
	/// Trame de confort sérialisée ; `sequence` est incrémentée.
	[[nodiscard]] std::vector<uint8_t> PacketizeComfort(uint64_t timestampMs, float floorDb = -90.f, bool radio = false);
	/// Force le prochain numéro de séquence (resynchronisation).
	void SetNextSequence(uint32_t sequence) noexcept { m_sequence = sequence; }
	[[nodiscard]] uint32_t NextSequence() const noexcept { return m_sequence; }

private:
	uint16_t m_sender;
	VoiceCodec m_codec;
	size_t m_frameSamples;
	uint32_t m_sequence = 0;
};

// ── Jitter buffer + PLC ──────────────────────────────────────────────────────

struct JitterConfig {
	/// Nombre de trames à accumuler avant de commencer la lecture (≥ 1).
	size_t targetDelayPackets = 2;
	/// Capacité maximale de trames en attente.
	size_t capacity = 64;
	/// Nombre maximal de trames synthétisées consécutivement (PLC) avant de sauter au paquet suivant.
	size_t maxConcealFrames = 3;
	/// Décroissance d'amplitude par trame masquée.
	float plcDecay = 0.7f;
};

struct JitterStats {
	uint64_t received = 0;
	uint64_t duplicates = 0;
	uint64_t late = 0;
	uint64_t overflow = 0;
	uint64_t lost = 0;
	uint64_t concealed = 0;
	uint64_t played = 0;
	double jitterMs = 0.0;
};

class JitterBuffer {
public:
	enum class InsertResult : uint8_t { Accepted, Duplicate, Late, Overflow };

	struct Playout {
		bool valid = false;
		bool concealed = false;
		uint32_t sequence = 0;
		uint64_t timestampMs = 0;
		uint16_t senderId = 0;
		uint8_t flags = 0;
		float rmsDb = -120.f;
		std::vector<float> samples; ///< échantillons mono −1 … 1
	};

	explicit JitterBuffer(JitterConfig config = {}) : m_config(config) { Sanitize(); }

	void Configure(const JitterConfig &config) {
		m_config = config;
		Sanitize();
	}
	[[nodiscard]] const JitterConfig &Config() const noexcept { return m_config; }

	/// Insère une trame décodée. `arrivalMs` (optionnel, > 0) sert à estimer la gigue.
	InsertResult Push(const VoiceFrame &frame, uint64_t arrivalMs = 0);
	/// Produit la prochaine trame à jouer (réelle, PLC, ou invalide si silence).
	Playout Next();
	/// Nombre de trames réellement en attente.
	[[nodiscard]] size_t Buffered() const noexcept { return m_buffer.size(); }
	[[nodiscard]] bool Started() const noexcept { return m_started; }
	[[nodiscard]] uint32_t NextSequence() const noexcept { return m_nextSequence; }
	[[nodiscard]] const JitterStats &Stats() const noexcept { return m_stats; }
	void Reset();

private:
	struct Entry {
		VoiceFrame frame;
		uint64_t arrivalMs = 0;
	};
	void Sanitize() noexcept;
	[[nodiscard]] Playout Conceal();

	JitterConfig m_config;
	std::map<uint32_t, Entry> m_buffer;
	bool m_started = false;
	uint32_t m_nextSequence = 0;
	bool m_hasLast = false;
	VoiceFrame m_last;
	size_t m_concealCount = 0;
	uint64_t m_lastPlayedSequence = 0;
	bool m_hasPlayed = false;
	bool m_hasTransit = false;
	double m_lastTransit = 0.0;
	JitterStats m_stats;
};

// ── Routage serveur par proximité ────────────────────────────────────────────

struct VoicePeerState {
	uint16_t id = 0;
	math::FVector3 position{};
	float hearRange = 16.f; ///< portée de la voix de ce pair (m)
	bool radio = false;		///< parle actuellement sur le canal radio
};

class ProximityRouter {
public:
	void UpdatePeer(const VoicePeerState &peer);
	void UpdatePosition(uint16_t id, const math::FVector3 &position);
	void RemovePeer(uint16_t id);
	void Clear() noexcept { m_peers.clear(); }
	[[nodiscard]] bool HasPeer(uint16_t id) const noexcept { return m_peers.contains(id); }
	[[nodiscard]] const VoicePeerState *Find(uint16_t id) const noexcept;

	/// Destinataires d'une trame émise par `senderId` : tous les pairs (sauf l'émetteur) si
	/// radio, sinon ceux à portée de voix de l'émetteur (distance ≤ hearRange de l'émetteur).
	[[nodiscard]] std::vector<uint16_t> Route(uint16_t senderId, bool radio) const;
	/// Vrai si `listenerId` entend `senderId` pour une trame de proximité (toujours vrai en radio).
	[[nodiscard]] bool Audible(uint16_t senderId, uint16_t listenerId, bool radio) const;
	[[nodiscard]] float Distance(uint16_t a, uint16_t b) const noexcept;

private:
	std::unordered_map<uint16_t, VoicePeerState> m_peers;
};

} // namespace net::audio
