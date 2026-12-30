#pragma once
// Puce sonore des consoles 8 bits : impulsions, triangle en marches, bruit à registre, arpèges.
#include "common.hpp"

namespace {

struct ChipVoice : PolyVoice {
	float phase = 0.f, clock = 0.f, age = 0.f, noise = 1.f;
	uint32_t shift = 1; ///< registre à décalage du bruit
};

struct Chip final : Polyphonic<ChipVoice, 12> {
	static constexpr std::string_view kId = "chip", kCategory = "synth";
	static constexpr std::string_view kWaves[] = {"pulse_12", "pulse_25", "pulse_50", "stepped_triangle", "stepped_saw", "long_noise", "short_noise"};
	static constexpr std::string_view kChords[] = {"off", "major", "minor", "octave", "fifth", "seventh"};
	static constexpr int kSteps[6][4] = {{0, 0, 0, 0}, {0, 4, 7, 12}, {0, 3, 7, 12}, {0, 12, 0, 12}, {0, 7, 12, 7}, {0, 4, 7, 10}};
	enum : size_t { kWave, kDuty, kDutyRate, kChord, kChordRate, kSweep, kSweepTime, kVibrato, kVibratoRate, kAttack, kDecay, kSustain, kRelease, kSteppedVolume, kSpread, kVelocity, kLevel };
	static constexpr Param kParams[] = {
		{"wave", 0.f, 6.f, 1.f, Scale::Choice, Unit::None, kWaves, "oscillator"},
		{"duty_sweep", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "oscillator"}, // largeur d'impulsion balayée
		{"duty_rate", 0.05f, 12.f, 1.f, Scale::Logarithmic, Unit::Hertz, {}, "oscillator"},
		{"arpeggio", 0.f, 5.f, 0.f, Scale::Choice, Unit::None, kChords, "arpeggiator"},
		{"arpeggio_rate", 1.f, 60.f, 20.f, Scale::Logarithmic, Unit::Hertz, {}, "arpeggiator"},
		{"sweep", -48.f, 48.f, 0.f, Scale::Linear, Unit::Semitones, {}, "modulation"}, // hauteur de départ, ramenée à la note
		{"sweep_time", 0.005f, 2.f, 0.1f, Scale::Logarithmic, Unit::Seconds, {}, "modulation"},
		{"vibrato", 0.f, 100.f, 0.f, Scale::Linear, Unit::Cents, {}, "modulation"},
		{"vibrato_rate", 0.1f, 12.f, 6.f, Scale::Logarithmic, Unit::Hertz, {}, "modulation"},
		{"attack", 0.001f, 8.f, 0.001f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"decay", 0.005f, 8.f, 0.25f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"sustain", 0.f, 1.f, 0.6f, Scale::Linear, Unit::Percent, {}, "envelope"},
		{"release", 0.005f, 8.f, 0.06f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"stepped_volume", 0.f, 1.f, 1.f, Scale::Toggle, Unit::None, {}, "output"}, // seize niveaux, comme l'original
		{"spread", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "output"},
		{"velocity", 0.f, 1.f, 0.6f, Scale::Linear, Unit::Percent, {}, "output"},
		{"level", 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain, {}, "output"},
	};

	void Reset() noexcept override {
		Polyphonic::Reset();
		m_dc = {};
	}
	void Update() noexcept override {
		for (ChipVoice &v : m_voices)
			if (v.Active())
				Configure(v);
	}
	void Start(ChipVoice &v, bool stolen) noexcept override {
		if (!stolen)
			v.phase = 0.f;
		v.age = v.clock = 0.f;
		v.shift = 1;
		v.noise = 1.f;
		Configure(v);
	}
	void Render(float *l, float *r, size_t frames) noexcept override {
		const int wave = Int(kWave);
		std::array<float, kBlock> left{}, right{};
		constexpr size_t kControl = 16; // un arpège rapide change de note plus d'une fois par bloc
		for (ChipVoice &v : m_voices) {
			for (size_t done = 0; done < frames && v.Active();) {
				const size_t n = std::min(kControl, frames - done);
				const auto turn = size_t(v.age * P(kChordRate)) % 4;
				const float sweep = P(kSweep) * std::exp(-4.f * v.age / P(kSweepTime)), vibrato = P(kVibrato) / 100.f * Sine(Wrap(v.age * P(kVibratoRate)));
				const float step = std::min(audio::KeyFrequency(v.key + float(kSteps[size_t(std::clamp(Int(kChord), 0, 5))][turn]) + sweep + vibrato) / Rate(), 0.45f);
				constexpr float kDuties[] = {0.125f, 0.25f, 0.5f};
				const float duty = std::clamp(kDuties[size_t(std::min(wave, 2))] + 0.35f * P(kDuty) * Sine(Wrap(v.age * P(kDutyRate))), 0.06f, 0.94f);
				const float side = std::clamp((v.key - 60.f) / 24.f, -1.f, 1.f) * P(kSpread), gain = Touch(v, P(kVelocity)) * P(kLevel) * 0.3f;
				const float gl = v.pan.left * gain * (1.f - std::max(side, 0.f)), gr = v.pan.right * gain * (1.f + std::min(side, 0.f));
				for (size_t i = done; i < done + n; ++i) {
					float x = 0.f;
					if (wave <= 2)
						x = Edge(v.phase, step) - Edge(Wrap(v.phase + 1.f - duty), step) + 2.f * duty - 1.f;
					else if (wave == 3) // trente-deux marches, comme le canal grave d'origine
						x = Stair(std::fabs(4.f * v.phase - 2.f) - 1.f, 7.5f) * 1.8f;
					else if (wave == 4)
						x = Stair(2.f * v.phase - 1.f, 3.5f) * 1.4f;
					else {
						v.clock += step * 24.f;
						while (v.clock >= 1.f) {
							v.clock -= 1.f;
							const uint32_t bit = (v.shift ^ (v.shift >> (wave == 6 ? 6u : 1u))) & 1u;
							v.shift = (v.shift >> 1) | (bit << 14);
							v.noise = (v.shift & 1u) != 0 ? 0.7f : -0.7f;
						}
						x = v.noise;
					}
					v.phase = Wrap(v.phase + step);
					float env = v.amp.Next();
					if (On(kSteppedVolume))
						env = std::ceil(env * 15.f - 0.05f) / 15.f;
					left[i] += x * env * gl;
					right[i] += x * env * gr;
				}
				v.age += float(n) / Rate();
				done += n;
			}
		}
		for (size_t i = 0; i < frames; ++i) {
			l[i] += m_dc[0].Step(left[i], Rate());
			r[i] += m_dc[1].Step(right[i], Rate());
		}
	}

private:
	void Configure(ChipVoice &v) noexcept { v.amp.Configure(Rate(), P(kAttack), P(kDecay), P(kSustain), P(kRelease)); }
	/// Dent de scie au saut arrondi ; deux d'entre elles font une impulsion.
	[[nodiscard]] static float Edge(float phase, float step) noexcept {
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
	[[nodiscard]] static float Stair(float x, float steps) noexcept { return std::floor(x * steps + 0.5f) / steps; }

	std::array<DcBlocker, 2> m_dc;
};

} // namespace
