// Réverbération à convolution : la réponse d'un lieu, déposée par l'utilisateur ou calculée ici.
#include <daw/plugins/dsp.hpp>

using namespace daw::plugin;

namespace {

constexpr std::string_view kSpaces[] = {"own_sound", "room", "plate", "hall", "cathedral", "spring"};

/// Réponse synthétique : réflexions précoces, puis bruit dont l'aigu s'éteint avant le grave.
struct Space {
	float seconds, lowDecay, highDecay, brightness;
	int reflections;
	float firstReflection; ///< secondes
};
constexpr Space kRooms[] = {
	{0.7f, 0.5f, 0.25f, 6000.f, 14, 0.004f},  // pièce
	{1.8f, 1.6f, 1.1f, 12000.f, 0, 0.f},	  // plaque
	{2.6f, 2.3f, 1.2f, 7000.f, 22, 0.012f},	  // salle de concert
	{4.5f, 4.2f, 1.8f, 5000.f, 30, 0.025f},	  // cathédrale
};

std::vector<float> MakeRoom(const Space &s, float rate, uint32_t seed) {
	Random random(seed);
	std::vector<float> out(size_t(s.seconds * rate));
	audio::BiQuad low, tone;
	low.Design(audio::BiQuadKind::LowPass, rate, 900.f);
	tone.Design(audio::BiQuadKind::LowPass, rate, std::min(s.brightness, rate * 0.45f));
	const float slow = std::exp(-6.9078f / (s.lowDecay * rate)), fast = std::exp(-6.9078f / (s.highDecay * rate));
	float bass = 1.f, treble = 1.f;
	const float rise = std::max(s.firstReflection * 1.5f, 0.0005f) * rate;
	for (size_t i = 0; i < out.size(); ++i) {
		const float x = tone.Step(random.Signed()), l = low.Step(x);
		out[i] = (l * 1.6f * bass + (x - l) * treble) * std::min(float(i) / rise, 1.f);
		bass *= slow;
		treble *= fast;
	}
	for (int k = 0; k < s.reflections; ++k) { // de plus en plus serrées et faibles
		const float t = s.firstReflection * (1.f + float(k) * 0.45f + 0.35f * random.Unit());
		if (const auto at = size_t(t * rate); at < out.size())
			out[at] += (random.Unit() > 0.5f ? 1.6f : -1.6f) / (1.f + 0.35f * float(k));
	}
	return out;
}

/// Ressort : échos dont chaque fréquence voyage à sa propre vitesse.
std::vector<float> MakeSpring(float rate, uint32_t seed) {
	Random random(seed);
	std::vector<float> out(size_t(1.9f * rate));
	const float period = 0.043f + 0.004f * random.Unit();
	for (int k = 0; k < 26; ++k)
		if (const auto at = size_t(float(k) * period * rate); at < out.size())
			out[at] = std::pow(0.8f, float(k)) * (k % 2 ? -1.f : 1.f);
	for (int stage = 0; stage < 70; ++stage) {
		float state = 0.f;
		for (float &x : out) {
			const float y = 0.62f * x + state;
			state = x - 0.62f * y;
			x = y;
		}
	}
	audio::BiQuad tone;
	tone.Design(audio::BiQuadKind::LowPass, rate, 4500.f);
	tone.Process(out);
	return out;
}

struct Convolution final : Effect {
	static constexpr std::string_view kId = "reverb", kCategory = "space";
	static constexpr float kMix = 0.3f;
	static constexpr size_t kSounds = 1;
	enum : size_t { kSpace, kPredelay, kDecay, kLowCut, kHighCut, kWidth, kLevel };
	static constexpr Param kParams[] = {
		{"space", 0.f, 5.f, 3.f, Scale::Choice, Unit::None, kSpaces},
		{"predelay", 0.f, 0.25f, 0.01f, Scale::Linear, Unit::Seconds},
		{"decay", 0.05f, 1.f, 1.f, Scale::Linear, Unit::Percent},
		{"low_cut", 20.f, 1000.f, 120.f, Scale::Logarithmic, Unit::Hertz},
		{"high_cut", 1000.f, 20000.f, 12000.f, Scale::Logarithmic, Unit::Hertz},
		{"width", 0.f, 1.f, 1.f, Scale::Linear, Unit::Percent},
		{"level", 0.f, 2.f, 1.f, Scale::Fader, Unit::Gain},
	};

