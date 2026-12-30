// Échantillonneurs : clavier à huit zones, et découpeur de boucles. Le lecteur d'un seul son est
// l'instrument natif « sampler ».
#include <daw/plugins/dsp.hpp>
#include <daw/plugins/voice.hpp>

using namespace daw::plugin;

namespace {

// ── Clavier à zones ─────────────────────────────────────────────────────────

struct ZoneVoice : PolyVoice {
	static constexpr size_t kLayers = 4;
	struct Layer {
		const Sound *sound = nullptr;
		double at = 0.0;
		float speed = 1.f, gain = 1.f, left = 1.f, right = 1.f;
		bool back = false; ///< sens courant d'une boucle en aller-retour
	};
	std::array<Layer, kLayers> layers;
	audio::Adsr mod;
	std::array<SweepFilter, 2> filter;
};

struct MultiSampler final : Polyphonic<ZoneVoice, 24> {
	static constexpr std::string_view kId = "multi_sampler", kCategory = "sampler";
	static constexpr size_t kSounds = 8;
	static constexpr std::string_view kLoops[] = {"off", "forward", "ping_pong"};
	enum : size_t {
		kLoop, kStart, kLoopStart, kLoopEnd, kCrossfade, kAttack, kDecay, kSustain, kRelease, kCutoff, kResonance, kFilterEnv, kFilterDecay, kVelocity, kLevel, kFill, kFirst
	};
	enum : size_t { kRoot, kLow, kHigh, kSoft, kLoud, kTune, kGain, kPan, kPerZone };
#define DAW_ZONE(n, root, low, high)                                                                                                                 \
	{"root_key_" n, 0.f, 127.f, root, Scale::Integer, Unit::Key, {}, "zone_" n}, {"low_key_" n, 0.f, 127.f, low, Scale::Integer, Unit::Key, {}, "zone_" n},         \
		{"high_key_" n, 0.f, 127.f, high, Scale::Integer, Unit::Key, {}, "zone_" n}, {"low_velocity_" n, 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "zone_" n}, \
		{"high_velocity_" n, 0.f, 1.f, 1.f, Scale::Linear, Unit::Percent, {}, "zone_" n}, {"tune_" n, -12.f, 12.f, 0.f, Scale::Linear, Unit::Semitones, {}, "zone_" n}, \
		{"gain_" n, 0.f, 2.f, 1.f, Scale::Fader, Unit::Gain, {}, "zone_" n}, {"pan_" n, -1.f, 1.f, 0.f, Scale::Linear, Unit::Pan, {}, "zone_" n}
	static constexpr Param kParams[] = {
		{"loop_mode", 0.f, 2.f, 0.f, Scale::Choice, Unit::None, kLoops, "loop"},
		{"start", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "loop"},
		{"loop_start", 0.f, 1.f, 0.3f, Scale::Linear, Unit::Percent, {}, "loop"},
		{"loop_end", 0.f, 1.f, 0.9f, Scale::Linear, Unit::Percent, {}, "loop"},
		{"crossfade", 0.f, 0.2f, 0.01f, Scale::Linear, Unit::Seconds, {}, "loop"},
		{"attack", 0.001f, 8.f, 0.002f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"decay", 0.005f, 8.f, 0.5f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"sustain", 0.f, 1.f, 1.f, Scale::Linear, Unit::Percent, {}, "envelope"},
		{"release", 0.005f, 8.f, 0.2f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"cutoff", 30.f, 20000.f, 20000.f, Scale::Logarithmic, Unit::Hertz, {}, "filter"},
		{"resonance", 0.5f, 12.f, 0.7f, Scale::Logarithmic, Unit::None, {}, "filter"},
		{"filter_amount", -1.f, 1.f, 0.f, Scale::Linear, Unit::Percent, {}, "filter"},
		{"filter_decay", 0.005f, 8.f, 0.4f, Scale::Logarithmic, Unit::Seconds, {}, "filter"},
		{"velocity", 0.f, 1.f, 0.7f, Scale::Linear, Unit::Percent, {}, "output"},
		{"level", 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain, {}, "output"},
		{"fill_gaps", 0.f, 1.f, 1.f, Scale::Toggle, Unit::None, {}, "output"}, // une touche sans zone joue la plus proche
		// Une zone par octave, autour de sa note d'origine.
		DAW_ZONE("1", 60.f, 54.f, 65.f), DAW_ZONE("2", 24.f, 18.f, 29.f), DAW_ZONE("3", 36.f, 30.f, 41.f), DAW_ZONE("4", 48.f, 42.f, 53.f),
		DAW_ZONE("5", 72.f, 66.f, 77.f), DAW_ZONE("6", 84.f, 78.f, 89.f), DAW_ZONE("7", 96.f, 90.f, 101.f), DAW_ZONE("8", 108.f, 102.f, 127.f),
	};
#undef DAW_ZONE
	static constexpr Output kOutputs[] = {{"zone", View::Value, 0.f, 8.f, Unit::Count}};
	[[nodiscard]] float Zone(size_t zone, size_t param) const noexcept { return P(kFirst + zone * kPerZone + param); }

