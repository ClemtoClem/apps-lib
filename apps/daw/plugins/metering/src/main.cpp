// Mesure : spectre, vumètre, phase, et générateur de signaux d'essai.
#include <daw/plugins/dsp.hpp>

using namespace daw::plugin;

namespace {

/// Le signal traverse inchangé ; l'analyse porte sur une copie.
struct Spectrum final : Effect {
	static constexpr std::string_view kId = "spectrum", kCategory = "metering";
	static constexpr std::string_view kSources[] = {"stereo", "left_only", "right_only", "mid_only", "side_only"};
	static constexpr size_t kSize = 4096, kPoints = 128;
	enum : size_t { kSource, kFall, kTilt, kHold };
	static constexpr Param kParams[] = {
		{"source", 0.f, 4.f, 0.f, Scale::Choice, Unit::None, kSources},
		{"fall", 6.f, 120.f, 36.f, Scale::Logarithmic, Unit::Decibel}, // par seconde
		{"tilt", 0.f, 6.f, 3.f, Scale::Linear, Unit::Decibel},		   // par octave, autour de 1 kHz : un bruit rose s'affiche plat
		{"freeze", 0.f, 1.f, 0.f, Scale::Toggle},
	};
	static constexpr Output kOutputs[] = {{"spectrum", View::Spectrum, -90.f, 6.f, Unit::Decibel, kPoints}, {"peak_hz", View::Value, 0.f, 24000.f, Unit::Hertz}};

