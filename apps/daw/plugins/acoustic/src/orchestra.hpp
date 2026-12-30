#pragma once
// Archets, vents et chœurs : pupitres soutenus à formants.
#include "common.hpp"

namespace {

struct SectionVoice : PolyVoice {
	static constexpr size_t kPlayers = 6;
	std::array<float, kPlayers> phase{}, wobble{}, speed{}, drift{}, stroke{};
	std::array<audio::BiQuad, 2> filter, breath;
	audio::Adsr bloom; ///< ouverture du timbre, plus lente que le volume
};

/// Source, enveloppe et résonances d'un pupitre.
struct Section {
	float gain; ///< aligne les modèles entre eux, d’après leur niveau mesuré
	float saw, pulse, sine, breath;		///< mélange des sources
	float attack, release;				///< secondes
	float harmonics, bloom;				///< coupure en multiples de la note ; part ouverte par l'archet ou le souffle
	float vibrato, rate;				///< cents, Hz
	int players;
	bool plucked;
	std::array<std::array<float, 2>, 3> formants; ///< Hz, dB
	float chiff = 0.f;					///< souffle en plus à l'attaque
	float scoop = 0.f;					///< cents : la note arrive par en dessous
	float tremolo = 0.f;				///< Hz : va-et-vient de l'archet
};

struct Orchestra final : Polyphonic<SectionVoice, 12> {
	static constexpr std::string_view kId = "orchestra", kCategory = "orchestra";
	static constexpr std::string_view kSections[] = {
		"violins", "cellos", "pizzicato", "trumpets", "horns", "flute", "clarinet", "oboe", "choir", "strings", "solo_violin", "viola", "solo_cello", "double_basses",
		"tremolo_strings", "spiccato", "solo_trumpet", "muted_trumpet", "flugelhorn", "trombones", "tuba", "brass", "piccolo", "recorder", "english_horn", "bassoon",
		"bass_clarinet", "soprano_sax", "alto_sax", "tenor_sax", "baritone_sax", "harmonica", "pan_flute", "shakuhachi", "ocarina", "whistle", "bagpipe", "erhu", "duduk",
		"shehnai", "didgeridoo", "ooh_choir", "humming_choir", "boys_choir",
	};
	/// Dans l'ordre de `kSections`. En fin de liste seulement : les projets gardent le rang.
	static constexpr Section kTable[] = {
		{1.f, 1.f, 0.f, 0.f, 0.03f, 0.09f, 0.25f, 11.f, 0.5f, 14.f, 5.8f, 6, false, {{{480.f, 3.f}, {1100.f, 3.f}, {2900.f, 5.f}}}},
		{1.f, 1.f, 0.f, 0.f, 0.03f, 0.12f, 0.3f, 13.f, 0.5f, 12.f, 5.2f, 5, false, {{{230.f, 4.f}, {600.f, 3.f}, {1500.f, 3.f}}}},
		{1.f, 0.8f, 0.f, 0.4f, 0.05f, 0.002f, 0.2f, 8.f, 0.9f, 0.f, 5.f, 4, true, {{{300.f, 4.f}, {700.f, 3.f}, {1900.f, 1.f}}}},
		{1.f, 1.f, 0.f, 0.f, 0.02f, 0.035f, 0.12f, 9.f, 1.6f, 7.f, 5.2f, 3, false, {{{1200.f, 6.f}, {2300.f, 4.f}, {3500.f, 0.f}}}},
		{1.f, 0.8f, 0.f, 0.4f, 0.02f, 0.06f, 0.2f, 5.f, 1.2f, 4.f, 4.8f, 3, false, {{{340.f, 6.f}, {750.f, 2.f}, {2000.f, -4.f}}}},
		{1.f, 0.12f, 0.f, 1.f, 0.16f, 0.06f, 0.12f, 6.f, 0.4f, 16.f, 5.1f, 1, false, {{{800.f, 2.f}, {1600.f, 0.f}, {4500.f, -3.f}}}},
		{1.f, 0.f, 1.f, 0.15f, 0.04f, 0.04f, 0.1f, 8.f, 0.5f, 3.f, 5.f, 1, false, {{{1500.f, 3.f}, {3700.f, 1.f}, {5500.f, -3.f}}}},
		{1.f, 1.f, 0.f, 0.f, 0.04f, 0.035f, 0.1f, 12.f, 0.4f, 11.f, 5.5f, 1, false, {{{250.f, -5.f}, {1100.f, 9.f}, {2900.f, 6.f}}}},
		{1.f, 1.f, 0.f, 0.2f, 0.1f, 0.18f, 0.45f, 9.f, 0.3f, 18.f, 5.f, 6, false, {{{620.f, 9.f}, {1100.f, 7.f}, {2700.f, 6.f}}}},
		{0.92f, 1.f, 0.f, 0.f, 0.03f, 0.13f, 0.35f, 10.f, 0.4f, 12.f, 5.4f, 6, false, {{{300.f, 3.f}, {700.f, 2.f}, {2600.f, 3.f}}}},
		{0.83f, 1.f, 0.f, 0.f, 0.04f, 0.06f, 0.18f, 12.f, 0.4f, 18.f, 5.9f, 1, false, {{{460.f, 3.f}, {1200.f, 3.f}, {3000.f, 6.f}}}},
		{1.f, 1.f, 0.f, 0.f, 0.04f, 0.08f, 0.22f, 11.f, 0.4f, 15.f, 5.6f, 1, false, {{{350.f, 4.f}, {900.f, 3.f}, {2000.f, 3.f}}}},
		{1.2f, 1.f, 0.f, 0.f, 0.04f, 0.09f, 0.25f, 12.f, 0.4f, 15.f, 5.3f, 1, false, {{{220.f, 4.f}, {600.f, 3.f}, {1500.f, 3.f}}}},
		{1.4f, 1.f, 0.f, 0.f, 0.04f, 0.12f, 0.3f, 14.f, 0.4f, 8.f, 4.8f, 4, false, {{{100.f, 4.f}, {250.f, 3.f}, {700.f, 2.f}}}},
		{0.95f, 1.f, 0.f, 0.f, 0.05f, 0.07f, 0.25f, 11.f, 0.4f, 6.f, 5.8f, 6, false, {{{480.f, 3.f}, {1100.f, 3.f}, {2900.f, 5.f}}}, 0.f, 0.f, 11.f},
		{1.75f, 1.f, 0.f, 0.f, 0.08f, 0.006f, 0.12f, 9.f, 0.7f, 0.f, 5.f, 6, true, {{{480.f, 3.f}, {1100.f, 3.f}, {2900.f, 4.f}}}, 0.4f},
		{0.95f, 1.f, 0.f, 0.f, 0.02f, 0.03f, 0.1f, 10.f, 1.6f, 9.f, 5.3f, 1, false, {{{1200.f, 6.f}, {2300.f, 5.f}, {3500.f, 1.f}}}, 0.1f},
		{1.05f, 1.f, 0.f, 0.f, 0.03f, 0.03f, 0.1f, 16.f, 0.8f, 6.f, 5.3f, 1, false, {{{500.f, -9.f}, {1800.f, 9.f}, {3600.f, 8.f}}}, 0.1f},
		{1.38f, 0.8f, 0.f, 0.4f, 0.03f, 0.045f, 0.14f, 6.f, 1.2f, 7.f, 5.f, 1, false, {{{550.f, 5.f}, {1200.f, 1.f}, {2600.f, -4.f}}}, 0.1f},
		{0.98f, 1.f, 0.f, 0.f, 0.02f, 0.045f, 0.15f, 9.f, 1.5f, 5.f, 5.f, 3, false, {{{480.f, 6.f}, {1100.f, 4.f}, {2400.f, 0.f}}}, 0.1f},
		{2.20f, 0.8f, 0.f, 0.5f, 0.02f, 0.06f, 0.18f, 6.f, 1.1f, 3.f, 4.6f, 1, false, {{{230.f, 6.f}, {460.f, 3.f}, {1200.f, -4.f}}}, 0.15f},
		{0.78f, 1.f, 0.f, 0.f, 0.02f, 0.04f, 0.16f, 9.f, 1.7f, 5.f, 5.f, 6, false, {{{700.f, 5.f}, {1400.f, 4.f}, {2800.f, 1.f}}}, 0.1f},
		{0.83f, 0.05f, 0.f, 1.f, 0.14f, 0.04f, 0.08f, 5.f, 0.4f, 12.f, 5.6f, 1, false, {{{1600.f, 2.f}, {3200.f, 1.f}, {6500.f, -2.f}}}, 0.4f},
		{1.39f, 0.04f, 0.22f, 1.f, 0.1f, 0.025f, 0.07f, 5.f, 0.2f, 5.f, 5.f, 1, false, {{{1000.f, 1.f}, {2200.f, 0.f}, {5000.f, -4.f}}}, 0.5f},
		{1.f, 1.f, 0.f, 0.f, 0.04f, 0.045f, 0.12f, 10.f, 0.4f, 10.f, 5.2f, 1, false, {{{300.f, -2.f}, {940.f, 8.f}, {2400.f, 4.f}}}},
		{1.32f, 1.f, 0.f, 0.f, 0.04f, 0.045f, 0.12f, 12.f, 0.5f, 7.f, 4.9f, 1, false, {{{440.f, 9.f}, {1200.f, 4.f}, {2800.f, -2.f}}}},
		{1.9f, 0.f, 1.f, 0.2f, 0.05f, 0.05f, 0.12f, 9.f, 0.5f, 3.f, 4.8f, 1, false, {{{300.f, 4.f}, {900.f, 2.f}, {2600.f, -2.f}}}},
		{0.61f, 1.f, 0.3f, 0.f, 0.07f, 0.04f, 0.1f, 10.f, 0.7f, 14.f, 5.4f, 1, false, {{{900.f, 4.f}, {1900.f, 5.f}, {3400.f, 3.f}}}, 0.2f, 25.f},
		{0.78f, 1.f, 0.3f, 0.f, 0.08f, 0.04f, 0.11f, 9.f, 0.8f, 14.f, 5.3f, 1, false, {{{620.f, 5.f}, {1350.f, 5.f}, {2800.f, 3.f}}}, 0.25f, 30.f},
		{1.05f, 1.f, 0.3f, 0.f, 0.1f, 0.045f, 0.12f, 10.f, 0.8f, 13.f, 5.1f, 1, false, {{{430.f, 5.f}, {1050.f, 5.f}, {2400.f, 3.f}}}, 0.3f, 30.f},
		{1.15f, 1.f, 0.4f, 0.f, 0.08f, 0.05f, 0.13f, 12.f, 0.8f, 9.f, 4.9f, 1, false, {{{280.f, 5.f}, {700.f, 5.f}, {1900.f, 3.f}}}, 0.3f, 15.f},
		{0.88f, 0.7f, 0.6f, 0.f, 0.05f, 0.035f, 0.09f, 11.f, 0.4f, 8.f, 5.4f, 2, false, {{{700.f, 3.f}, {1700.f, 5.f}, {3300.f, 3.f}}}, 0.1f, 20.f},
		{1.28f, 0.06f, 0.f, 1.f, 0.3f, 0.04f, 0.14f, 5.f, 0.3f, 9.f, 5.2f, 1, false, {{{900.f, 1.f}, {2000.f, 0.f}, {4500.f, -2.f}}}, 1.6f, 25.f},
		{1.16f, 0.15f, 0.f, 1.f, 0.4f, 0.09f, 0.16f, 6.f, 0.5f, 26.f, 4.8f, 1, false, {{{700.f, 2.f}, {1500.f, 3.f}, {3500.f, 0.f}}}, 1.3f, 90.f},
		{0.79f, 0.f, 0.f, 1.f, 0.07f, 0.04f, 0.09f, 5.f, 0.2f, 9.f, 5.f, 1, false, {{{800.f, 0.f}, {1800.f, 0.f}, {4000.f, 0.f}}}, 0.3f, 10.f},
		{0.87f, 0.f, 0.f, 1.f, 0.05f, 0.05f, 0.1f, 5.f, 0.2f, 22.f, 5.8f, 1, false, {{{1200.f, 0.f}, {2400.f, 0.f}, {5000.f, 0.f}}}, 0.f, 50.f},
		{0.70f, 1.f, 0.5f, 0.f, 0.01f, 0.015f, 0.03f, 18.f, 0.1f, 0.f, 5.f, 1, false, {{{500.f, -3.f}, {1300.f, 8.f}, {2800.f, 8.f}}}},
		{0.87f, 1.f, 0.f, 0.f, 0.05f, 0.06f, 0.15f, 11.f, 0.4f, 26.f, 6.1f, 1, false, {{{700.f, 7.f}, {1300.f, 6.f}, {2700.f, 4.f}}}, 0.f, 40.f},
		{0.78f, 1.f, 0.4f, 0.2f, 0.1f, 0.08f, 0.16f, 7.f, 0.4f, 16.f, 4.9f, 1, false, {{{480.f, 7.f}, {1100.f, 3.f}, {2600.f, -3.f}}}, 0.2f, 40.f},
		{0.81f, 1.f, 0.f, 0.f, 0.03f, 0.03f, 0.08f, 15.f, 0.3f, 20.f, 5.6f, 1, false, {{{900.f, 6.f}, {1700.f, 8.f}, {3200.f, 5.f}}}, 0.1f, 60.f},
		{1.05f, 1.f, 0.3f, 0.f, 0.12f, 0.06f, 0.15f, 14.f, 1.2f, 0.f, 5.f, 1, false, {{{180.f, 6.f}, {500.f, 6.f}, {1500.f, 4.f}}}, 0.3f, 0.f, 3.f},
		{1.14f, 0.8f, 0.f, 0.5f, 0.08f, 0.18f, 0.45f, 7.f, 0.3f, 17.f, 5.f, 6, false, {{{320.f, 10.f}, {780.f, 6.f}, {2500.f, -2.f}}}},
		{1.76f, 0.7f, 0.f, 0.6f, 0.06f, 0.2f, 0.5f, 5.f, 0.3f, 16.f, 5.f, 6, false, {{{280.f, 9.f}, {1000.f, -4.f}, {2400.f, -6.f}}}},
		{0.70f, 0.8f, 0.f, 0.4f, 0.08f, 0.15f, 0.4f, 8.f, 0.3f, 12.f, 5.4f, 6, false, {{{750.f, 8.f}, {1250.f, 7.f}, {3400.f, 6.f}}}},
	};
	static_assert(std::size(kTable) == std::size(kSections));
	enum : size_t { kSection, kPlayersParam, kAttack, kRelease, kExpression, kBrightness, kVibrato, kBreath, kLoose, kSpread, kHall, kVelocity, kLevel };
	static constexpr Param kParams[] = {
		{"section", 0.f, float(std::size(kSections) - 1), 0.f, Scale::Choice, Unit::None, kSections},
		{"players", 0.f, 1.f, 1.f, Scale::Linear, Unit::Percent}, // part du pupitre : 0 laisse un soliste
		{"attack_scale", 0.25f, 8.f, 1.f, Scale::Logarithmic, Unit::None},
		{"release_scale", 0.25f, 8.f, 1.f, Scale::Logarithmic, Unit::None},
		{"expression", 0.f, 1.f, 1.f, Scale::Linear, Unit::Percent}, // à automatiser : volume et éclat ensemble
		{"brightness", 0.f, 1.f, 0.5f, Scale::Linear, Unit::Percent},
		{"vibrato_depth", 0.f, 3.f, 1.f, Scale::Linear, Unit::Percent},
		{"breath", 0.f, 3.f, 1.f, Scale::Linear, Unit::Percent},
		{"ensemble", 0.f, 1.f, 0.4f, Scale::Linear, Unit::Percent}, // écarts de justesse entre musiciens
		{"spread", 0.f, 1.f, 0.7f, Scale::Linear, Unit::Percent},
		{"hall", 0.f, 1.f, 0.25f, Scale::Linear, Unit::Percent},
		{"velocity", 0.f, 1.f, 0.6f, Scale::Linear, Unit::Percent},
		{"level", 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain},
	};
	[[nodiscard]] const Section &Current() const noexcept { return kTable[std::min(size_t(Int(kSection)), std::size(kTable) - 1)]; }