	void Update() noexcept override {
		for (ZoneVoice &v : m_voices)
			if (v.Active())
				Configure(v);
	}
	void Start(ZoneVoice &v, bool) noexcept override {
		size_t count = 0; // jusqu'à quatre zones superposées
		for (ZoneVoice::Layer &layer : v.layers)
			layer.sound = nullptr;
		size_t nearest = kSounds;
		for (size_t z = 0; z < kSounds; ++z) {
			if (const Sound *sound = Sample(z); !sound || sound->Frames() < 2)
				continue;
			if (v.key >= Zone(z, kLow) && v.key <= Zone(z, kHigh) && v.velocity >= Zone(z, kSoft) && v.velocity <= Zone(z, kLoud) && count < ZoneVoice::kLayers)
				Add(v.layers[count++], z, v.key);
			if (nearest == kSounds || std::fabs(v.key - Zone(z, kRoot)) < std::fabs(v.key - Zone(nearest, kRoot)))
				nearest = z;
		}
		if (count == 0 && nearest < kSounds && On(kFill))
			Add(v.layers[count++], nearest, v.key);
		if (count == 0) {
			v.amp.Reset();
			return;
		}
		Configure(v);
		v.mod.Reset();
		v.mod.NoteOn();
		for (SweepFilter &f : v.filter)
			f.Reset();
	}
	void Render(float *l, float *r, size_t frames) noexcept override {
		constexpr size_t kControl = 32;
		for (size_t done = 0; done < frames;) {
			const size_t n = std::min(kControl, frames - done);
			for (ZoneVoice &v : m_voices)
				if (v.Active())
					RenderVoice(v, l + done, r + done, n);
			done += n;
		}
	}

private:
	void Add(ZoneVoice::Layer &layer, size_t z, float key) noexcept {
		const Sound *sound = Sample(z);
		const audio::StereoGain pan = audio::Pan(Zone(z, kPan));
		layer = {.sound = sound,
				 .at = double(P(kStart)) * double(sound->Frames() - 1),
				 .speed = audio::PitchRatio(key - Zone(z, kRoot) + Zone(z, kTune)) * sound->sampleRate / Rate(),
				 .gain = Zone(z, kGain),
				 .left = pan.left * 1.41421356f,
				 .right = pan.right * 1.41421356f,
				 .back = false};
		Show(0, float(z + 1));
	}
	void Configure(ZoneVoice &v) noexcept {
		v.amp.Configure(Rate(), P(kAttack), P(kDecay), P(kSustain), P(kRelease));
		v.mod.Configure(Rate(), 0.002f, P(kFilterDecay), 0.f, P(kFilterDecay));
	}
	void RenderVoice(ZoneVoice &v, float *l, float *r, size_t n) noexcept {
		std::array<float, 32> left{}, right{};
		const int loop = Int(kLoop);
		bool alive = false;
		for (ZoneVoice::Layer &y : v.layers) {
			if (!y.sound)
				continue;
			const double length = double(y.sound->Frames() - 1);
			const double from = double(std::min(P(kLoopStart), P(kLoopEnd))) * length, to = std::max(double(std::max(P(kLoopStart), P(kLoopEnd))) * length, from + 32.0);
			const double fade = std::clamp(double(P(kCrossfade) * y.sound->sampleRate), 0.0, std::min(from, (to - from) * 0.5));
			for (size_t i = 0; i < n; ++i) {
				float a = 0.f, b = 0.f;
				y.sound->Read(y.at, a, b);
				if (loop == 1 && fade > 1.0 && y.at > to - fade) { // la fin de boucle se fond dans ce qui précède son début
					const float t = float((y.at - (to - fade)) / fade);
					float c = 0.f, d = 0.f;
					y.sound->Read(y.at - (to - from), c, d);
					a += (c - a) * t;
					b += (d - b) * t;
				}
				left[i] += a * y.gain * y.left;
				right[i] += b * y.gain * y.right;
				y.at += y.back ? -double(y.speed) : double(y.speed);
				if (loop == 1 && y.at >= to)
					y.at = from + std::fmod(y.at - from, to - from);
				else if (loop == 2) {
					if (!y.back && y.at >= to) {
						y.at = std::max(2.0 * to - y.at, from);
						y.back = true;
					} else if (y.back && y.at <= from) {
						y.at = std::min(2.0 * from - y.at, to);
						y.back = false;
					}
				} else if (y.at >= length) {
					y.sound = nullptr;
					break;
				}
			}
			alive = alive || y.sound;
		}
		const float cutoff = P(kCutoff) * std::exp2(v.mod.Value() * P(kFilterEnv) * 6.f);
		const bool open = cutoff >= 19900.f; // filtre grand ouvert : son intact
		v.filter[0].Set(SweepFilter::Kind::LowPass, Rate(), std::clamp(cutoff, 20.f, Rate() * 0.45f), P(kResonance));
		v.filter[1].CopyDesign(v.filter[0]);
		const float gain = Touch(v, P(kVelocity)) * P(kLevel);
		for (size_t i = 0; i < n; ++i) {
			const float env = v.amp.Next() * gain, fl = v.filter[0].Step(left[i]), fr = v.filter[1].Step(right[i]);
			(void)v.mod.Next();
			l[i] += (open ? left[i] : fl) * env * v.pan.left;
			r[i] += (open ? right[i] : fr) * env * v.pan.right;
		}
		if (!alive)
			v.amp.Reset();
	}
};

// ── Découpeur ───────────────────────────────────────────────────────────────

struct SliceVoice : PolyVoice {
	double at = 0.0, from = 0.0, to = 0.0;
	float speed = 1.f;
};

struct Slicer final : Polyphonic<SliceVoice, 16> {
	static constexpr std::string_view kId = "slicer", kCategory = "sampler";
	static constexpr size_t kSounds = 1, kMaxSlices = 64;
	static constexpr std::string_view kModes[] = {"equal", "transients"};
	static constexpr std::string_view kPlays[] = {"one_shot", "held", "loop"};
	enum : size_t { kMode, kSlices, kSensitivity, kBaseKey, kPlay, kReverse, kPitch, kStretch, kBeats, kAttack, kRelease, kChoke, kVelocity, kLevel };
	static constexpr Param kParams[] = {
		{"slice_mode", 0.f, 1.f, 0.f, Scale::Choice, Unit::None, kModes, "slicing"},
		{"slices", 2.f, float(kMaxSlices), 16.f, Scale::Integer, Unit::None, {}, "slicing"},
		{"sensitivity", 0.f, 1.f, 0.5f, Scale::Linear, Unit::Percent, {}, "slicing"},
		{"base_key", 0.f, 96.f, 36.f, Scale::Integer, Unit::Key, {}, "slicing"},
		{"play_mode", 0.f, 2.f, 0.f, Scale::Choice, Unit::None, kPlays, "playback"},
		{"reverse", 0.f, 1.f, 0.f, Scale::Toggle, Unit::None, {}, "playback"},
		{"pitch", -24.f, 24.f, 0.f, Scale::Linear, Unit::Semitones, {}, "playback"},
		{"tempo_sync", 0.f, 1.f, 0.f, Scale::Toggle, Unit::None, {}, "playback"}, // la vitesse suit le tempo du morceau
		{"loop_beats", 1.f, 32.f, 4.f, Scale::Integer, Unit::None, {}, "playback"}, // durée du son entier, en noires
		{"attack", 0.0005f, 0.5f, 0.001f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"release", 0.002f, 2.f, 0.02f, Scale::Logarithmic, Unit::Seconds, {}, "envelope"},
		{"choke", 0.f, 1.f, 1.f, Scale::Toggle, Unit::None, {}, "envelope"}, // une tranche coupe la précédente
		{"velocity", 0.f, 1.f, 0.7f, Scale::Linear, Unit::Percent, {}, "output"},
		{"level", 0.f, 2.f, 0.8f, Scale::Fader, Unit::Gain, {}, "output"},
	};
	static constexpr Output kOutputs[] = {{"slice", View::Value, 0.f, float(kMaxSlices), Unit::Count}, {"slice_count", View::Value, 0.f, float(kMaxSlices), Unit::Count}};

