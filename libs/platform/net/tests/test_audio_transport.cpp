// Tests du transport audio réseau : ADPCM, paquets vocaux, jitter buffer, PLC et routage.
#include <cpp-maker/test.hpp>

#include <cmath>
#include <algorithm>
#include <vector>

#include <net/audio_transport.hpp>

using namespace net::audio;

namespace {

std::vector<float> Tone(size_t n, float freq = 440.f, float rate = 16000.f, float amp = 0.4f) {
	std::vector<float> out(n);
	for (size_t i = 0; i < n; ++i)
		out[i] = amp * std::sin(6.2831853f * freq * float(i) / rate);
	return out;
}

VoiceFrame MakeFrame(uint16_t sender, uint32_t seq, uint16_t samples = 320, float value = 0.25f) {
	VoiceFrame f;
	f.senderId = sender;
	f.sequence = seq;
	f.timestampMs = 1000 + uint64_t(seq) * 20;
	f.frameSamples = samples;
	f.codec = VoiceCodec::AdpcmIma;
	f.flags = kVoiceSpeech;
	f.pcm.assign(samples, int16_t(value * 32767.f));
	f.rmsDb = -12.f;
	return f;
}

} // namespace

TEST(VoiceTransport, AdpcmRoundTrip) {
	const std::vector<float> tone = Tone(320, 440.f);
	std::vector<int16_t> pcm(tone.size());
	for (size_t i = 0; i < tone.size(); ++i)
		pcm[i] = int16_t(std::lround(tone[i] * 32767.f));
	const std::vector<uint8_t> encoded = EncodeAdpcm(pcm);
	CHECK_EQ(encoded.size(), size_t(3 + 160)); // 3 octets d'en-tête + 319 quartets → 160 octets
	const std::vector<int16_t> decoded = DecodeAdpcm(encoded, pcm.size());
	ASSERT_EQ(decoded.size(), pcm.size());
	double signal = 0.0, noise = 0.0;
	for (size_t i = 0; i < pcm.size(); ++i) {
		const double s = double(pcm[i]) / 32768.0;
		const double e = s - double(decoded[i]) / 32768.0;
		signal += s * s;
		noise += e * e;
	}
	const double snr = 10.0 * std::log10(signal / std::max(noise, 1e-12));
	CHECK(snr > 18.0); // ADPCM 4 bits : rapport signal/bruit confortable pour la voix
	CHECK(DecodeAdpcm(std::span(encoded).first(10), pcm.size()).empty()); // tronqué
	CHECK(EncodeAdpcm({}).empty());
	// Constante : le décodeur suit la valeur sans dérive notable.
	std::vector<int16_t> flat(160, 12000);
	const auto decFlat = DecodeAdpcm(EncodeAdpcm(flat), flat.size());
	CHECK(std::abs(int(decFlat.back()) - 12000) < 800);
}

