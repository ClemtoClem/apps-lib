#pragma once
// Synthèse additive : trente-deux partiels dont l'accord, la pente et la vie se règlent ensemble.
#include "common.hpp"

namespace {

struct PartialVoice : PolyVoice {
	static constexpr size_t kPartials = 32;
	alignas(16) std::array<float, kPartials> re{}, im{};
	std::array<float, kPartials> level{}, twinkle{}, place{};
	float age = 0.f;
};

struct Additive final : Polyphonic<PartialVoice, 12> {
	static constexpr std::string_view kId = "additive", kCategory = "synth";
	enum : size_t { kPartialsParam, kTilt, kOdd, kStretch, kGather, kShimmer, kShimmerRate, kUnfold, kFade, kAttack, kDecay, kSustain, kRelease, kSpread, kVelocity, kLevel };
	static constexpr Param kParams[] = {
		{"partials", 1.f, 32.f, 20.f, Scale::Integer, Unit::None, {}, "partials"},
		{"tilt", -18.f, 0.f, -6.f, Scale::Linear, Unit::Decibel, {}, "partials"}, // par octave
		{"odd_even", 0.f, 1.f, 0.5f, Scale::Linear, Unit::Percent, {}, "partials"}, // 0 : pairs seuls, 1 : impairs seuls
		{"stretch", -1.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "partials"}, // au-dessus de zéro : cloche
		{"detune", 0.f, 50.f, 2.f, Scale::Linear, Unit::Cents, {}, "partials"},
		{"shimmer", 0.f, 1.f, 0.3f, Scale::Linear, Unit::Percent, {}, "modulation"}, // chaque partiel respire à son rythme
		{"shimmer_rate", 0.05f, 8.f, 0.5f, Scale::Logarithmic, Unit::Hertz, {}, "modulation"},
		{"unfold", 0.f, 8.f, 0.3f, Scale::Linear, Unit::Seconds, {}, "modulation"}, // retard du dernier partiel sur le premier
		{"fade_highs", 0.f, 1.f, 0.3f, Scale::Linear, Unit::Percent, {}, "modulation"},
		{"attack", 0.001f, 8.f, 0.02f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"decay", 0.005f, 8.f, 1.5f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"sustain", 0.f, 1.f, 0.6f, Scale::Linear, Unit::Percent, {}, "envelope"},
		{"release", 0.005f, 8.f, 0.6f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"spread", 0.f, 1.f, 0.6f, Scale::Linear, Unit::Percent, {}, "output"},
		{"velocity", 0.f, 1.f, 0.6f, Scale::Linear, Unit::Percent, {}, "output"},
		{"level", 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain, {}, "output"},
	};

	void Reset() noexcept override {
		Polyphonic::Reset();
		m_random = Random(3232);
	}
	void Update() noexcept override {
		for (PartialVoice &v : m_voices)
			if (v.Active())
				v.amp.Configure(Rate(), P(kAttack), P(kDecay), P(kSustain), P(kRelease));
	}
	void Start(PartialVoice &v, bool stolen) noexcept override {
		v.amp.Configure(Rate(), P(kAttack), P(kDecay), P(kSustain), P(kRelease));
		v.age = 0.f;
		for (size_t k = 0; k < PartialVoice::kPartials; ++k) {
			const float phase = m_random.Unit();
			if (!stolen) {
				v.re[k] = std::cos(kTwoPi * phase);
				v.im[k] = std::sin(kTwoPi * phase);
				v.level[k] = 0.f;
			}
			v.twinkle[k] = m_random.Unit();
			v.place[k] = m_random.Signed();
		}
	}
	void Render(float *l, float *r, size_t n) noexcept override {
		const auto count = size_t(std::clamp(Int(kPartialsParam), 1, int(PartialVoice::kPartials)));
		const float even = std::min(2.f - 2.f * P(kOdd), 1.f), odd = std::min(2.f * P(kOdd), 1.f), bend = P(kStretch) * std::fabs(P(kStretch)) * 0.35f;
		std::array<float, PartialVoice::kPartials> weight{};
		float power = 0.f;
		for (size_t k = 0; k < count; ++k) {
			weight[k] = audio::FromDb(P(kTilt) * std::log2(float(k + 1))) * (k == 0 ? 1.f : k % 2 == 0 ? odd : even);
			power += weight[k] * weight[k];
		}
		const float scale = 0.34f / std::sqrt(std::max(power, 1e-6f)) * P(kLevel);
		for (PartialVoice &v : m_voices) {
			if (!v.Active())
				continue;
			const float hz = audio::KeyFrequency(v.key), force = Touch(v, P(kVelocity));
			alignas(16) std::array<float, PartialVoice::kPartials> cs, sn{}, gl{}, gr{}, step{};
			cs.fill(1.f); // un partiel hors service garde sa phase
			for (size_t k = 0; k < count; ++k) {
				const float h = float(k + 1), f = hz * std::pow(h, 1.f + bend) * std::exp2(P(kGather) * v.place[k] * (k == 0 ? 0.f : 1.f) / 1200.f), turn = kTwoPi * f / Rate();
				cs[k] = std::cos(turn);
				sn[k] = std::sin(turn);
				const float late = P(kUnfold) * float(k) / 32.f, rise = std::clamp((v.age - late) / (0.02f + late * 0.5f), 0.f, 1.f);
				const float breathe = 1.f - P(kShimmer) * (0.5f + 0.5f * Sine(Wrap(v.twinkle[k] + v.age * P(kShimmerRate) * (0.6f + 0.8f * std::fabs(v.place[k])))));
				const float gone = std::exp(-v.age * P(kFade) * float(k) * 0.35f), target = f < Rate() * 0.45f ? weight[k] * rise * breathe * gone * scale * std::pow(force, 1.f + 0.05f * float(k)) : 0.f;
				step[k] = (target - v.level[k]) / float(n);
				const audio::StereoGain pan = audio::Pan(k == 0 ? 0.f : v.place[k] * P(kSpread));
				gl[k] = pan.left * 1.414f;
				gr[k] = pan.right * 1.414f;
			}
			for (size_t i = 0; i < n; ++i) {
				std::array<float, 8> a{}, b{};
				for (size_t p = 0; p < count; p += 8)
					for (size_t q = 0; q < 8; ++q) {
						const size_t k = p + q;
						const float re = v.re[k] * cs[k] - v.im[k] * sn[k], im = v.re[k] * sn[k] + v.im[k] * cs[k];
						v.re[k] = re;
						v.im[k] = im;
						v.level[k] += step[k];
						a[q] += im * v.level[k] * gl[k];
						b[q] += im * v.level[k] * gr[k];
					}
				float x = 0.f, y = 0.f;
				for (size_t q = 0; q < 8; ++q) {
					x += a[q];
					y += b[q];
				}
				const float env = v.amp.Next();
				l[i] += x * env * v.pan.left;
				r[i] += y * env * v.pan.right;
			}
			for (size_t k = 0; k < count; ++k) { // la rotation dérive : on la ramène sur le cercle
				const float fix = 1.5f - 0.5f * (v.re[k] * v.re[k] + v.im[k] * v.im[k]);
				v.re[k] *= fix;
				v.im[k] *= fix;
			}
			v.age += float(n) / Rate();
		}
	}

private:
	Random m_random{3232};
};

} // namespace
