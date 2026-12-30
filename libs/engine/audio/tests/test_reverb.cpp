#include <cpp-maker/test.hpp>

#include <cmath>
#include <cstdint>
#include <vector>

#include <audio/reverb.hpp>

using audio::Reverb;

TEST(Reverb, ImpulseDecays) {
	Reverb reverb(48000.f);
	reverb.SetMix(0.5f);
	reverb.SetRoomSize(0.5f);
	reverb.SetDamping(0.5f);
	std::vector<float> buf(96000, 0.f); // 2 secondes
	buf[0] = 1.f;						 // impulsion
	reverb.Process(buf.data(), buf.size());
	// Queue de réverbération non nulle après l'impulsion.
	float tail = 0.f;
	for (size_t i = 100; i < buf.size(); ++i)
		tail += std::fabs(buf[i]);
	CHECK(tail > 0.01f);
	// Décroissance : la fin est bien plus faible que les premiers échos (~1215 échantillons).
	float early = 0.f, late = 0.f;
	for (size_t i = 1200; i < 4000; ++i)
		early = std::max(early, std::fabs(buf[i]));
	for (size_t i = buf.size() - 1000; i < buf.size(); ++i)
		late = std::max(late, std::fabs(buf[i]));
	CHECK(late < early);
	CHECK(late < 0.01f);
}

TEST(Reverb, DryMixPassesThrough) {
	Reverb reverb(48000.f);
	reverb.SetMix(0.f);
	std::vector<float> buf(1000, 0.5f);
	const std::vector<float> orig = buf;
	reverb.Process(buf.data(), buf.size());
	for (size_t i = 0; i < buf.size(); ++i)
		CHECK_NEAR(buf[i], orig[i], 1e-6f); // sec : signal inchangé
}

TEST(Reverb, ResetClearsTail) {
	Reverb reverb(48000.f);
	reverb.SetMix(1.f);
	std::vector<float> buf(1000, 1.f);
	reverb.Process(buf.data(), buf.size()); // charge les lignes de retard
	reverb.Reset();
	std::vector<float> silence(1000, 0.f);
	reverb.Process(silence.data(), silence.size());
	for (float s : silence)
		CHECK_NEAR(s, 0.f, 1e-6f); // après Reset, rien ne sort
}

TEST(Reverb, WetGainPredictsTheTailLevel) {
	// Bruit blanc : le niveau mesuré suit le gain annoncé, à 1,5 dB près, de la cabine au hall.
	for (const float size : {0.f, 0.5f, 0.9f})
		for (const float damping : {0.2f, 0.5f, 0.8f}) {
			Reverb reverb(48000.f);
			reverb.SetMix(1.f);
			reverb.SetRoomSize(size);
			reverb.SetDamping(damping);
			uint32_t seed = 1;
			std::vector<float> buf(48000 * 4);
			for (float &v : buf) {
				seed = seed * 1664525u + 1013904223u;
				v = float(seed >> 8) / float(1u << 23) - 1.f;
			}
			double in = 0.0, out = 0.0;
			for (size_t i = buf.size() / 2; i < buf.size(); ++i)
				in += double(buf[i]) * double(buf[i]);
			reverb.Process(buf.data(), buf.size());
			for (size_t i = buf.size() / 2; i < buf.size(); ++i)
				out += double(buf[i]) * double(buf[i]);
			const float decibels = 20.f * std::log10(float(std::sqrt(out / in)) / reverb.WetGain());
			CHECK(std::abs(decibels) < 1.5f);
		}
}

TEST(Reverb, RoomSizeGivesTheDecayTime) {
	for (const float seconds : {0.7f, 1.4f, 3.f}) {
		Reverb reverb(48000.f);
		reverb.SetMix(1.f);
		reverb.SetDamping(0.f);
		reverb.SetRoomSize(Reverb::RoomSizeFor(seconds));
		std::vector<float> buf(size_t(48000.f * (seconds + 0.3f)), 0.f);
		buf[0] = 1.f;
		reverb.Process(buf.data(), buf.size());
		const auto level = [&](float at) {
			double sum = 0.0;
			for (size_t i = size_t(at * 48000.f), n = 0; n < 4800; ++n, ++i)
				sum += double(buf[i]) * double(buf[i]);
			return 10.0 * std::log10(sum);
		};
		CHECK_NEAR(float(level(0.1f) - level(0.1f + seconds)), 60.f, 6.f);
	}
	CHECK(Reverb::RoomSizeFor(0.1f) == 0.f);
}
