#include "audio/instrument.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "audio/synth.hpp"
#include "registry.hpp"
#include "soundfont_player.hpp"

namespace audio {

float KeyFrequency(float key) noexcept { return 440.f * std::exp2((key - 69.f) / 12.f); }

void Instrument::Process(std::span<const NoteEvent> events, float *left, float *right, size_t frames, const Transport &transport) noexcept {
	std::fill_n(left, frames, 0.f);
	std::fill_n(right, frames, 0.f);
	Update(transport);
	size_t done = 0;
	for (const NoteEvent &event : events) { // rendu découpé aux évènements : précision à la trame
		const size_t at = std::min<size_t>(event.frame, frames);
		if (at > done) {
			Render(left + done, right + done, at - done);
			done = at;
		}
		Handle(event);
	}
	if (done < frames)
		Render(left + done, right + done, frames - done);
}

namespace {

constexpr float kTwoPi = 6.28318530718f;
constexpr size_t kControlFrames = 16; ///< filtres et hauteurs modulés tous les 16 échantillons

constexpr std::array<std::string_view, 5> kWaves = {"sine", "triangle", "sawtooth", "square", "noise"};
constexpr std::array<std::string_view, 4> kFilters = {"lowpass", "highpass", "bandpass", "notch"};
constexpr std::array<std::string_view, 4> kLfoTargets = {"none", "pitch", "cutoff", "volume"};

[[nodiscard]] Waveform WaveOf(int index) noexcept {
	constexpr Waveform kMap[] = {Waveform::Sine, Waveform::Triangle, Waveform::Sawtooth, Waveform::Square, Waveform::Noise};
	return kMap[std::clamp(index, 0, 4)];
}
[[nodiscard]] BiQuadKind FilterOf(int index) noexcept {
	constexpr BiQuadKind kMap[] = {BiQuadKind::LowPass, BiQuadKind::HighPass, BiQuadKind::BandPass, BiQuadKind::Notch};
	return kMap[std::clamp(index, 0, 3)];
}

/// Oscillateur basse fréquence (sinus), avancé une fois par tranche de contrôle.
struct Lfo {
	float phase = 0.f;
	[[nodiscard]] float Advance(float rate, float sampleRate, size_t frames) noexcept {
		const float value = std::sin(kTwoPi * phase);
		phase += rate * float(frames) / sampleRate;
		phase -= std::floor(phase);
		return value;
	}
};

struct LfoAmounts {
	float semitones = 0.f, octaves = 0.f, gain = 1.f;
};
/// Répartition du LFO : ±12 demi-tons, ±4 octaves de coupure, ou trémolo.
[[nodiscard]] LfoAmounts RouteLfo(int target, float value, float depth) noexcept {
	LfoAmounts out;
	switch (target) {
	case 1: out.semitones = value * depth * depth * 12.f; break; // course fine près de zéro (vibrato)
	case 2: out.octaves = value * depth * 4.f; break;
	case 3: out.gain = 1.f - depth * (0.5f + 0.5f * value); break;
	default: break;
	}
	return out;
}

// ── Synthétiseur polyphonique ───────────────────────────────────────────────

enum PolyParam : size_t {
	kOsc1Wave, kOsc1Pitch, kOsc1Level, kOsc2Wave, kOsc2Pitch, kOsc2Detune, kOsc2Level, kNoiseLevel,
	kFilterType, kCutoff, kResonance, kFilterAmount, kKeyTrack,
	kAttack, kDecay, kSustain, kRelease, kFilterAttack, kFilterDecay, kFilterSustain, kFilterRelease,
	kLfoRate, kLfoDepth, kLfoTarget, kVelocity, kPolyLevel,
	kPolyCount
};

constexpr ParamInfo kPolyInfos[kPolyCount] = {
	{"osc1_wave", 0.f, 4.f, 2.f, ParamScale::Choice, ParamUnit::None, kWaves},
	{"osc1_pitch", -24.f, 24.f, 0.f, ParamScale::Integer, ParamUnit::Semitones},
	{"osc1_level", 0.f, 1.f, 0.7f, ParamScale::Linear, ParamUnit::Percent},
	{"osc2_wave", 0.f, 4.f, 2.f, ParamScale::Choice, ParamUnit::None, kWaves},
	{"osc2_pitch", -24.f, 24.f, 0.f, ParamScale::Integer, ParamUnit::Semitones},
	{"osc2_detune", 0.f, 50.f, 8.f, ParamScale::Linear, ParamUnit::Cents},
	{"osc2_level", 0.f, 1.f, 0.5f, ParamScale::Linear, ParamUnit::Percent},
	{"noise_level", 0.f, 1.f, 0.f, ParamScale::Linear, ParamUnit::Percent},
	{"filter_type", 0.f, 3.f, 0.f, ParamScale::Choice, ParamUnit::None, kFilters},
	{"cutoff", 30.f, 18000.f, 4000.f, ParamScale::Logarithmic, ParamUnit::Hertz},
	{"resonance", 0.5f, 12.f, 0.8f, ParamScale::Logarithmic, ParamUnit::None},
	{"filter_amount", -1.f, 1.f, 0.25f, ParamScale::Linear, ParamUnit::Percent},
	{"key_track", 0.f, 1.f, 0.3f, ParamScale::Linear, ParamUnit::Percent},
	{"attack", 0.001f, 8.f, 0.005f, ParamScale::Logarithmic, ParamUnit::Seconds},
	{"decay", 0.005f, 8.f, 0.3f, ParamScale::Logarithmic, ParamUnit::Seconds},
	{"sustain", 0.f, 1.f, 0.7f, ParamScale::Linear, ParamUnit::Percent},
	{"release", 0.005f, 8.f, 0.25f, ParamScale::Logarithmic, ParamUnit::Seconds},
	{"filter_attack", 0.001f, 8.f, 0.005f, ParamScale::Logarithmic, ParamUnit::Seconds},
	{"filter_decay", 0.005f, 8.f, 0.4f, ParamScale::Logarithmic, ParamUnit::Seconds},
	{"filter_sustain", 0.f, 1.f, 0.3f, ParamScale::Linear, ParamUnit::Percent},
	{"filter_release", 0.005f, 8.f, 0.3f, ParamScale::Logarithmic, ParamUnit::Seconds},
	{"lfo_rate", 0.05f, 20.f, 5.f, ParamScale::Logarithmic, ParamUnit::Hertz},
	{"lfo_depth", 0.f, 1.f, 0.f, ParamScale::Linear, ParamUnit::Percent},
	{"lfo_target", 0.f, 3.f, 1.f, ParamScale::Choice, ParamUnit::None, kLfoTargets},
	{"velocity", 0.f, 1.f, 0.7f, ParamScale::Linear, ParamUnit::Percent},
	{"level", 0.f, 2.f, 0.7f, ParamScale::Fader, ParamUnit::Gain},
};

class PolySynth final : public Instrument {
public:
	explicit PolySynth(float rate) : Instrument(InstrumentKind::PolySynth, kPolyInfos, rate) {}

