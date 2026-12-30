// test_soundfont.cpp — Banques SF2 : aller-retour, règles de la norme, fichiers abîmés, lecture.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

#include "audio/engine.hpp"
#include "audio/instrument.hpp"
#include "audio/soundfont.hpp"

namespace {

using namespace audio;
constexpr float kRate = 48000.f;

/// Sinus dont la boucle compte un nombre entier de périodes ; écrit exactement en 16 bits.
SoundRecording Tone(const char *name, float hz, uint8_t root, size_t frames = 4410, float level = 0.5f) {
	SoundRecording r{.name = name, .sampleRate = 44100.f, .rootKey = root, .data = {}};
	const double period = 44100.0 / double(hz);
	r.data.resize(frames);
	for (size_t i = 0; i < frames; ++i)
		r.data[i] = std::round(level * 32767.f * float(std::sin(2.0 * std::numbers::pi * double(i) / period))) / 32768.f;
	r.loopStart = uint32_t(std::lround(period * 4.0));
	r.loopEnd = uint32_t(std::lround(period * std::floor(double(frames - 8) / period)));
	return r;
}

/// Région neutre : passe par le lecteur, seul à connaître les valeurs par défaut.
SoundProgram Simple(std::vector<SoundRecording> recordings) {
	SoundProgram p{.name = "Essai", .font = "Banque d'essai", .bank = 0, .program = 5, .regions = {}, .recordings = std::move(recordings)};
	SoundRegion r;
	const auto set = [&](SfGen g, int v) { r.generators[size_t(g)] = int16_t(v); };
	set(SfGen::FilterCutoff, 13500);
	set(SfGen::ScaleTuning, 100);
	for (const SfGen g : {SfGen::KeyNumber, SfGen::Velocity, SfGen::RootKey})
		set(g, -1);
	for (const SfGen g : {SfGen::ModLfoDelay, SfGen::VibLfoDelay, SfGen::ModEnvDelay, SfGen::ModEnvAttack, SfGen::ModEnvHold, SfGen::ModEnvDecay, SfGen::ModEnvRelease, SfGen::VolEnvDelay,
						  SfGen::VolEnvAttack, SfGen::VolEnvHold, SfGen::VolEnvDecay, SfGen::VolEnvRelease})
		set(g, -12000);
	set(SfGen::SampleModes, 1);
	r.modulators = {{0x0502, 48, 960, 0, 0}, {0x0081, 6, 50, 0, 0}, {0x058B, 48, 960, 0, 0}};
	for (size_t i = 0; i < p.recordings.size(); ++i) {
		r.recording = uint32_t(i);
		p.regions.push_back(r);
	}
	return p;
}
int16_t &Gen(SoundRegion &r, SfGen g) { return r.generators[size_t(g)]; }

struct Played {
	std::vector<float> left, right;
	std::unique_ptr<Instrument> instrument;
	[[nodiscard]] float Rms(size_t from, size_t count) const {
		double sum = 0.0;
		for (size_t i = from; i < from + count; ++i)
			sum += double(left[i]) * double(left[i]) + double(right[i]) * double(right[i]);
		return float(std::sqrt(sum / double(2 * count)));
	}
	/// Fréquence par passages à zéro montants, à partir de `from`.
	[[nodiscard]] float Hz(size_t from) const {
		double first = -1.0, last = 0.0;
		int count = 0;
		for (size_t i = from + 1; i < left.size(); ++i)
			if (left[i - 1] < 0.f && left[i] >= 0.f) {
				last = double(i) - double(left[i]) / double(left[i] - left[i - 1]);
				if (first < 0.0)
					first = last;
				else
					++count;
			}
		return count > 0 ? float(double(count) * double(kRate) / (last - first)) : 0.f;
	}
};

Played Play(const SoundProgram &program, std::vector<std::pair<size_t, NoteEvent>> notes, size_t frames, std::vector<std::pair<const char *, float>> params = {}) {
	Played out;
	out.left.resize(frames);
	out.right.resize(frames);
	out.instrument = MakeInstrument(InstrumentKind::SoundFont, kRate, MakeProgramSound(std::make_shared<const SoundProgram>(program)));
	for (const auto &[id, value] : params)
		CHECK(out.instrument->Params().Set(id, value));
	for (size_t i = 0; i + kBlockFrames <= frames; i += kBlockFrames) {
		std::vector<NoteEvent> events;
		for (auto [at, e] : notes)
			if (at >= i && at < i + kBlockFrames) {
				e.frame = uint32_t(at - i);
				events.push_back(e);
			}
		out.instrument->Process(events, out.left.data() + i, out.right.data() + i, kBlockFrames);
	}
	return out;
}
NoteEvent On(int key, float velocity = 1.f, uint32_t id = 1) { return {.type = NoteEvent::Type::On, .key = uint8_t(key), .id = id, .velocity = velocity}; }
NoteEvent Off(uint32_t id = 1) { return {.type = NoteEvent::Type::Off, .id = id}; }

} // namespace

