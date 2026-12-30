// Voix : correction de hauteur et chaîne vocale complète. Le dé-esseur seul est dans « dynamics ».
#include <daw/plugins/dsp.hpp>

#include <audio/reverb.hpp>

using namespace daw::plugin;

namespace {

/// Période d'une voix monophonique (méthode YIN), mesurée sur le signal divisé par deux en cadence.
class PitchTracker {
public:
	void Prepare(float rate) {
		m_rate = rate * 0.5f;
		m_longest = size_t(m_rate / 70.f);
		m_shortest = std::max<size_t>(size_t(m_rate / 1000.f), 4);
		m_window = m_longest + size_t(m_rate * 0.012f);
		m_ring.assign(m_window + m_longest + 1, 0.f);
		m_line.assign(m_ring.size(), 0.f);
		m_difference.assign(m_longest + 1, 1.f);
		m_low.Design(audio::BiQuadKind::LowPass, rate, 1800.f);
	}
	void Clear() noexcept {
		std::ranges::fill(m_ring, 0.f);
		m_low.Reset();
		m_hz = 0.f;
		m_fill = 0;
	}
	/// Fréquence en Hz, 0 si le son n'est pas voisé.
	[[nodiscard]] float Hz() const noexcept { return m_hz; }
	void Push(float x) noexcept {
		const float y = m_low.Step(x);
		if ((m_odd = !m_odd))
			return;
		m_ring[m_at] = y;
		m_at = (m_at + 1) % m_ring.size();
		if (++m_fill >= size_t(m_rate * 0.006f)) {
			m_fill = 0;
			Measure();
		}
	}

private:
	void Measure() noexcept {
		for (size_t i = 0; i < m_line.size(); ++i)
			m_line[i] = m_ring[(m_at + i) % m_ring.size()];
		float energy = 0.f;
		for (size_t i = 0; i < m_window; ++i)
			energy += m_line[i] * m_line[i];
		if (energy < 1e-5f * float(m_window)) { // −50 dB : silence
			m_hz = 0.f;
			return;
		}
		// Différence cumulée normalisée : le premier creux franc est la période.
		float sum = 0.f;
		m_difference[0] = 1.f;
		for (size_t lag = 1; lag <= m_longest; ++lag) {
			float d = 0.f;
			const float *a = m_line.data(), *b = a + lag;
			for (size_t i = 0; i < m_window; ++i)
				d += (a[i] - b[i]) * (a[i] - b[i]);
			sum += d;
			m_difference[lag] = sum > 0.f ? d * float(lag) / sum : 1.f;
		}
		size_t best = 0;
		for (size_t lag = m_shortest; lag < m_longest; ++lag)
			if (m_difference[lag] < 0.15f) {
				while (lag + 1 < m_longest && m_difference[lag + 1] < m_difference[lag])
					++lag;
				best = lag;
				break;
			}
		if (best == 0) {
			m_hz = 0.f;
			return;
		}
		const float a = m_difference[best - 1], b = m_difference[best], c = m_difference[best + 1], bend = a - 2.f * b + c;
		m_hz = m_rate / (float(best) + (std::fabs(bend) > 1e-9f ? std::clamp(0.5f * (a - c) / bend, -0.5f, 0.5f) : 0.f));
	}
	std::vector<float> m_ring, m_line, m_difference;
	audio::BiQuad m_low;
	float m_rate = 24000.f, m_hz = 0.f;
	size_t m_longest = 1, m_shortest = 1, m_window = 1, m_at = 0, m_fill = 0;
	bool m_odd = false;
};

constexpr std::string_view kKeys[] = {"c", "c_sharp", "d", "d_sharp", "e", "f", "f_sharp", "g", "g_sharp", "a", "a_sharp", "b"};
constexpr std::string_view kScales[] = {"chromatic", "major", "minor", "harmonic_minor", "major_pentatonic", "minor_pentatonic", "blues"};
constexpr uint32_t kDegrees[] = {0xFFF, 0b101010110101, 0b010110101101, 0b100110101101, 0b001010010101, 0b010010101001, 0b010011101001};

/// Ramène la voix sur la gamme : grains de deux périodes reposés à l'intervalle voulu (PSOLA), ce qui
/// change la hauteur sans changer le timbre.
struct PitchCorrection final : Effect {
	static constexpr std::string_view kId = "pitch_correction", kCategory = "vocal";
	enum : size_t { kKey, kScale, kAmount, kSpeed, kTranspose, kFormant };
	static constexpr Param kParams[] = {
		{"key", 0.f, 11.f, 0.f, Scale::Choice, Unit::None, kKeys},		   {"scale", 0.f, 6.f, 0.f, Scale::Choice, Unit::None, kScales},
		{"amount", 0.f, 1.f, 1.f, Scale::Linear, Unit::Percent},		   {"glide", 0.001f, 0.5f, 0.03f, Scale::Logarithmic, Unit::Seconds},
		{"transpose", -12.f, 12.f, 0.f, Scale::Integer, Unit::Semitones}, {"formant", -5.f, 5.f, 0.f, Scale::Linear, Unit::Semitones},
	};
	static constexpr Output kOutputs[] = {{"note", View::Value, -1.f, 127.f, Unit::Key}, {"correction", View::Value, -1200.f, 1200.f, Unit::Cents}};