	void Prepare() override {
		m_sound = Sample();
		if (!m_sound || m_sound->Frames() < 512) {
			m_sound = nullptr;
			return;
		}
		// Attaques : sauts de l'énergie des aigus d'une tranche de 5 ms à la suivante.
		const auto hop = size_t(m_sound->sampleRate * 0.005f);
		float previous = 0.f, strongest = 1e-9f;
		size_t last = 0;
		for (size_t at = hop; at + hop < m_sound->Frames(); at += hop) {
			float energy = 0.f;
			for (size_t i = at; i < at + hop; ++i) {
				const float d = m_sound->left[i] - m_sound->left[i - 1] + m_sound->right[i] - m_sound->right[i - 1];
				energy += d * d;
			}
			energy = std::sqrt(energy / float(hop));
			const float rise = energy - previous * 1.15f;
			previous = std::max(energy, previous * 0.8f);
			if (rise <= 0.f)
				continue;
			strongest = std::max(strongest, rise);
			if (!m_onsets.empty() && at - last < hop * 8) { // 40 ms au moins entre deux : on garde le plus net
				if (rise > m_onsets.back().strength)
					m_onsets.back().strength = rise;
				continue;
			}
			m_onsets.push_back({double(at > hop / 4 ? at - hop / 4 : 0), rise});
			last = at;
		}
		for (Onset &o : m_onsets)
			o.strength /= strongest;
	}
	void Update() noexcept override {
		for (SliceVoice &v : m_voices)
			if (v.Active())
				v.amp.Configure(Rate(), P(kAttack), 1.f, 1.f, P(kRelease));
		if (!m_sound)
			return;
		const double length = double(m_sound->Frames());
		m_count = 0;
		if (Int(kMode) == 0) {
			m_count = size_t(std::clamp(Int(kSlices), 2, int(kMaxSlices)));
			for (size_t i = 0; i < m_count; ++i)
				m_cuts[i] = length * double(i) / double(m_count);
		} else {
			const float least = std::pow(1.f - P(kSensitivity), 2.f) * 0.8f + 0.01f;
			m_cuts[m_count++] = 0.0;
			for (const Onset &o : m_onsets)
				if (o.strength >= least && o.at > 0.0 && m_count < kMaxSlices)
					m_cuts[m_count++] = o.at;
		}
		m_cuts[m_count] = length;
		Show(1, float(m_count));
	}
	void Start(SliceVoice &v, bool) noexcept override {
		const int slice = int(v.key) - Int(kBaseKey);
		if (!m_sound || slice < 0 || slice >= int(m_count)) {
			v.amp.Reset();
			return;
		}
		if (On(kChoke))
			for (SliceVoice &other : m_voices)
				if (&other != &v && other.Active())
					other.amp.Kill();
		v.amp.Configure(Rate(), P(kAttack), 1.f, 1.f, P(kRelease));
		v.from = m_cuts[size_t(slice)];
		v.to = m_cuts[size_t(slice) + 1];
		v.at = On(kReverse) ? v.to - 1.0 : v.from;
		Show(0, float(slice + 1));
	}
	void Release(SliceVoice &v) noexcept override {
		if (Int(kPlay) != 0)
			v.amp.NoteOff();
	}
	void AllOff() noexcept override {
		for (SliceVoice &v : m_voices)
			v.amp.NoteOff();
	}
	void Render(float *l, float *r, size_t n) noexcept override {
		if (!m_sound)
			return;
		float speed = audio::PitchRatio(P(kPitch)) * m_sound->sampleRate / Rate();
		if (On(kStretch))
			speed = float(double(m_sound->Frames()) / (double(P(kBeats)) * BeatFrames())) * audio::PitchRatio(P(kPitch));
		const double step = On(kReverse) ? -double(speed) : double(speed);
		const bool loop = Int(kPlay) == 2;
		for (SliceVoice &v : m_voices) {
			if (!v.Active())
				continue;
			const float gain = Touch(v, P(kVelocity)) * P(kLevel);
			const double fade = double(speed) * double(Rate()) * 0.002; // bords de tranche adoucis sur 2 ms
			for (size_t i = 0; i < n && v.Active(); ++i) {
				float a = 0.f, b = 0.f;
				m_sound->Read(v.at, a, b);
				const float edge = float(std::clamp((step > 0.0 ? v.to - v.at : v.at - v.from) / fade, 0.0, 1.0)), env = v.amp.Next() * gain * edge;
				l[i] += a * env * v.pan.left;
				r[i] += b * env * v.pan.right;
				v.at += step;
				if (v.at >= v.to || v.at < v.from) {
					if (loop && !v.Released())
						v.at = step > 0.0 ? v.from : v.to - 1.0;
					else
						v.amp.Reset();
				}
			}
		}
	}

private:
	struct Onset {
		double at;
		float strength;
	};
	const Sound *m_sound = nullptr;
	std::vector<Onset> m_onsets;
	std::array<double, kMaxSlices + 1> m_cuts{};
	size_t m_count = 0;
};

} // namespace

DAW_PLUGIN(MultiSampler, Slicer)
