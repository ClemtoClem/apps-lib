#pragma once
// Voix chantée par formants : la hauteur change, les voyelles restent.
#include "common.hpp"

namespace {

struct SingerVoice : PolyVoice {
	static constexpr size_t kSingers = 4;
	std::array<float, kSingers> phase{}, wobble{}, drift{};
	std::array<std::array<SweepFilter, 5>, 2> formant;
	float age = 0.f, from = 60.f; ///< secondes depuis l'attaque ; touche quittée, pour le glissement
};

struct Singer final : Polyphonic<SingerVoice, 12> {
	static constexpr std::string_view kId = "singer", kCategory = "vocal";
	static constexpr std::string_view kRanges[] = {"soprano", "alto", "tenor", "bass_voice"};
	static constexpr std::string_view kVowels[] = {"vowel_a", "vowel_e", "vowel_i", "vowel_o", "vowel_u"};
	static constexpr std::string_view kNext[] = {"same_vowel", "vowel_a", "vowel_e", "vowel_i", "vowel_o", "vowel_u"};
	struct Shape {
		std::array<float, 5> hz, db, width;
	};
	/// Formants mesurés de voix chantées, par tessiture puis a, e, i, o, u.
	static constexpr Shape kShapes[4][5] = {
		{{{800, 1150, 2900, 3900, 4950}, {0, -6, -32, -20, -50}, {80, 90, 120, 130, 140}},
		 {{350, 2000, 2800, 3600, 4950}, {0, -20, -15, -40, -56}, {60, 100, 120, 150, 200}},
		 {{270, 2140, 2950, 3900, 4950}, {0, -12, -26, -26, -44}, {60, 90, 100, 120, 120}},
		 {{450, 800, 2830, 3800, 4950}, {0, -11, -22, -22, -50}, {70, 80, 100, 130, 135}},
		 {{325, 700, 2700, 3800, 4950}, {0, -16, -35, -40, -60}, {50, 60, 170, 180, 200}}},
		{{{800, 1150, 2800, 3500, 4950}, {0, -4, -20, -36, -60}, {80, 90, 120, 130, 140}},
		 {{400, 1600, 2700, 3300, 4950}, {0, -24, -30, -35, -60}, {60, 80, 120, 150, 200}},
		 {{350, 1700, 2700, 3700, 4950}, {0, -20, -30, -36, -60}, {50, 100, 120, 150, 200}},
		 {{450, 800, 2830, 3500, 4950}, {0, -9, -16, -28, -55}, {70, 80, 100, 130, 135}},
		 {{325, 700, 2530, 3500, 4950}, {0, -12, -30, -40, -64}, {50, 60, 170, 180, 200}}},
		{{{650, 1080, 2650, 2900, 3250}, {0, -6, -7, -8, -22}, {80, 90, 120, 130, 140}},
		 {{400, 1700, 2600, 3200, 3580}, {0, -14, -12, -14, -20}, {70, 80, 100, 120, 120}},
		 {{290, 1870, 2800, 3250, 3540}, {0, -15, -18, -20, -30}, {40, 90, 100, 120, 120}},
		 {{400, 800, 2600, 2800, 3000}, {0, -10, -12, -12, -26}, {70, 80, 100, 130, 135}},
		 {{350, 600, 2700, 2900, 3300}, {0, -20, -17, -14, -26}, {40, 60, 100, 120, 120}}},
		{{{600, 1040, 2250, 2450, 2750}, {0, -7, -9, -9, -20}, {60, 70, 110, 120, 130}},
		 {{400, 1620, 2400, 2800, 3100}, {0, -12, -9, -12, -18}, {40, 80, 100, 120, 120}},
		 {{250, 1750, 2600, 3050, 3340}, {0, -30, -16, -22, -28}, {60, 90, 100, 120, 120}},
		 {{400, 750, 2400, 2600, 2900}, {0, -11, -21, -20, -40}, {40, 80, 100, 120, 120}},
		 {{350, 600, 2400, 2675, 2950}, {0, -20, -32, -28, -36}, {40, 80, 100, 120, 120}}},
	};
	enum : size_t { kRange, kVowel, kVowelEnd, kMorph, kFormant, kSingersParam, kLoose, kBreath, kGlide, kVibrato, kVibratoRate, kVibratoDelay, kAttack, kRelease, kSpread, kVelocity, kLevel };
	static constexpr Param kParams[] = {
		{"voice_range", 0.f, 3.f, 0.f, Scale::Choice, Unit::None, kRanges, "voice"},
		{"vowel_start", 0.f, 4.f, 0.f, Scale::Choice, Unit::None, kVowels, "voice"},
		{"vowel_end", 0.f, 5.f, 0.f, Scale::Choice, Unit::None, kNext, "voice"},
		{"morph_time", 0.01f, 8.f, 0.4f, Scale::Logarithmic, Unit::Seconds, {}, "voice"}, // d'une voyelle à l'autre
		{"formant", -12.f, 12.f, 0.f, Scale::Linear, Unit::Semitones, {}, "voice"},
		{"unison", 1.f, 4.f, 1.f, Scale::Integer, Unit::None, {}, "voice"},
		{"detune", 0.f, 50.f, 12.f, Scale::Linear, Unit::Cents, {}, "voice"},
		{"breath", 0.f, 1.f, 0.12f, Scale::Linear, Unit::Percent, {}, "voice"},
		{"glide", 0.f, 1.f, 0.f, Scale::Linear, Unit::Seconds, {}, "modulation"},
		{"vibrato", 0.f, 100.f, 28.f, Scale::Linear, Unit::Cents, {}, "modulation"},
		{"vibrato_rate", 0.1f, 12.f, 5.4f, Scale::Logarithmic, Unit::Hertz, {}, "modulation"},
		{"vibrato_delay", 0.f, 2.f, 0.35f, Scale::Linear, Unit::Seconds, {}, "modulation"},
		{"attack", 0.001f, 8.f, 0.07f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"release", 0.005f, 8.f, 0.2f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"spread", 0.f, 1.f, 0.6f, Scale::Linear, Unit::Percent, {}, "output"},
		{"velocity", 0.f, 1.f, 0.5f, Scale::Linear, Unit::Percent, {}, "output"},
		{"level", 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain, {}, "output"},
	};

