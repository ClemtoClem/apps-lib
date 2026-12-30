#pragma once
// Synthèse FM à quatre opérateurs.
#include "common.hpp"

namespace {

constexpr size_t kOperators = 4;

struct FmVoice : PolyVoice {
	std::array<audio::Adsr, kOperators> env;
	std::array<float, kOperators> phase{}, out{};
	float last = 0.f; ///< réinjection : moyenne des deux dernières sorties
};

struct Fm final : Polyphonic<FmVoice, 16> {
	static constexpr std::string_view kId = "fm", kCategory = "synth";
	static constexpr std::string_view kAlgorithms[] = {"stack", "branches", "three_to_one", "two_pairs", "one_to_three", "pair_and_two", "fork", "parallel"};
	/// Pour chaque algorithme : modulateurs de l'opérateur 1, 2, 3 (bits), puis opérateurs entendus.
	/// Le quatrième se module lui-même.
	static constexpr uint8_t kRouting[8][4] = {
		{0b0010, 0b0100, 0b1000, 0b0001}, {0b0110, 0b0000, 0b1000, 0b0001}, {0b1110, 0b0000, 0b0000, 0b0001}, {0b0010, 0b0000, 0b1000, 0b0101},
		{0b1000, 0b1000, 0b1000, 0b0111}, {0b0000, 0b0000, 0b1000, 0b0111}, {0b0010, 0b1100, 0b0000, 0b0001}, {0b0000, 0b0000, 0b0000, 0b1111},
	};
	enum : size_t { kAlgorithm, kFeedback, kTranspose, kVibratoRate, kVibrato, kVelocity, kSpread, kLevel, kFirst };
	enum : size_t { kRatio, kDetune, kAmount, kAttack, kDecay, kSustain, kRelease, kPerOperator };
#define DAW_OPERATOR(n, ratio, amount, decay, sustain)                                                                                                       \
	{"ratio_" n, 0.25f, 16.f, ratio, Scale::Logarithmic, Unit::None, {}, "operator_" n}, {"detune_" n, -50.f, 50.f, 0.f, Scale::Linear, Unit::Cents, {}, "operator_" n},      \
		{"amount_" n, 0.f, 1.f, amount, Scale::Linear, Unit::Percent, {}, "operator_" n}, {"attack_" n, 0.001f, 8.f, 0.002f, Scale::Logarithmic, Unit::Seconds, {}, "operator_" n}, \
		{"decay_" n, 0.005f, 10.f, decay, Scale::Logarithmic, Unit::Seconds, {}, "operator_" n}, {"sustain_" n, 0.f, 1.f, sustain, Scale::Linear, Unit::Percent, {}, "operator_" n}, \
		{"release_" n, 0.005f, 8.f, 0.3f, Scale::Logarithmic, Unit::Seconds, {}, "operator_" n}
	static constexpr Param kParams[] = {
		{"algorithm", 0.f, 7.f, 3.f, Scale::Choice, Unit::None, kAlgorithms},
		{"feedback", 0.f, 1.f, 0.1f, Scale::Linear, Unit::Percent},
		{"transpose", -24.f, 24.f, 0.f, Scale::Integer, Unit::Semitones},
		{"vibrato_rate", 0.1f, 12.f, 5.f, Scale::Logarithmic, Unit::Hertz},
		{"vibrato", 0.f, 100.f, 0.f, Scale::Linear, Unit::Cents},
		{"velocity", 0.f, 1.f, 0.7f, Scale::Linear, Unit::Percent},
		{"spread", 0.f, 1.f, 0.3f, Scale::Linear, Unit::Percent},
		{"level", 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain},
		DAW_OPERATOR("1", 1.f, 1.f, 2.5f, 0.f),
		DAW_OPERATOR("2", 1.f, 0.45f, 1.2f, 0.f),
		DAW_OPERATOR("3", 1.f, 0.7f, 1.6f, 0.f),
		DAW_OPERATOR("4", 14.f, 0.3f, 0.25f, 0.f),
	};
#undef DAW_OPERATOR
	[[nodiscard]] float Op(size_t k, size_t param) const noexcept { return P(kFirst + k * kPerOperator + param); }

