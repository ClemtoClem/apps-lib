#pragma once
// Cordes de synthèse des années 1970 : octaves divisées et triple chœur.
#include "common.hpp"

namespace {

struct EnsembleVoice : PolyVoice {
	std::array<float, 4> phase{};
};

/// Quatre jeux d'octaves aux phases libres ; l'épaisseur vient du chœur à trois lignes, pas des oscillateurs.
struct StringMachine final : Polyphonic<EnsembleVoice, 24> {
	static constexpr std::string_view kId = "string_machine", kCategory = "synth";
	enum : size_t { kBass, kCello, kViola, kViolin, kBrightness, kAttack, kRelease, kEnsemble, kSpeed, kPhaser, kSpread, kVelocity, kLevel };
	static constexpr Param kParams[] = {
		{"foot_16", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "stops"},
		{"foot_8", 0.f, 1.f, 0.7f, Scale::Linear, Unit::Percent, {}, "stops"},
		{"foot_4", 0.f, 1.f, 0.6f, Scale::Linear, Unit::Percent, {}, "stops"},
		{"foot_2", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "stops"},
		{"brightness", 0.f, 1.f, 0.55f, Scale::Linear, Unit::Percent, {}, "tone"},
		{"attack", 0.001f, 8.f, 0.12f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"release", 0.005f, 8.f, 0.7f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"ensemble", 0.f, 1.f, 0.8f, Scale::Linear, Unit::Percent, {}, "modulation"},
		{"speed", 0.25f, 4.f, 1.f, Scale::Logarithmic, Unit::None, {}, "modulation"},
		{"phaser", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "modulation"},
		{"spread", 0.f, 1.f, 0.8f, Scale::Linear, Unit::Percent, {}, "output"},
		{"velocity", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "output"},
		{"level", 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain, {}, "output"},
	};

	void Prepare() override {
		static const WaveBank shared = [] {
			WaveBank bank;
			bank.Build(1, [](size_t, std::span<audio::Complex> bins) {
				for (size_t h = 1; h <= WaveBank::kHarmonics; ++h)
					bins[h] = {0.f, -1.f / float(h)};
			});
			return bank;
		}();
		m_saw = &shared;
		for (audio::DelayLine &d : m_lines)
			d = audio::DelayLine(size_t(Rate() * 0.02f) + 4);
	}
	void Reset() noexcept override {
		Polyphonic::Reset();
		for (audio::DelayLine &d : m_lines)
			d.Clear();
		for (SmoothFilter &f : m_tone)
			f.Reset();
		m_stage = {};
		m_random = Random(1974);
		m_slow = m_fast = m_sweep = 0.f;
	}
	void Update() noexcept override {
		for (EnsembleVoice &v : m_voices)
			if (v.Active())
				v.amp.Configure(Rate(), P(kAttack), 1.f, 1.f, P(kRelease));
	}
	void Start(EnsembleVoice &v, bool stolen) noexcept override {
		v.amp.Configure(Rate(), P(kAttack), 1.f, 1.f, P(kRelease));
		if (!stolen)
			for (float &p : v.phase)
				p = m_random.Unit();
	}
	void Render(float *l, float *r, size_t n) noexcept override {
		std::array<float, kBlock> left{}, right{};
		constexpr float kFeet[] = {0.5f, 1.f, 2.f, 4.f};
		for (EnsembleVoice &v : m_voices) {
			if (!v.Active())
				continue;
			std::array<float, kBlock> sum{};
			for (size_t k = 0; k < std::size(kFeet); ++k) {
				const float level = P(kBass + k), step = std::min(audio::KeyFrequency(v.key) * kFeet[k] / Rate(), 0.45f);
				if (level <= 0.f)
					continue;
				const float *table = m_saw->Table(0, WaveBank::Mip(step));
				float phase = v.phase[k];
				for (size_t i = 0; i < n; ++i) {
					sum[i] += WaveBank::Read(table, phase) * level;
					phase += step;
					phase -= phase >= 1.f ? 1.f : 0.f;
				}
				v.phase[k] = phase;
			}
			const float gain = Touch(v, P(kVelocity)) * 0.3f;
			for (size_t i = 0; i < n; ++i) {
				const float x = sum[i] * v.amp.Next() * gain;
				left[i] += x * v.pan.left;
				right[i] += x * v.pan.right;
			}
		}
		m_tone[0].Set(audio::BiQuadKind::HighPass, Rate(), 90.f, 0.7f);
		m_tone[1].Set(audio::BiQuadKind::Peak, Rate(), 2400.f, 0.6f, (P(kBrightness) - 0.4f) * 8.f);
		m_tone[2].Set(audio::BiQuadKind::LowPass, Rate(), 1200.f * std::exp2(P(kBrightness) * 3.6f), 0.7f);
		for (SmoothFilter &f : m_tone)
			f.Process(left.data(), right.data(), n);
		if (P(kPhaser) > 0.f)
			Phase(left.data(), right.data(), n);
		// Trois lignes à 120° ; chacune mêle une ondulation lente et une rapide.
		const float wet = P(kEnsemble), slow = 0.63f * P(kSpeed) / Rate(), fast = 6.1f * P(kSpeed) / Rate(), ms = Rate() * 0.001f;
		const float narrow = 0.5f - 0.5f * P(kSpread), level = P(kLevel);
		for (size_t i = 0; i < n; ++i) {
			const float dry = 0.5f * (left[i] + right[i]);
			std::array<float, 3> tap;
			for (size_t k = 0; k < 3; ++k) {
				const float turn = float(k) / 3.f;
				m_lines[k].Write(dry);
				tap[k] = m_lines[k].Tap(ms * (6.f + 2.6f * Sine(m_slow + turn) + 0.32f * Sine(m_fast + turn)));
			}
			m_slow = Wrap(m_slow + slow);
			m_fast = Wrap(m_fast + fast);
			const float a = left[i] * (1.f - wet) + wet * 0.62f * (tap[0] + tap[1]), b = right[i] * (1.f - wet) + wet * 0.62f * (tap[1] + tap[2]);
			l[i] += level * (a + (b - a) * narrow);
			r[i] += level * (b + (a - b) * narrow);
		}
	}

private:
	/// Quatre passe-tout balayés lentement.
	void Phase(float *l, float *r, size_t n) noexcept {
		const float hz = 700.f * std::exp2(1.6f * Sine(m_sweep)), t = std::tan(3.14159265f * hz / Rate()), a = (t - 1.f) / (t + 1.f);
		m_sweep = Wrap(m_sweep + 0.22f * P(kSpeed) * float(n) / Rate());
		const std::array<float *, 2> side = {l, r};
		for (size_t c = 0; c < 2; ++c)
			for (size_t i = 0; i < n; ++i) {
				float x = side[c][i];
				for (float &z : m_stage[c]) {
					const float y = a * x + z;
					z = x - a * y;
					x = y;
				}
				side[c][i] = (side[c][i] + x * P(kPhaser)) / (1.f + 0.4f * P(kPhaser));
			}
	}

	const WaveBank *m_saw = nullptr;
	std::array<audio::DelayLine, 3> m_lines{audio::DelayLine(8), audio::DelayLine(8), audio::DelayLine(8)};
	std::array<SmoothFilter, 3> m_tone;
	std::array<std::array<float, 4>, 2> m_stage{};
	Random m_random{1974};
	float m_slow = 0.f, m_fast = 0.f, m_sweep = 0.f;
};

} // namespace
