// Boîte à rythmes : huit fûts synthétisés ou échantillonnés, et un séquenceur de seize pas qui suit le
// transport. Les notes de la piste frappent les mêmes fûts.
#include <limits>

#include <daw/plugins/dsp.hpp>
#include <daw/plugins/voice.hpp>

using namespace daw::plugin;

namespace {

struct DrumMachine final : Instrument {
	static constexpr std::string_view kId = "drum_machine", kCategory = "drums";
	static constexpr size_t kPads = 8, kSounds = kPads;
	static constexpr std::string_view kKits[] = {"deep", "punchy", "crisp", "arcade"};
	static constexpr std::string_view kSizes[] = {"1/8", "1/8t", "1/16", "1/16t", "1/32"};
	static constexpr double kSizeBeats[] = {0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125};
	enum : size_t { kKit, kRun, kSteps, kSize, kSwing, kAccent, kAccentLevel, kHuman, kDrive, kVelocity, kLevel, kFirst };
	enum : size_t { kPattern, kPadLevel, kPan, kTune, kDecay, kPerPad };
#define DAW_PAD(n, name, pattern, pan)                                                                                                                       \
	{"pattern_" n, 0.f, 65535.f, float(pattern), Scale::Steps, Unit::None, {}, name}, {"level_" n, 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain, {}, name},      \
		{"pan_" n, -1.f, 1.f, pan, Scale::Linear, Unit::Pan, {}, name}, {"tune_" n, -24.f, 24.f, 0.f, Scale::Linear, Unit::Semitones, {}, name},              \
		{"decay_scale_" n, 0.25f, 4.f, 1.f, Scale::Logarithmic, Unit::None, {}, name}
	static constexpr Param kParams[] = {
		{"kit", 0.f, 3.f, 1.f, Scale::Choice, Unit::None, kKits, "sequencer"},
		{"run", 0.f, 1.f, 1.f, Scale::Toggle, Unit::None, {}, "sequencer"},
		{"step_count", 1.f, 16.f, 16.f, Scale::Integer, Unit::None, {}, "sequencer"},
		{"step_size", 0.f, 4.f, 2.f, Scale::Choice, Unit::None, kSizes, "sequencer"},
		{"swing", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "sequencer"},
		{"accents", 0.f, 65535.f, float(0x1111), Scale::Steps, Unit::None, {}, "sequencer"},
		{"accent_level", 0.f, 1.f, 0.35f, Scale::Linear, Unit::Percent, {}, "sequencer"},
		{"humanize", 0.f, 1.f, 0.1f, Scale::Linear, Unit::Percent, {}, "sequencer"},
		{"drive", 0.f, 1.f, 0.1f, Scale::Linear, Unit::Percent, {}, "output"},
		{"velocity", 0.f, 1.f, 0.8f, Scale::Linear, Unit::Percent, {}, "output"},
		{"level", 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain, {}, "output"},
		DAW_PAD("1", "kick", 0x1111, 0.f), DAW_PAD("2", "snare", 0x1010, 0.f), DAW_PAD("3", "clap", 0x0000, 0.1f), DAW_PAD("4", "closed_hat", 0x3333, -0.2f),
		DAW_PAD("5", "open_hat", 0x4444, 0.2f), DAW_PAD("6", "tom", 0x0000, 0.3f), DAW_PAD("7", "cowbell", 0x0000, -0.3f), DAW_PAD("8", "crash", 0x0000, 0.35f),
	};
#undef DAW_PAD
	static constexpr Output kOutputs[] = {{"step", View::Value, 0.f, 16.f, Unit::Count}};
	[[nodiscard]] float Pad(size_t pad, size_t param) const noexcept { return P(kFirst + pad * kPerPad + param); }