	void Update() noexcept override {
		for (FmVoice &v : m_voices)
			if (v.Active())
				Configure(v);
	}
	void Start(FmVoice &v, bool stolen) noexcept override {
		if (!stolen) {
			v.phase = v.out = {};
			v.last = 0.f;
			for (audio::Adsr &e : v.env)
				e.Reset();
		}
		Configure(v);
		for (audio::Adsr &e : v.env)
			e.NoteOn();
	}
	void Release(FmVoice &v) noexcept override {
		v.amp.NoteOff();
		for (audio::Adsr &e : v.env)
			e.NoteOff();
	}
	void Render(float *l, float *r, size_t n) noexcept override {
		const uint8_t *routing = kRouting[size_t(std::clamp(Int(kAlgorithm), 0, 7))];
		const float feedback = P(kFeedback) * P(kFeedback) * 0.8f, wobble = P(kVibrato) / 1200.f * Sine(m_lfo);
		m_lfo = Wrap(m_lfo + P(kVibratoRate) * float(n) / Rate());
		const int heard = std::popcount(routing[3]);
		const float level = P(kLevel) * 0.32f / std::sqrt(float(heard));
		for (FmVoice &v : m_voices) {
			if (!v.Active())
				continue;
			std::array<float, kOperators> step, amount;
			const float base = audio::KeyFrequency(v.key + P(kTranspose)) * std::exp2(wobble) / Rate();
			for (size_t k = 0; k < kOperators; ++k) {
				step[k] = std::min(base * Op(k, kRatio) * std::exp2(Op(k, kDetune) / 1200.f), 0.49f);
				const bool carrier = (routing[3] >> k & 1u) != 0;
				const float a = Op(k, kAmount);
				// Porteuse : volume. Modulateur : indice, plus vif quand on frappe fort, bridé dans l'aigu.
				amount[k] = carrier ? a * a * Touch(v, P(kVelocity)) : a * a * 1.6f * Touch(v, P(kVelocity)) * std::min(1.f, 0.35f / step[k] / 6.f);
			}
			const float side = std::clamp((v.key - 60.f) / 36.f, -1.f, 1.f) * P(kSpread) * 0.6f;
			const float gl = level * v.pan.left * (1.f - std::max(side, 0.f)), gr = level * v.pan.right * (1.f + std::min(side, 0.f));
			for (size_t i = 0; i < n; ++i) {
				float mix = 0.f;
				for (size_t k = kOperators; k-- > 0;) {
					float push = 0.f;
					if (k == kOperators - 1)
						push = v.last * feedback;
					else
						for (size_t m = k + 1; m < kOperators; ++m)
							if (routing[k] >> m & 1u)
								push += v.out[m];
					const float x = Sine(v.phase[k] + push) * v.env[k].Next() * amount[k];
					v.phase[k] = Wrap(v.phase[k] + step[k]);
					if (k == kOperators - 1)
						v.last = 0.5f * (v.last + x);
					v.out[k] = x;
					if (routing[3] >> k & 1u)
						mix += x;
				}
				mix *= v.amp.Next();
				l[i] += mix * gl;
				r[i] += mix * gr;
			}
			// Toutes les porteuses éteintes : la voix se libère sans attendre le relâchement.
			bool alive = false;
			for (size_t k = 0; k < kOperators; ++k)
				alive = alive || ((routing[3] >> k & 1u) != 0 && v.env[k].Active() && (v.env[k].Value() > 1e-5f || Op(k, kSustain) > 0.f || v.env[k].Value() == 0.f));
			if (!alive)
				v.amp.Reset();
		}
	}

private:
	void Configure(FmVoice &v) noexcept {
		float longest = 0.005f;
		for (size_t k = 0; k < kOperators; ++k) {
			v.env[k].Configure(Rate(), Op(k, kAttack), Op(k, kDecay), Op(k, kSustain), Op(k, kRelease));
			longest = std::max(longest, Op(k, kRelease));
		}
		v.amp.Configure(Rate(), 0.0005f, 1.f, 1.f, longest * 2.f); // les opérateurs portent la forme, elle ne fait que clore
	}
	float m_lfo = 0.f;
};

} // namespace