TEST(SoundFont, RoundTripIsExact) {
	SoundProgram p = Simple({Tone("la", 440.f, 69), Tone("grave", 110.f, 45, 6000)});
	p.name = p.recordings[1].name = "Vingt lettres pile !";
	p.regions[0].keyLow = 58;
	p.regions[1].keyHigh = 57;
	p.regions[1].velocityLow = 40;
	Gen(p.regions[0], SfGen::Pan) = -250;
	Gen(p.regions[1], SfGen::VolEnvRelease) = 1200;
	Gen(p.regions[1], SfGen::StartOffset) = 12;
	p.regions[1].modulators[0].amount = 480; // remplace le lien implicite
	p.regions[1].modulators.push_back({0x0102, uint16_t(SfGen::FilterCutoff), -2400, 0, 0});
	auto font = SoundFont::Open(EncodeSoundFont(p));
	REQUIRE(bool(font));
	CHECK_EQ(font->Title(), p.font);
	REQUIRE(font->Presets().size() == 1);
	CHECK_EQ(font->Presets()[0].program, 5);
	CHECK_EQ(font->Find(0, 5), size_t(0));
	CHECK_EQ(font->Find(1, 5), size_t(1));
	const auto back = font->Load(0);
	REQUIRE(bool(back));
	CHECK(**back == p);
	CHECK(!bool(font->Load(1)));
	// 24 bits : une valeur qui ne tient pas sur 16 fait écrire le complément.
	p.recordings[0].data[10] = 1.f / 8388608.f;
	auto wide = SoundFont::Open(EncodeSoundFont(p));
	REQUIRE(bool(wide));
	const auto fine = wide->Load(0);
	REQUIRE(bool(fine));
	CHECK(**fine == p);
}

TEST(SoundFont, ManyRegionsStayWithinTheFormat) {
	SoundProgram p = Simple({Tone("la", 440.f, 69, 600)});
	SoundRegion r = p.regions.front();
	p.regions.clear();
	for (int i = 0; i < 6000; ++i) { // vingt générateurs communs à toutes : la zone globale les porte
		r.keyLow = r.keyHigh = uint8_t(i % 128);
		for (const SfGen g : {SfGen::VolEnvRelease, SfGen::VolEnvDecay, SfGen::VolEnvHold, SfGen::Attenuation, SfGen::FilterCutoff, SfGen::FilterQ, SfGen::ReverbSend, SfGen::ChorusSend, SfGen::ModEnvToFilter})
			Gen(r, g) = 800;
		Gen(r, SfGen::Pan) = int16_t(i % 7);
		p.regions.push_back(r);
	}
	Gen(p.regions.front(), SfGen::FilterCutoff) = 13500; // une région au défaut quand la zone globale ne l'est pas
	Gen(p.regions.front(), SfGen::Attenuation) = 0;
	for (SoundRegion &x : p.regions)
		Gen(x, SfGen::FilterCutoff) = std::max<int16_t>(Gen(x, SfGen::FilterCutoff), 1500);
	auto font = SoundFont::Open(EncodeSoundFont(p));
	REQUIRE(bool(font));
	const auto back = font->Load(0);
	REQUIRE(bool(back));
	CHECK(**back == p);
}

