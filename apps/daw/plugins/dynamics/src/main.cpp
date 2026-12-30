// Dynamique : maximiseur, porte de bruit et dé-esseur. Le compresseur et le limiteur sont natifs.
#include <daw/plugins/dsp.hpp>

using namespace daw::plugin;

namespace {

constexpr Output kReduction[] = {{"reduction", View::Reduction, -24.f, 0.f, Unit::Decibel}};

/// Monte le niveau perçu : le seuil abaissé devient gain, un écrêtage doux arrondit les crêtes, un
/// limiteur à anticipation tient le plafond. Le relâchement s'allonge quand la réduction dure.
struct Maximizer final : Effect {
	static constexpr std::string_view kId = "maximizer", kCategory = "dynamics";
	enum : size_t { kThreshold, kCeiling, kRelease, kAdaptive, kWarmth };
	static constexpr Param kParams[] = {
		{"threshold", -24.f, 0.f, -6.f, Scale::Linear, Unit::Decibel},	   {"ceiling", -12.f, 0.f, -0.3f, Scale::Linear, Unit::Decibel},
		{"release", 0.005f, 1.f, 0.06f, Scale::Logarithmic, Unit::Seconds}, {"adaptive", 0.f, 1.f, 1.f, Scale::Toggle},
		{"warmth", 0.f, 1.f, 0.2f, Scale::Linear, Unit::Percent},
	};
	static constexpr std::span<const Output> kOutputs = kReduction;
	void Prepare() override { m_limiter.Prepare(); }
	void Reset() noexcept override {
		m_limiter.Reset();
		m_over[0].Clear();
		m_over[1].Clear();
		m_slow = 0.f;
	}
	[[nodiscard]] size_t Latency() const noexcept override { return LookaheadLimiter::Latency() + m_over[0].Latency(); }
	void Process(float *l, float *r, size_t n) noexcept override {
		const float ceiling = audio::FromDb(P(kCeiling)), warmth = P(kWarmth);
		m_gain.Begin(audio::FromDb(-P(kThreshold)), n, Rate());
		const float knee = 1.f - 0.6f * warmth;
		const auto soften = [&](float x) { return warmth <= 0.f ? x : audio::SoftClip(x * 0.5f, knee) * 2.f; }; // jusqu'à +6 dB au-dessus du plafond
		float lowest = 1.f;
		for (size_t i = 0; i < n; ++i) {
			const float gain = m_gain.Next();
			l[i] = m_over[0].Process(l[i] * gain, soften) * ceiling;
			r[i] = m_over[1].Process(r[i] * gain, soften) * ceiling;
			const float seconds = P(kRelease) * (On(kAdaptive) ? 1.f + 6.f * m_slow : 1.f);
			const float applied = m_limiter.Step(l[i], r[i], ceiling, 1.f - std::exp(-1.f / (seconds * Rate())));
			m_slow += ((1.f - applied) - m_slow) / (0.4f * Rate());
			lowest = std::min(lowest, applied);
		}
		Show(0, audio::ToDb(lowest));
	}

private:
	LookaheadLimiter m_limiter;
	std::array<audio::Oversampler, 2> m_over{audio::Oversampler(1), audio::Oversampler(1)};
	Ramp m_gain;
	float m_slow = 0.f;
};

struct Gate final : Effect {
	static constexpr std::string_view kId = "gate", kCategory = "dynamics";
	enum : size_t { kThreshold, kHysteresis, kRange, kAttack, kHold, kRelease, kLowCut, kHighCut };
	static constexpr Param kParams[] = {
		{"threshold", -80.f, 0.f, -40.f, Scale::Linear, Unit::Decibel},	 {"hysteresis", 0.f, 24.f, 4.f, Scale::Linear, Unit::Decibel},
		{"range", -90.f, 0.f, -60.f, Scale::Linear, Unit::Decibel},		 {"attack", 0.0001f, 0.1f, 0.001f, Scale::Logarithmic, Unit::Seconds},
		{"hold", 0.001f, 2.f, 0.05f, Scale::Logarithmic, Unit::Seconds}, {"release", 0.005f, 4.f, 0.15f, Scale::Logarithmic, Unit::Seconds},
		{"low_cut", 20.f, 2000.f, 20.f, Scale::Logarithmic, Unit::Hertz, {}, "detection"}, {"high_cut", 500.f, 20000.f, 20000.f, Scale::Logarithmic, Unit::Hertz, {}, "detection"},
	};
	static constexpr std::span<const Output> kOutputs = kReduction;
	void Reset() noexcept override {
		m_low.Reset();
		m_high.Reset();
		m_level.Reset();
		m_gain = 0.f;
		m_hold = 0;
		m_open = false;
	}
	void Process(float *l, float *r, size_t n) noexcept override {
		m_low.Set(audio::BiQuadKind::HighPass, Rate(), P(kLowCut), 0.7071f);
		m_high.Set(audio::BiQuadKind::LowPass, Rate(), P(kHighCut), 0.7071f);
		m_level.Configure(Rate(), 0.0002f, 0.02f);
		const float open = audio::FromDb(P(kThreshold)), close = audio::FromDb(P(kThreshold) - P(kHysteresis)), floor = P(kRange) <= -89.f ? 0.f : audio::FromDb(P(kRange));
		const float attack = 1.f - std::exp(-3.f / (P(kAttack) * Rate())), release = 1.f - std::exp(-3.f / (P(kRelease) * Rate()));
		const auto hold = size_t(P(kHold) * Rate());
		for (size_t i = 0; i < n; ++i) {
			const float level = m_level.Next(std::fabs(m_high.Left(m_low.Left(0.5f * (l[i] + r[i])))));
			if (level > open) {
				m_open = true;
				m_hold = hold;
			} else if (level > close && m_open) {
				m_hold = hold;
			} else if (m_hold > 0) {
				--m_hold;
			} else {
				m_open = false;
			}
			const float target = m_open ? 1.f : floor;
			m_gain += (target - m_gain) * (target > m_gain ? attack : release);
			l[i] *= m_gain;
			r[i] *= m_gain;
		}
		Show(0, audio::ToDb(m_gain));
	}

private:
	SmoothFilter m_low, m_high;
	Follower m_level;
	float m_gain = 0.f;
	size_t m_hold = 0;
	bool m_open = false;
};

/// Atténue les sifflantes : seule la bande aiguë baisse, quand elle domine le reste de la voix.
struct DeEsser final : Effect {
	static constexpr std::string_view kId = "deesser", kCategory = "dynamics";
	enum : size_t { kFreq, kThreshold, kRange, kRelease, kListen };
	static constexpr Param kParams[] = {
		{"freq", 2000.f, 14000.f, 6000.f, Scale::Logarithmic, Unit::Hertz}, {"threshold", -40.f, 6.f, -14.f, Scale::Linear, Unit::Decibel},
		{"range", 0.f, 24.f, 10.f, Scale::Linear, Unit::Decibel},			 {"release", 0.01f, 0.5f, 0.06f, Scale::Logarithmic, Unit::Seconds},
		{"listen", 0.f, 1.f, 0.f, Scale::Toggle},
	};
	static constexpr std::span<const Output> kOutputs = kReduction;
	void Reset() noexcept override {
		m_split.Reset();
		m_split2.Reset();
		m_high.Reset();
		m_full.Reset(1e-4f);
		m_reduction = 0.f;
	}
	void Process(float *l, float *r, size_t n) noexcept override {
		m_split.Set(audio::BiQuadKind::HighPass, Rate(), P(kFreq), 0.7071f);
		m_split2.Set(audio::BiQuadKind::HighPass, Rate(), P(kFreq), 0.7071f);
		m_high.Configure(Rate(), 0.0005f, 0.01f);
		m_full.Configure(Rate(), 0.005f, 0.2f);
		const float attack = 1.f - std::exp(-1.f / (0.0008f * Rate())), release = 1.f - std::exp(-1.f / (P(kRelease) * Rate()));
		const bool listen = On(kListen);
		for (size_t i = 0; i < n; ++i) {
			const float hl = m_split2.Left(m_split.Left(l[i])), hr = m_split2.Right(m_split.Right(r[i]));
			const float high = m_high.Next(0.5f * (std::fabs(hl) + std::fabs(hr))), full = m_full.Next(0.5f * (std::fabs(l[i]) + std::fabs(r[i])));
			// Niveau de la bande rapporté à la voix : le réglage ne dépend pas du volume d'entrée.
			const float over = high > 1e-4f ? audio::ToDb(high / std::max(full, 1e-4f)) - P(kThreshold) : 0.f;
			const float wanted = std::clamp(over, 0.f, P(kRange));
			m_reduction += (wanted - m_reduction) * (wanted > m_reduction ? attack : release);
			const float cut = 1.f - audio::FromDb(-m_reduction);
			l[i] = listen ? hl : l[i] - hl * cut;
			r[i] = listen ? hr : r[i] - hr * cut;
		}
		Show(0, -m_reduction);
	}

private:
	SmoothFilter m_split, m_split2;
	Follower m_high, m_full;
	float m_reduction = 0.f;
};

} // namespace

DAW_PLUGIN(Maximizer, Gate, DeEsser)