TEST(VoiceTransport, PacketEncodeDecodeAndValidation) {
	VoicePacketizer packetizer(7, VoiceCodec::AdpcmIma, 320);
	const auto tone = Tone(320);
	const std::vector<uint8_t> packet = packetizer.Packetize(tone, 4200, true);
	CHECK_EQ(packetizer.NextSequence(), uint32_t(1));
	CHECK(IsVoicePacket(packet));
	const auto frame = DecodeVoicePacket(packet);
	ASSERT_TRUE(frame.IsSome());
	CHECK_EQ(frame->senderId, uint16_t(7));
	CHECK_EQ(frame->sequence, uint32_t(0));
	CHECK_EQ(frame->timestampMs, uint64_t(4200));
	CHECK(frame->Radio());
	CHECK(!frame->Comfort());
	CHECK_EQ(frame->pcm.size(), size_t(320));
	CHECK(frame->rmsDb < 0.f && frame->rmsDb > -30.f);
	const auto second = packetizer.Packetize(tone, 4220, false);
	const auto f2 = DecodeVoicePacket(second);
	ASSERT_TRUE(f2.IsSome());
	CHECK_EQ(f2->sequence, uint32_t(1));
	CHECK(!f2->Radio());

	// Confort : silence, drapeau dédié.
	const std::vector<uint8_t> comfort = packetizer.PacketizeComfort(4240, -95.f, false);
	const auto fc = DecodeVoicePacket(comfort);
	ASSERT_TRUE(fc.IsSome());
	CHECK(fc->Comfort());
	CHECK_EQ(fc->pcm.size(), size_t(320));
	for (int16_t s : fc->pcm)
		CHECK_EQ(s, int16_t(0));
	CHECK(fc->rmsDb <= -90.f);

	// PCM16 brut.
	VoicePacketizer raw(3, VoiceCodec::Pcm16, 64);
	const auto pcmPacket = raw.Packetize(Tone(64, 220.f), 99, false);
	const auto fp = DecodeVoicePacket(pcmPacket);
	ASSERT_TRUE(fp.IsSome());
	CHECK_EQ(fp->pcm.size(), size_t(64));
	CHECK(fp->rmsDb < 0.f);

	// Invalide : mauvaise magie, tronqué, drapeau de taille incohérente.
	auto bad = packet;
	bad[0] = 'X';
	CHECK(DecodeVoicePacket(bad).IsNone());
	CHECK(!IsVoicePacket(bad));
	CHECK(DecodeVoicePacket(std::span(packet).first(packet.size() - 5)).IsNone());
	CHECK(DecodeVoicePacket({}).IsNone());
	VoiceFrame invalid = MakeFrame(1, 0, 320);
	invalid.pcm.resize(10);
	CHECK(!ValidateVoiceFrame(invalid));
}