	void Reset() noexcept override {
		for (Hit &h : m_hits)
			h = Hit{};
		m_noise = audio::Noise(audio::NoiseColor::White, 303);
		m_random = Random(303);
		m_played = kNone;
		m_expected = -1.0;
		m_next = 0;
	}
	void Update() noexcept override {
		m_beat = Time().beat;
		if (!Time().playing || std::fabs(m_beat - m_expected) > 1e-3) // départ, saut ou retour de boucle
			m_played = kNone;
		if (!Time().playing)
			Show(0, 0.f);
	}
	void NoteOn(const Note &note) noexcept override { Strike(PadOf(note.key), 1.f + P(kVelocity) * (note.velocity - 1.f), note.pan, note.key); }
	void NoteOff(const Note &) noexcept override {}
	void AllOff() noexcept override {}
	[[nodiscard]] size_t Voices() const noexcept override { return size_t(std::ranges::count_if(m_hits, &Hit::active)); }

	void Render(float *l, float *r, size_t n) noexcept override {
		if (!Time().playing) {
			Mix(l, r, n);
			return;
		}
		const double beats = 1.0 / BeatFrames(), size = kSizeBeats[size_t(std::clamp(Int(kSize), 0, 4))];
		size_t done = 0;
		if (On(kRun))
			for (;;) { // chaque pas du bloc est joué à l'échantillon près
				const double begin = m_beat + double(done) * beats, end = m_beat + double(n) * beats;
				int64_t step = kNone;
				double when = 0.0;
				for (int64_t s = int64_t(std::floor(begin / size)) - 1;; ++s) {
					const double at = (double(s) + (s % 2 != 0 ? double(P(kSwing)) * 0.5 : 0.0)) * size;
					if (at >= end)
						break;
					if (s >= 0 && at >= begin - 1e-4 && (m_played == kNone || s > m_played)) {
						step = s;
						when = at;
						break;
					}
				}
				if (step == kNone)
					break;
				const size_t frame = std::clamp(size_t(std::max((when - m_beat) / beats, 0.0)), done, n);
				Mix(l + done, r + done, frame - done);
				done = frame;
				Play(step);
				m_played = step;
			}
		Mix(l + done, r + done, n - done);
		m_beat += double(n) * beats;
		m_expected = m_beat;
	}

private:
	static constexpr int64_t kNone = std::numeric_limits<int64_t>::min();
	/// Recette d'un fût : corps glissant, bruit filtré, métal ; durées en secondes.
	struct Recipe {
		float from, to, sweep, body, bodyTime;
		float noise, noiseTime, noiseHz;
		audio::BiQuadKind kind;
		float metal, metalHz, metalTime;
		int bursts; ///< frappes serrées d'un clap
	};
	static constexpr auto kLow = audio::BiQuadKind::LowPass;
	static constexpr auto kHigh = audio::BiQuadKind::HighPass;
	static constexpr auto kBand = audio::BiQuadKind::BandPass;
	static constexpr Recipe kRecipes[4][kPads] = {
		{{120.f, 42.f, 0.035f, 1.1f, 1.1f, 0.12f, 0.01f, 1800.f, kLow, 0.f, 0.f, 0.f, 1}, {240.f, 175.f, 0.02f, 0.6f, 0.22f, 0.5f, 0.2f, 1800.f, kHigh, 0.f, 0.f, 0.f, 1},
		 {0.f, 0.f, 0.01f, 0.f, 0.f, 1.2f, 0.3f, 1100.f, kBand, 0.f, 0.f, 0.f, 3}, {0.f, 0.f, 0.01f, 0.f, 0.f, 0.1f, 0.06f, 8000.f, kHigh, 0.35f, 420.f, 0.06f, 1},
		 {0.f, 0.f, 0.01f, 0.f, 0.f, 0.1f, 0.5f, 8000.f, kHigh, 0.35f, 420.f, 0.5f, 1}, {150.f, 92.f, 0.05f, 0.9f, 0.55f, 0.05f, 0.03f, 1200.f, kLow, 0.f, 0.f, 0.f, 1},
		 {0.f, 0.f, 0.01f, 0.f, 0.f, 0.f, 0.f, 1000.f, kBand, 0.6f, 540.f, 0.35f, 1}, {0.f, 0.f, 0.01f, 0.f, 0.f, 0.3f, 1.8f, 5000.f, kHigh, 0.35f, 380.f, 1.6f, 1}},
		{{260.f, 50.f, 0.025f, 1.15f, 0.42f, 0.35f, 0.012f, 3500.f, kLow, 0.f, 0.f, 0.f, 1}, {330.f, 190.f, 0.015f, 0.65f, 0.16f, 0.75f, 0.22f, 1500.f, kHigh, 0.f, 0.f, 0.f, 1},
		 {0.f, 0.f, 0.01f, 0.f, 0.f, 1.5f, 0.2f, 1500.f, kBand, 0.f, 0.f, 0.f, 4}, {0.f, 0.f, 0.01f, 0.f, 0.f, 0.35f, 0.05f, 7500.f, kHigh, 0.25f, 520.f, 0.05f, 1},
		 {0.f, 0.f, 0.01f, 0.f, 0.f, 0.35f, 0.4f, 7000.f, kHigh, 0.25f, 520.f, 0.4f, 1}, {240.f, 115.f, 0.04f, 1.f, 0.35f, 0.15f, 0.03f, 2500.f, kLow, 0.f, 0.f, 0.f, 1},
		 {0.f, 0.f, 0.01f, 0.f, 0.f, 0.f, 0.f, 1000.f, kBand, 0.6f, 620.f, 0.25f, 1}, {0.f, 0.f, 0.01f, 0.f, 0.f, 0.5f, 1.4f, 4500.f, kHigh, 0.3f, 460.f, 1.2f, 1}},
		{{180.f, 58.f, 0.012f, 1.f, 0.2f, 0.5f, 0.006f, 6000.f, kLow, 0.f, 0.f, 0.f, 1}, {420.f, 230.f, 0.01f, 0.5f, 0.1f, 0.9f, 0.12f, 2600.f, kHigh, 0.f, 0.f, 0.f, 1},
		 {0.f, 0.f, 0.01f, 0.f, 0.f, 1.6f, 0.12f, 2200.f, kBand, 0.f, 0.f, 0.f, 2}, {0.f, 0.f, 0.01f, 0.f, 0.f, 0.6f, 0.025f, 9500.f, kHigh, 0.f, 0.f, 0.f, 1},
		 {0.f, 0.f, 0.01f, 0.f, 0.f, 0.5f, 0.22f, 9000.f, kHigh, 0.1f, 700.f, 0.2f, 1}, {320.f, 170.f, 0.02f, 0.9f, 0.18f, 0.3f, 0.01f, 5000.f, kLow, 0.f, 0.f, 0.f, 1},
		 {1800.f, 1750.f, 0.01f, 0.5f, 0.04f, 0.2f, 0.004f, 4000.f, kHigh, 0.f, 0.f, 0.f, 1}, {0.f, 0.f, 0.01f, 0.f, 0.f, 0.6f, 0.8f, 6500.f, kHigh, 0.1f, 600.f, 0.6f, 1}},
		{{400.f, 40.f, 0.05f, 0.9f, 0.25f, 0.f, 0.f, 1000.f, kLow, 0.f, 0.f, 0.f, 1}, {500.f, 120.f, 0.03f, 0.3f, 0.1f, 0.8f, 0.14f, 700.f, kHigh, 0.f, 0.f, 0.f, 1},
		 {0.f, 0.f, 0.01f, 0.f, 0.f, 1.2f, 0.1f, 1800.f, kBand, 0.f, 0.f, 0.f, 2}, {0.f, 0.f, 0.01f, 0.f, 0.f, 0.f, 0.f, 8000.f, kHigh, 0.5f, 1900.f, 0.03f, 1},
		 {0.f, 0.f, 0.01f, 0.f, 0.f, 0.f, 0.f, 8000.f, kHigh, 0.5f, 1900.f, 0.18f, 1}, {600.f, 150.f, 0.08f, 0.8f, 0.25f, 0.f, 0.f, 1000.f, kLow, 0.f, 0.f, 0.f, 1},
		 {880.f, 880.f, 0.01f, 0.5f, 0.15f, 0.f, 0.f, 1000.f, kLow, 0.2f, 880.f, 0.15f, 1}, {0.f, 0.f, 0.01f, 0.f, 0.f, 0.8f, 0.6f, 1500.f, kHigh, 0.f, 0.f, 0.f, 1}},
	};
	struct Hit {
		bool active = false;
		size_t pad = 0;
		float left = 0.f, right = 0.f, gain = 1.f, attack = 0.f;
		float phase = 0.f, hz = 0.f, to = 0.f, glide = 0.f, body = 0.f, bodyFall = 0.f;
		float noise = 0.f, noiseFall = 0.f, noiseStart = 0.f;
		float metal = 0.f, metalFall = 0.f;
		std::array<float, 6> tone{}, step{};
		audio::BiQuad filter, bright;
		int bursts = 0;
		size_t wait = 0;
		const Sound *sound = nullptr;
		double at = 0.0;
		float speed = 1.f, soundFall = 1.f, soundGain = 0.f;
		bool choked = false;
	};
	/// Touches General MIDI ; les autres défilent dans l'ordre des fûts.
	[[nodiscard]] static size_t PadOf(int key) noexcept {
		switch (key) {
		case 35: case 36: return 0;
		case 37: case 38: case 40: return 1;
		case 39: return 2;
		case 42: case 44: return 3;
		case 46: return 4;
		case 41: case 43: case 45: case 47: case 48: case 50: return 5;
		case 53: case 56: return 6;
		case 49: case 51: case 52: case 55: case 57: case 59: return 7;
		default: return size_t(key) % kPads;
		}
	}
	void Play(int64_t step) noexcept {
		const int at = int(step % std::clamp(Int(kSteps), 1, 16));
		Show(0, float(at + 1));
		const float accent = Step(kAccent, at) ? 1.f : 1.f - P(kAccentLevel);
		for (size_t p = 0; p < kPads; ++p)
			if (Step(kFirst + p * kPerPad + kPattern, at))
				Strike(p, accent * (1.f - 0.4f * P(kHuman) * m_random.Unit()), 0.f, 45);
	}
	[[nodiscard]] float Fall(float seconds) const noexcept { return std::exp(-6.9078f / std::max(seconds * Rate(), 1.f)); }
	void Strike(size_t pad, float force, float pan, int key) noexcept {
		for (Hit &h : m_hits) // un fût n'a qu'une peau ; le charleston fermé étouffe l'ouvert
			if (h.active && (h.pad == pad || (pad == 3 && h.pad == 4)))
				h.choked = true;
		const Recipe &c = kRecipes[size_t(std::clamp(Int(kKit), 0, 3))][pad];
		const float tune = audio::PitchRatio(Pad(pad, kTune) + (pad == 5 ? float(key - 45) : 0.f)), decay = Pad(pad, kDecay);
		const audio::StereoGain side = audio::Pan(std::clamp(Pad(pad, kPan) + pan, -1.f, 1.f));
		Hit &h = m_hits[m_next++ % m_hits.size()];
		h = Hit{};
		h.active = true;
		h.pad = pad;
		h.left = side.left * force * Pad(pad, kPadLevel);
		h.right = side.right * force * Pad(pad, kPadLevel);
		if (const Sound *sound = Sample(pad); sound && sound->Frames() > 1) { // le son déposé remplace la synthèse
			h.sound = sound;
			h.speed = tune * sound->sampleRate / Rate();
			h.soundGain = 1.41421356f;
			h.soundFall = decay < 1.f ? Fall(float(sound->Seconds()) * decay) : 1.f;
			return;
		}
		h.hz = c.from * tune / Rate();
		h.to = c.to * tune / Rate();
		h.glide = 1.f - std::exp(-1.f / (c.sweep * Rate()));
		h.body = c.body;
		h.bodyFall = Fall(c.bodyTime * decay);
		h.noise = h.noiseStart = c.noise;
		h.bursts = c.bursts - 1;
		h.noiseFall = Fall(h.bursts > 0 ? 0.03f : c.noiseTime * decay);
		h.wait = size_t(0.011f * Rate());
		h.filter.Design(c.kind, Rate(), std::clamp(c.noiseHz * std::sqrt(tune), 40.f, Rate() * 0.45f), c.kind == kBand ? 1.4f : 0.8f);
		h.metal = c.metal;
		h.metalFall = Fall(c.metalTime * decay);
		constexpr float kRatios[6] = {1.f, 1.342f, 1.2312f, 1.6532f, 1.9523f, 2.1523f};
		const int voices = pad == 6 ? 2 : 6; // une cloche : deux carrés à la quinte environ
		for (int k = 0; k < voices; ++k)
			h.step[size_t(k)] = std::min(c.metalHz * tune * (pad == 6 && k == 1 ? 1.48f : kRatios[size_t(k)]) / Rate(), 0.45f);
		h.bright.Design(pad == 6 ? kBand : kHigh, Rate(), pad == 6 ? std::min(c.metalHz * tune * 1.6f, Rate() * 0.4f) : 6500.f, 0.8f);
	}
	void Mix(float *l, float *r, size_t n) noexcept {
		if (n == 0)
			return;
		const float drive = 1.f + P(kDrive) * 6.f, makeup = P(kLevel) * 1.2f / std::sqrt(drive), mute = std::exp(-1.f / (0.002f * Rate())), rise = 1.f / (0.0006f * Rate());
		std::array<float, kBlock> left{}, right{};
		for (Hit &h : m_hits) {
			if (!h.active)
				continue;
			const float later = Fall(kRecipes[size_t(std::clamp(Int(kKit), 0, 3))][h.pad].noiseTime * Pad(h.pad, kDecay));
			for (size_t i = 0; i < n; ++i) {
				if (h.sound) {
					float a = 0.f, b = 0.f;
					h.sound->Read(h.at, a, b);
					h.at += double(h.speed);
					left[i] += a * h.left * h.soundGain * h.gain;
					right[i] += b * h.right * h.soundGain * h.gain;
					h.soundGain *= h.soundFall;
				} else {
					h.attack = std::min(h.attack + rise, 1.f);
					float x = 0.f;
					if (h.body > 1e-5f) {
						x += Sine(h.phase) * h.body * h.attack;
						h.phase += h.hz;
						h.phase -= std::floor(h.phase);
						h.hz += (h.to - h.hz) * h.glide;
						h.body *= h.bodyFall;
					}
					if (h.noise > 1e-5f) {
						x += h.filter.Step(m_noise.Next()) * h.noise;
						h.noise *= h.noiseFall;
						if (h.bursts > 0 && --h.wait == 0) {
							h.noise = h.noiseStart;
							h.wait = size_t(0.011f * Rate());
							if (--h.bursts == 0)
								h.noiseFall = later;
						}
					}
					if (h.metal > 1e-5f) {
						float ring = 0.f;
						for (size_t k = 0; k < h.tone.size(); ++k) {
							ring += h.step[k] > 0.f ? (h.tone[k] < 0.5f ? 1.f : -1.f) : 0.f;
							h.tone[k] += h.step[k];
							h.tone[k] -= h.tone[k] >= 1.f ? 1.f : 0.f;
						}
						x += h.bright.Step(ring) * h.metal * h.attack * (h.pad == 6 ? 1.f : 0.5f);
						h.metal *= h.metalFall;
					}
					left[i] += x * h.left * h.gain;
					right[i] += x * h.right * h.gain;
				}
				if (h.choked)
					h.gain *= mute;
			}
			h.active = h.gain > 1e-4f && (h.sound ? h.at < double(h.sound->Frames()) && h.soundGain > 1e-4f : h.body > 1e-4f || h.noise > 1e-4f || h.metal > 1e-4f || h.bursts > 0);
		}
		for (size_t i = 0; i < n; ++i) {
			l[i] += std::tanh(left[i] * drive) * makeup;
			r[i] += std::tanh(right[i] * drive) * makeup;
		}
	}

	std::array<Hit, 24> m_hits{};
	audio::Noise m_noise{audio::NoiseColor::White, 303};
	Random m_random{303};
	double m_beat = 0.0, m_expected = -1.0;
	int64_t m_played = kNone;
	size_t m_next = 0;
};

} // namespace

DAW_PLUGIN(DrumMachine)