	void Reset() noexcept override {
		for (SynthVoice &v : m_voices) {
			v.amp.Reset();
			v.filterEnv.Reset();
		}
	}
	[[nodiscard]] size_t ActiveVoices() const noexcept override { return m_voices.ActiveCount(); }

protected:
	void Update(const Transport &) noexcept override {
		for (size_t i = 0; i < kPolyCount; ++i)
			m_p[i] = Params().Get(i);
		for (SynthVoice &v : m_voices)
			if (v.Active())
				Configure(v);
	}

	void Handle(const NoteEvent &e) noexcept override {
		if (e.type == NoteEvent::Type::On) {
			bool stolen = false;
			SynthVoice &v = m_voices.Allocate(&stolen);
			if (!stolen) { // une voix volée garde phases et filtres : pas de saut
				v.osc1.Reset();
				v.osc2[0].Reset();
				v.osc2[1].Reset();
				v.filter[0].Reset();
				v.filter[1].Reset();
				v.amp.Reset();
				v.filterEnv.Reset();
			}
			v.id = e.id;
			v.key = float(e.key);
			v.gain = 1.f + m_p[kVelocity] * (e.velocity - 1.f);
			v.pan = Pan(e.pan);
			Configure(v);
			v.amp.NoteOn();
			v.filterEnv.NoteOn();
			return;
		}
		for (SynthVoice &v : m_voices)
			if (v.Active() && (e.type == NoteEvent::Type::AllOff || v.id == e.id)) {
				v.amp.NoteOff();
				v.filterEnv.NoteOff();
			}
	}

