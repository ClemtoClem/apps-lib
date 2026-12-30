// Modulation : flanger, phaser, trémolo et vibrato. Chaque balayage peut suivre le tempo.
#include <daw/plugins/sdk.hpp>

using namespace daw::plugin;

namespace {

constexpr std::string_view kShapes[] = {"sine", "triangle", "square", "sawtooth"};

/// Forme d'onde lente, −1…1.
float Shape(int shape, float phase) noexcept {
	phase -= std::floor(phase);
	switch (shape) {
	case 1: return 1.f - 4.f * std::fabs(phase - 0.5f);
	case 2: return std::tanh(8.f * std::sin(kTwoPi * phase)); // fronts adoucis : pas de clic
	case 3: { // dent de scie au retour arrondi
		constexpr float kBack = 0.04f;
		return phase < 1.f - kBack ? 1.f - 2.f * phase / (1.f - kBack) : -1.f + 2.f * (phase - (1.f - kBack)) / kBack;
	}
	default: return std::sin(kTwoPi * phase);
	}
}

/// Phase du balayage : vitesse libre, ou calée sur les temps du morceau.
class Sweep {
public:
	/// Prépare un bloc ; `sync` : balayage par division rythmique.
	void Begin(bool sync, float hz, int division, const Transport &time, float rate) noexcept {
		if (sync) {
			const double beats = double(DivisionBeats(division));
			m_step = float(double(time.bpm) / 60.0 / beats / double(rate));
			if (time.playing) { // la phase suit la position : un retour en arrière rejoue le même son
				const double cycles = time.beat / beats;
				m_phase = float(cycles - std::floor(cycles));
			}
		} else {
			m_step = hz / rate;
		}
	}
	[[nodiscard]] float Next() noexcept {
		const float now = m_phase;
		m_phase += m_step;
		m_phase -= std::floor(m_phase);
		return now;
	}
	void Reset() noexcept { m_phase = 0.f; }

private:
	float m_phase = 0.f, m_step = 0.f;
};

/// Passe-tout du premier ordre, brique du phaser.
class AllPass {
public:
	[[nodiscard]] float Step(float x, float a) noexcept {
		const float y = a * x + m_state;
		m_state = x - a * y;
		return y;
	}
	void Reset() noexcept { m_state = 0.f; }

private:
	float m_state = 0.f;
};

struct Flanger final : Effect {
	static constexpr std::string_view kId = "flanger", kCategory = "modulation";
	static constexpr float kMix = 0.5f;
	enum : size_t { kSync, kRate, kDivision, kDepth, kTime, kFeedback, kSpread };
	static constexpr Param kParams[] = {
		{"sync", 0.f, 1.f, 0.f, Scale::Toggle},
		{"rate", 0.02f, 10.f, 0.25f, Scale::Logarithmic, Unit::Hertz},
		{"division", 0.f, 11.f, 1.f, Scale::Choice, Unit::None, kDivisions},
		{"depth", 0.f, 1.f, 0.7f, Scale::Linear, Unit::Percent},
		{"time", 0.0002f, 0.01f, 0.002f, Scale::Logarithmic, Unit::Seconds},
		{"feedback", -0.95f, 0.95f, 0.5f, Scale::Linear, Unit::Percent},
		{"spread", 0.f, 1.f, 0.5f, Scale::Linear, Unit::Percent},
	};
	void Prepare() override {
		for (audio::DelayLine &d : m_lines)
			d = audio::DelayLine(size_t(Rate() * 0.022f) + 4);
	}
	void Reset() noexcept override {
		for (audio::DelayLine &d : m_lines)
			d.Clear();
		m_back[0] = m_back[1] = 0.f;
		m_sweep.Reset();
	}
	void Process(float *l, float *r, size_t n) noexcept override {
		m_sweep.Begin(On(kSync), P(kRate), Int(kDivision), Time(), Rate());
		m_base.Begin(P(kTime) * Rate(), n, Rate());
		m_depth.Begin(P(kDepth), n, Rate());
		const float feedback = P(kFeedback), spread = P(kSpread) * 0.5f;
		for (size_t i = 0; i < n; ++i) {
			const float phase = m_sweep.Next(), base = m_base.Next(), depth = m_depth.Next();
			float *const channel[2] = {l + i, r + i};
			for (size_t c = 0; c < 2; ++c) {
				const float lfo = 0.5f + 0.5f * std::sin(kTwoPi * (phase + float(c) * spread));
				m_lines[c].Write(*channel[c] + m_back[c] * feedback);
				m_back[c] = m_lines[c].Tap(base * (1.f + depth * lfo) + 1.f);
				*channel[c] = m_back[c];
			}
		}
	}

private:
	std::array<audio::DelayLine, 2> m_lines;
	std::array<float, 2> m_back{};
	Sweep m_sweep;
	Ramp m_base, m_depth;
};

struct Phaser final : Effect {
	static constexpr std::string_view kId = "phaser", kCategory = "modulation";
	static constexpr float kMix = 0.5f;
	static constexpr std::string_view kStageCounts[] = {"4", "6", "8", "12"};
	enum : size_t { kSync, kRate, kDivision, kDepth, kCenter, kStages, kFeedback, kSpread };
	static constexpr Param kParams[] = {
		{"sync", 0.f, 1.f, 0.f, Scale::Toggle},
		{"rate", 0.02f, 10.f, 0.4f, Scale::Logarithmic, Unit::Hertz},
		{"division", 0.f, 11.f, 1.f, Scale::Choice, Unit::None, kDivisions},
		{"depth", 0.f, 1.f, 0.7f, Scale::Linear, Unit::Percent},
		{"center", 100.f, 6000.f, 900.f, Scale::Logarithmic, Unit::Hertz},
		{"stages", 0.f, 3.f, 1.f, Scale::Choice, Unit::None, kStageCounts},
		{"feedback", -0.9f, 0.9f, 0.4f, Scale::Linear, Unit::Percent},
		{"spread", 0.f, 1.f, 0.4f, Scale::Linear, Unit::Percent},
	};
	void Reset() noexcept override {
		for (auto &c : m_stages)
			for (AllPass &s : c)
				s.Reset();
		m_back[0] = m_back[1] = 0.f;
		m_sweep.Reset();
	}
	void Process(float *l, float *r, size_t n) noexcept override {
		constexpr size_t kCounts[] = {4, 6, 8, 12};
		const size_t stages = kCounts[size_t(std::clamp(Int(kStages), 0, 3))];
		m_sweep.Begin(On(kSync), P(kRate), Int(kDivision), Time(), Rate());
		const float depth = P(kDepth) * 2.f, feedback = P(kFeedback), spread = P(kSpread) * 0.5f, center = P(kCenter);
		for (size_t i = 0; i < n; ++i) {
			const float phase = m_sweep.Next();
			float *const channel[2] = {l + i, r + i};
			for (size_t c = 0; c < 2; ++c) {
				if (i % 8 == 0) { // coefficient recalculé six mille fois par seconde : inaudible, bien moins cher
					const float hz = std::clamp(center * std::exp2(depth * std::sin(kTwoPi * (phase + float(c) * spread))), 30.f, Rate() * 0.45f);
					const float t = std::tan(0.5f * kTwoPi * hz / Rate());
					m_coefficient[c] = (t - 1.f) / (t + 1.f);
				}
				float x = *channel[c] + m_back[c] * feedback;
				for (size_t s = 0; s < stages; ++s)
					x = m_stages[c][s].Step(x, m_coefficient[c]);
				m_back[c] = x;
				*channel[c] = x;
			}
		}
	}

private:
	std::array<std::array<AllPass, 12>, 2> m_stages{};
	std::array<float, 2> m_back{}, m_coefficient{};
	Sweep m_sweep;
};

struct Tremolo final : Effect {
	static constexpr std::string_view kId = "tremolo", kCategory = "modulation";
	enum : size_t { kSync, kRate, kDivision, kShape, kDepth, kPan };
	static constexpr Param kParams[] = {
		{"sync", 0.f, 1.f, 0.f, Scale::Toggle},
		{"rate", 0.1f, 30.f, 5.f, Scale::Logarithmic, Unit::Hertz},
		{"division", 0.f, 11.f, 7.f, Scale::Choice, Unit::None, kDivisions},
		{"shape", 0.f, 3.f, 0.f, Scale::Choice, Unit::None, kShapes},
		{"depth", 0.f, 1.f, 0.6f, Scale::Linear, Unit::Percent},
		{"auto_pan", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent}, // 1 : les deux côtés en opposition
	};
	void Reset() noexcept override { m_sweep.Reset(); }
	void Process(float *l, float *r, size_t n) noexcept override {
		m_sweep.Begin(On(kSync), P(kRate), Int(kDivision), Time(), Rate());
		m_depth.Begin(P(kDepth), n, Rate());
		const int shape = Int(kShape);
		const float shift = P(kPan) * 0.5f;
		for (size_t i = 0; i < n; ++i) {
			const float phase = m_sweep.Next(), depth = m_depth.Next();
			l[i] *= 1.f - depth * (0.5f - 0.5f * Shape(shape, phase));
			r[i] *= 1.f - depth * (0.5f - 0.5f * Shape(shape, phase + shift));
		}
	}

private:
	Sweep m_sweep;
	Ramp m_depth;
};

struct Vibrato final : Effect {
	static constexpr std::string_view kId = "vibrato", kCategory = "modulation";
	enum : size_t { kSync, kRate, kDivision, kDepth, kSpread };
	static constexpr Param kParams[] = {
		{"sync", 0.f, 1.f, 0.f, Scale::Toggle},
		{"rate", 0.1f, 14.f, 5.5f, Scale::Logarithmic, Unit::Hertz},
		{"division", 0.f, 11.f, 7.f, Scale::Choice, Unit::None, kDivisions},
		{"depth", 0.f, 100.f, 25.f, Scale::Linear, Unit::Cents},
		{"spread", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent},
	};
	void Prepare() override {
		for (audio::DelayLine &d : m_lines)
			d = audio::DelayLine(size_t(Rate() * kLongest) + 4);
	}
	void Reset() noexcept override {
		for (audio::DelayLine &d : m_lines)
			d.Clear();
		m_sweep.Reset();
	}
	void Process(float *l, float *r, size_t n) noexcept override {
		const bool sync = On(kSync);
		const float hz = sync ? Time().bpm / 60.f / DivisionBeats(Int(kDivision)) : P(kRate);
		m_sweep.Begin(sync, hz, Int(kDivision), Time(), Rate());
		// Un retard d·sin(ωt) dévie la hauteur de d·ω : l'amplitude rend le nombre de centièmes demandé.
		const float deviation = std::exp2(P(kDepth) / 1200.f) - 1.f;
		m_swing.Begin(std::min(deviation / (kTwoPi * std::max(hz, 0.01f)), kLongest * 0.49f) * Rate(), n, Rate(), 0.05f);
		const float spread = P(kSpread) * 0.5f;
		for (size_t i = 0; i < n; ++i) {
			const float phase = m_sweep.Next(), swing = m_swing.Next();
			m_lines[0].Write(l[i]);
			m_lines[1].Write(r[i]);
			l[i] = m_lines[0].Tap(swing * (1.f + std::sin(kTwoPi * phase)) + 1.f);
			r[i] = m_lines[1].Tap(swing * (1.f + std::sin(kTwoPi * (phase + spread))) + 1.f);
		}
	}

private:
	static constexpr float kLongest = 0.05f; ///< secondes
	std::array<audio::DelayLine, 2> m_lines;
	Sweep m_sweep;
	Ramp m_swing;
};

} // namespace

DAW_PLUGIN(Flanger, Phaser, Tremolo, Vibrato)