	void Prepare() override {
		static const WaveBank shared = [] { // onde glottique : pente douce, sans creux
			WaveBank bank;
			bank.Build(1, [](size_t, std::span<audio::Complex> bins) {
				for (size_t h = 1; h <= WaveBank::kHarmonics; ++h)
					bins[h] = {0.f, -1.f / std::pow(float(h), 1.15f)};
			});
			return bank;
		}();
		m_glottis = &shared;
	}
	void Reset() noexcept override {
		Polyphonic::Reset();
		m_random = Random(440);
		m_noise = audio::Noise(audio::NoiseColor::White, 19);
		m_last = -1.f;
	}
	void Update() noexcept override {
		for (SingerVoice &v : m_voices)
			if (v.Active())
				v.amp.Configure(Rate(), P(kAttack), 1.f, 1.f, P(kRelease));
	}
	void Start(SingerVoice &v, bool stolen) noexcept override {
		v.amp.Configure(Rate(), P(kAttack), 1.f, 1.f, P(kRelease));
		v.from = m_last < 0.f ? v.key : m_last;
		m_last = v.key;
		v.age = 0.f;
		for (size_t k = 0; k < SingerVoice::kSingers; ++k) {
			if (!stolen)
				v.phase[k] = m_random.Unit();
			v.wobble[k] = m_random.Unit();
			v.drift[k] = m_random.Signed();
		}
		if (!stolen)
			for (auto &side : v.formant)
				for (SweepFilter &f : side)
					f.Reset();
	}
	void Render(float *l, float *r, size_t n) noexcept override {
		const int singers = std::clamp(Int(kSingersParam), 1, int(SingerVoice::kSingers));
		const auto &shapes = kShapes[size_t(std::clamp(Int(kRange), 0, 3))];
		const Shape &first = shapes[size_t(std::clamp(Int(kVowel), 0, 4))], &last = Int(kVowelEnd) == 0 ? first : shapes[size_t(std::clamp(Int(kVowelEnd) - 1, 0, 4))];
		const float shift = audio::PitchRatio(P(kFormant)), scale = 1.f / std::sqrt(float(singers));
		for (SingerVoice &v : m_voices) {
			if (!v.Active())
				continue;
			std::array<float, kBlock> left{}, right{};
			const float glide = P(kGlide) > 0.f ? std::exp(-3.f * v.age / P(kGlide)) : 0.f, key = v.key + (v.from - v.key) * glide;
			const float swell = std::clamp((v.age - P(kVibratoDelay)) / 0.3f, 0.f, 1.f), hz = audio::KeyFrequency(key);
			for (size_t k = 0; k < size_t(singers); ++k) {
				const float cents = Sine(v.wobble[k]) * P(kVibrato) * swell + (singers > 1 ? v.drift[k] * P(kLoose) : 0.f);
				v.wobble[k] = Wrap(v.wobble[k] + P(kVibratoRate) * (1.f + 0.08f * v.drift[k]) * float(n) / Rate());
				const float step = std::min(hz * std::exp2(cents / 1200.f) / Rate(), 0.45f);
				const float *table = m_glottis->Table(0, WaveBank::Mip(step));
				const audio::StereoGain pan = audio::Pan(singers == 1 ? 0.f : (2.f * float(k) / float(singers - 1) - 1.f) * P(kSpread));
				float phase = v.phase[k];
				for (size_t i = 0; i < n; ++i) {
					const float x = WaveBank::Read(table, phase) * scale;
					left[i] += x * pan.left;
					right[i] += x * pan.right;
					phase += step;
					phase -= phase >= 1.f ? 1.f : 0.f;
				}
				v.phase[k] = phase;
			}
			const float morph = std::clamp(v.age / P(kMorph), 0.f, 1.f), blend = morph * morph * (3.f - 2.f * morph);
			std::array<float, 5> level;
			for (size_t f = 0; f < level.size(); ++f) {
				float center = (first.hz[f] + (last.hz[f] - first.hz[f]) * blend) * shift;
				if (f == 0)
					center = std::max(center, hz); // une soprano ouvre la bouche pour suivre sa note
				const float width = first.width[f] + (last.width[f] - first.width[f]) * blend;
				level[f] = audio::FromDb(first.db[f] + (last.db[f] - first.db[f]) * blend) * (f == 0 ? 1.f : 1.4f);
				v.formant[0][f].Set(SweepFilter::Kind::BandPass, Rate(), std::min(center, Rate() * 0.45f), center / (width * 1.3f));
				v.formant[1][f].CopyDesign(v.formant[0][f]);
			}
			const float gain = Touch(v, P(kVelocity)) * P(kLevel) * 1.5f, air = P(kBreath) * 0.35f;
			for (size_t i = 0; i < n; ++i) {
				const float noise = m_noise.Next() * air, env = v.amp.Next() * gain;
				const float inLeft = left[i] + noise, inRight = right[i] + noise;
				float a = 0.03f * left[i], b = 0.03f * right[i];
				for (size_t f = 0; f < level.size(); ++f) {
					a += v.formant[0][f].Step(inLeft) * level[f];
					b += v.formant[1][f].Step(inRight) * level[f];
				}
				l[i] += a * env * v.pan.left;
				r[i] += b * env * v.pan.right;
			}
			v.age += float(n) / Rate();
		}
	}

private:
	const WaveBank *m_glottis = nullptr;
	Random m_random{440};
	audio::Noise m_noise{audio::NoiseColor::White, 19};
	float m_last = -1.f; ///< dernière touche chantée ; négative au départ
};

} // namespace