	void Render(float *left, float *right, size_t frames) noexcept override {
		for (size_t done = 0; done < frames;) {
			const size_t n = std::min(kControlFrames, frames - done);
			const LfoAmounts lfo = RouteLfo(int(m_p[kLfoTarget]), m_lfo.Advance(m_p[kLfoRate], m_rate, n), m_p[kLfoDepth]);
			const float level = m_p[kPolyLevel] * 0.35f * lfo.gain; // marge : accords sans saturation
			for (SynthVoice &v : m_voices) {
				if (!v.Active())
					continue;
				const float detune = m_p[kOsc2Detune] / 100.f;
				v.osc1.frequency = KeyFrequency(v.key + m_p[kOsc1Pitch] + lfo.semitones);
				v.osc2[0].frequency = KeyFrequency(v.key + m_p[kOsc2Pitch] + detune + lfo.semitones);
				v.osc2[1].frequency = KeyFrequency(v.key + m_p[kOsc2Pitch] - detune + lfo.semitones);
				const float octaves = v.filterEnv.Value() * m_p[kFilterAmount] * 6.f + (v.key - 60.f) / 12.f * m_p[kKeyTrack] + lfo.octaves;
				const float cutoff = std::clamp(m_p[kCutoff] * std::exp2(octaves), 20.f, 20000.f);
				const BiQuadKind kind = FilterOf(int(m_p[kFilterType]));
				v.filter[0].Design(kind, m_rate, cutoff, m_p[kResonance]);
				v.filter[1].CopyDesign(v.filter[0]);
				const float gl = v.gain * level * v.pan.left * 1.41421356f, gr = v.gain * level * v.pan.right * 1.41421356f;
				for (size_t i = done; i < done + n; ++i) {
					const float env = v.amp.Next();
					(void)v.filterEnv.Next();
					const float common = v.osc1.Next(m_rate) + (m_p[kNoiseLevel] > 0.f ? m_noise.Next() * m_p[kNoiseLevel] : 0.f);
					float l = common + v.osc2[0].Next(m_rate), r = common + v.osc2[1].Next(m_rate);
					l = v.filter[0].Step(l);
					r = v.filter[1].Step(r);
					left[i] += l * env * gl;
					right[i] += r * env * gr;
				}
			}
			done += n;
		}
	}

private:
	struct SynthVoice {
		Oscillator osc1, osc2[2];
		BiQuad filter[2];
		Adsr amp, filterEnv;
		uint32_t id = 0;
		float key = 60.f, gain = 1.f;
		StereoGain pan{0.7071f, 0.7071f};
		[[nodiscard]] bool Active() const noexcept { return amp.Active(); }
		[[nodiscard]] bool Released() const noexcept { return amp.Released(); }
	};
	void Configure(SynthVoice &v) noexcept {
		v.osc1.shape = WaveOf(int(m_p[kOsc1Wave]));
		v.osc1.amplitude = m_p[kOsc1Level];
		for (Oscillator &o : v.osc2) {
			o.shape = WaveOf(int(m_p[kOsc2Wave]));
			o.amplitude = m_p[kOsc2Level];
		}
		v.amp.Configure(m_rate, m_p[kAttack], m_p[kDecay], m_p[kSustain], m_p[kRelease]);
		v.filterEnv.Configure(m_rate, m_p[kFilterAttack], m_p[kFilterDecay], m_p[kFilterSustain], m_p[kFilterRelease]);
	}
	float m_p[kPolyCount]{};
	VoiceBank<SynthVoice, 16> m_voices;
	Lfo m_lfo;
	Noise m_noise{NoiseColor::White, 0x51A7E1u};
};

// ── Batterie ────────────────────────────────────────────────────────────────

constexpr std::array<std::string_view, 10> kPads = {"keys", "kick", "snare", "clap", "closed_hat", "open_hat", "tom", "crash", "cowbell", "rim"};
enum class Pad : uint8_t { Keys, Kick, Snare, Clap, ClosedHat, OpenHat, Tom, Crash, Cowbell, Rim };

enum DrumParam : size_t { kPad, kTune, kDrumDecay, kTone, kSnap, kDrive, kSampleMix, kDrumLevel, kDrumCount };
constexpr ParamInfo kDrumInfos[kDrumCount] = {
	{"pad", 0.f, 9.f, 0.f, ParamScale::Choice, ParamUnit::None, kPads},
	{"tune", -24.f, 24.f, 0.f, ParamScale::Linear, ParamUnit::Semitones},
	{"drum_decay", 0.25f, 4.f, 1.f, ParamScale::Logarithmic, ParamUnit::None},
	{"tone", 0.f, 1.f, 0.5f, ParamScale::Linear, ParamUnit::Percent},
	{"snap", 0.f, 1.f, 0.5f, ParamScale::Linear, ParamUnit::Percent},
	{"drive", 0.f, 1.f, 0.f, ParamScale::Linear, ParamUnit::Percent},
	{"sample_mix", 0.f, 1.f, 1.f, ParamScale::Linear, ParamUnit::Percent},
	{"level", 0.f, 2.f, 0.8f, ParamScale::Fader, ParamUnit::Gain},
};

/// Touche General MIDI → percussion.
[[nodiscard]] Pad PadOfKey(int key) noexcept {
	switch (key) {
	case 35: case 36: return Pad::Kick;
	case 37: return Pad::Rim;
	case 38: case 40: return Pad::Snare;
	case 39: return Pad::Clap;
	case 42: case 44: return Pad::ClosedHat;
	case 46: return Pad::OpenHat;
	case 41: case 43: case 45: case 47: case 48: case 50: return Pad::Tom;
	case 49: case 51: case 55: case 57: case 59: return Pad::Crash;
	case 53: case 56: return Pad::Cowbell;
	default: break;
	}
	constexpr Pad kCycle[12] = {Pad::Kick, Pad::Rim, Pad::Snare, Pad::Clap, Pad::Snare, Pad::Tom, Pad::ClosedHat, Pad::Tom, Pad::ClosedHat, Pad::Tom, Pad::OpenHat, Pad::Crash};
	return kCycle[((key % 12) + 12) % 12]; // autres octaves : même disposition
}

class DrumKit final : public Instrument {
public:
	DrumKit(float rate, SamplePtr sample) : Instrument(InstrumentKind::DrumKit, kDrumInfos, rate), m_sample(std::move(sample)) {}