	void Prepare() override {
		m_tracker.Prepare(Rate());
		m_longest = Rate() / 75.f;
		m_delay = size_t(m_longest * 3.f);
		const size_t size = size_t(m_longest * 8.f);
		for (auto *ring : {&m_in[0], &m_in[1], &m_out[0], &m_out[1]})
			ring->assign(size, 0.f);
	}
	void Reset() noexcept override {
		m_tracker.Clear();
		for (auto *ring : {&m_in[0], &m_in[1], &m_out[0], &m_out[1]})
			std::ranges::fill(*ring, 0.f);
		m_time = 0;
		m_mark = m_place = 0.0;
		m_shift = 0.f;
	}
	[[nodiscard]] size_t Latency() const noexcept override { return m_delay; }

	void Process(float *l, float *r, size_t n) noexcept override {
		const auto size = int64_t(m_in[0].size());
		const float glide = 1.f - std::exp(-1.f / (P(kSpeed) * Rate()));
		for (size_t i = 0; i < n; ++i) {
			const auto at = size_t(m_time % size);
			m_in[0][at] = l[i];
			m_in[1][at] = r[i];
			m_tracker.Push(0.5f * (l[i] + r[i]));
			const float hz = m_tracker.Hz();
			float wanted = P(kTranspose);
			if (hz > 0.f) {
				const float note = 69.f + 12.f * std::log2(hz / 440.f);
				m_note = note;
				wanted += (Nearest(note) - note) * P(kAmount);
				m_period = std::clamp(Rate() / hz, Rate() / 1000.f, m_longest);
			} else {
				m_note = -1.f;
				m_period += (Rate() * 0.006f - m_period) * 0.001f; // bruit et consonnes : grains courts, posés tels quels
			}
			m_shift += (wanted - m_shift) * glide;
			// Le grain centré en `m_place` ne dépend que d'entrées déjà reçues.
			while (m_place + double(m_period) * 1.5 + double(m_longest) * 0.5 < double(m_time))
				Lay();
			const int64_t out = m_time - int64_t(m_delay);
			++m_time;
			if (out < 0) {
				l[i] = r[i] = 0.f;
				continue;
			}
			const auto from = size_t(out % size);
			l[i] = std::exchange(m_out[0][from], 0.f);
			r[i] = std::exchange(m_out[1][from], 0.f);
		}
		Show(0, m_note);
		Show(1, m_note < 0.f ? 0.f : m_shift * 100.f);
	}

private:
	[[nodiscard]] float Nearest(float note) const noexcept {
		const uint32_t degrees = kDegrees[size_t(Int(kScale))];
		float best = note, distance = 1e9f;
		for (int k = int(note) - 3; k <= int(note) + 4; ++k)
			if (degrees >> uint32_t(((k - Int(kKey)) % 12 + 12) % 12) & 1u)
				if (const float d = std::fabs(float(k) - note); d < distance) {
					distance = d;
					best = float(k);
				}
		return best;
	}
	void Lay() noexcept {
		const double period = double(m_period), ratio = std::exp2(double(m_shift) / 12.0);
		// Repère d'analyse le plus proche : toujours un nombre entier de périodes après le précédent.
		if (std::fabs(m_place - m_mark) > 8.0 * period)
			m_mark = m_place;
		m_mark += period * std::round((m_place - m_mark) / period);
		const float stretch = std::exp2(P(kFormant) / 12.f), gain = float(1.0 / ratio);
		const auto half = int64_t(m_period);
		const auto size = int64_t(m_in[0].size());
		const auto center = int64_t(std::floor(m_place));
		const double fraction = m_place - double(center);
		for (int64_t k = -half; k <= half; ++k) {
			const double from = m_mark + (double(k) - fraction) * double(stretch);
			const auto base = int64_t(std::floor(from));
			if (base < 0 || center + k < 0 || base + 1 >= m_time || base <= m_time - size)
				continue;
			const float t = float(from - double(base)), window = (0.5f + 0.5f * std::cos(kTwoPi * 0.5f * float((double(k) - fraction) / period))) * gain;
			const size_t a = size_t(base % size), b = size_t((base + 1) % size), to = size_t((center + k) % size);
			for (size_t c = 0; c < 2; ++c)
				m_out[c][to] += (m_in[c][a] + (m_in[c][b] - m_in[c][a]) * t) * window;
		}
		m_place += period / ratio;
	}