TEST(SoundFont, PlaysInTuneAndLoops) {
	const SoundProgram p = Simple({Tone("la", 441.f, 69)}); // 0,1 s d'enregistrement, tenu une seconde
	for (const int key : {57, 69, 81}) {
		const Played s = Play(p, {{0, On(key)}}, 48000);
		CHECK_NEAR(1200.f * std::log2(s.Hz(4800) / (441.f * std::exp2(float(key - 69) / 12.f))), 0.f, 1.5f);
		CHECK_NEAR(s.Rms(40000, 4800), s.Rms(2400, 4800), 0.002f);
	}
	CHECK_NEAR(1200.f * std::log2(Play(p, {{0, On(69)}}, 48000, {{"tune", 0.5f}}).Hz(4800) / 441.f), 50.f, 1.5f);
	CHECK_NEAR(1200.f * std::log2(Play(p, {{0, On(69)}}, 48000, {{"transpose", 7.f}}).Hz(4800) / 441.f), 700.f, 1.5f);
}

TEST(SoundFont, SampleModesAndRelease) {
	SoundProgram p = Simple({Tone("la", 441.f, 69)});
	Gen(p.regions[0], SfGen::SampleModes) = 0;
	Played s = Play(p, {{0, On(69)}}, 9600);
	CHECK(s.Rms(1000, 1000) > 0.05f);
	CHECK_EQ(s.Rms(6000, 1000), 0.f); // fini avec l'enregistrement
	CHECK_EQ(s.instrument->ActiveVoices(), size_t(0));
	Gen(p.regions[0], SfGen::SampleModes) = 1;
	Gen(p.regions[0], SfGen::VolEnvRelease) = 0; // 96 dB en une seconde
	s = Play(p, {{0, On(69)}, {4800, Off()}}, 48000);
	const float drop = 20.f * std::log10(s.Rms(4800 + 12000, 480) / s.Rms(4800 + 2400, 480));
	CHECK_NEAR(drop, -19.2f, 0.5f); // 0,2 s plus tard
	s = Play(p, {{0, On(69)}, {4800, Off()}}, 48000, {{"release_scale", 0.5f}});
	CHECK_NEAR(20.f * std::log10(s.Rms(4800 + 12000, 480) / s.Rms(4800 + 2400, 480)), -38.4f, 1.f);
}

TEST(SoundFont, VelocityZonesPanAndExclusiveClass) {
	SoundProgram p = Simple({Tone("doux", 441.f, 69), Tone("fort", 882.f, 69)});
	p.regions[0].velocityHigh = 63;
	p.regions[1].velocityLow = 64;
	Gen(p.regions[0], SfGen::Pan) = -500;
	Gen(p.regions[1], SfGen::Pan) = 500;
	CHECK_NEAR(Play(p, {{0, On(69, 0.4f)}}, 9600).Hz(960), 441.f, 1.f);
	const Played loud = Play(p, {{0, On(69, 1.f)}}, 9600);
	float left = 0.f, right = 0.f;
	for (size_t i = 0; i < loud.left.size(); ++i) {
		left = std::max(left, std::fabs(loud.left[i]));
		right = std::max(right, std::fabs(loud.right[i]));
	}
	CHECK(left < 1e-4f && right > 0.2f);
	// Vélocité 64 : 40·log10(64/127) = −11,9 dB.
	SoundProgram one = Simple({Tone("la", 441.f, 69)});
	const float full = Play(one, {{0, On(69, 1.f)}}, 9600).Rms(2400, 4800), half = Play(one, {{0, On(69, 64.f / 127.f)}}, 9600).Rms(2400, 4800);
	CHECK_NEAR(20.f * std::log10(half / full), -11.9f, 0.1f);
	// Atténuation négative, relue d'un fichier : −100 cB × 0,4 = +4 dB, sans dépasser la réserve.
	const auto boosted = [&](int attenuation, float velocity) {
		Gen(one.regions[0], SfGen::Attenuation) = int16_t(attenuation);
		const auto read = SoundFont::Open(EncodeSoundFont(one))->Load(0);
		return 20.f * std::log10(Play(**read, {{0, On(69, velocity)}}, 9600).Rms(2400, 4800) / (velocity < 1.f ? half : full));
	};
	CHECK_NEAR(boosted(-100, 64.f / 127.f), 4.f, 0.1f);
	CHECK_NEAR(boosted(-1000, 1.f), 4.15f, 0.1f);
	// Même classe : la seconde note coupe la première ; deux régions d'une même note cohabitent.
	SoundProgram hats = Simple({Tone("a", 441.f, 69), Tone("b", 882.f, 69)});
	for (SoundRegion &r : hats.regions)
		Gen(r, SfGen::ExclusiveClass) = 1;
	const Played cut = Play(hats, {{0, On(69)}, {4800, On(76, 1.f, 2)}}, 14400);
	CHECK_EQ(cut.instrument->ActiveVoices(), size_t(2));
}