	void Reset() noexcept override {
		m_bodies = VoicePool<8>(Waveform::Sine);
		m_metal = VoicePool<4>(Waveform::Square);
		for (NoiseHit &h : m_hits)
			h = NoiseHit{};
		for (SampleHit &h : m_samples)
			h = SampleHit{};
	}
	[[nodiscard]] size_t ActiveVoices() const noexcept override {
		size_t n = m_bodies.ActiveCount() + m_metal.ActiveCount();
		for (const NoiseHit &h : m_hits)
			n += h.Active() ? size_t{1} : size_t{0};
		for (const SampleHit &h : m_samples)
			n += h.active ? size_t{1} : size_t{0};
		return n;
	}

protected:
	void Update(const Transport &) noexcept override {
		for (size_t i = 0; i < kDrumCount; ++i)
			m_p[i] = Params().Get(i);
	}
	void Handle(const NoteEvent &e) noexcept override {
		if (e.type != NoteEvent::Type::On)
			return; // percussions : la frappe s'éteint d'elle-même
		const auto fixed = Pad(int(m_p[kPad]));
		const Pad pad = fixed == Pad::Keys ? PadOfKey(e.key) : fixed;
		// Son choisi : la touche transpose autour du do central. Kit : elle désigne le fût.
		const float shift = m_p[kTune] + (fixed == Pad::Keys ? TomShift(e.key) : float(e.key) - 60.f);
		Strike(pad, PitchRatio(shift), e.velocity, e.pan);
		if (m_sample && m_p[kSampleMix] > 0.f) {
			SampleHit &h = m_samples[m_nextSample++ % m_samples.size()];
			h.play = {.sample = m_sample.get(), .end = double(m_sample->Frames()), .speed = double(PitchRatio(shift) * m_sample->sampleRate / m_rate), .fadeOut = 48.0};
			h.index = 0.0;
			h.gain = e.velocity * m_p[kSampleMix];
			h.pan = Pan(e.pan);
			h.active = true;
		}
	}
	void Render(float *left, float *right, size_t frames) noexcept override {
		const float level = m_p[kDrumLevel], drive = 1.f + m_p[kDrive] * 7.f, makeup = 1.f / std::sqrt(drive);
		for (size_t i = 0; i < frames; ++i) {
			float l = 0.f, r = 0.f, send = 0.f;
			m_bodies.Mix(m_rate, l, r, send);
			m_metal.Mix(m_rate, l, r, send);
			for (NoiseHit &h : m_hits)
				h.Mix(m_noise, m_rate, l, r);
			for (SampleHit &h : m_samples) {
				if (!h.active)
					continue;
				float sl = 0.f, sr = 0.f;
				h.active = h.play.Mix(h.index, 0.0, h.gain, sl, sr);
				h.index += 1.0;
				l += sl * h.pan.left * 1.41421356f;
				r += sr * h.pan.right * 1.41421356f;
			}
			if (drive > 1.f) {
				l = std::tanh(l * drive) * makeup;
				r = std::tanh(r * drive) * makeup;
			}
			left[i] += l * level;
			right[i] += r * level;
		}
	}

private:
	/// Bouffée de bruit filtré, éventuellement différée (frappes multiples d'un clap).
	struct NoiseHit {
		BiQuad filter;
		Envelope env;
		StereoGain pan{0.7071f, 0.7071f};
		size_t delay = 0;
		bool open = false; ///< charleston ouvert : étouffé par le fermé
		[[nodiscard]] bool Active() const noexcept { return delay > 0 || env.Active(); }
		void Mix(Noise &noise, float rate, float &l, float &r) noexcept {
			if (delay > 0) {
				--delay;
				return;
			}
			if (!env.Active())
				return;
			const float s = filter.Step(noise.Next()) * env.Next(rate);
			l += s * pan.left;
			r += s * pan.right;
		}
	};
	struct SampleHit {
		SamplePlayback play;
		double index = 0.0;
		float gain = 0.f;
		StereoGain pan{0.7071f, 0.7071f};
		bool active = false;
	};

	/// Kit par touches : seuls les toms sont accordés à leur touche.
	[[nodiscard]] static float TomShift(int key) noexcept { return PadOfKey(key) == Pad::Tom ? float(key) - 45.f : 0.f; }