	PitchTracker m_tracker;
	std::array<std::vector<float>, 2> m_in, m_out;
	float m_longest = 640.f, m_period = 200.f, m_note = -1.f, m_shift = 0.f;
	size_t m_delay = 0;
	int64_t m_time = 0;
	double m_mark = 0.0, m_place = 0.0;
};

/// Chaîne prête à l'emploi : coupe-bas, porte, dé-esseur, compresseur, présence, chaleur, écho et pièce.
struct VocalChain final : Effect {
	static constexpr std::string_view kId = "vocal_chain", kCategory = "vocal";
	enum : size_t { kLowCut, kGate, kDeEss, kThreshold, kRatio, kMakeup, kBody, kPresence, kAir, kWarmth, kEcho, kEchoTime, kReverb, kRoomSize, kOutput };
	static constexpr Param kParams[] = {
		{"low_cut", 20.f, 400.f, 90.f, Scale::Logarithmic, Unit::Hertz, {}, "cleaning"},
		{"gate", -80.f, -20.f, -60.f, Scale::Linear, Unit::Decibel, {}, "cleaning"},
		{"deess", 0.f, 18.f, 6.f, Scale::Linear, Unit::Decibel, {}, "cleaning"},
		{"threshold", -48.f, 0.f, -20.f, Scale::Linear, Unit::Decibel, {}, "dynamics"},
		{"ratio", 1.f, 12.f, 3.f, Scale::Logarithmic, Unit::Ratio, {}, "dynamics"},
		{"makeup", 0.f, 24.f, 4.f, Scale::Linear, Unit::Decibel, {}, "dynamics"},
		{"body", -12.f, 12.f, 0.f, Scale::Linear, Unit::Decibel, {}, "tone"},
		{"presence", -12.f, 12.f, 2.5f, Scale::Linear, Unit::Decibel, {}, "tone"},
		{"air", -12.f, 12.f, 2.f, Scale::Linear, Unit::Decibel, {}, "tone"},
		{"warmth", 0.f, 1.f, 0.2f, Scale::Linear, Unit::Percent, {}, "tone"},
		{"echo", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "space"},
		{"echo_time", 0.f, 11.f, 7.f, Scale::Choice, Unit::None, kDivisions, "space"},
		{"reverb", 0.f, 1.f, 0.15f, Scale::Linear, Unit::Percent, {}, "space"},
		{"room_size", 0.f, 1.f, 0.5f, Scale::Linear, Unit::Percent, {}, "space"},
		{"output", -24.f, 12.f, 0.f, Scale::Linear, Unit::Decibel, {}, "output"},
	};
	static constexpr Output kOutputs[] = {{"reduction", View::Reduction, -24.f, 0.f, Unit::Decibel}, {"deess", View::Reduction, -24.f, 0.f, Unit::Decibel}};

