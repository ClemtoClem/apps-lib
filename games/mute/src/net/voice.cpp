// Définitions de mute/net/voice.cpp
#include "mute/net/voice.hpp"

#include <algorithm>
#include <cmath>

namespace mute {

void VoiceSender::Configure(int sampleRate, size_t frameSamples16k, net::audio::VoiceCodec codec) {
	m_sampleRate = sampleRate >= 16000 ? sampleRate : 48000;
	m_downsample = size_t(std::max(1, m_sampleRate / 16000));
	m_frameSamples = frameSamples16k > 0 ? frameSamples16k : net::audio::kDefaultFrameSamples;
	m_packetizer = net::audio::VoicePacketizer(m_packetizer.Sender(), codec, m_frameSamples);
	Reset();
}

void VoiceSender::Reset() {
	m_decimated.clear();
	m_downAccum = 0.f;
	m_downCount = 0;
	m_packetizer.Reset();
	m_outSeq = 0;
}

void VoiceSender::Push(std::span<const float> mono, bool talkActive, bool radio, uint64_t nowMs, std::vector<VoicePacketOut> &out) {
	if (!talkActive) {
		// Vide le reliquat de sous-échantillonnage pour ne pas coller le début de la phrase suivante.
		m_decimated.clear();
		m_downAccum = 0.f;
		m_downCount = 0;
		return;
	}
	for (float s : mono) {
		m_downAccum += s;
		++m_downCount;
		if (m_downCount >= int(m_downsample)) {
			m_decimated.push_back(m_downAccum / float(m_downCount));
			m_downAccum = 0.f;
			m_downCount = 0;
			if (m_decimated.size() == m_frameSamples) {
				VoicePacketOut p;
				p.radio = radio;
				p.bytes = m_packetizer.Packetize(m_decimated, nowMs, radio);
				const auto frame = net::audio::DecodeVoicePacket(p.bytes);
				p.rmsDb = frame ? frame->rmsDb : -120.f;
				p.active = true;
				out.push_back(std::move(p));
				m_decimated.clear();
				++m_outSeq;
			}
		}
	}
}

void VoiceSender::PushComfort(uint64_t nowMs, bool radio, std::vector<VoicePacketOut> &out) {
	VoicePacketOut p;
	p.radio = radio;
	p.active = false;
	p.rmsDb = -90.f;
	p.bytes = m_packetizer.PacketizeComfort(nowMs, -90.f, radio);
	out.push_back(std::move(p));
}

void VoiceReceiver::Configure(size_t jitterPackets, size_t maxConcealFrames) {
	m_jitterPackets = std::max<size_t>(1, jitterPackets);
	m_maxConceal = maxConcealFrames;
	for (auto &[id, stream] : m_streams) {
		net::audio::JitterConfig cfg;
		cfg.targetDelayPackets = m_jitterPackets;
		cfg.maxConcealFrames = m_maxConceal;
		stream.jitter.Configure(cfg);
	}
}

void VoiceReceiver::Push(uint16_t senderId, std::span<const uint8_t> packet, uint64_t nowMs) {
	const auto frame = net::audio::DecodeVoicePacket(packet);
	if (!frame)
		return;
	Stream &stream = m_streams[senderId];
	if (!stream.started) {
		net::audio::JitterConfig cfg;
		cfg.targetDelayPackets = m_jitterPackets;
		cfg.maxConcealFrames = m_maxConceal;
		stream.jitter.Configure(cfg);
		stream.started = true;
	}
	stream.jitter.Push(*frame, nowMs);
	stream.radio = frame->Radio();
	if (!frame->Comfort() && frame->rmsDb > -60.f) {
		stream.lastSpeechMs = nowMs;
		stream.lastRmsDb = frame->rmsDb;
	} else if (frame->Comfort()) {
		stream.lastRmsDb = -120.f;
	}
}

void VoiceReceiver::Upsample(const std::vector<float> &in16k, std::vector<float> &out48k) {
	const size_t n = in16k.size();
	out48k.resize(n * 3);
	for (size_t i = 0; i < n; ++i) {
		const float a = in16k[i];
		const float b = i + 1 < n ? in16k[i + 1] : a;
		out48k[i * 3] = a;
		out48k[i * 3 + 1] = a + (b - a) * (1.f / 3.f);
		out48k[i * 3 + 2] = a + (b - a) * (2.f / 3.f);
	}
}

void VoiceReceiver::Poll(uint64_t nowMs, std::vector<VoicePlayback> &out) {
	for (auto &[senderId, stream] : m_streams) {
		if (!stream.started)
			continue;
		if (stream.nextPlayMs == 0)
			stream.nextPlayMs = nowMs;
		// Si l'on prend du retard (pause, premier paquet), on recale la cadence.
		if (nowMs > stream.nextPlayMs + 200)
			stream.nextPlayMs = nowMs;
		int guard = 0;
		while (nowMs >= stream.nextPlayMs && guard++ < 4) {
			stream.nextPlayMs += 20;
			auto play = stream.jitter.Next();
			if (!play.valid)
				break;
			const bool speech = (play.flags & net::audio::kVoiceComfort) == 0 && !play.concealed;
			if (!speech && (play.flags & net::audio::kVoiceComfort) != 0)
				continue; // trame de confort : silence
			VoicePlayback vp;
			vp.senderId = senderId;
			vp.radio = (play.flags & net::audio::kVoiceRadio) != 0;
			vp.concealed = play.concealed;
			vp.rmsDb = play.rmsDb;
			Upsample(play.samples, vp.samples);
			out.push_back(std::move(vp));
		}
	}
}

void VoiceReceiver::RemoveSender(uint16_t senderId) { m_streams.erase(senderId); }

bool VoiceReceiver::IsActive(uint16_t senderId, uint64_t nowMs, float *lastRms) const noexcept {
	const auto it = m_streams.find(senderId);
	if (it == m_streams.end())
		return false;
	const Stream &s = it->second;
	if (lastRms)
		*lastRms = s.lastRmsDb;
	return s.lastSpeechMs != 0 && nowMs <= s.lastSpeechMs + 220;
}

void VoiceReceiver::Reset() { m_streams.clear(); }

} // namespace mute
