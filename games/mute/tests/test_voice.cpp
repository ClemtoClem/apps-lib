// Tests de la chaîne voix de MUTE : sous-échantillonnage 48→16 kHz, paquetage, gigue et PLC.
#include <cpp-maker/test.hpp>

#include <cmath>
#include <vector>

#include "mute/net/voice.hpp"

using namespace mute;

namespace {
std::vector<float> Tone48k(size_t n, float freq = 300.f) {
	std::vector<float> v(n);
	for (size_t i = 0; i < n; ++i)
		v[i] = 0.35f * std::sin(6.2831853f * freq * float(i) / 48000.f);
	return v;
}
} // namespace

TEST(Voice, SenderReceiverLoopbackWithLoss) {
	VoiceSender sender;
	sender.Configure(48000, 320, net::audio::VoiceCodec::AdpcmIma);
	sender.SetSender(2);
	VoiceReceiver receiver(2); // délai cible : 2 trames
	std::vector<VoicePacketOut> packets;
	uint64_t now = 1000;
	const std::vector<float> tone = Tone48k(960); // 20 ms à 48 kHz
	for (int block = 0; block < 6; ++block) {
		sender.Push(tone, true, false, now, packets);
		now += 20;
	}
	CHECK_EQ(packets.size(), size_t(6));
	for (const auto &p : packets) {
		CHECK(!p.bytes.empty());
		CHECK(p.active);
		CHECK(p.rmsDb < 0.f && p.rmsDb > -30.f);
	}
	// Silence : rien n'est émis.
	const size_t before = packets.size();
	sender.Push(tone, false, false, now, packets);
	CHECK_EQ(packets.size(), before);

	// Insère dans le désordre et perd la trame 2.
	uint64_t t = 2000;
	receiver.Push(2, packets[1].bytes, t + 4);
	receiver.Push(2, packets[0].bytes, t + 1);
	receiver.Push(2, packets[3].bytes, t + 8);
	receiver.Push(2, packets[4].bytes, t + 9);
	receiver.Push(2, packets[5].bytes, t + 10);
	CHECK_EQ(receiver.SenderCount(), size_t(1));
	CHECK(receiver.IsActive(2, t + 20));
	float rms = 0.f;
	CHECK(receiver.IsActive(2, t + 20, &rms));
	CHECK(rms < 0.f && rms > -30.f);

	std::vector<VoicePlayback> play;
	for (int i = 0; i < 8; ++i) {
		receiver.Poll(t + uint64_t(i) * 20, play);
		t += 20;
	}
	// 5 trames reçues + 1 masquée (séquence 2 perdue) = 6 trames jouées.
	CHECK(play.size() >= 6);
	int real = 0, concealed = 0;
	for (const auto &p : play) {
		CHECK_EQ(p.senderId, uint16_t(2));
		CHECK_EQ(p.samples.size(), size_t(960)); // 320 × 3
		if (p.concealed)
			++concealed;
		else
			++real;
	}
	CHECK_EQ(real, 5);
	CHECK_EQ(concealed, 1);
	double peak = 0.0;
	for (float s : play[0].samples)
		peak = std::max(peak, double(std::abs(s)));
	CHECK(peak > 0.05);
	// La trame masquée est atténuée par rapport aux trames réelles.
	double peakPlc = 0.0;
	for (const auto &p : play)
		if (p.concealed)
			for (float s : p.samples)
				peakPlc = std::max(peakPlc, double(std::abs(s)));
	CHECK(peakPlc > 0.0);
	CHECK(peakPlc <= peak + 1e-4);

	// Activité retombe après 220 ms sans parole ; émetteur retiré.
	CHECK(!receiver.IsActive(2, t + 500));
	receiver.RemoveSender(2);
	CHECK_EQ(receiver.SenderCount(), size_t(0));
	// Paquet corrompu ignoré.
	receiver.Push(3, std::vector<uint8_t>{1, 2, 3}, t);
	CHECK_EQ(receiver.SenderCount(), size_t(0));
}

TEST(Voice, RadioFlagAndComfort) {
	VoiceSender sender;
	sender.Configure();
	sender.SetSender(4);
	std::vector<VoicePacketOut> packets;
	sender.Push(Tone48k(960), true, true, 100, packets);
	ASSERT_EQ(packets.size(), size_t(1));
	CHECK(packets[0].radio);
	sender.PushComfort(120, false, packets);
	ASSERT_EQ(packets.size(), size_t(2));
	CHECK(!packets[1].active);
	VoiceReceiver receiver(1);
	receiver.Push(4, packets[0].bytes, 100);
	receiver.Push(4, packets[1].bytes, 120);
	// La trame radio est marquée radio ; la trame de confort met l'activité à -120 dB.
	std::vector<VoicePlayback> play;
	receiver.Poll(120, play);
	receiver.Poll(140, play);
	bool sawRadio = false;
	for (const auto &p : play)
		sawRadio |= p.radio;
	CHECK(sawRadio);
}