	void Burst(BiQuadKind kind, float hz, float q, float level, float seconds, float pan, float delaySeconds = 0.f, bool open = false) noexcept {
		NoiseHit &h = m_hits[m_nextHit++ % m_hits.size()];
		h = NoiseHit{};
		h.filter.Design(kind, m_rate, hz, q);
		h.env.Trigger(level, 0.0008f, seconds * m_p[kDrumDecay] / 5.f);
		h.pan = Pan(pan);
		h.delay = size_t(delaySeconds * m_rate);
		h.open = open;
	}
	void Strike(Pad pad, float ratio, float velocity, float pan) noexcept {
		const float decay = m_p[kDrumDecay], tone = m_p[kTone], snap = m_p[kSnap], v = velocity;
		const float bright = 0.5f + tone; // 0,5…1,5
		switch (pad) {
		case Pad::Keys:
		case Pad::Kick:
			m_bodies.Play({.from = (110.f + 130.f * tone) * ratio, .to = 44.f * ratio, .duration = 0.09f * decay, .level = v * 0.55f, .attack = 0.001f, .pan = pan});
			m_bodies.Play({.from = 58.f * ratio, .to = 42.f * ratio, .duration = 0.55f * decay, .level = v * 0.95f, .attack = 0.002f, .pan = pan});
			Burst(BiQuadKind::LowPass, 2500.f * bright, 0.7f, v * 0.5f * snap, 0.02f, pan);
			break;
		case Pad::Snare:
			m_bodies.Play({.from = 280.f * ratio, .to = 180.f * ratio, .duration = 0.18f * decay, .level = v * 0.6f, .attack = 0.001f, .pan = pan});
			Burst(BiQuadKind::HighPass, 1200.f * bright, 0.8f, v * (0.25f + 0.6f * snap), 0.24f, pan);
			break;
		case Pad::Clap:
			for (int i = 0; i < 3; ++i)
				Burst(BiQuadKind::BandPass, 1500.f * bright * ratio, 1.6f, v * 1.1f, 0.03f, pan, 0.011f * float(i));
			Burst(BiQuadKind::BandPass, 1500.f * bright * ratio, 1.3f, v * (0.5f + snap), 0.28f, pan, 0.033f);
			break;
		case Pad::ClosedHat:
			for (NoiseHit &h : m_hits)
				if (h.open)
					h.env.Trigger(0.0001f, 0.0008f, 0.001f);
			Burst(BiQuadKind::HighPass, 6500.f * bright * ratio, 0.9f, v * 0.5f, 0.07f, pan);
			break;
		case Pad::OpenHat: Burst(BiQuadKind::HighPass, 6000.f * bright * ratio, 0.9f, v * 0.45f, 0.55f, pan, 0.f, true); break;
		case Pad::Tom:
			m_bodies.Play({.from = 170.f * ratio, .to = 95.f * ratio, .duration = 0.4f * decay, .level = v * 0.85f, .attack = 0.001f, .pan = pan});
			Burst(BiQuadKind::LowPass, 1500.f * bright, 0.7f, v * 0.3f * snap, 0.04f, pan);
			break;
		case Pad::Crash:
			Burst(BiQuadKind::HighPass, 4000.f * bright * ratio, 0.7f, v * 0.4f, 1.8f, pan);
			Burst(BiQuadKind::BandPass, 7500.f * bright * ratio, 1.2f, v * 0.4f, 1.1f, pan);
			break;
		case Pad::Cowbell:
			m_metal.Play({.from = 562.f * ratio, .to = 560.f * ratio, .duration = 0.35f * decay, .level = v * 0.22f, .attack = 0.001f, .pan = pan});
			m_metal.Play({.from = 847.f * ratio, .to = 845.f * ratio, .duration = 0.3f * decay, .level = v * 0.22f, .attack = 0.001f, .pan = pan});
			break;
		case Pad::Rim:
			m_metal.Play({.from = 1750.f * ratio, .to = 1650.f * ratio, .duration = 0.045f * decay, .level = v * 0.35f, .attack = 0.0005f, .pan = pan});
			Burst(BiQuadKind::BandPass, 3000.f * bright * ratio, 1.5f, v * 0.6f * snap, 0.03f, pan);
			break;
		}
	}

