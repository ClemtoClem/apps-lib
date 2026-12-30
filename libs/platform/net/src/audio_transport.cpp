// Définitions de net/audio_transport.hpp
#include "net/audio_transport.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "protocol_bytes.hpp"

namespace net::audio {

namespace {

constexpr uint8_t kVoiceMagic0 = 'M', kVoiceMagic1 = 'V';
constexpr uint8_t kVoiceVersion = 1;
constexpr size_t kHeaderBytes = 2 + 1 + 1 + 1 + 2 + 4 + 8 + 2 + 2 + 2;

constexpr std::array<int8_t, 16> kIndexTable = {-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};
constexpr std::array<int16_t, 89> kStepTable = {
	7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55,
	60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
	337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411,
	1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
	5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500,
	20350, 22385, 24623, 27086, 29794, 32767};

float RmsDbOf(std::span<const int16_t> pcm) noexcept {
	if (pcm.empty())
		return -120.f;
	double sum = 0.0;
	for (int16_t s : pcm) {
		const double v = double(s) / 32768.0;
		sum += v * v;
	}
	const double rms = std::sqrt(sum / double(pcm.size()));
	if (rms < 1e-6)
		return -120.f;
	return float(std::clamp(20.0 * std::log10(rms), -120.0, 0.0));
}

// Encode un échantillon relativement à `predictor` / `index`, met à jour l'état (norme IMA).
uint8_t EncodeNibble(int16_t sample, int32_t &predictor, int &index) noexcept {
	const int step = kStepTable[size_t(index)];
	const int diff = int(sample) - predictor;
	uint8_t code = 0;
	if (diff < 0)
		code |= 8;
	int vpdiff = step >> 3;
	int delta = std::abs(diff);
	if (delta >= step) {
		code |= 4;
		delta -= step;
		vpdiff += step;
	}
	if (delta >= step >> 1) {
		code |= 2;
		delta -= step >> 1;
		vpdiff += step >> 1;
	}
	if (delta >= step >> 2) {
		code |= 1;
		vpdiff += step >> 2;
	}
	if (code & 8)
		predictor -= vpdiff;
	else
		predictor += vpdiff;
	predictor = std::clamp(predictor, -32768, 32767);
	index = std::clamp(index + int(kIndexTable[code & 0x0F]), 0, 88);
	return code;
}

int16_t DecodeNibble(uint8_t code, int32_t &predictor, int &index) noexcept {
	const int step = kStepTable[size_t(index)];
	int vpdiff = step >> 3;
	if (code & 1)
		vpdiff += step >> 2;
	if (code & 2)
		vpdiff += step >> 1;
	if (code & 4)
		vpdiff += step;
	if (code & 8)
		predictor -= vpdiff;
	else
		predictor += vpdiff;
	predictor = std::clamp(predictor, -32768, 32767);
	index = std::clamp(index + int(kIndexTable[code & 0x0F]), 0, 88);
	return int16_t(predictor);
}

} // namespace

// ── ADPCM ────────────────────────────────────────────────────────────────────

std::vector<uint8_t> EncodeAdpcm(std::span<const int16_t> pcm) {
	if (pcm.empty())
		return {};
	const int16_t initial = pcm[0];
	const size_t encodedSamples = pcm.size() - 1;
	// Index de pas initial choisi d'après la pente des premiers échantillons : sans cela,
	// l'échelle minimale (7) rend les premières millisecondes très bruitées.
	int index = 0;
	if (pcm.size() >= 2) {
		const int delta = std::abs(int(pcm[1]) - int(initial));
		while (index < 88 && int(kStepTable[size_t(index)]) * 2 < delta)
			++index;
	}
	std::vector<uint8_t> out;
	out.reserve(3 + (encodedSamples + 1) / 2);
	out.push_back(uint8_t(uint16_t(initial) & 0xFF));
	out.push_back(uint8_t(uint16_t(initial) >> 8));
	out.push_back(uint8_t(index));
	int32_t predictor = initial;
	for (size_t i = 0; i < encodedSamples; i += 2) {
		const uint8_t lo = EncodeNibble(pcm[i + 1], predictor, index);
		uint8_t hi = 0;
		if (i + 2 <= encodedSamples)
			hi = EncodeNibble(pcm[i + 2], predictor, index);
		out.push_back(uint8_t(lo | (hi << 4)));
	}
	return out;
}

std::vector<int16_t> DecodeAdpcm(std::span<const uint8_t> payload, size_t sampleCount) {
	if (sampleCount == 0 || payload.size() < 3)
		return {};
	const uint16_t raw = uint16_t(payload[0]) | uint16_t(uint16_t(payload[1]) << 8);
	int32_t predictor = int16_t(raw);
	int index = std::clamp(int(payload[2]), 0, 88);
	const size_t encodedSamples = sampleCount - 1;
	const size_t needed = 3 + (encodedSamples + 1) / 2;
	if (payload.size() < needed)
		return {};
	std::vector<int16_t> pcm;
	pcm.reserve(sampleCount);
	pcm.push_back(int16_t(predictor));
	size_t done = 0;
	for (size_t i = 3; i < needed && done < encodedSamples; ++i) {
		const uint8_t byte = payload[i];
		pcm.push_back(DecodeNibble(byte & 0x0F, predictor, index));
		++done;
		if (done < encodedSamples) {
			pcm.push_back(DecodeNibble(byte >> 4, predictor, index));
			++done;
		}
	}
	return pcm;
}

// ── Paquet vocal ─────────────────────────────────────────────────────────────

bool ValidateVoiceFrame(const VoiceFrame &frame) noexcept {
	if (frame.frameSamples > 4096)
		return false;
	if (!frame.Comfort() && frame.pcm.size() != frame.frameSamples)
		return false;
	return true;
}

std::vector<uint8_t> EncodeVoicePacket(const VoiceFrame &frame) {
	WriteBytes w;
	w.U8(kVoiceMagic0).U8(kVoiceMagic1).U8(kVoiceVersion).U8(uint8_t(frame.codec)).U8(frame.flags).U16(frame.senderId).U32(frame.sequence).U64(frame.timestampMs).U16(frame.frameSamples).I16(
		int16_t(std::clamp(std::lround(frame.rmsDb * 10.f), -1200L, 0L)));
	std::vector<uint8_t> payload;
	if (!frame.Comfort()) {
		if (frame.codec == VoiceCodec::AdpcmIma) {
			payload = EncodeAdpcm(frame.pcm);
		} else {
			payload.reserve(frame.pcm.size() * 2);
			for (int16_t s : frame.pcm) {
				payload.push_back(uint8_t(uint16_t(s) & 0xFF));
				payload.push_back(uint8_t(uint16_t(s) >> 8));
			}
		}
	}
	const size_t n = std::min(payload.size(), kMaxVoicePayload);
	w.U16(uint16_t(n)).Bytes(std::span<const uint8_t>(payload).first(n));
	return std::move(w.Data());
}

Option<VoiceFrame> DecodeVoicePacket(std::span<const uint8_t> bytes) {
	if (bytes.size() < kHeaderBytes || bytes[0] != kVoiceMagic0 || bytes[1] != kVoiceMagic1 || bytes[2] != kVoiceVersion)
		return NONE;
	ReadBytes r(bytes.subspan(3));
	const auto codec = r.U8();
	const auto flags = r.U8();
	const auto sender = r.U16();
	const auto seq = r.U32();
	const auto time = r.U64();
	const auto samples = r.U16();
	const auto rms = r.I16();
	const auto length = r.U16();
	if (!codec || !flags || !sender || !seq || !time || !samples || !rms || !length)
		return NONE;
	if (*codec > uint8_t(VoiceCodec::AdpcmIma) || *length > kMaxVoicePayload || r.Remaining() < *length)
		return NONE;
	VoiceFrame frame;
	frame.codec = VoiceCodec(*codec);
	frame.flags = *flags;
	frame.senderId = *sender;
	frame.sequence = *seq;
	frame.timestampMs = *time;
	frame.frameSamples = *samples;
	frame.rmsDb = float(*rms) / 10.f;
	const std::span<const uint8_t> payload = r.Bytes(*length);
	if (frame.Comfort()) {
		frame.pcm.assign(frame.frameSamples, 0);
		return Some(std::move(frame));
	}
	if (frame.codec == VoiceCodec::AdpcmIma) {
		frame.pcm = DecodeAdpcm(payload, frame.frameSamples);
		if (frame.pcm.size() != frame.frameSamples)
			return NONE;
	} else {
		if (payload.size() != size_t(frame.frameSamples) * 2)
			return NONE;
		frame.pcm.resize(frame.frameSamples);
		for (size_t i = 0; i < frame.frameSamples; ++i) {
			const uint16_t lo = payload[i * 2], hi = payload[i * 2 + 1];
			frame.pcm[i] = int16_t(uint16_t(lo | (hi << 8)));
		}
	}
	return Some(std::move(frame));
}

bool IsVoicePacket(std::span<const uint8_t> bytes) noexcept {
	return bytes.size() >= 3 && bytes[0] == kVoiceMagic0 && bytes[1] == kVoiceMagic1 && bytes[2] == kVoiceVersion;
}

// ── Paqueteur ────────────────────────────────────────────────────────────────

VoiceFrame VoicePacketizer::EncodeFrame(std::span<const float> samples, uint64_t timestampMs, bool radio) const {
	VoiceFrame frame;
	frame.senderId = m_sender;
	frame.sequence = m_sequence;
	frame.timestampMs = timestampMs;
	frame.codec = m_codec;
	frame.flags = uint8_t((radio ? uint8_t(kVoiceRadio) : uint8_t(0)) | uint8_t(kVoiceSpeech));
	frame.frameSamples = uint16_t(std::min(samples.size(), m_frameSamples));
	frame.pcm.resize(frame.frameSamples);
	for (size_t i = 0; i < frame.frameSamples; ++i) {
		const float v = std::clamp(samples[i], -1.f, 1.f);
		frame.pcm[i] = int16_t(std::lround(v * 32767.f));
	}
	frame.rmsDb = RmsDbOf(frame.pcm);
	return frame;
}

VoiceFrame VoicePacketizer::EncodeComfort(uint64_t timestampMs, float floorDb, bool radio) const {
	VoiceFrame frame;
	frame.senderId = m_sender;
	frame.sequence = m_sequence;
	frame.timestampMs = timestampMs;
	frame.codec = m_codec;
	frame.flags = uint8_t((radio ? uint8_t(kVoiceRadio) : uint8_t(0)) | uint8_t(kVoiceComfort));
	frame.frameSamples = uint16_t(m_frameSamples);
	frame.rmsDb = std::clamp(floorDb, -120.f, 0.f);
	frame.pcm.assign(m_frameSamples, 0);
	return frame;
}

std::vector<uint8_t> VoicePacketizer::Packetize(std::span<const float> samples, uint64_t timestampMs, bool radio) {
	const VoiceFrame frame = EncodeFrame(samples, timestampMs, radio);
	++m_sequence;
	return EncodeVoicePacket(frame);
}

std::vector<uint8_t> VoicePacketizer::PacketizeComfort(uint64_t timestampMs, float floorDb, bool radio) {
	const VoiceFrame frame = EncodeComfort(timestampMs, floorDb, radio);
	++m_sequence;
	return EncodeVoicePacket(frame);
}

// ── Jitter buffer ────────────────────────────────────────────────────────────

void JitterBuffer::Sanitize() noexcept {
	if (m_config.targetDelayPackets < 1)
		m_config.targetDelayPackets = 1;
	if (m_config.capacity < 4)
		m_config.capacity = 4;
	if (m_config.maxConcealFrames > 32)
		m_config.maxConcealFrames = 32;
	m_config.plcDecay = std::clamp(m_config.plcDecay, 0.f, 0.99f);
}

void JitterBuffer::Reset() {
	m_buffer.clear();
	m_started = false;
	m_nextSequence = 0;
	m_hasLast = false;
	m_last = {};
	m_concealCount = 0;
	m_hasPlayed = false;
	m_hasTransit = false;
	m_lastTransit = 0.0;
	m_stats = {};
}

JitterBuffer::InsertResult JitterBuffer::Push(const VoiceFrame &frame, uint64_t arrivalMs) {
	++m_stats.received;
	if (m_started && frame.sequence < m_nextSequence) {
		if ((m_hasPlayed && frame.sequence == m_lastPlayedSequence) || m_buffer.contains(frame.sequence))
			++m_stats.duplicates;
		else
			++m_stats.late;
		return m_buffer.contains(frame.sequence) || (m_hasPlayed && frame.sequence == m_lastPlayedSequence) ? InsertResult::Duplicate : InsertResult::Late;
	}
	if (m_buffer.contains(frame.sequence)) {
		++m_stats.duplicates;
		return InsertResult::Duplicate;
	}
	if (m_buffer.size() >= m_config.capacity) {
		++m_stats.overflow;
		return InsertResult::Overflow;
	}
	if (arrivalMs > 0 && frame.timestampMs > 0) {
		const double transit = double(arrivalMs) - double(frame.timestampMs);
		if (m_hasTransit) {
			const double d = std::abs(transit - m_lastTransit);
			m_stats.jitterMs += (d - m_stats.jitterMs) / 16.0;
		}
		m_lastTransit = transit;
		m_hasTransit = true;
	}
	m_buffer.emplace(frame.sequence, Entry{frame, arrivalMs});
	return InsertResult::Accepted;
}

JitterBuffer::Playout JitterBuffer::Conceal() {
	Playout out;
	if (!m_hasLast)
		return out;
	out.valid = true;
	out.concealed = true;
	out.sequence = m_nextSequence;
	out.timestampMs = m_last.timestampMs;
	out.senderId = m_last.senderId;
	out.flags = m_last.flags;
	out.rmsDb = m_last.rmsDb;
	out.samples.resize(m_last.pcm.size());
	const float gain = std::pow(m_config.plcDecay, float(m_concealCount));
	for (size_t i = 0; i < m_last.pcm.size(); ++i)
		out.samples[i] = float(m_last.pcm[i]) / 32768.f * gain;
	return out;
}

JitterBuffer::Playout JitterBuffer::Next() {
	Playout out;
	if (!m_started) {
		if (m_buffer.size() < m_config.targetDelayPackets)
			return out;
		m_started = true;
		m_nextSequence = m_buffer.begin()->first;
	}
	if (m_buffer.empty())
		return out;
	for (;;) {
		const auto it = m_buffer.find(m_nextSequence);
		if (it != m_buffer.end()) {
			const VoiceFrame &frame = it->second.frame;
			out.valid = true;
			out.concealed = false;
			out.sequence = frame.sequence;
			out.timestampMs = frame.timestampMs;
			out.senderId = frame.senderId;
			out.flags = frame.flags;
			out.rmsDb = frame.rmsDb;
			out.samples.resize(frame.pcm.size());
			for (size_t i = 0; i < frame.pcm.size(); ++i)
				out.samples[i] = float(frame.pcm[i]) / 32768.f;
			m_last = frame;
			m_hasLast = true;
			m_lastPlayedSequence = frame.sequence;
			m_hasPlayed = true;
			m_concealCount = 0;
			++m_stats.played;
			++m_nextSequence;
			m_buffer.erase(it);
			return out;
		}
		// Séquence attendue absente alors que des trames ultérieures sont déjà là.
		if (m_concealCount < m_config.maxConcealFrames && m_hasLast) {
			++m_concealCount;
			++m_stats.lost;
			++m_stats.concealed;
			out = Conceal();
			++m_nextSequence;
			// timestamp et séquence mis à jour pour la trame masquée.
			out.sequence = m_nextSequence - 1;
			return out;
		}
		// Trop de pertes consécutives : sauter à la trame disponible suivante.
		m_nextSequence = m_buffer.begin()->first;
		m_concealCount = 0;
	}
}

// ── Routage par proximité ────────────────────────────────────────────────────

void ProximityRouter::UpdatePeer(const VoicePeerState &peer) { m_peers[peer.id] = peer; }

void ProximityRouter::UpdatePosition(uint16_t id, const math::FVector3 &position) {
	if (auto it = m_peers.find(id); it != m_peers.end())
		it->second.position = position;
}

void ProximityRouter::RemovePeer(uint16_t id) { m_peers.erase(id); }

const VoicePeerState *ProximityRouter::Find(uint16_t id) const noexcept {
	const auto it = m_peers.find(id);
	return it == m_peers.end() ? nullptr : &it->second;
}

float ProximityRouter::Distance(uint16_t a, uint16_t b) const noexcept {
	const VoicePeerState *pa = Find(a);
	const VoicePeerState *pb = Find(b);
	if (!pa || !pb)
		return 0.f;
	return pa->position.Distance(pb->position);
}

std::vector<uint16_t> ProximityRouter::Route(uint16_t senderId, bool radio) const {
	std::vector<uint16_t> out;
	const VoicePeerState *sender = Find(senderId);
	for (const auto &[id, peer] : m_peers) {
		if (id == senderId)
			continue;
		if (radio) {
			out.push_back(id);
			continue;
		}
		if (!sender)
			continue;
		if (sender->position.Distance(peer.position) <= sender->hearRange)
			out.push_back(id);
	}
	std::sort(out.begin(), out.end());
	return out;
}

bool ProximityRouter::Audible(uint16_t senderId, uint16_t listenerId, bool radio) const {
	if (radio)
		return true;
	const VoicePeerState *sender = Find(senderId);
	const VoicePeerState *listener = Find(listenerId);
	if (!sender || !listener)
		return false;
	return sender->position.Distance(listener->position) <= sender->hearRange;
}

} // namespace net::audio