TEST(SoundFont, PitchBendMovesAHeldNote) {
	const SoundProgram p = Simple({Tone("la", 441.f, 69)});
	CHECK_NEAR(1200.f * std::log2(Play(p, {{0, On(69)}}, 48000, {{"pitch_bend", 2.f}}).Hz(4800) / 441.f), 200.f, 1.5f);
	Played s = Play(p, {{0, On(69)}}, 9600);
	REQUIRE(s.instrument->Params().Set("pitch_bend", -12.f));
	s.left.assign(48000, 0.f);
	s.right.assign(48000, 0.f);
	for (size_t i = 0; i + kBlockFrames <= s.left.size(); i += kBlockFrames)
		s.instrument->Process({}, s.left.data() + i, s.right.data() + i, kBlockFrames);
	CHECK_NEAR(1200.f * std::log2(s.Hz(4800) / 441.f), -1200.f, 1.5f);
}

TEST(SoundFont, ReverbAndChorusFollowTheBankSends) {
	SoundProgram p = Simple({Tone("la", 441.f, 69)});
	const std::vector<std::pair<size_t, NoteEvent>> notes = {{0, On(69)}, {4800, Off()}};
	/// Niveau qui reste bien après la note.
	const auto tail = [&](const char *effect, float amount, size_t from) { return Play(p, notes, 24000, {{effect, amount}}).Rms(from, 2400); };
	CHECK_EQ(tail("reverb", 0.f, 9600), 0.f);
	const float plain = tail("reverb", 1.f, 9600);
	CHECK(plain > 1e-5f);
	Gen(p.regions[0], SfGen::ReverbSend) = 1000; // de la moitié à la totalité
	CHECK_NEAR(tail("reverb", 1.f, 9600) / plain, 2.f, 0.05f);
	const Played dry = Play(p, notes, 4800), wet = Play(p, notes, 4800, {{"chorus", 1.f}});
	float gap = 0.f, width = 0.f;
	for (size_t i = 2400; i < 4800; ++i) {
		gap = std::max(gap, std::fabs(wet.left[i] - dry.left[i]));
		width = std::max(width, std::fabs(wet.left[i] - wet.right[i]));
	}
	CHECK(gap > 0.01f && width > 0.005f);
	// Coupée en cours de route, la réverbération s'éteint au lieu de rester figée.
	Played s = Play(p, notes, 9600, {{"reverb", 1.f}});
	REQUIRE(s.instrument->Params().Set("reverb", 0.f));
	for (int turn = 0; turn < 2; ++turn) {
		s.left.assign(9600, 0.f);
		s.right.assign(9600, 0.f);
		for (size_t i = 0; i + kBlockFrames <= s.left.size(); i += kBlockFrames)
			s.instrument->Process({}, s.left.data() + i, s.right.data() + i, kBlockFrames);
	}
	CHECK_EQ(s.Rms(0, 9600), 0.f);
}