	void Prepare() override { m_hall.Prepare(Rate()); }
	void Reset() noexcept override {
		Polyphonic::Reset();
		for (SmoothFilter &f : m_formants)
			f.Reset();
		m_hall.Reset();
		m_random = Random(1812);
		m_noise = audio::Noise(audio::NoiseColor::Pink, 31);
	}
	void Update() noexcept override {
		for (SectionVoice &v : m_voices)
			if (v.Active())
				Configure(v);
	}
	void Start(SectionVoice &v, bool stolen) noexcept override {
		if (!stolen) {
			for (size_t k = 0; k < SectionVoice::kPlayers; ++k) {
				v.phase[k] = m_random.Unit();
				v.wobble[k] = m_random.Unit();
			}
			for (size_t c = 0; c < 2; ++c) {
				v.filter[c].Reset();
				v.breath[c].Reset();
			}
			v.bloom.Reset();
		}
		for (size_t k = 0; k < SectionVoice::kPlayers; ++k) {
			v.speed[k] = 0.85f + 0.3f * m_random.Unit();
			v.drift[k] = m_random.Signed();
			if (Current().tremolo > 0.f)
				v.stroke[k] = m_random.Unit();
		}
		Configure(v);
		v.bloom.NoteOn();
	}
	void Release(SectionVoice &v) noexcept override {
		v.amp.NoteOff();
		v.bloom.NoteOff();
	}
	void Render(float *l, float *r, size_t frames) noexcept override {
		std::array<float, kBlock> left{}, right{};
		constexpr size_t kControl = 32;
		for (size_t done = 0; done < frames;) {
			const size_t n = std::min(kControl, frames - done);
			for (SectionVoice &v : m_voices)
				if (v.Active())
					RenderVoice(v, left.data() + done, right.data() + done, n);
			done += n;
		}
		const Section &s = Current();
		for (size_t k = 0; k < m_formants.size(); ++k) {
			m_formants[k].Set(audio::BiQuadKind::Peak, Rate(), s.formants[k][0], 1.6f, s.formants[k][1]);
			m_formants[k].Process(left.data(), right.data(), frames);
		}
		m_hall.Add(left.data(), right.data(), l, r, frames, P(kHall) * 0.5f, 0.75f, 0.35f);
	}

private:
	void Configure(SectionVoice &v) noexcept {
		const Section &s = Current();
		const float attack = s.attack * P(kAttack) * (1.4f - 0.7f * v.velocity), release = s.release * P(kRelease);
		if (s.plucked)
			v.amp.Configure(Rate(), attack, 0.55f * P(kRelease) * std::exp2((60.f - v.key) / 24.f), 0.f, release);
		else
			v.amp.Configure(Rate(), attack, 0.3f, 0.85f, release);
		v.bloom.Configure(Rate(), s.plucked ? 0.001f : attack * 1.8f, s.plucked ? 0.12f : 0.5f, s.plucked ? 0.05f : 0.7f, release);
	}
	/// Dent de scie à bande limitée : le saut est arrondi sur deux échantillons.
	[[nodiscard]] static float Saw(float phase, float step) noexcept {
		float y = 2.f * phase - 1.f;
		if (phase < step) {
			const float t = phase / step;
			y -= t + t - t * t - 1.f;
		} else if (phase > 1.f - step) {
			const float t = (phase - 1.f) / step;
			y -= t * t + t + t + 1.f;
		}
		return y;
	}
	void RenderVoice(SectionVoice &v, float *l, float *r, size_t n) noexcept {
		const Section &s = Current();
		const int players = 1 + int(std::lround(P(kPlayersParam) * float(s.players - 1)));
		const float expression = P(kExpression), hz = audio::KeyFrequency(v.key), scale = 1.f / std::sqrt(float(players));
		const float early = std::max(1.f - v.bloom.Value() * 1.45f, 0.f), scoop = v.Released() ? 0.f : s.scoop * early * early;
		std::array<float, 32> left{}, right{};
		for (size_t k = 0; k < size_t(players); ++k) {
			// Le vibrato naît avec la tenue ; chacun a le sien.
			const float cents = Sine(v.wobble[k]) * s.vibrato * P(kVibrato) * v.bloom.Value() + v.drift[k] * P(kLoose) * (players > 1 ? 14.f : 4.f) - scoop;
			v.wobble[k] += s.rate * v.speed[k] * float(n) / Rate();
			v.wobble[k] -= std::floor(v.wobble[k]);
			const float step = std::min(hz * std::exp2(cents / 1200.f) / Rate(), 0.45f), place = players == 1 ? 0.f : (2.f * float(k) / float(players - 1) - 1.f) * P(kSpread);
			const audio::StereoGain pan = audio::Pan(place);
			float phase = v.phase[k], bow = scale;
			if (s.tremolo > 0.f) { // l'archet s'arrête à chaque changement de sens
				bow *= 0.35f + 0.9f * std::fabs(Sine(0.5f * v.stroke[k]));
				v.stroke[k] = std::fmod(v.stroke[k] + s.tremolo * v.speed[k] * float(n) / Rate(), 2.f);
			}
			for (size_t i = 0; i < n; ++i) {
				float x = 0.f;
				if (s.saw > 0.f)
					x += s.saw * Saw(phase, step);
				if (s.pulse > 0.f)
					x += s.pulse * 0.6f * (Saw(phase, step) - Saw(phase >= 0.5f ? phase - 0.5f : phase + 0.5f, step));
				if (s.sine > 0.f)
					x += s.sine * Sine(phase);
				left[i] += x * bow * pan.left;
				right[i] += x * bow * pan.right;
				phase += step;
				phase -= phase >= 1.f ? 1.f : 0.f;
			}
			v.phase[k] = phase;
		}
		const float bright = std::exp2((P(kBrightness) - 0.5f) * 3.f) * (0.45f + 0.75f * v.velocity) * (0.4f + 0.6f * expression);
		const float cutoff = std::clamp(hz * s.harmonics * bright * (1.f + s.bloom * (v.bloom.Value() * 2.f - 1.f)), 120.f, Rate() * 0.42f);
		v.filter[0].Design(audio::BiQuadKind::LowPass, Rate(), cutoff, 0.7f);
		v.filter[1].CopyDesign(v.filter[0]);
		v.breath[0].Design(audio::BiQuadKind::BandPass, Rate(), std::clamp(hz * 3.f, 900.f, 6000.f), 0.6f);
		v.breath[1].CopyDesign(v.breath[0]);
		const float gain = Touch(v, P(kVelocity)) * expression * P(kLevel) * 0.28f * s.gain, air = (s.breath + (v.Released() ? 0.f : s.chiff * early)) * P(kBreath) * 2.f;
		for (size_t i = 0; i < n; ++i) {
			const float env = v.amp.Next() * gain;
			(void)v.bloom.Next();
			l[i] += (v.filter[0].Step(left[i]) + v.breath[0].Step(m_noise.Next()) * air) * env * v.pan.left;
			r[i] += (v.filter[1].Step(right[i]) + v.breath[1].Step(m_noise.Next()) * air) * env * v.pan.right;
		}
		if (s.plucked && v.bloom.Value() < 0.06f && v.amp.Value() < 1e-4f)
			v.amp.Reset();
	}

	std::array<SmoothFilter, 3> m_formants;
	Room m_hall;
	Random m_random{1812};
	audio::Noise m_noise{audio::NoiseColor::Pink, 31};
};

} // namespace
