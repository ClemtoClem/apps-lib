#include "audio/effect.hpp"

#include <algorithm>
#include <cmath>

#include "audio/reverb.hpp"
#include "registry.hpp"

namespace audio {

Effect::Effect(EffectKind kind, std::span<const ParamInfo> infos, float sampleRate, size_t latency, std::span<const OutputInfo> outputs)
	: m_rate(sampleRate), m_kind(kind), m_latency(latency), m_params(std::make_shared<ParamSet>(infos)), m_outputs(std::make_shared<OutputSet>(outputs)), m_wet(0.f, 0.008f),
	  m_dry{DelayLine(latency + 1), DelayLine(latency + 1)} {}

void Effect::Reset() noexcept {
	Clear();
	for (DelayLine &d : m_dry)
		d.Clear();
	m_primed = false;
}

void Effect::Process(float *left, float *right, size_t frames, const Transport &transport) noexcept {
	const float target = m_params->GetBool(kEnabled) ? P(kMix) : 0.f;
	m_wet.SetTarget(target);
	if (!m_primed) { // premier bloc : pas de fondu depuis une valeur arbitraire
		m_wet.Jump(target);
		m_primed = true;
	}
	for (size_t done = 0; done < frames;) {
		const size_t n = std::min(kBlockFrames, frames - done);
		float *l = left + done, *r = right + done;
		float dryLeft[kBlockFrames], dryRight[kBlockFrames];
		if (m_latency == 0) {
			std::copy_n(l, n, dryLeft);
			std::copy_n(r, n, dryRight);
		} else {
			for (size_t i = 0; i < n; ++i) {
				m_dry[0].Write(l[i]);
				m_dry[1].Write(r[i]);
				dryLeft[i] = m_dry[0].Tap(float(m_latency));
				dryRight[i] = m_dry[1].Tap(float(m_latency));
			}
		}
		if (target <= 0.f && m_wet.Value() < 1e-4f) { // coupé : ni calcul, ni vieille queue au réveil
			if (!m_asleep) {
				Clear();
				m_asleep = true;
			}
			m_wet.Jump(0.f);
			std::copy_n(dryLeft, n, l);
			std::copy_n(dryRight, n, r);
		} else {
			m_asleep = false;
			Transport now = transport;
			if (now.playing)
				now.beat += double(done) * double(now.bpm) / 60.0 / double(m_rate);
			Run(l, r, n, now);
			for (size_t i = 0; i < n; ++i) {
				const float wet = m_wet.Next(m_rate);
				l[i] = dryLeft[i] + (l[i] - dryLeft[i]) * wet;
				r[i] = dryRight[i] + (r[i] - dryRight[i]) * wet;
			}
		}
		done += n;
	}
}

namespace {

constexpr float kTwoPi = 6.28318530718f;
constexpr size_t kControlFrames = 16;
constexpr OutputInfo kReduction[1] = {{"reduction", OutputView::Reduction, -24.f, 0.f, ParamUnit::Decibel}};

/// Réglage lissé une fois par tranche de contrôle ; le premier appel saute à la cible.
class Glide {
public:
	float Step(float target, size_t frames, float rate, float tau = 0.02f) noexcept {
		if (!m_ready) {
			m_ready = true;
			return m_value = target;
		}
		return m_value += (target - m_value) * (1.f - std::exp(-float(frames) / (tau * rate)));
	}
	void Forget() noexcept { m_ready = false; }

private:
	float m_value = 0.f;
	bool m_ready = false;
};

template <typename Fn> void ForEachSlice(size_t frames, Fn &&fn) noexcept {
	for (size_t done = 0; done < frames;) {
		const size_t n = std::min(kControlFrames, frames - done);
		fn(done, n);
		done += n;
	}
}

#define AUDIO_COMMON_PARAMS(mixDefault)                                                                                                    \
	ParamInfo{"enabled", 0.f, 1.f, 1.f, ParamScale::Toggle, ParamUnit::None}, ParamInfo {                                                  \
		"mix", 0.f, 1.f, mixDefault, ParamScale::Linear, ParamUnit::Percent                                                                \
	}

// ── Égaliseur ───────────────────────────────────────────────────────────────

enum EqParam : size_t { kLowFreq = Effect::kFirstOwn, kLowGain, kMid1Freq, kMid1Gain, kMid1Q, kMid2Freq, kMid2Gain, kMid2Q, kHighFreq, kHighGain, kEqCount };
constexpr ParamInfo kEqInfos[kEqCount] = {
	AUDIO_COMMON_PARAMS(1.f),
	{"low_freq", 20.f, 1000.f, 120.f, ParamScale::Logarithmic, ParamUnit::Hertz},
	{"low_gain", -24.f, 24.f, 0.f, ParamScale::Linear, ParamUnit::Decibel},
	{"mid1_freq", 40.f, 8000.f, 500.f, ParamScale::Logarithmic, ParamUnit::Hertz},
	{"mid1_gain", -24.f, 24.f, 0.f, ParamScale::Linear, ParamUnit::Decibel},
	{"mid1_q", 0.2f, 10.f, 1.f, ParamScale::Logarithmic, ParamUnit::None},
	{"mid2_freq", 100.f, 16000.f, 2500.f, ParamScale::Logarithmic, ParamUnit::Hertz},
	{"mid2_gain", -24.f, 24.f, 0.f, ParamScale::Linear, ParamUnit::Decibel},
	{"mid2_q", 0.2f, 10.f, 1.f, ParamScale::Logarithmic, ParamUnit::None},
	{"high_freq", 1000.f, 18000.f, 8000.f, ParamScale::Logarithmic, ParamUnit::Hertz},
	{"high_gain", -24.f, 24.f, 0.f, ParamScale::Linear, ParamUnit::Decibel},
};
struct EqBand {
	BiQuadKind kind;
	size_t freq, gain, q; ///< `q` = 0 : plateau, Q fixe
};
constexpr EqBand kEqBands[4] = {
	{BiQuadKind::LowShelf, kLowFreq, kLowGain, 0},
	{BiQuadKind::Peak, kMid1Freq, kMid1Gain, kMid1Q},
	{BiQuadKind::Peak, kMid2Freq, kMid2Gain, kMid2Q},
	{BiQuadKind::HighShelf, kHighFreq, kHighGain, 0},
};

class Equalizer final : public Effect {
public:
	explicit Equalizer(float rate) : Effect(EffectKind::Equalizer, kEqInfos, rate) {}

protected:
	void Clear() noexcept override {
		for (Band &b : m_bands) {
			b.filter[0].Reset();
			b.filter[1].Reset();
		}
	}
	void Run(float *l, float *r, size_t frames, const Transport &) noexcept override {
		ForEachSlice(frames, [&](size_t at, size_t n) {
			for (size_t b = 0; b < 4; ++b) {
				Band &band = m_bands[b];
				const EqBand &def = kEqBands[b];
				const float freq = std::exp2(band.freq.Step(std::log2(P(def.freq)), n, m_rate));
				const float gain = band.gain.Step(P(def.gain), n, m_rate);
				band.filter[0].Design(def.kind, m_rate, freq, def.q ? P(def.q) : 0.7071f, gain);
				band.filter[1].CopyDesign(band.filter[0]);
				band.filter[0].Process({l + at, n});
				band.filter[1].Process({r + at, n});
			}
		});
	}

private:
	struct Band {
		BiQuad filter[2];
		Glide freq, gain;
	};
	std::array<Band, 4> m_bands;
};

// ── Filtre à LFO ────────────────────────────────────────────────────────────

constexpr std::array<std::string_view, 4> kFilterKinds = {"lowpass", "highpass", "bandpass", "notch"};
enum FilterParam : size_t { kFilterType = Effect::kFirstOwn, kFilterCutoff, kFilterResonance, kFilterLfoRate, kFilterLfoDepth, kFilterCount };
constexpr ParamInfo kFilterInfos[kFilterCount] = {
	AUDIO_COMMON_PARAMS(1.f),
	{"filter_type", 0.f, 3.f, 0.f, ParamScale::Choice, ParamUnit::None, kFilterKinds},
	{"cutoff", 20.f, 20000.f, 1200.f, ParamScale::Logarithmic, ParamUnit::Hertz},
	{"resonance", 0.5f, 16.f, 0.9f, ParamScale::Logarithmic, ParamUnit::None},
	{"lfo_rate", 0.02f, 20.f, 0.5f, ParamScale::Logarithmic, ParamUnit::Hertz},
	{"lfo_depth", 0.f, 1.f, 0.f, ParamScale::Linear, ParamUnit::Percent},
};

class SweepFilter final : public Effect {
public:
	explicit SweepFilter(float rate) : Effect(EffectKind::Filter, kFilterInfos, rate) {}

protected:
	void Clear() noexcept override {
		for (BiQuad &f : m_filters)
			f.Reset();
	}
	void Run(float *l, float *r, size_t frames, const Transport &) noexcept override {
		constexpr BiQuadKind kMap[] = {BiQuadKind::LowPass, BiQuadKind::HighPass, BiQuadKind::BandPass, BiQuadKind::Notch};
		ForEachSlice(frames, [&](size_t at, size_t n) {
			const float octaves = std::sin(kTwoPi * m_phase) * P(kFilterLfoDepth) * 3.f;
			m_phase += P(kFilterLfoRate) * float(n) / m_rate;
			m_phase -= std::floor(m_phase);
			const float cutoff = std::exp2(m_cutoff.Step(std::log2(P(kFilterCutoff)), n, m_rate) + octaves);
			m_filters[0].Design(kMap[std::clamp(int(P(kFilterType)), 0, 3)], m_rate, std::clamp(cutoff, 20.f, 20000.f), P(kFilterResonance));
			m_filters[1].CopyDesign(m_filters[0]);
			m_filters[0].Process({l + at, n});
			m_filters[1].Process({r + at, n});
		});
	}

private:
	std::array<BiQuad, 2> m_filters;
	Glide m_cutoff;
	float m_phase = 0.f;
};

// ── Écho ────────────────────────────────────────────────────────────────────

constexpr std::array<std::string_view, 9> kSyncs = {"free", "1/2", "1/4", "1/4d", "1/4t", "1/8", "1/8d", "1/8t", "1/16"};
constexpr float kSyncBeats[9] = {0.f, 2.f, 1.f, 1.5f, 2.f / 3.f, 0.5f, 0.75f, 1.f / 3.f, 0.25f};
constexpr float kMaxDelaySeconds = 3.f;
enum DelayParam : size_t { kDelaySync = Effect::kFirstOwn, kDelayTime, kDelayFeedback, kDelayTone, kDelayPingPong, kDelayCount };
constexpr ParamInfo kDelayInfos[kDelayCount] = {
	AUDIO_COMMON_PARAMS(0.3f),
	{"sync", 0.f, 8.f, 6.f, ParamScale::Choice, ParamUnit::None, kSyncs},
	{"time", 0.01f, kMaxDelaySeconds, 0.35f, ParamScale::Logarithmic, ParamUnit::Seconds},
	{"feedback", 0.f, 0.95f, 0.4f, ParamScale::Linear, ParamUnit::Percent},
	{"tone", 200.f, 18000.f, 6000.f, ParamScale::Logarithmic, ParamUnit::Hertz},
	{"ping_pong", 0.f, 1.f, 1.f, ParamScale::Toggle, ParamUnit::None},
};

class Echo final : public Effect {
public:
	explicit Echo(float rate) : Effect(EffectKind::Delay, kDelayInfos, rate), m_lines{DelayLine(Capacity(rate)), DelayLine(Capacity(rate))} {}

protected:
	void Clear() noexcept override {
		for (size_t c = 0; c < 2; ++c) {
			m_lines[c].Clear();
			m_tone[c].Reset();
		}
		m_time.Forget();
	}
	void Run(float *l, float *r, size_t frames, const Transport &transport) noexcept override {
		const int sync = std::clamp(int(P(kDelaySync)), 0, 8);
		const float seconds = std::min(sync == 0 ? P(kDelayTime) : kSyncBeats[sync] * 60.f / std::max(transport.bpm, 1.f), kMaxDelaySeconds);
		const float feedback = P(kDelayFeedback);
		const bool pingPong = P(kDelayPingPong) >= 0.5f;
		m_tone[0].Design(BiQuadKind::LowPass, m_rate, P(kDelayTone));
		m_tone[1].CopyDesign(m_tone[0]);
		ForEachSlice(frames, [&](size_t at, size_t n) {
			const float delay = std::max(m_time.Step(seconds * m_rate, n, m_rate, 0.08f) - 1.f, 0.f); // glisse comme une bande
			for (size_t i = at; i < at + n; ++i) {
				const float a = m_tone[0].Step(m_lines[0].Tap(delay)), b = m_tone[1].Step(m_lines[1].Tap(delay));
				if (pingPong) { // l'entrée part à gauche, chaque répétition change de côté
					m_lines[0].Write((l[i] + r[i]) * 0.5f + b * feedback);
					m_lines[1].Write(a * (feedback > 0.f ? 1.f : 0.f));
				} else {
					m_lines[0].Write(l[i] + a * feedback);
					m_lines[1].Write(r[i] + b * feedback);
				}
				l[i] = a;
				r[i] = b;
			}
		});
	}

private:
	[[nodiscard]] static size_t Capacity(float rate) noexcept { return size_t(kMaxDelaySeconds * rate) + 8; }
	std::array<DelayLine, 2> m_lines;
	std::array<BiQuad, 2> m_tone;
	Glide m_time;
};

// ── Réverbération ───────────────────────────────────────────────────────────

enum ReverbParam : size_t { kRoomSize = Effect::kFirstOwn, kDamping, kPreDelay, kLowCut, kWidth, kReverbCount };
constexpr ParamInfo kReverbInfos[kReverbCount] = {
	AUDIO_COMMON_PARAMS(0.25f),
	{"room_size", 0.f, 1.f, 0.6f, ParamScale::Linear, ParamUnit::Percent},
	{"damping", 0.f, 1.f, 0.4f, ParamScale::Linear, ParamUnit::Percent},
	{"pre_delay", 0.f, 0.2f, 0.015f, ParamScale::Linear, ParamUnit::Seconds},
	{"low_cut", 20.f, 1000.f, 150.f, ParamScale::Logarithmic, ParamUnit::Hertz},
	{"width", 0.f, 1.f, 1.f, ParamScale::Linear, ParamUnit::Percent},
};

class RoomReverb final : public Effect {
public:
	explicit RoomReverb(float rate) : Effect(EffectKind::Reverb, kReverbInfos, rate), m_reverbs{Reverb(rate), Reverb(rate, 23.f)}, m_pre(size_t(0.2f * rate) + 8) {
		for (Reverb &r : m_reverbs)
			r.SetMix(1.f);
	}

protected:
	void Clear() noexcept override {
		for (Reverb &r : m_reverbs)
			r.Reset();
		m_pre.Clear();
		m_lowCut.Reset();
	}
	void Run(float *l, float *r, size_t frames, const Transport &) noexcept override {
		for (Reverb &v : m_reverbs) {
			v.SetRoomSize(P(kRoomSize));
			v.SetDamping(P(kDamping));
		}
		m_lowCut.Design(BiQuadKind::HighPass, m_rate, P(kLowCut));
		const float pre = P(kPreDelay) * m_rate;
		for (size_t i = 0; i < frames; ++i) {
			m_pre.Write((l[i] + r[i]) * 0.5f);
			l[i] = r[i] = m_lowCut.Step(m_pre.Tap(pre)) * 0.09f; // gain d'entrée : les 8 peignes s'additionnent
		}
		m_reverbs[0].Process(l, frames);
		m_reverbs[1].Process(r, frames);
		const float width = P(kWidth);
		for (size_t i = 0; i < frames; ++i) {
			const float mid = (l[i] + r[i]) * 0.5f, side = (l[i] - r[i]) * 0.5f * width;
			l[i] = mid + side;
			r[i] = mid - side;
		}
	}

private:
	std::array<Reverb, 2> m_reverbs;
	DelayLine m_pre;
	BiQuad m_lowCut;
};

// ── Saturation ──────────────────────────────────────────────────────────────

enum DriveParam : size_t { kDriveAmount = Effect::kFirstOwn, kDriveTone, kDriveOutput, kDriveCount };
constexpr ParamInfo kDriveInfos[kDriveCount] = {
	AUDIO_COMMON_PARAMS(1.f),
	{"drive", 0.f, 36.f, 9.f, ParamScale::Linear, ParamUnit::Decibel},
	{"tone", 200.f, 18000.f, 12000.f, ParamScale::Logarithmic, ParamUnit::Hertz},
	{"output", -24.f, 12.f, -3.f, ParamScale::Linear, ParamUnit::Decibel},
};

class Drive final : public Effect {
public:
	explicit Drive(float rate) : Effect(EffectKind::Drive, kDriveInfos, rate) {}

protected:
	void Clear() noexcept override {
		for (BiQuad &f : m_tone)
			f.Reset();
	}
	void Run(float *l, float *r, size_t frames, const Transport &) noexcept override {
		m_tone[0].Design(BiQuadKind::LowPass, m_rate, P(kDriveTone));
		m_tone[1].CopyDesign(m_tone[0]);
		ForEachSlice(frames, [&](size_t at, size_t n) {
			const float in = FromDb(m_in.Step(P(kDriveAmount), n, m_rate)), out = FromDb(m_out.Step(P(kDriveOutput), n, m_rate));
			for (size_t i = at; i < at + n; ++i) {
				l[i] = m_tone[0].Step(std::tanh(l[i] * in)) * out;
				r[i] = m_tone[1].Step(std::tanh(r[i] * in)) * out;
			}
		});
	}

private:
	std::array<BiQuad, 2> m_tone;
	Glide m_in, m_out;
};

// ── Compresseur ─────────────────────────────────────────────────────────────

enum CompParam : size_t { kThreshold = Effect::kFirstOwn, kRatio, kCompAttack, kCompRelease, kMakeup, kCompCount };
constexpr ParamInfo kCompInfos[kCompCount] = {
	AUDIO_COMMON_PARAMS(1.f),
	{"threshold", -60.f, 0.f, -18.f, ParamScale::Linear, ParamUnit::Decibel},
	{"ratio", 1.f, 20.f, 3.f, ParamScale::Logarithmic, ParamUnit::Ratio},
	{"attack", 0.0002f, 0.2f, 0.01f, ParamScale::Logarithmic, ParamUnit::Seconds},
	{"release", 0.01f, 2.f, 0.15f, ParamScale::Logarithmic, ParamUnit::Seconds},
	{"makeup", 0.f, 24.f, 0.f, ParamScale::Linear, ParamUnit::Decibel},
};

class Compressor final : public Effect {
public:
	explicit Compressor(float rate) : Effect(EffectKind::Compressor, kCompInfos, rate, 0, kReduction) {}

protected:
	void Clear() noexcept override { m_reduction = 0.f; }
	void Run(float *l, float *r, size_t frames, const Transport &) noexcept override {
		const float threshold = P(kThreshold), slope = 1.f - 1.f / std::max(P(kRatio), 1.f);
		const float attack = 1.f - std::exp(-1.f / (P(kCompAttack) * m_rate)), release = 1.f - std::exp(-1.f / (P(kCompRelease) * m_rate));
		constexpr float kKnee = 6.f;
		for (size_t i = 0; i < frames; ++i) {
			const float over = ToDb(std::max(std::fabs(l[i]), std::fabs(r[i]))) - threshold;
			// Coude doux de 6 dB autour du seuil.
			const float wanted = over <= -kKnee / 2.f ? 0.f : over >= kKnee / 2.f ? over * slope : slope * (over + kKnee / 2.f) * (over + kKnee / 2.f) / (2.f * kKnee);
			m_reduction += (wanted - m_reduction) * (wanted > m_reduction ? attack : release);
			const float gain = FromDb(P(kMakeup) - m_reduction);
			l[i] *= gain;
			r[i] *= gain;
		}
		Outputs()->Set(0, -m_reduction);
	}

private:
	float m_reduction = 0.f; ///< dB
};

// ── Chorus ──────────────────────────────────────────────────────────────────

enum ChorusParam : size_t { kChorusRate = Effect::kFirstOwn, kChorusDepth, kChorusDelay, kChorusFeedback, kChorusCount };
constexpr ParamInfo kChorusInfos[kChorusCount] = {
	AUDIO_COMMON_PARAMS(0.5f),
	{"rate", 0.02f, 8.f, 0.6f, ParamScale::Logarithmic, ParamUnit::Hertz},
	{"depth", 0.f, 1.f, 0.4f, ParamScale::Linear, ParamUnit::Percent},
	{"time", 0.001f, 0.03f, 0.012f, ParamScale::Logarithmic, ParamUnit::Seconds},
	{"feedback", 0.f, 0.9f, 0.1f, ParamScale::Linear, ParamUnit::Percent},
};

class Chorus final : public Effect {
public:
	explicit Chorus(float rate) : Effect(EffectKind::Chorus, kChorusInfos, rate), m_lines{DelayLine(size_t(rate * 0.05f) + 8), DelayLine(size_t(rate * 0.05f) + 8)} {}

protected:
	void Clear() noexcept override {
		for (DelayLine &d : m_lines)
			d.Clear();
	}
	void Run(float *l, float *r, size_t frames, const Transport &) noexcept override {
		const float step = P(kChorusRate) / m_rate, feedback = P(kChorusFeedback);
		const float baseTarget = P(kChorusDelay) * m_rate, sweepTarget = P(kChorusDepth) * 0.012f * m_rate;
		if (m_ready) {
			m_base.SetTarget(baseTarget);
			m_sweep.SetTarget(sweepTarget);
		} else {
			m_base.Jump(baseTarget);
			m_sweep.Jump(sweepTarget);
			m_ready = true;
		}
		for (size_t i = 0; i < frames; ++i) {
			const float base = m_base.Next(m_rate), sweep = m_sweep.Next(m_rate);
			m_phase += step;
			if (m_phase >= 1.f)
				m_phase -= 1.f;
			const float a = m_lines[0].Tap(base + sweep * (0.5f + 0.5f * std::sin(kTwoPi * m_phase)));
			const float b = m_lines[1].Tap(base + sweep * (0.5f + 0.5f * std::cos(kTwoPi * m_phase))); // quadrature : largeur stéréo
			m_lines[0].Write(l[i] + a * feedback);
			m_lines[1].Write(r[i] + b * feedback);
			l[i] = a;
			r[i] = b;
		}
	}

private:
	std::array<DelayLine, 2> m_lines;
	Smoother m_base{480.f, 0.05f}, m_sweep{200.f, 0.05f};
	bool m_ready = false;
	float m_phase = 0.f;
};

// ── Limiteur à anticipation ─────────────────────────────────────────────────

enum LimitParam : size_t { kLimitGain = Effect::kFirstOwn, kCeiling, kLimitRelease, kLimitCount };
constexpr ParamInfo kLimitInfos[kLimitCount] = {
	AUDIO_COMMON_PARAMS(1.f),
	{"gain", 0.f, 24.f, 0.f, ParamScale::Linear, ParamUnit::Decibel},
	{"ceiling", -24.f, 0.f, -0.3f, ParamScale::Linear, ParamUnit::Decibel},
	{"release", 0.01f, 1.f, 0.1f, ParamScale::Logarithmic, ParamUnit::Seconds},
};

/// Le gain voulu passe par un minimum glissant de `kWindow` échantillons puis une moyenne de même
/// longueur : la réduction arrive en douceur et est complète quand la crête, retardée d'autant, sort.
class PeakLimiter final : public Effect {
	static constexpr size_t kWindow = 72; ///< 1,5 ms à 48 kHz

public:
	explicit PeakLimiter(float rate) : Effect(EffectKind::Limiter, kLimitInfos, rate, kWindow - 1, kReduction), m_delay{DelayLine(kWindow), DelayLine(kWindow)} { Clear(); }

protected:
	void Clear() noexcept override {
		for (DelayLine &d : m_delay)
			d.Clear();
		m_average.fill(1.f);
		m_sum = double(kWindow);
		m_envelope = 1.f;
		m_head = m_count = m_at = 0;
		m_clock = 0;
	}
	void Run(float *l, float *r, size_t frames, const Transport &) noexcept override {
		if (m_ready)
			m_gain.SetTarget(P(kLimitGain));
		else
			m_gain.Jump(P(kLimitGain));
		m_ready = true;
		const float ceiling = FromDb(P(kCeiling)), release = 1.f - std::exp(-1.f / (P(kLimitRelease) * m_rate));
		for (size_t i = 0; i < frames; ++i) {
			const float gain = FromDb(m_gain.Next(m_rate));
			const float inLeft = l[i] * gain, inRight = r[i] * gain;
			const float peak = std::max(std::fabs(inLeft), std::fabs(inRight));
			const float wanted = peak > ceiling ? ceiling / peak : 1.f;
			// Minimum glissant (file monotone de taille bornée).
			while (m_count > 0 && At(m_count - 1).value >= wanted)
				--m_count;
			At(m_count++) = {wanted, m_clock};
			if (m_clock - At(0).time >= kWindow) {
				m_head = (m_head + 1) % m_queue.size();
				--m_count;
			}
			++m_clock;
			m_envelope = std::min(At(0).value, m_envelope + (1.f - m_envelope) * release);
			m_sum += double(m_envelope) - double(m_average[m_at]);
			m_average[m_at] = m_envelope;
			m_at = (m_at + 1) % kWindow;
			const float g = float(m_sum / double(kWindow));
			m_delay[0].Write(inLeft);
			m_delay[1].Write(inRight);
			l[i] = std::clamp(m_delay[0].Tap(float(kWindow - 1)) * g, -ceiling, ceiling);
			r[i] = std::clamp(m_delay[1].Tap(float(kWindow - 1)) * g, -ceiling, ceiling);
		}
		Outputs()->Set(0, ToDb(float(m_sum / double(kWindow))));
	}

private:
	struct Entry {
		float value = 1.f;
		uint64_t time = 0;
	};
	[[nodiscard]] Entry &At(size_t i) noexcept { return m_queue[(m_head + i) % m_queue.size()]; }
	std::array<DelayLine, 2> m_delay;
	std::array<Entry, kWindow + 1> m_queue{};
	std::array<float, kWindow> m_average{};
	size_t m_head = 0, m_count = 0, m_at = 0;
	uint64_t m_clock = 0;
	double m_sum = 0.0;
	float m_envelope = 1.f;
	Smoother m_gain{0.f, 0.02f};
	bool m_ready = false;
};

/// Type connu dont le code n'est pas chargé : le signal passe inchangé.
class PassThrough final : public Effect {
public:
	PassThrough(EffectKind kind, std::span<const ParamInfo> infos, float rate, std::span<const OutputInfo> outputs) : Effect(kind, infos, rate, 0, outputs) {}

protected:
	void Run(float *, float *, size_t, const Transport &) noexcept override {}
	void Clear() noexcept override {}
};

using EffectRegistry = Registry<EffectKind, EffectFactory>;

template <typename T> EffectFactory Native() {
	return [](EffectKind, std::span<const ParamInfo>, std::span<const OutputInfo>, float rate, std::span<const SamplePtr>) -> std::unique_ptr<Effect> { return std::make_unique<T>(rate); };
}

EffectRegistry &Effects() {
	static EffectRegistry registry;
	static const bool ready = [] { // dans l'ordre de `EffectKind`
		registry.Register({.id = "equalizer", .category = "equalizer", .params = kEqInfos}, Native<Equalizer>());
		registry.Register({.id = "filter", .category = "filter", .params = kFilterInfos}, Native<SweepFilter>());
		registry.Register({.id = "delay", .category = "space", .params = kDelayInfos}, Native<Echo>());
		registry.Register({.id = "reverb", .category = "space", .params = kReverbInfos}, Native<RoomReverb>());
		registry.Register({.id = "drive", .category = "saturation", .params = kDriveInfos}, Native<Drive>());
		registry.Register({.id = "compressor", .category = "dynamics", .params = kCompInfos, .outputs = kReduction}, Native<Compressor>());
		registry.Register({.id = "chorus", .category = "modulation", .params = kChorusInfos}, Native<Chorus>());
		registry.Register({.id = "limiter", .category = "dynamics", .params = kLimitInfos, .outputs = kReduction}, Native<PeakLimiter>());
		return true;
	}();
	(void)ready;
	return registry;
}

} // namespace

std::array<ParamInfo, Effect::kFirstOwn> CommonEffectParams(float mix) noexcept { return {AUDIO_COMMON_PARAMS(mix)}; }
#undef AUDIO_COMMON_PARAMS

std::string_view EffectId(EffectKind kind) noexcept { return Effects().Info(kind).id; }
bool EffectFromId(std::string_view id, EffectKind &out) noexcept { return Effects().Find(id, out); }
NodeInfo EffectInfo(EffectKind kind) noexcept { return Effects().Info(kind); }
std::span<const ParamInfo> EffectParams(EffectKind kind) noexcept { return Effects().Info(kind).params; }
EffectKind RegisterEffect(const NodeInfo &info, EffectFactory factory) { return Effects().Register(info, std::move(factory)); }
EffectKind CurrentEffect(EffectKind kind) noexcept { return Effects().Current(kind); }
std::vector<EffectKind> EffectKinds() { return Effects().All(); }

std::unique_ptr<Effect> MakeEffect(EffectKind kind, float sampleRate, std::span<const SamplePtr> samples) {
	const NodeInfo info = EffectInfo(kind);
	if (const EffectFactory factory = Effects().Make(kind))
		if (auto effect = factory(kind, info.params, info.outputs, sampleRate, samples))
			return effect;
	return std::make_unique<PassThrough>(kind, info.params, sampleRate, info.outputs);
}

float EqualizerResponseDb(const ParamSet &params, float sampleRate, float hz) noexcept {
	if (params.Count() != kEqCount)
		return 0.f;
	float db = 0.f;
	for (const EqBand &b : kEqBands) {
		BiQuad filter;
		filter.Design(b.kind, sampleRate, params.Get(b.freq), b.q ? params.Get(b.q) : 0.7071f, params.Get(b.gain));
		db += filter.ResponseDb(sampleRate, hz);
	}
	return db;
}

} // namespace audio