	float m_p[kDrumCount]{};
	SamplePtr m_sample;
	VoicePool<8> m_bodies{Waveform::Sine};
	VoicePool<4> m_metal{Waveform::Square};
	std::array<NoiseHit, 12> m_hits{};
	std::array<SampleHit, 6> m_samples{};
	size_t m_nextHit = 0, m_nextSample = 0;
	Noise m_noise{NoiseColor::White, 0xD12A5u};
};

// ── Basse / lead monophonique ───────────────────────────────────────────────

enum MonoParam : size_t {
	kMonoWave, kMonoOctave, kSubLevel, kGlide, kLegato, kMonoCutoff, kMonoResonance, kMonoAmount, kMonoFilterDecay,
	kMonoAttack, kMonoDecay, kMonoSustain, kMonoRelease, kMonoLfoRate, kMonoLfoDepth, kMonoLfoTarget, kMonoDrive, kMonoVelocity, kMonoLevel,
	kMonoCount
};
constexpr ParamInfo kMonoInfos[kMonoCount] = {
	{"osc1_wave", 0.f, 4.f, 2.f, ParamScale::Choice, ParamUnit::None, kWaves},
	{"octave", -3.f, 3.f, -1.f, ParamScale::Integer, ParamUnit::None},
	{"sub_level", 0.f, 1.f, 0.4f, ParamScale::Linear, ParamUnit::Percent},
	{"glide", 0.001f, 2.f, 0.04f, ParamScale::Logarithmic, ParamUnit::Seconds},
	{"legato", 0.f, 1.f, 1.f, ParamScale::Toggle, ParamUnit::None},
	{"cutoff", 30.f, 18000.f, 700.f, ParamScale::Logarithmic, ParamUnit::Hertz},
	{"resonance", 0.5f, 16.f, 2.f, ParamScale::Logarithmic, ParamUnit::None},
	{"filter_amount", -1.f, 1.f, 0.4f, ParamScale::Linear, ParamUnit::Percent},
	{"filter_decay", 0.005f, 8.f, 0.25f, ParamScale::Logarithmic, ParamUnit::Seconds},
	{"attack", 0.001f, 8.f, 0.003f, ParamScale::Logarithmic, ParamUnit::Seconds},
	{"decay", 0.005f, 8.f, 0.3f, ParamScale::Logarithmic, ParamUnit::Seconds},
	{"sustain", 0.f, 1.f, 0.8f, ParamScale::Linear, ParamUnit::Percent},
	{"release", 0.005f, 8.f, 0.08f, ParamScale::Logarithmic, ParamUnit::Seconds},
	{"lfo_rate", 0.05f, 20.f, 5.f, ParamScale::Logarithmic, ParamUnit::Hertz},
	{"lfo_depth", 0.f, 1.f, 0.f, ParamScale::Linear, ParamUnit::Percent},
	{"lfo_target", 0.f, 3.f, 1.f, ParamScale::Choice, ParamUnit::None, kLfoTargets},
	{"drive", 0.f, 1.f, 0.2f, ParamScale::Linear, ParamUnit::Percent},
	{"velocity", 0.f, 1.f, 0.6f, ParamScale::Linear, ParamUnit::Percent},
	{"level", 0.f, 2.f, 0.7f, ParamScale::Fader, ParamUnit::Gain},
};

class MonoSynth final : public Instrument {
public:
	explicit MonoSynth(float rate) : Instrument(InstrumentKind::MonoSynth, kMonoInfos, rate) {}
	void Reset() noexcept override {
		m_amp.Reset();
		m_filterEnv.Reset();
		m_held = 0;
	}
	[[nodiscard]] size_t ActiveVoices() const noexcept override { return m_amp.Active() ? 1 : 0; }

protected:
	void Update(const Transport &) noexcept override {
		for (size_t i = 0; i < kMonoCount; ++i)
			m_p[i] = Params().Get(i);
		m_osc.shape = WaveOf(int(m_p[kMonoWave]));
		m_osc.amplitude = 0.8f;
		m_sub.shape = Waveform::Sine;
		m_sub.amplitude = m_p[kSubLevel];
		m_amp.Configure(m_rate, m_p[kMonoAttack], m_p[kMonoDecay], m_p[kMonoSustain], m_p[kMonoRelease]);
		m_filterEnv.Configure(m_rate, 0.001f, m_p[kMonoFilterDecay], 0.f, m_p[kMonoFilterDecay]);
	}
	void Handle(const NoteEvent &e) noexcept override {
		if (e.type == NoteEvent::Type::AllOff) {
			m_held = 0;
			m_amp.NoteOff();
			return;
		}
		if (e.type == NoteEvent::Type::On) {
			const bool legato = m_held > 0 && m_p[kLegato] >= 0.5f;
			if (m_held == m_notes.size()) { // pile pleine : la plus ancienne est oubliée
				std::shift_left(m_notes.begin(), m_notes.end(), 1);
				--m_held;
			}
			m_notes[m_held++] = {e.id, float(e.key), e.velocity, e.pan};
			if (!m_amp.Active()) { // premier son : pas de glissando depuis une note éteinte
				m_pitch = float(e.key);
				m_osc.Reset();
				m_sub.Reset();
				m_filter.Reset();
			}
			if (!legato) {
				m_amp.NoteOn();
				m_filterEnv.NoteOn();
			}
			Aim();
			return;
		}
		const auto end = m_notes.begin() + std::ptrdiff_t(m_held);
		const auto it = std::find_if(m_notes.begin(), end, [&](const Held &h) { return h.id == e.id; });
		if (it == end)
			return;
		std::move(it + 1, end, it);
		if (--m_held == 0)
			m_amp.NoteOff();
		else
			Aim(); // retour à la note encore tenue
	}
	void Render(float *left, float *right, size_t frames) noexcept override {
		if (!m_amp.Active())
			return;
		const float glide = 1.f - std::exp(-float(kControlFrames) / (std::max(m_p[kGlide], 0.001f) * 0.33f * m_rate));
		const float drive = 1.f + m_p[kMonoDrive] * 9.f, makeup = 1.f / std::sqrt(drive);
		for (size_t done = 0; done < frames;) {
			const size_t n = std::min(kControlFrames, frames - done);
			m_pitch += (m_target - m_pitch) * (n == kControlFrames ? glide : glide * float(n) / float(kControlFrames));
			const LfoAmounts lfo = RouteLfo(int(m_p[kMonoLfoTarget]), m_lfo.Advance(m_p[kMonoLfoRate], m_rate, n), m_p[kMonoLfoDepth]);
			const float key = m_pitch + m_p[kMonoOctave] * 12.f + lfo.semitones;
			m_osc.frequency = KeyFrequency(key);
			m_sub.frequency = KeyFrequency(key - 12.f);
			m_filter.Design(BiQuadKind::LowPass, m_rate, std::clamp(m_p[kMonoCutoff] * std::exp2(m_filterEnv.Value() * m_p[kMonoAmount] * 6.f + lfo.octaves), 20.f, 20000.f),
							m_p[kMonoResonance]);
			const float level = m_p[kMonoLevel] * 0.6f * lfo.gain;
			for (size_t i = done; i < done + n; ++i) {
				(void)m_filterEnv.Next();
				float s = m_filter.Step(m_osc.Next(m_rate) + m_sub.Next(m_rate));
				s = std::tanh(s * drive) * makeup * m_amp.Next() * m_gain.Next(m_rate) * level;
				left[i] += s * m_pan.left * 1.41421356f;
				right[i] += s * m_pan.right * 1.41421356f;
			}
			done += n;
		}
	}

private:
	struct Held {
		uint32_t id = 0;
		float key = 60.f, velocity = 1.f, pan = 0.f;
	};
	void Aim() noexcept {
		const Held &h = m_notes[m_held - 1];
		m_target = h.key;
		m_pan = Pan(h.pan);
		m_gain.SetTarget(1.f + m_p[kMonoVelocity] * (h.velocity - 1.f));
	}
	float m_p[kMonoCount]{};
	std::array<Held, 16> m_notes{};
	size_t m_held = 0;
	float m_pitch = 60.f, m_target = 60.f;
	StereoGain m_pan{0.7071f, 0.7071f};
	Smoother m_gain{1.f, 0.003f};
	Oscillator m_osc, m_sub;
	BiQuad m_filter;
	Adsr m_amp, m_filterEnv;
	Lfo m_lfo;
};

// ── Échantillonneur ─────────────────────────────────────────────────────────

enum SamplerParam : size_t {
	kRootKey, kSampleTune, kSampleStart, kSampleEnd, kSampleLoop, kSampleReverse, kOneShot, kPitchTrack,
	kSampleAttack, kSampleRelease, kSampleVelocity, kSampleLevel, kSamplerCount
};
constexpr ParamInfo kSamplerInfos[kSamplerCount] = {
	{"root_key", 0.f, 127.f, 60.f, ParamScale::Integer, ParamUnit::Key},
	{"tune", -24.f, 24.f, 0.f, ParamScale::Linear, ParamUnit::Semitones},
	{"sample_start", 0.f, 1.f, 0.f, ParamScale::Linear, ParamUnit::Percent},
	{"sample_end", 0.f, 1.f, 1.f, ParamScale::Linear, ParamUnit::Percent},
	{"loop", 0.f, 1.f, 0.f, ParamScale::Toggle, ParamUnit::None},
	{"reverse", 0.f, 1.f, 0.f, ParamScale::Toggle, ParamUnit::None},
	{"one_shot", 0.f, 1.f, 1.f, ParamScale::Toggle, ParamUnit::None},
	{"pitch_track", 0.f, 1.f, 1.f, ParamScale::Toggle, ParamUnit::None},
	{"attack", 0.001f, 8.f, 0.001f, ParamScale::Logarithmic, ParamUnit::Seconds},
	{"release", 0.005f, 8.f, 0.05f, ParamScale::Logarithmic, ParamUnit::Seconds},
	{"velocity", 0.f, 1.f, 1.f, ParamScale::Linear, ParamUnit::Percent},
	{"level", 0.f, 2.f, 1.f, ParamScale::Fader, ParamUnit::Gain},
};

class Sampler final : public Instrument {
public:
	Sampler(float rate, SamplePtr sample) : Instrument(InstrumentKind::Sampler, kSamplerInfos, rate), m_sample(std::move(sample)) {}
	void Reset() noexcept override {
		for (SamplerVoice &v : m_voices)
			v.amp.Reset();
	}
	[[nodiscard]] size_t ActiveVoices() const noexcept override { return m_voices.ActiveCount(); }

protected:
	void Update(const Transport &) noexcept override {
		for (size_t i = 0; i < kSamplerCount; ++i)
			m_p[i] = Params().Get(i);
	}
	void Handle(const NoteEvent &e) noexcept override {
		if (e.type == NoteEvent::Type::On) {
			if (!m_sample || m_sample->Frames() == 0)
				return;
			const double frames = double(m_sample->Frames());
			const double a = double(std::min(m_p[kSampleStart], m_p[kSampleEnd])) * frames, b = double(std::max(m_p[kSampleStart], m_p[kSampleEnd])) * frames;
			if (b - a < 1.0)
				return;
			SamplerVoice &v = m_voices.Allocate();
			const float shift = m_p[kSampleTune] + (m_p[kPitchTrack] >= 0.5f ? float(e.key) - m_p[kRootKey] : 0.f);
			v.play = {.sample = m_sample.get(), .start = a, .end = b, .speed = double(PitchRatio(shift) * m_sample->sampleRate / m_rate),
					  .loop = m_p[kSampleLoop] >= 0.5f, .reverse = m_p[kSampleReverse] >= 0.5f, .fadeOut = double(m_rate) * 0.001};
			v.index = 0.0;
			v.id = e.id;
			v.oneShot = m_p[kOneShot] >= 0.5f && !v.play.loop;
			v.gain = 1.f + m_p[kSampleVelocity] * (e.velocity - 1.f);
			v.pan = Pan(e.pan);
			v.amp.Reset();
			v.amp.Configure(m_rate, m_p[kSampleAttack], 0.01f, 1.f, m_p[kSampleRelease]);
			v.amp.NoteOn();
			return;
		}
		for (SamplerVoice &v : m_voices)
			if (v.Active() && (e.type == NoteEvent::Type::AllOff || (v.id == e.id && !v.oneShot)))
				v.amp.NoteOff();
	}
	void Render(float *left, float *right, size_t frames) noexcept override {
		for (SamplerVoice &v : m_voices) {
			const float gl = v.gain * m_p[kSampleLevel] * v.pan.left * 1.41421356f, gr = v.gain * m_p[kSampleLevel] * v.pan.right * 1.41421356f;
			for (size_t i = 0; i < frames && v.Active(); ++i) {
				float l = 0.f, r = 0.f;
				if (!v.play.Mix(v.index, 0.0, v.amp.Next(), l, r)) {
					v.amp.Reset(); // fin du son
					break;
				}
				v.index += 1.0;
				left[i] += l * gl;
				right[i] += r * gr;
			}
		}
	}

private:
	struct SamplerVoice {
		SamplePlayback play;
		Adsr amp;
		double index = 0.0;
		uint32_t id = 0;
		float gain = 1.f;
		StereoGain pan{0.7071f, 0.7071f};
		bool oneShot = true;
		[[nodiscard]] bool Active() const noexcept { return amp.Active(); }
		[[nodiscard]] bool Released() const noexcept { return amp.Released(); }
	};
	float m_p[kSamplerCount]{};
	SamplePtr m_sample;
	VoiceBank<SamplerVoice, 24> m_voices;
};

/// Type connu dont le code n'est pas chargé : silence.
class Silence final : public Instrument {
public:
	Silence(InstrumentKind kind, std::span<const ParamInfo> infos, float rate, std::span<const OutputInfo> outputs) : Instrument(kind, infos, rate, outputs) {}
	void Reset() noexcept override {}
	[[nodiscard]] size_t ActiveVoices() const noexcept override { return 0; }

protected:
	void Update(const Transport &) noexcept override {}
	void Handle(const NoteEvent &) noexcept override {}
	void Render(float *, float *, size_t) noexcept override {}
};

using InstrumentRegistry = Registry<InstrumentKind, InstrumentFactory>;

template <typename T, bool Sampled = false> InstrumentFactory Native() {
	return [](InstrumentKind, std::span<const ParamInfo>, std::span<const OutputInfo>, float rate, std::span<const SamplePtr> samples) -> std::unique_ptr<Instrument> {
		if constexpr (Sampled)
			return std::make_unique<T>(rate, samples.empty() ? SamplePtr() : samples.front());
		else
			return std::make_unique<T>(rate);
	};
}

InstrumentRegistry &Instruments() {
	static InstrumentRegistry registry;
	static const bool ready = [] { // dans l'ordre de `InstrumentKind`
		registry.Register({.id = "poly_synth", .category = "synth", .params = kPolyInfos}, Native<PolySynth>());
		registry.Register({.id = "drum_kit", .category = "drums", .params = kDrumInfos, .samples = 1}, Native<DrumKit, true>());
		registry.Register({.id = "mono_synth", .category = "synth", .params = kMonoInfos}, Native<MonoSynth>());
		registry.Register({.id = "sampler", .category = "sampler", .params = kSamplerInfos, .samples = 1}, Native<Sampler, true>());
		registry.Register({.id = "soundfont", .category = "sampler", .params = SoundFontPlayer::Infos(), .samples = 1}, Native<SoundFontPlayer, true>());
		return true;
	}();
	(void)ready;
	return registry;
}

} // namespace

std::string_view InstrumentId(InstrumentKind kind) noexcept { return Instruments().Info(kind).id; }
bool InstrumentFromId(std::string_view id, InstrumentKind &out) noexcept { return Instruments().Find(id, out); }
NodeInfo InstrumentInfo(InstrumentKind kind) noexcept { return Instruments().Info(kind); }
std::span<const ParamInfo> InstrumentParams(InstrumentKind kind) noexcept { return Instruments().Info(kind).params; }
InstrumentKind RegisterInstrument(const NodeInfo &info, InstrumentFactory factory) { return Instruments().Register(info, std::move(factory)); }
InstrumentKind CurrentInstrument(InstrumentKind kind) noexcept { return Instruments().Current(kind); }
std::vector<InstrumentKind> InstrumentKinds() { return Instruments().All(); }

std::unique_ptr<Instrument> MakeInstrument(InstrumentKind kind, float sampleRate, std::span<const SamplePtr> samples) {
	const NodeInfo info = InstrumentInfo(kind);
	if (const InstrumentFactory factory = Instruments().Make(kind))
		if (auto instrument = factory(kind, info.params, info.outputs, sampleRate, samples))
			return instrument;
	return std::make_unique<Silence>(kind, info.params, sampleRate, info.outputs);
}

} // namespace audio