	void Prepare() override {
		for (audio::DelayLine &d : m_echo)
			d = audio::DelayLine(size_t(Rate() * 2.5f) + 4);
		m_room = {audio::Reverb(Rate()), audio::Reverb(Rate(), 23.f)};
	}
	void Reset() noexcept override {
		for (SmoothFilter *f : {&m_low, &m_split, &m_body, &m_presence, &m_air})
			f->Reset();
		for (audio::DelayLine &d : m_echo)
			d.Clear();
		for (audio::Reverb &r : m_room)
			r.Reset();
		m_gateLevel.Reset();
		m_level.Reset();
		m_high.Reset();
		m_full.Reset(1e-4f);
		m_open = 1.f;
		m_sibilance = 0.f;
	}
	void Process(float *l, float *r, size_t n) noexcept override {
		m_low.Set(audio::BiQuadKind::HighPass, Rate(), P(kLowCut), 0.7071f);
		m_low.Process(l, r, n);
		m_split.Set(audio::BiQuadKind::HighPass, Rate(), 5500.f, 0.7071f);
		m_gateLevel.Configure(Rate(), 0.001f, 0.08f);
		m_level.Configure(Rate(), 0.004f, 0.12f);
		m_high.Configure(Rate(), 0.0005f, 0.01f);
		m_full.Configure(Rate(), 0.005f, 0.2f);
		m_makeup.Begin(audio::FromDb(P(kMakeup)), n, Rate());
		const float gate = P(kGate), open = 1.f - std::exp(-1.f / (0.002f * Rate())), close = 1.f - std::exp(-1.f / (0.12f * Rate()));
		const float attack = 1.f - std::exp(-1.f / (0.0008f * Rate())), release = 1.f - std::exp(-1.f / (0.05f * Rate()));
		const float warmth = P(kWarmth), drive = 1.f + 3.f * warmth;
		float reduction = 0.f;
		for (size_t i = 0; i < n; ++i) {
			const float mono = 0.5f * (std::fabs(l[i]) + std::fabs(r[i]));
			const float target = gate <= -79.f || audio::ToDb(m_gateLevel.Next(mono)) > gate ? 1.f : 0.03f;
			m_open += (target - m_open) * (target > m_open ? open : close);
			const float hl = m_split.Left(l[i]), hr = m_split.Right(r[i]);
			const float high = m_high.Next(0.5f * (std::fabs(hl) + std::fabs(hr))), full = m_full.Next(mono);
			const float over = std::clamp(high > 1e-4f ? audio::ToDb(high / std::max(full, 1e-4f)) + 8.f : 0.f, 0.f, P(kDeEss));
			m_sibilance += (over - m_sibilance) * (over > m_sibilance ? attack : release);
			const float cut = 1.f - audio::FromDb(-m_sibilance);
			l[i] = (l[i] - hl * cut) * m_open;
			r[i] = (r[i] - hr * cut) * m_open;
			reduction = Compression(audio::ToDb(m_level.Next(std::max(std::fabs(l[i]), std::fabs(r[i])))), P(kThreshold), P(kRatio));
			const float gain = audio::FromDb(-reduction) * m_makeup.Next();
			for (float *x : {l + i, r + i}) {
				*x *= gain;
				*x += (std::tanh(*x * drive) / drive - *x) * warmth;
			}
		}
		m_body.Set(audio::BiQuadKind::Peak, Rate(), 220.f, 0.8f, P(kBody));
		m_presence.Set(audio::BiQuadKind::Peak, Rate(), 3600.f, 0.8f, P(kPresence));
		m_air.Set(audio::BiQuadKind::HighShelf, Rate(), 11000.f, 0.7f, P(kAir));
		for (SmoothFilter *f : {&m_body, &m_presence, &m_air})
			f->Process(l, r, n);

		m_time.Begin(std::min(float(BeatFrames()) * DivisionBeats(Int(kEchoTime)), Rate() * 2.4f), n, Rate(), 0.1f);
		m_wetEcho.Begin(P(kEcho), n, Rate());
		m_wetRoom.Begin(P(kReverb), n, Rate());
		m_output.Begin(audio::FromDb(P(kOutput)), n, Rate());
		std::array<float, kBlock> left, right;
		for (size_t i = 0; i < n; ++i) {
			left[i] = l[i];
			right[i] = r[i];
		}
		for (size_t c = 0; c < 2; ++c) {
			m_room[c].SetMix(1.f);
			m_room[c].SetRoomSize(P(kRoomSize));
			m_room[c].SetDamping(0.5f);
		}
		m_room[0].Process(left.data(), n);
		m_room[1].Process(right.data(), n);
		for (size_t i = 0; i < n; ++i) {
			const float time = m_time.Next(), echo = m_wetEcho.Next(), room = m_wetRoom.Next(), out = m_output.Next();
			const float el = m_echo[0].Tap(time), er = m_echo[1].Tap(time);
			m_echo[0].Write(0.5f * (l[i] + r[i]) + er * 0.35f); // aller-retour d'un côté à l'autre
			m_echo[1].Write(el * 0.85f);
			l[i] = (l[i] + el * echo * 0.7f + left[i] * room) * out;
			r[i] = (r[i] + er * echo * 0.7f + right[i] * room) * out;
		}
		Show(0, -reduction);
		Show(1, -m_sibilance);
	}

private:
	SmoothFilter m_low, m_split, m_body, m_presence, m_air;
	Follower m_gateLevel, m_level, m_high, m_full;
	std::array<audio::DelayLine, 2> m_echo;
	std::array<audio::Reverb, 2> m_room;
	Ramp m_makeup, m_time, m_wetEcho, m_wetRoom, m_output;
	float m_open = 1.f, m_sibilance = 0.f;
};

} // namespace

DAW_PLUGIN(PitchCorrection, VocalChain)