	void Prepare() override {
		for (audio::DelayLine &d : m_predelay)
			d = audio::DelayLine(size_t(Rate() * 0.25f) + 4);
		if (const Sound *s = Sample())
			Add(0, Resampled(*s, s->left), Resampled(*s, s->right));
		for (size_t i = 0; i < std::size(kRooms); ++i)
			Add(i + 1, MakeRoom(kRooms[i], Rate(), uint32_t(101 + i * 7)), MakeRoom(kRooms[i], Rate(), uint32_t(911 + i * 13)));
		Add(5, MakeSpring(Rate(), 5), MakeSpring(Rate(), 77));
	}
	void Reset() noexcept override {
		for (Response &r : m_responses)
			for (audio::Convolver &c : r)
				c.Clear();
		for (audio::DelayLine &d : m_predelay)
			d.Clear();
		m_low.Reset();
		m_high.Reset();
	}
	[[nodiscard]] size_t Latency() const noexcept override { return kPartition; }

	void Process(float *l, float *r, size_t n) noexcept override {
		const size_t wanted = m_responses[size_t(Int(kSpace))].empty() ? 1 : size_t(Int(kSpace)); // aucun son déposé : la pièce
		if (wanted != m_current && m_fade <= 0.f) {
			m_current = wanted;
			for (audio::Convolver &c : m_responses[m_current])
				c.Clear();
			m_decay = -1.f;
		}
		Response &response = m_responses[m_current];
		if (m_decay != P(kDecay)) {
			m_decay = P(kDecay);
			for (audio::Convolver &c : response)
				for (size_t s = 0; s < c.Slices(); ++s)
					c.SetGain(s, std::exp(-6.9078f * (1.f / m_decay - 1.f) * float(s) / float(c.Slices())));
		}
		m_delay.Begin(P(kPredelay) * Rate(), n, Rate(), 0.05f);
		for (size_t i = 0; i < n; ++i) {
			const float delay = m_delay.Next();
			m_predelay[0].Write(l[i]);
			m_predelay[1].Write(r[i]);
			l[i] = m_predelay[0].Tap(delay);
			r[i] = m_predelay[1].Tap(delay);
		}
		response[0].Process({l, n});
		response[1].Process({r, n});
		m_low.Set(audio::BiQuadKind::HighPass, Rate(), P(kLowCut), 0.7071f);
		m_high.Set(audio::BiQuadKind::LowPass, Rate(), P(kHighCut), 0.7071f);
		m_low.Process(l, r, n);
		m_high.Process(l, r, n);
		m_level.Begin(P(kLevel), n, Rate());
		m_width.Begin(P(kWidth), n, Rate());
		const float step = 1.f / (0.02f * Rate()), target = wanted == m_current ? 1.f : 0.f;
		for (size_t i = 0; i < n; ++i) { // changer de lieu : l'ancien s'efface, le nouveau s'ouvre
			m_fade = std::clamp(m_fade + (target > m_fade ? step : -step), 0.f, 1.f);
			const float gain = m_level.Next() * m_fade, mid = 0.5f * (l[i] + r[i]), side = 0.5f * (l[i] - r[i]) * m_width.Next();
			l[i] = (mid + side) * gain;
			r[i] = (mid - side) * gain;
		}
	}

private:
	static constexpr size_t kPartition = 512;
	using Response = std::vector<audio::Convolver>;

	[[nodiscard]] std::vector<float> Resampled(const Sound &s, std::span<const float> from) const {
		const double step = double(s.sampleRate) / double(Rate());
		std::vector<float> out(std::min(size_t(double(from.size()) / step), size_t(Rate() * 8.f)));
		for (size_t i = 0; i < out.size(); ++i) {
			const double at = double(i) * step;
			const auto k = size_t(at);
			const float a = from[std::min(k, from.size() - 1)], b = from[std::min(k + 1, from.size() - 1)];
			out[i] = a + (b - a) * float(at - double(k));
		}
		return out;
	}
	/// Niveau rapporté à l'énergie : tous les lieux sonnent aussi fort.
	void Add(size_t slot, std::vector<float> left, std::vector<float> right) {
		double energy = 1e-9;
		for (const float x : left)
			energy += double(x) * double(x);
		for (const float x : right)
			energy += double(x) * double(x);
		const auto gain = float(0.8 / std::sqrt(0.5 * energy));
		for (std::vector<float> *side : {&left, &right}) {
			for (float &x : *side)
				x *= gain;
			m_responses[slot].emplace_back(*side, kPartition);
		}
	}

	std::array<Response, 6> m_responses;
	std::array<audio::DelayLine, 2> m_predelay;
	SmoothFilter m_low, m_high;
	Ramp m_delay, m_level, m_width;
	size_t m_current = 1;
	float m_fade = 0.f, m_decay = -1.f;
};

} // namespace

DAW_PLUGIN(Convolution)
