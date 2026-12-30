// Saturation : bande magnétique, distorsion et ampli à lampes. Suréchantillonnage ×4 contre le repliement.
#include <daw/plugins/dsp.hpp>

using namespace daw::plugin;

namespace {

using Kind = audio::BiQuadKind;

/// Magnétophone : saturation à mémoire, bosse du grave, perte d'aigu selon la vitesse, pleurage et souffle.
struct Tape final : Effect {
	static constexpr std::string_view kId = "tape", kCategory = "saturation";
	static constexpr std::string_view kSpeeds[] = {"7.5 ips", "15 ips", "30 ips"};
	enum : size_t { kDrive, kSpeed, kWow, kFlutter, kHiss, kOutput };
	static constexpr Param kParams[] = {
		{"drive", 0.f, 24.f, 6.f, Scale::Linear, Unit::Decibel},	{"speed", 0.f, 2.f, 1.f, Scale::Choice, Unit::None, kSpeeds},
		{"wow", 0.f, 1.f, 0.1f, Scale::Linear, Unit::Percent},		{"flutter", 0.f, 1.f, 0.1f, Scale::Linear, Unit::Percent},
		{"hiss", 0.f, 1.f, 0.f, Scale::Linear, Unit::Percent},		{"output", -24.f, 12.f, 0.f, Scale::Linear, Unit::Decibel},
	};
	void Prepare() override {
		for (audio::DelayLine &d : m_line)
			d = audio::DelayLine(size_t(Rate() * 0.02f) + 4);
	}
	void Reset() noexcept override {
		for (size_t c = 0; c < 2; ++c) {
			m_line[c].Clear();
			m_over[c].Clear();
			m_dc[c].Reset();
			m_magnet[c] = 0.f;
		}
		m_bump.Reset();
		m_loss.Reset();
		m_wow = m_flutter = 0.f;
	}
	[[nodiscard]] size_t Latency() const noexcept override { return m_over[0].Latency(); }
	void Process(float *l, float *r, size_t n) noexcept override {
		constexpr float kBump[] = {55.f, 80.f, 110.f}, kLoss[] = {9000.f, 14000.f, 19000.f};
		const auto speed = size_t(Int(kSpeed));
		m_bump.Set(Kind::Peak, Rate(), kBump[speed], 0.9f, 2.5f);
		m_loss.Set(Kind::LowPass, Rate(), kLoss[speed], 0.6f);
		const float drive = audio::FromDb(P(kDrive));
		m_drive.Begin(drive, n, Rate());
		m_output.Begin(audio::FromDb(P(kOutput)) / std::pow(drive, 0.6f), n, Rate()); // volume à peu près constant
		m_depth.Begin(P(kWow) * 0.0022f * Rate(), n, Rate(), 0.1f);
		m_shake.Begin(P(kFlutter) * 0.00012f * Rate(), n, Rate(), 0.1f);
		const float hiss = P(kHiss) * P(kHiss) * 0.012f;
		float *const channel[2] = {l, r};
		for (size_t i = 0; i < n; ++i) {
			m_wow += 0.9f / Rate();
			m_wow -= std::floor(m_wow);
			m_flutter += 9.7f / Rate();
			m_flutter -= std::floor(m_flutter);
			const float depth = m_depth.Next(), shake = m_shake.Next(), gain = m_drive.Next(), out = m_output.Next();
			const float delay = 1.f + depth * (1.f + std::sin(kTwoPi * m_wow)) + shake * (1.f + std::sin(kTwoPi * m_flutter));
			for (size_t c = 0; c < 2; ++c) {
				m_line[c].Write(channel[c][i]);
				float &magnet = m_magnet[c];
				const float x = m_over[c].Process(m_line[c].Tap(delay) * gain, [&](float v) {
					const float target = std::tanh(v + 0.28f * magnet); // l'aimantation passée retient le signal
					magnet += 0.55f * (target - magnet);
					return 0.5f * (target + magnet);
				});
				channel[c][i] = (m_dc[c].Step(x, Rate()) + hiss * m_noise.Next()) * out;
			}
		}
		m_bump.Process(l, r, n);
		m_loss.Process(l, r, n);
	}

private:
	std::array<audio::DelayLine, 2> m_line;
	std::array<audio::Oversampler, 2> m_over;
	std::array<DcBlocker, 2> m_dc;
	std::array<float, 2> m_magnet{};
	SmoothFilter m_bump, m_loss;
	Ramp m_drive, m_output, m_depth, m_shake;
	audio::Noise m_noise{audio::NoiseColor::White, 7};
	float m_wow = 0.f, m_flutter = 0.f;
};

struct Distortion final : Effect {
	static constexpr std::string_view kId = "distortion", kCategory = "saturation";
	static constexpr std::string_view kModes[] = {"soft", "hard", "fuzz", "fold", "rectify"};
	enum : size_t { kMode, kDrive, kLowCut, kTone, kOutput };
	static constexpr Param kParams[] = {
		{"mode", 0.f, 4.f, 1.f, Scale::Choice, Unit::None, kModes},		  {"drive", 0.f, 48.f, 18.f, Scale::Linear, Unit::Decibel},
		{"low_cut", 20.f, 1000.f, 80.f, Scale::Logarithmic, Unit::Hertz}, {"tone", 500.f, 18000.f, 6000.f, Scale::Logarithmic, Unit::Hertz},
		{"output", -36.f, 12.f, -9.f, Scale::Linear, Unit::Decibel},
	};
	void Reset() noexcept override {
		m_low.Reset();
		m_tone.Reset();
		for (size_t c = 0; c < 2; ++c) {
			m_over[c].Clear();
			m_dc[c].Reset();
		}
	}
	[[nodiscard]] size_t Latency() const noexcept override { return m_over[0].Latency(); }
	void Process(float *l, float *r, size_t n) noexcept override {
		m_low.Set(Kind::HighPass, Rate(), P(kLowCut), 0.7071f);
		m_tone.Set(Kind::LowPass, Rate(), P(kTone), 0.7071f);
		m_low.Process(l, r, n);
		m_drive.Begin(audio::FromDb(P(kDrive)), n, Rate());
		m_output.Begin(audio::FromDb(P(kOutput)), n, Rate());
		const int mode = Int(kMode);
		const auto shape = [mode](float x) {
			switch (mode) {
			case 0: return std::tanh(x);
			case 1: return std::clamp(x, -1.f, 1.f);
			case 2: return x > 0.f ? 1.f - std::exp(-x) : -std::tanh(-x * 3.f) * 0.7f; // dissymétrique : harmoniques paires
			case 3: { // repliement en triangle, sans limite de niveau
				const float t = 0.25f * x + 0.25f;
				return 4.f * std::fabs(t - std::floor(t) - 0.5f) - 1.f;
			}
			default: return 2.f * std::fabs(std::tanh(x)) - 0.5f;
			}
		};
		float *const channel[2] = {l, r};
		for (size_t i = 0; i < n; ++i) {
			const float drive = m_drive.Next(), out = m_output.Next();
			for (size_t c = 0; c < 2; ++c)
				channel[c][i] = m_dc[c].Step(m_over[c].Process(channel[c][i] * drive, shape), Rate()) * out;
		}
		m_tone.Process(l, r, n);
	}

private:
	SmoothFilter m_low, m_tone;
	std::array<audio::Oversampler, 2> m_over;
	std::array<DcBlocker, 2> m_dc;
	Ramp m_drive, m_output;
};

/// Ampli : deux étages de triode, correction à trois bandes, puis haut-parleur.
struct Tube final : Effect {
	static constexpr std::string_view kId = "tube", kCategory = "saturation";
	enum : size_t { kGain, kBias, kBass, kMid, kTreble, kCabinet, kOutput };
	static constexpr Param kParams[] = {
		{"input", 0.f, 42.f, 14.f, Scale::Linear, Unit::Decibel},	{"bias", 0.f, 1.f, 0.35f, Scale::Linear, Unit::Percent},
		{"bass", -12.f, 12.f, 2.f, Scale::Linear, Unit::Decibel},	{"mid", -12.f, 12.f, -1.f, Scale::Linear, Unit::Decibel},
		{"treble", -12.f, 12.f, 2.f, Scale::Linear, Unit::Decibel}, {"cabinet", 0.f, 1.f, 1.f, Scale::Toggle},
		{"output", -36.f, 12.f, -9.f, Scale::Linear, Unit::Decibel},
	};
	void Reset() noexcept override {
		for (size_t c = 0; c < 2; ++c) {
			m_over[c].Clear();
			m_dc[c].Reset();
			m_held[c] = 0.f;
		}
		for (SmoothFilter *f : {&m_bass, &m_mid, &m_treble, &m_box, &m_cone, &m_roll, &m_rumble})
			f->Reset();
	}
	[[nodiscard]] size_t Latency() const noexcept override { return m_over[0].Latency(); }
	void Process(float *l, float *r, size_t n) noexcept override {
		m_gain.Begin(audio::FromDb(P(kGain)), n, Rate());
		m_output.Begin(audio::FromDb(P(kOutput)), n, Rate());
		const float bias = P(kBias) * 0.8f, rest = std::tanh(bias);
		const float couple = 1.f - std::exp(-kTwoPi * 18.f / (Rate() * 4.f));
		float *const channel[2] = {l, r};
		for (size_t i = 0; i < n; ++i) {
			const float gain = m_gain.Next(), out = m_output.Next();
			for (size_t c = 0; c < 2; ++c) {
				float &held = m_held[c];
				channel[c][i] = m_dc[c].Step(m_over[c].Process(channel[c][i] * gain, [&](float x) {
					const float first = std::tanh(x + bias) - rest; // le point de repos décalé écrase un côté avant l'autre
					held += (first - held) * couple;				   // condensateur de liaison
					const float second = 1.8f * (first - held);
					return second > 0.f ? std::tanh(second) : second / (1.f + 0.75f * std::fabs(second));
				}), Rate()) * out;
			}
		}
		m_bass.Set(Kind::LowShelf, Rate(), 180.f, 0.7f, P(kBass));
		m_mid.Set(Kind::Peak, Rate(), 650.f, 0.6f, P(kMid));
		m_treble.Set(Kind::HighShelf, Rate(), 2800.f, 0.7f, P(kTreble));
		m_bass.Process(l, r, n);
		m_mid.Process(l, r, n);
		m_treble.Process(l, r, n);
		if (On(kCabinet)) {
			m_rumble.Set(Kind::HighPass, Rate(), 75.f, 0.9f);
			m_box.Set(Kind::Peak, Rate(), 115.f, 1.2f, 3.5f);
			m_cone.Set(Kind::Peak, Rate(), 2900.f, 1.4f, 4.5f);
			m_roll.Set(Kind::LowPass, Rate(), 4800.f, 0.9f);
			for (SmoothFilter *f : {&m_rumble, &m_box, &m_cone, &m_roll})
				f->Process(l, r, n);
		}
	}

private:
	std::array<audio::Oversampler, 2> m_over;
	std::array<DcBlocker, 2> m_dc;
	std::array<float, 2> m_held{};
	SmoothFilter m_bass, m_mid, m_treble, m_box, m_cone, m_roll, m_rumble;
	Ramp m_gain, m_output;
};

} // namespace

DAW_PLUGIN(Tape, Distortion, Tube)