TEST(VoiceTransport, JitterBufferReordersAndConcealsLoss) {
	JitterConfig cfg;
	cfg.targetDelayPackets = 2;
	cfg.maxConcealFrames = 2;
	cfg.plcDecay = 0.5f;
	JitterBuffer jb(cfg);

	// Arrivée désordonnée : 2, 1, 4, 5 (3 manquant).
	const auto pushFrame = [&](uint32_t seq, int16_t sample = 4000) {
		VoiceFrame f = MakeFrame(2, seq, 4);
		for (int16_t &s : f.pcm)
			s = sample;
		return jb.Push(f, 1000 + seq * 20 + (seq == 1 ? 15 : 2));
	};
	CHECK(pushFrame(2) == JitterBuffer::InsertResult::Accepted);
	CHECK(!jb.Started());
	CHECK(pushFrame(1) == JitterBuffer::InsertResult::Accepted);
	CHECK(pushFrame(4) == JitterBuffer::InsertResult::Accepted);
	CHECK(pushFrame(5) == JitterBuffer::InsertResult::Accepted);

	// Doublon (dans le tampon) et retard (déjà joué).
	CHECK(pushFrame(4) == JitterBuffer::InsertResult::Duplicate);
	auto p = jb.Next();
	ASSERT_TRUE(p.valid);
	CHECK(!p.concealed);
	CHECK_EQ(p.sequence, uint32_t(1));
	CHECK(jb.Started());
	CHECK(p.samples.size() == 4 && std::abs(p.samples[0] - 4000.f / 32768.f) < 1e-4f);
	CHECK(pushFrame(1) == JitterBuffer::InsertResult::Duplicate); // déjà joué
	CHECK(pushFrame(0) == JitterBuffer::InsertResult::Late);      // jamais joué, arrive trop tard
	p = jb.Next();
	CHECK(p.valid && !p.concealed);
	CHECK_EQ(p.sequence, uint32_t(2));
	// Séquence 3 perdue : PLC d'après la trame 2, amplitude atténuée.
	p = jb.Next();
	ASSERT_TRUE(p.valid);
	CHECK(p.concealed);
	CHECK_EQ(p.sequence, uint32_t(3));
	CHECK_NEAR(p.samples[0], 4000.f / 32768.f * 0.5f, 1e-4f);
	// Puis 4 et 5 réelles.
	p = jb.Next();
	CHECK(p.valid && !p.concealed);
	CHECK_EQ(p.sequence, uint32_t(4));
	p = jb.Next();
	CHECK(p.valid && !p.concealed);
	CHECK_EQ(p.sequence, uint32_t(5));
	// Tampon vide : plus rien.
	CHECK(!jb.Next().valid);
	const JitterStats &st = jb.Stats();
	CHECK_EQ(st.played, uint64_t(4));
	CHECK_EQ(st.concealed, uint64_t(1));
	CHECK_EQ(st.lost, uint64_t(1));
	CHECK_EQ(st.duplicates, uint64_t(2)); // trame 4 en double + trame 1 déjà jouée
	CHECK_EQ(st.late, uint64_t(1));
	CHECK(st.jitterMs >= 0.0);

	// Trop de pertes consécutives : saut à la trame suivante après maxConcealFrames.
	jb.Reset();
	CHECK(!jb.Started());
	CHECK(jb.Push(MakeFrame(1, 10, 4)) == JitterBuffer::InsertResult::Accepted);
	CHECK(jb.Push(MakeFrame(1, 20, 4)) == JitterBuffer::InsertResult::Accepted); // 11..19 manquantes
	p = jb.Next();
	CHECK(p.valid && p.sequence == 10);
	p = jb.Next(); // 11 masquée
	CHECK(p.valid && p.concealed && p.sequence == 11);
	p = jb.Next(); // 12 masquée
	CHECK(p.valid && p.concealed && p.sequence == 12);
	p = jb.Next(); // saute à 20
	ASSERT_TRUE(p.valid);
	CHECK(!p.concealed);
	CHECK_EQ(p.sequence, uint32_t(20));

	// Débordement de capacité.
	jb.Reset();
	JitterConfig small;
	small.capacity = 4;
	small.targetDelayPackets = 1;
	jb.Configure(small);
	for (uint32_t s = 0; s < 4; ++s)
		CHECK(jb.Push(MakeFrame(1, s, 4)) == JitterBuffer::InsertResult::Accepted);
	CHECK(jb.Push(MakeFrame(1, 4, 4)) == JitterBuffer::InsertResult::Overflow);
	CHECK_EQ(jb.Stats().overflow, uint64_t(1));
	CHECK_EQ(jb.Buffered(), size_t(4));
}

TEST(VoiceTransport, ProximityRouter) {
	ProximityRouter router;
	router.UpdatePeer({.id = 1, .position = {0.f, 0.f, 0.f}, .hearRange = 10.f});
	router.UpdatePeer({.id = 2, .position = {3.f, 0.f, 0.f}, .hearRange = 10.f});
	router.UpdatePeer({.id = 3, .position = {25.f, 0.f, 0.f}, .hearRange = 10.f});
	router.UpdatePeer({.id = 4, .position = {-4.f, 0.f, 0.f}, .hearRange = 2.f});

	auto near = router.Route(1, false);
	CHECK_EQ(near.size(), size_t(2));
	CHECK(std::find(near.begin(), near.end(), 2) != near.end());
	CHECK(std::find(near.begin(), near.end(), 4) != near.end());
	CHECK(std::find(near.begin(), near.end(), 3) == near.end());
	CHECK(router.Audible(1, 2, false));
	CHECK(!router.Audible(1, 3, false));
	CHECK(router.Audible(1, 3, true)); // radio : tout le monde
	auto radio = router.Route(3, true);
	CHECK_EQ(radio.size(), size_t(3));
	CHECK(router.Route(3, false).empty()); // personne à portée de 3
	router.UpdatePosition(3, {1.f, 0.f, 0.f});
	CHECK(router.Audible(1, 3, false));
	CHECK_NEAR(router.Distance(1, 3), 1.f, 1e-5f);
	router.RemovePeer(3);
	CHECK(!router.HasPeer(3));
	CHECK_EQ(router.Route(1, true).size(), size_t(2));
}
