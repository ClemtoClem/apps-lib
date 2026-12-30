// Stéréo : élargisseur et balance. Le corrélateur de phase est dans « metering ».
#include <daw/plugins/dsp.hpp>

using namespace daw::plugin;

namespace {

constexpr Output kCorrelation[] = {{"correlation", View::Value, -1.f, 1.f}};

/// Corrélation gauche-droite lissée : 1 mono, 0 sans rapport, −1 opposition (disparaît en mono).
class Correlator {
public:
	void Push(const float *l, const float *r, size_t n, float rate) noexcept {
		const float k = 1.f - std::exp(-1.f / (0.15f * rate));
		for (size_t i = 0; i < n; ++i) {
			m_cross += (l[i] * r[i] - m_cross) * k;
			m_left += (l[i] * l[i] - m_left) * k;
			m_right += (r[i] * r[i] - m_right) * k;
		}
	}
	[[nodiscard]] float Value() const noexcept {
		const float power = std::sqrt(m_left * m_right);
		return power < 1e-9f ? 0.f : std::clamp(m_cross / power, -1.f, 1.f);
	}
	void Reset() noexcept { m_cross = m_left = m_right = 0.f; }

private:
	float m_cross = 0.f, m_left = 0.f, m_right = 0.f;
};

struct Widener final : Effect {
	static constexpr std::string_view kId = "widener", kCategory = "stereo";
	enum : size_t { kWidth, kLowMono, kDecorrelate, kHaas };
	static constexpr Param kParams[] = {
		{"width", 0.f, 2.f, 1.4f, Scale::Linear, Unit::Percent},
		{"low_mono", 20.f, 500.f, 120.f, Scale::Logarithmic, Unit::Hertz}, // sous cette fréquence, le grave reste au centre
		{"decorrelate", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent},
		{"haas", -0.03f, 0.03f, 0.f, Scale::Linear, Unit::Seconds}, // retard d'un côté
	};
	static constexpr std::span<const Output> kOutputs = kCorrelation;
	void Prepare() override {
		for (audio::DelayLine &d : m_late)
			d = audio::DelayLine(size_t(Rate() * 0.03f) + 4);
		for (size_t k = 0; k < kStages; ++k)
			m_spread[k] = audio::DelayLine(size_t(Rate() * kTimes[k]) + 2);
	}
	void Reset() noexcept override {
		for (audio::DelayLine &d : m_late)
			d.Clear();
		for (audio::DelayLine &d : m_spread)
			d.Clear();
		m_bass.Reset();
		m_correlator.Reset();
	}
	void Process(float *l, float *r, size_t n) noexcept override {
		m_width.Begin(P(kWidth), n, Rate());
		m_amount.Begin(P(kDecorrelate), n, Rate());
		m_delay.Begin(P(kHaas) * Rate(), n, Rate(), 0.05f);
		m_bass.Set(audio::BiQuadKind::HighPass, Rate(), P(kLowMono), 0.7071f);
		for (size_t i = 0; i < n; ++i) {
			const float mid = 0.5f * (l[i] + r[i]);
			float side = m_bass.Left(0.5f * (l[i] - r[i])) * m_width.Next();
			float diffuse = mid; // passe-tout en série : même couleur, phases brouillées
			for (size_t k = 0; k < kStages; ++k) {
				const float back = m_spread[k].Tap(kTimes[k] * Rate()), in = diffuse + back * 0.55f;
				m_spread[k].Write(in);
				diffuse = back - in * 0.55f;
			}
			side += m_bass.Right(diffuse) * m_amount.Next() * 0.6f;
			const float delay = m_delay.Next();
			m_late[0].Write(mid + side);
			m_late[1].Write(mid - side);
			l[i] = m_late[0].Tap(std::max(-delay, 0.f));
			r[i] = m_late[1].Tap(std::max(delay, 0.f));
		}
		m_correlator.Push(l, r, n, Rate());
		Show(0, m_correlator.Value());
	}

private:
	static constexpr size_t kStages = 3;
	static constexpr float kTimes[kStages] = {0.0047f, 0.0083f, 0.0121f};
	std::array<audio::DelayLine, 2> m_late;
	std::array<audio::DelayLine, kStages> m_spread;
	SmoothFilter m_bass;
	Correlator m_correlator;
	Ramp m_width, m_amount, m_delay;
};

struct Balance final : Effect {
	static constexpr std::string_view kId = "balance", kCategory = "stereo";
	static constexpr std::string_view kModes[] = {"balance", "constant_power", "stereo_pan"};
	static constexpr std::string_view kSources[] = {"stereo", "swapped", "mono", "left_only", "right_only", "mid_only", "side_only"};
	enum : size_t { kSource, kMode, kPan, kInvertLeft, kInvertRight, kGain };
	static constexpr Param kParams[] = {
		{"source", 0.f, 6.f, 0.f, Scale::Choice, Unit::None, kSources}, {"mode", 0.f, 2.f, 0.f, Scale::Choice, Unit::None, kModes},
		{"pan", -1.f, 1.f, 0.f, Scale::Linear, Unit::Pan},				 {"invert_left", 0.f, 1.f, 0.f, Scale::Toggle},
		{"invert_right", 0.f, 1.f, 0.f, Scale::Toggle},				 {"level", 0.f, 2.f, 1.f, Scale::Fader, Unit::Gain},
	};
	static constexpr std::span<const Output> kOutputs = kCorrelation;
	void Reset() noexcept override {
		m_correlator.Reset();
		for (Ramp &g : m_gains)
			g.Forget();
	}
	void Process(float *l, float *r, size_t n) noexcept override {
		// Tout réglage est une matrice 2×2 : lissée, elle change de mode sans clic.
		float a = 1.f, b = 0.f, c = 0.f, d = 1.f; // gauche = a·G + b·D, droite = c·G + d·D
		switch (Int(kSource)) {
		case 1: a = d = 0.f; b = c = 1.f; break;
		case 2: a = b = c = d = 0.5f; break;
		case 3: a = c = 1.f; b = d = 0.f; break;
		case 4: a = c = 0.f; b = d = 1.f; break;
		case 5: a = b = c = d = 0.5f; break;
		case 6: a = 0.5f; b = -0.5f; c = -0.5f; d = 0.5f; break;
		default: break;
		}
		const float pan = P(kPan);
		if (Int(kMode) == 2) { // le côté fermé rejoint l'autre au lieu de disparaître
			const float away = std::fabs(pan);
			if (pan < 0.f) {
				a += c * away * 0.7071f;
				b += d * away * 0.7071f;
				c *= 1.f - away;
				d *= 1.f - away;
			} else {
				c += a * away * 0.7071f;
				d += b * away * 0.7071f;
				a *= 1.f - away;
				b *= 1.f - away;
			}
		} else {
			const audio::StereoGain power = audio::Pan(pan);
			const float left = Int(kMode) == 1 ? power.left * 1.41421356f : std::min(1.f, 1.f - pan), right = Int(kMode) == 1 ? power.right * 1.41421356f : std::min(1.f, 1.f + pan);
			a *= left;
			b *= left;
			c *= right;
			d *= right;
		}
		const float gl = On(kInvertLeft) ? -P(kGain) : P(kGain), gr = On(kInvertRight) ? -P(kGain) : P(kGain);
		m_gains[0].Begin(a * gl, n, Rate());
		m_gains[1].Begin(b * gl, n, Rate());
		m_gains[2].Begin(c * gr, n, Rate());
		m_gains[3].Begin(d * gr, n, Rate());
		for (size_t i = 0; i < n; ++i) {
			const float x = l[i], y = r[i];
			l[i] = x * m_gains[0].Next() + y * m_gains[1].Next();
			r[i] = x * m_gains[2].Next() + y * m_gains[3].Next();
		}
		m_correlator.Push(l, r, n, Rate());
		Show(0, m_correlator.Value());
	}

private:
	std::array<Ramp, 4> m_gains;
	Correlator m_correlator;
};

} // namespace

DAW_PLUGIN(Widener, Balance)
