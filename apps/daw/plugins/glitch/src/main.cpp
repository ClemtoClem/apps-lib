// Créatif : réduction de bits, nuage granulaire, bégaiement et accidents calés au tempo.
#include <daw/plugins/dsp.hpp>

using namespace daw::plugin;

namespace {

/// Mémoire stéréo des dernières secondes, lue à une position absolue.
class Tape {
public:
	void Prepare(size_t frames) {
		m_left.assign(frames, 0.f);
		m_right.assign(frames, 0.f);
	}
	void Write(float l, float r) noexcept {
		m_left[size_t(m_time % int64_t(m_left.size()))] = l;
		m_right[size_t(m_time % int64_t(m_left.size()))] = r;
		++m_time;
	}
	/// Ajoute à `l` et `r` la trame `at`, pondérée ; silence hors de la mémoire.
	void Read(double at, float gain, float &l, float &r) const noexcept {
		const auto k = int64_t(std::floor(at));
		if (k < 0 || k < m_time - int64_t(m_left.size()) + 1 || k + 1 >= m_time)
			return;
		const auto t = float(at - double(k));
		const size_t a = size_t(k % int64_t(m_left.size())), b = size_t((k + 1) % int64_t(m_left.size()));
		l += (m_left[a] + (m_left[b] - m_left[a]) * t) * gain;
		r += (m_right[a] + (m_right[b] - m_right[a]) * t) * gain;
	}
	[[nodiscard]] int64_t Now() const noexcept { return m_time; }
	[[nodiscard]] size_t Size() const noexcept { return m_left.size(); }
	void Clear() noexcept {
		std::ranges::fill(m_left, 0.f);
		std::ranges::fill(m_right, 0.f);
		m_time = 0;
	}

private:
	std::vector<float> m_left, m_right;
	int64_t m_time = 0;
};

struct Bitcrusher final : Effect {
	static constexpr std::string_view kId = "bitcrusher", kCategory = "creative";
	enum : size_t { kBits, kFrequency, kJitter, kDither, kTone };
	static constexpr Param kParams[] = {
		{"bits", 1.f, 16.f, 8.f, Scale::Linear},									{"sample_rate", 200.f, 48000.f, 12000.f, Scale::Logarithmic, Unit::Hertz},
		{"jitter", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent},					{"dither", 0.f, 1.f, 0.f, Scale::Toggle},
		{"high_cut", 500.f, 20000.f, 20000.f, Scale::Logarithmic, Unit::Hertz},
	};
	void Reset() noexcept override {
		m_tone.Reset();
		m_clock = 1.f;
		m_left = m_right = 0.f;
	}
	void Process(float *l, float *r, size_t n) noexcept override {
		const float steps = std::exp2(P(kBits) - 1.f), step = std::min(P(kFrequency) / Rate(), 1.f), jitter = P(kJitter);
		const bool dither = On(kDither);
		const auto crush = [&](float x) {
			const float noise = dither ? m_random.Unit() - m_random.Unit() : 0.f;
			return std::clamp(std::round(x * steps + noise), -steps, steps) / steps;
		};
		for (size_t i = 0; i < n; ++i) {
			m_clock += step;
			if (m_clock >= 1.f) { // horloge plus lente que le son : l'échantillon tient jusqu'au suivant
				m_clock -= 1.f + jitter * 0.8f * m_random.Unit() * (step < 1.f ? 1.f : 0.f);
				m_left = crush(l[i]);
				m_right = crush(r[i]);
			}
			l[i] = m_left;
			r[i] = m_right;
		}
		m_tone.Set(audio::BiQuadKind::LowPass, Rate(), P(kTone), 0.7071f);
		m_tone.Process(l, r, n);
	}

private:
	SmoothFilter m_tone;
	Random m_random{11};
	float m_clock = 1.f, m_left = 0.f, m_right = 0.f;
};

struct Granulator final : Effect {
	static constexpr std::string_view kId = "granulator", kCategory = "creative";
	static constexpr float kMix = 0.6f;
	enum : size_t { kSize, kDensity, kPosition, kSpray, kPitch, kDetune, kReverse, kSpread, kFreeze, kFeedback };
	static constexpr Param kParams[] = {
		{"grain_size", 0.01f, 0.5f, 0.09f, Scale::Logarithmic, Unit::Seconds}, {"density", 1.f, 100.f, 22.f, Scale::Logarithmic, Unit::Hertz},
		{"position", 0.f, 2.f, 0.15f, Scale::Linear, Unit::Seconds},			{"spray", 0.f, 1.f, 0.15f, Scale::Linear, Unit::Seconds},
		{"pitch", -24.f, 24.f, 0.f, Scale::Integer, Unit::Semitones},			{"detune", 0.f, 100.f, 8.f, Scale::Linear, Unit::Cents},
		{"reverse_chance", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent},		{"spread", 0.f, 1.f, 0.6f, Scale::Linear, Unit::Percent},
		{"freeze", 0.f, 1.f, 0.f, Scale::Toggle},								{"feedback", 0.f, 0.9f, 0.f, Scale::Linear, Unit::Percent},
	};
	void Prepare() override { m_tape.Prepare(size_t(Rate() * 5.f)); }
	void Reset() noexcept override {
		m_tape.Clear();
		for (Grain &g : m_grains)
			g.age = g.length = 0;
		m_next = 0.f;
		m_backLeft = m_backRight = 0.f;
	}
	void Process(float *l, float *r, size_t n) noexcept override {
		const bool freeze = On(kFreeze);
		const float feedback = P(kFeedback), interval = Rate() / P(kDensity);
		const float gain = std::min(1.f, 1.6f / std::sqrt(std::max(P(kSize) * P(kDensity), 1.f)));
		for (size_t i = 0; i < n; ++i) {
			if (!freeze)
				m_tape.Write(l[i] + std::tanh(m_backLeft) * feedback, r[i] + std::tanh(m_backRight) * feedback);
			if ((m_next -= 1.f) <= 0.f) {
				m_next += interval * (0.6f + 0.8f * m_random.Unit());
				Launch();
			}
			float left = 0.f, right = 0.f;
			for (Grain &g : m_grains) {
				if (g.age >= g.length)
					continue;
				const float window = 0.5f - 0.5f * std::cos(kTwoPi * float(g.age) / float(g.length));
				float a = 0.f, b = 0.f;
				m_tape.Read(g.at, window * gain, a, b);
				g.at += g.speed;
				++g.age;
				left += a * g.left;
				right += b * g.right;
			}
			l[i] = m_backLeft = left;
			r[i] = m_backRight = right;
		}
	}

private:
	struct Grain {
		double at = 0.0, speed = 1.0;
		uint32_t age = 0, length = 0;
		float left = 1.f, right = 1.f;
	};
	void Launch() noexcept {
		for (Grain &g : m_grains) {
			if (g.age < g.length)
				continue;
			const float cents = P(kPitch) * 100.f + P(kDetune) * m_random.Signed();
			g.speed = double(std::exp2(cents / 1200.f));
			g.length = uint32_t(P(kSize) * Rate());
			g.age = 0;
			// Un grain accéléré lit plus loin que sa durée : il part d'autant plus tôt, sans dépasser le présent.
			const double span = g.speed * double(g.length);
			g.at = double(m_tape.Now()) - 2.0 - std::max(double((P(kPosition) + P(kSpray) * m_random.Unit()) * Rate()), span - double(g.length));
			if (On(kFreeze))
				g.at -= span;
			if (m_random.Unit() < P(kReverse)) {
				g.speed = -g.speed;
			}
			const audio::StereoGain pan = audio::Pan(P(kSpread) * m_random.Signed());
			g.left = pan.left * 1.41421356f;
			g.right = pan.right * 1.41421356f;
			return;
		}
	}
	Tape m_tape;
	std::array<Grain, 48> m_grains{};
	Random m_random{23};
	float m_next = 0.f, m_backLeft = 0.f, m_backRight = 0.f;
};

/// Horloge des pas : suit la position du morceau, ou tourne seule à l'arrêt.
class StepClock {
public:
	/// Rang du pas courant pour l'échantillon `i` du bloc ; `fresh` : vrai sur sa première trame.
	void Begin(const Transport &time, double beatFrames, float beats) noexcept {
		m_length = double(beats);
		m_step = 1.0 / beatFrames;
		if (time.playing)
			m_beat = time.beat;
	}
	[[nodiscard]] bool Next() noexcept {
		const auto now = int64_t(std::floor(m_beat / m_length));
		m_phase = m_beat / m_length - double(now);
		m_beat += m_step;
		const bool fresh = now != m_index;
		m_index = now;
		return fresh;
	}
	[[nodiscard]] int64_t Index() const noexcept { return m_index; }
	[[nodiscard]] float Phase() const noexcept { return float(m_phase); } ///< 0…1 dans le pas
	void Reset() noexcept {
		m_beat = 0.0;
		m_index = -1;
	}

private:
	double m_beat = 0.0, m_step = 0.0, m_length = 1.0, m_phase = 0.0;
	int64_t m_index = -1;
};

/// Tirage lié au numéro du pas : relire le même passage redonne le même accident.
float StepRandom(int64_t step, uint32_t salt) noexcept {
	Random r(uint32_t(step) * 2654435761u ^ (salt * 40503u + 0x5bd1e995u));
	(void)r.Bits();
	return r.Unit();
}

struct Stutter final : Effect {
	static constexpr std::string_view kId = "stutter", kCategory = "creative";
	enum : size_t { kPattern, kStepLength, kRepeat, kDecay, kPitch, kGate };
	static constexpr Param kParams[] = {
		{"pattern", 0.f, 65535.f, 34952.f, Scale::Steps}, // pas 4, 8, 12 et 16
		{"step_length", 0.f, 11.f, 9.f, Scale::Choice, Unit::None, kDivisions},
		{"repeat", 1.f, 16.f, 4.f, Scale::Integer},
		{"decay", 0.f, 1.f, 0.1f, Scale::Linear, Unit::Percent},
		{"pitch", -12.f, 12.f, 0.f, Scale::Linear, Unit::Semitones}, // glissement d'une répétition à la suivante
		{"gate", 0.05f, 1.f, 0.9f, Scale::Linear, Unit::Percent},
	};
	void Prepare() override { m_tape.Prepare(size_t(Rate() * 13.f)); }
	void Reset() noexcept override {
		m_tape.Clear();
		m_clock.Reset();
		m_active = false;
		m_blend = 0.f;
	}
	void Process(float *l, float *r, size_t n) noexcept override {
		const float beats = DivisionBeats(Int(kStepLength));
		m_clock.Begin(Time(), BeatFrames(), beats);
		const float slice = float(BeatFrames()) * beats / P(kRepeat);
		for (size_t i = 0; i < n; ++i) {
			m_tape.Write(l[i], r[i]);
			if (m_clock.Next()) {
				m_active = Step(kPattern, int(((m_clock.Index() % 16) + 16) % 16));
				if (m_active) {
					m_start = double(m_tape.Now()) - 2.0;
					m_age = 0.f;
				}
			}
			m_blend += ((m_active ? 1.f : 0.f) - m_blend) * 0.01f;
			if (m_blend < 1e-4f && !m_active)
				continue;
			const float turn = std::floor(m_age / slice), inside = m_age - turn * slice, open = slice * P(kGate), edge = std::min(48.f, open * 0.25f);
			const float speed = std::exp2(P(kPitch) * turn / 12.f);
			const float window = inside >= open ? 0.f : std::min({inside / edge, (open - inside) / edge, 1.f});
			float a = 0.f, b = 0.f;
			// Premier tour : le présent. Ensuite, le même fragment.
			m_tape.Read(m_start + double(inside * speed), window * std::pow(1.f - P(kDecay), turn), a, b);
			m_age += 1.f;
			l[i] += (a - l[i]) * m_blend;
			r[i] += (b - r[i]) * m_blend;
		}
	}

private:
	Tape m_tape;
	StepClock m_clock;
	double m_start = 0.0;
	float m_age = 0.f, m_blend = 0.f;
	bool m_active = false;
};

/// À chaque pas, un accident tiré au sort : répétition, marche arrière, arrêt de bande, porte hachée ou écrasement.
struct Glitch final : Effect {
	static constexpr std::string_view kId = "glitch", kCategory = "creative";
	enum : size_t { kStepLength, kChance, kSeed, kRepeat, kReverse, kTapeStop, kChop, kCrush };
	static constexpr Param kParams[] = {
		{"step_length", 0.f, 11.f, 7.f, Scale::Choice, Unit::None, kDivisions}, {"chance", 0.f, 1.f, 0.4f, Scale::Linear, Unit::Percent},
		{"seed", 1.f, 64.f, 1.f, Scale::Integer},								{"repeat", 0.f, 1.f, 1.f, Scale::Toggle, Unit::None, {}, "accidents"},
		{"reverse", 0.f, 1.f, 1.f, Scale::Toggle, Unit::None, {}, "accidents"}, {"tape_stop", 0.f, 1.f, 1.f, Scale::Toggle, Unit::None, {}, "accidents"},
		{"chop", 0.f, 1.f, 1.f, Scale::Toggle, Unit::None, {}, "accidents"},	{"crush", 0.f, 1.f, 1.f, Scale::Toggle, Unit::None, {}, "accidents"},
	};
	void Prepare() override { m_tape.Prepare(size_t(Rate() * 26.f)); }
	void Reset() noexcept override {
		m_tape.Clear();
		m_clock.Reset();
		m_kind = -1;
		m_blend = 0.f;
	}
	void Process(float *l, float *r, size_t n) noexcept override {
		const float beats = DivisionBeats(Int(kStepLength));
		const auto length = float(BeatFrames() * double(beats));
		m_clock.Begin(Time(), BeatFrames(), beats);
		for (size_t i = 0; i < n; ++i) {
			m_tape.Write(l[i], r[i]);
			if (m_clock.Next())
				Draw();
			const bool active = m_kind >= 0 && m_age < length - 64.f; // rend la main avant le pas suivant, sans clic
			m_blend += ((active ? 1.f : 0.f) - m_blend) * 0.02f;
			if (m_kind < 0 || m_blend < 1e-4f) {
				m_age += 1.f;
				continue;
			}
			float a = 0.f, b = 0.f;
			switch (m_kind) {
			case 0: { // répétition de plus en plus serrée
				const float slice = std::max(length / float(4 << m_variant), 256.f), inside = std::fmod(m_age, slice);
				m_tape.Read(m_start + double(inside), std::min({inside / 48.f, (slice - inside) / 48.f, 1.f}), a, b);
				break;
			}
			case 1: m_tape.Read(m_start - double(m_age), 1.f, a, b); break;
			case 2: { // la bande ralentit jusqu'à l'arrêt : position = intégrale de la vitesse
				const float t = std::min(m_age / length, 1.f);
				m_tape.Read(m_start + double(length * (t - 0.5f * t * t)), 1.f - t * t, a, b);
				break;
			}
			case 3: {
				const float phase = std::fmod(m_age / length * float(4 << m_variant), 1.f), open = std::clamp(std::min(phase, 0.5f - phase) * 40.f, 0.f, 1.f);
				a = l[i] * open;
				b = r[i] * open;
				break;
			}
			default: {
				if (std::fmod(m_age, float(6 << m_variant)) < 1.f) {
					m_heldLeft = std::round(l[i] * 12.f) / 12.f;
					m_heldRight = std::round(r[i] * 12.f) / 12.f;
				}
				a = m_heldLeft;
				b = m_heldRight;
				break;
			}
			}
			m_age += 1.f;
			l[i] += (a - l[i]) * m_blend;
			r[i] += (b - r[i]) * m_blend;
		}
	}

private:
	void Draw() noexcept {
		const auto seed = uint32_t(Int(kSeed));
		m_age = 0.f;
		m_kind = -1;
		if (StepRandom(m_clock.Index(), seed) >= P(kChance))
			return;
		int count = 0;
		std::array<int, 5> open{};
		for (int k = 0; k < 5; ++k)
			if (On(kRepeat + size_t(k)))
				open[size_t(count++)] = k;
		if (count == 0)
			return;
		m_kind = open[size_t(std::min(int(StepRandom(m_clock.Index(), seed + 101) * float(count)), count - 1))];
		m_variant = int(StepRandom(m_clock.Index(), seed + 202) * 3.f);
		m_start = double(m_tape.Now()) - 2.0;
	}
	Tape m_tape;
	StepClock m_clock;
	double m_start = 0.0;
	float m_age = 0.f, m_blend = 0.f, m_heldLeft = 0.f, m_heldRight = 0.f;
	int m_kind = -1, m_variant = 0;
};

} // namespace

DAW_PLUGIN(Bitcrusher, Granulator, Stutter, Glitch)