TEST(SoundFont, FilterAndControls) {
	SoundProgram p = Simple({Tone("aigu", 4410.f, 69)});
	const float open = Play(p, {{0, On(69)}}, 9600).Rms(2400, 4800);
	Gen(p.regions[0], SfGen::FilterCutoff) = int16_t(1200.f * std::log2(1102.5f / 8.1757989f));
	CHECK_NEAR(20.f * std::log10(Play(p, {{0, On(69)}}, 9600).Rms(2400, 4800) / open), -24.f, 1.f); // deux octaves plus haut, 12 dB par octave
	p = Simple({Tone("la", 441.f, 69)});
	CHECK(Play(p, {{0, On(69)}}, 9600, {{"expression", 0.f}}).Rms(2400, 4800) < 1e-4f);
	// La molette ouvre le vibrato : la hauteur bouge, sans lien elle est fixe.
	const auto wander = [&](float wheel) {
		const Played s = Play(p, {{0, On(69)}}, 48000, {{"mod_wheel", wheel}});
		float low = 1e9f, high = 0.f;
		size_t last = 0;
		for (size_t i = 4801; i < s.left.size(); ++i)
			if (s.left[i - 1] < 0.f && s.left[i] >= 0.f) {
				if (last > 0) {
					low = std::min(low, float(i - last));
					high = std::max(high, float(i - last));
				}
				last = i;
			}
		return high - low;
	};
	CHECK(wander(0.f) <= 1.f);
	CHECK(wander(1.f) >= 4.f);
}

TEST(SoundFont, DamagedFilesAreHarmless) {
	SoundProgram p = Simple({Tone("la", 440.f, 69, 700), Tone("si", 494.f, 71, 700)});
	p.regions[1].modulators.push_back({0x0102, 8, -2400, 0, 0});
	const std::vector<std::byte> good = EncodeSoundFont(p);
	CHECK(!bool(SoundFont::Open(std::vector<std::byte>{})));
	CHECK(!bool(SoundFont::Open(std::vector<std::byte>(64))));
	for (size_t cut = 0; cut < good.size(); cut += 37) { // tronqué
		auto font = SoundFont::Open(std::vector<std::byte>(good.begin(), good.begin() + std::ptrdiff_t(cut)));
		if (font)
			for (size_t i = 0; i < font->Presets().size(); ++i)
				(void)font->Load(i);
	}
	uint32_t state = 1;
	const auto next = [&] {
		state ^= state << 13;
		state ^= state >> 17;
		state ^= state << 5;
		return state;
	};
	const size_t samples = 700 * 2 * 2 + 200; // les tables sont après les échantillons
	int played = 0;
	for (int round = 0; round < 1500; ++round) {
		std::vector<std::byte> bad = good;
		for (int k = 0; k < 1 + round % 6; ++k)
			bad[round % 5 == 0 ? next() % 300 : samples + next() % (bad.size() - samples)] = std::byte(uint8_t(next()));
		auto font = SoundFont::Open(std::move(bad));
		if (!font || font->Presets().empty())
			continue;
		const auto loaded = font->Load(0);
		if (!loaded)
			continue;
		const Played s = Play(**loaded, {{0, On(60 + round % 20)}, {200, Off()}}, 512);
		played += std::ranges::all_of(s.left, [](float x) { return std::isfinite(x); }) ? 1 : -100000;
	}
	CHECK(played > 300);
}

TEST(SoundFont, EmptyInstrumentIsSilent) {
	const auto none = MakeInstrument(InstrumentKind::SoundFont, kRate);
	std::vector<float> l(64), r(64);
	const NoteEvent on = On(60);
	none->Process(std::span(&on, 1), l.data(), r.data(), 64);
	CHECK(std::ranges::all_of(l, [](float x) { return x == 0.f; }));
	// Et l'échantillonneur ignore un programme reçu par erreur.
	const auto sampler = MakeInstrument(InstrumentKind::Sampler, kRate, MakeProgramSound(std::make_shared<const SoundProgram>(Simple({Tone("la", 440.f, 69)}))));
	sampler->Process(std::span(&on, 1), l.data(), r.data(), 64);
	CHECK(std::ranges::all_of(l, [](float x) { return x == 0.f; }));
}