	void Prepare() override {
		m_ring.assign(kSize, 0.f);
		m_work.resize(kSize);
		m_window.resize(kSize);
		for (size_t i = 0; i < kSize; ++i)
			m_window[i] = 0.5f - 0.5f * std::cos(kTwoPi * float(i) / float(kSize));
		m_level.assign(kPoints, -90.f);
	}
	void Reset() noexcept override {
		std::ranges::fill(m_ring, 0.f);
		std::ranges::fill(m_level, -90.f);
	}
	void Process(float *l, float *r, size_t n) noexcept override {
		const int source = Int(kSource);
		for (size_t i = 0; i < n; ++i) {
			float x = 0.5f * (l[i] + r[i]);
			if (source == 1)
				x = l[i];
			else if (source == 2)
				x = r[i];
			else if (source == 4)
				x = 0.5f * (l[i] - r[i]);
			m_ring[m_at] = x;
			m_at = (m_at + 1) % kSize;
		}
		m_fill += n;
		if (On(kHold) || m_fill < 1024)
			return;
		const float seconds = float(m_fill) / Rate();
		m_fill = 0;
		for (size_t i = 0; i < kSize; ++i)
			m_work[i] = m_ring[(m_at + i) % kSize] * m_window[i];
		m_plan.Forward(m_work);
		float loudest = 0.f;
		size_t top = 0;
		for (size_t k = 1; k < kSize / 2; ++k)
			if (const float p = std::norm(m_work[k]); p > loudest) {
				loudest = p;
				top = k;
			}
		for (size_t p = 0; p < kPoints; ++p) { // crête de chaque tranche, interpolée quand la tranche est plus fine qu'une raie
			const float at = ViewHz(p, kPoints) * float(kSize) / Rate(), half = at * 0.0275f;
			const auto low = size_t(std::max(at - half, 1.f)), high = std::min(size_t(at + half), kSize / 2 - 2);
			float power = 0.f;
			if (high > low + 1) {
				for (size_t k = low; k <= high; ++k)
					power = std::max(power, std::norm(m_work[k]));
			} else if (low + 1 < kSize / 2) {
				const float t = at - std::floor(at);
				power = std::norm(m_work[low]) * (1.f - t) + std::norm(m_work[low + 1]) * t;
			}
			const float db = 10.f * std::log10(power * 16.f / (float(kSize) * float(kSize)) + 1e-12f) + P(kTilt) * std::log2(ViewHz(p, kPoints) / 1000.f);
			m_level[p] = std::clamp(std::max(db, m_level[p] - P(kFall) * seconds), -90.f, 24.f);
			Curve(0)[p] = m_level[p];
		}
		Show(1, loudest > 1e-3f ? float(top) * Rate() / float(kSize) : 0.f);
	}

private:
	audio::FftPlan m_plan{kSize};
	std::vector<float> m_ring, m_window, m_level;
	std::vector<audio::Complex> m_work;
	size_t m_at = 0, m_fill = 0;
};

/// Vumètre à la balistique classique (300 ms) et crêtes, avec niveau de référence.
struct VuMeter final : Effect {
	static constexpr std::string_view kId = "vu_meter", kCategory = "metering";
	enum : size_t { kReference, kGain };
	static constexpr Param kParams[] = {{"reference", -24.f, 0.f, -18.f, Scale::Linear, Unit::Decibel}, {"level", 0.f, 2.f, 1.f, Scale::Fader, Unit::Gain}};
	static constexpr Output kOutputs[] = {
		{"vu_left", View::Level, -20.f, 6.f, Unit::Decibel},  {"vu_right", View::Level, -20.f, 6.f, Unit::Decibel},
		{"peak_left", View::Level, -60.f, 6.f, Unit::Decibel}, {"peak_right", View::Level, -60.f, 6.f, Unit::Decibel},
		{"crest", View::Value, 0.f, 60.f, Unit::Decibel},
	};
	void Reset() noexcept override {
		m_vu = {};
		m_peak = {};
		m_power = {};
	}
	void Process(float *l, float *r, size_t n) noexcept override {
		const float gain = P(kGain), k = 1.f - std::exp(-1.f / (0.065f * Rate())), slow = 1.f - std::exp(-1.f / (0.3f * Rate())), fall = std::exp(-1.f / (0.6f * Rate()));
		for (size_t i = 0; i < n; ++i) {
			l[i] *= gain;
			r[i] *= gain;
			const float side[2] = {l[i], r[i]};
			for (size_t c = 0; c < 2; ++c) {
				m_vu[c][0] += (std::fabs(side[c]) - m_vu[c][0]) * k; // deux étages : 99 % en 300 ms
				m_vu[c][1] += (m_vu[c][0] - m_vu[c][1]) * k;
				m_power[c] += (side[c] * side[c] - m_power[c]) * slow;
				m_peak[c] = std::max(std::fabs(side[c]), m_peak[c] * fall);
			}
		}
		for (size_t c = 0; c < 2; ++c) {
			// Une sinusoïde au niveau de référence marque 0 VU (valeur moyenne redressée : 2/π).
			Show(c, audio::ToDb(m_vu[c][1] * 1.5708f) - P(kReference));
			Show(2 + c, audio::ToDb(m_peak[c]));
		}
		const float power = 0.5f * (m_power[0] + m_power[1]), peak = std::max(m_peak[0], m_peak[1]);
		Show(4, power > 1e-9f ? std::max(audio::ToDb(peak) - 10.f * std::log10(power), 0.f) : 0.f);
	}

private:
	std::array<std::array<float, 2>, 2> m_vu{};
	std::array<float, 2> m_peak{}, m_power{};
};

struct PhaseMeter final : Effect {
	static constexpr std::string_view kId = "phase_meter", kCategory = "metering";
	static constexpr size_t kPairs = 256;
	enum : size_t { kZoom };
	static constexpr Param kParams[] = {{"zoom", 0.f, 36.f, 6.f, Scale::Linear, Unit::Decibel}};
	static constexpr Output kOutputs[] = {{"figure", View::Scope, -1.f, 1.f, Unit::None, kPairs * 2}, {"correlation", View::Value, -1.f, 1.f}, {"width", View::Value, 0.f, 2.f, Unit::Percent}};
	void Reset() noexcept override { m_cross = m_left = m_right = m_mid = m_side = 0.f; }
	void Process(float *l, float *r, size_t n) noexcept override {
		const float k = 1.f - std::exp(-1.f / (0.2f * Rate())), zoom = audio::FromDb(P(kZoom)) * 0.7071f;
		for (size_t i = 0; i < n; ++i) {
			const float mid = 0.7071f * (l[i] + r[i]), side = 0.7071f * (l[i] - r[i]);
			m_cross += (l[i] * r[i] - m_cross) * k;
			m_left += (l[i] * l[i] - m_left) * k;
			m_right += (r[i] * r[i] - m_right) * k;
			m_mid += (mid * mid - m_mid) * k;
			m_side += (side * side - m_side) * k;
			if (++m_skip >= 4) { // un point sur quatre : ≈ 20 ms de trajectoire
				m_skip = 0;
				Curve(0)[m_at * 2] = std::clamp(-side * zoom, -1.f, 1.f); // la gauche à gauche
				Curve(0)[m_at * 2 + 1] = std::clamp(mid * zoom, -1.f, 1.f);
				m_at = (m_at + 1) % kPairs;
			}
		}
		const float power = std::sqrt(m_left * m_right);
		Show(1, power < 1e-9f ? 0.f : std::clamp(m_cross / power, -1.f, 1.f));
		Show(2, m_mid < 1e-9f ? 0.f : std::min(std::sqrt(m_side / m_mid), 2.f));
	}

private:
	float m_cross = 0.f, m_left = 0.f, m_right = 0.f, m_mid = 0.f, m_side = 0.f;
	size_t m_at = 0;
	int m_skip = 0;
};

/// Remplace (ou recouvre, selon « mix ») le signal par un son connu. Coupé, il ne produit rien.
struct Generator final : Effect {
	static constexpr std::string_view kId = "generator", kCategory = "metering";
	static constexpr std::string_view kSignals[] = {"sine", "triangle", "sawtooth", "square", "white_noise", "pink_noise", "brown_noise", "sweep", "impulse", "silence"};
	static constexpr std::string_view kTargets[] = {"stereo", "left_only", "right_only"};
	enum : size_t { kSignal, kFreq, kLevel, kTime, kChannel };
	static constexpr Param kParams[] = {
		{"signal", 0.f, 9.f, 0.f, Scale::Choice, Unit::None, kSignals},	  {"freq", 20.f, 20000.f, 1000.f, Scale::Logarithmic, Unit::Hertz},
		{"gain", -60.f, 0.f, -18.f, Scale::Linear, Unit::Decibel},		  {"period", 0.1f, 30.f, 5.f, Scale::Logarithmic, Unit::Seconds},
		{"channel", 0.f, 2.f, 0.f, Scale::Choice, Unit::None, kTargets},
	};
	void Reset() noexcept override {
		m_phase = 0.0;
		m_clock = 0.0;
	}
	void Process(float *l, float *r, size_t n) noexcept override {
		const int signal = Int(kSignal), channel = Int(kChannel);
		m_level.Begin(audio::FromDb(P(kLevel)), n, Rate());
		constexpr audio::Waveform kWaves[] = {audio::Waveform::Sine, audio::Waveform::Triangle, audio::Waveform::Sawtooth, audio::Waveform::Square};
		m_osc.shape = kWaves[size_t(std::clamp(signal, 0, 3))];
		m_osc.frequency = P(kFreq);
		m_osc.amplitude = 1.f;
		for (size_t i = 0; i < n; ++i) {
			float x = 0.f;
			const double before = m_clock;
			m_clock += 1.0 / double(Rate());
			const bool turned = m_clock >= double(P(kTime));
			if (turned)
				m_clock = std::fmod(m_clock, double(P(kTime)));
			switch (signal) {
			case 4: x = m_white.Next(); break;
			case 5: x = m_pink.Next(); break;
			case 6: x = m_brown.Next(); break;
			case 7: { // balayage exponentiel de 20 Hz à la fréquence choisie
				const double low = 20.0, high = std::max(double(P(kFreq)), 21.0);
				m_phase += low * std::pow(high / low, before / double(P(kTime))) / double(Rate());
				m_phase -= std::floor(m_phase);
				x = float(std::sin(double(kTwoPi) * m_phase));
				break;
			}
			case 8: x = turned || before == 0.0 ? 1.f : 0.f; break;
			case 9: break;
			default: x = m_osc.Next(Rate()); break;
			}
			x *= m_level.Next();
			l[i] = channel == 2 ? 0.f : x;
			r[i] = channel == 1 ? 0.f : x;
		}
	}

private:
	audio::Oscillator m_osc;
	audio::Noise m_white{audio::NoiseColor::White, 3}, m_pink{audio::NoiseColor::Pink, 5}, m_brown{audio::NoiseColor::Brown, 9};
	Ramp m_level;
	double m_phase = 0.0, m_clock = 0.0;
};

} // namespace

DAW_PLUGIN(Spectrum, VuMeter, PhaseMeter, Generator)
