// Égaliseurs : paramétrique, graphique, dynamique et à phase linéaire.
#include <daw/plugins/dsp.hpp>

using namespace daw::plugin;

namespace {

using Kind = audio::BiQuadKind;
constexpr size_t kPoints = 96;
constexpr Output kResponse[] = {{"response", View::Curve, -24.f, 24.f, Unit::Decibel, kPoints}};

constexpr std::string_view kShapes[] = {"off", "bell", "low_shelf", "high_shelf", "lowpass", "highpass", "notch"};
constexpr Kind kKinds[] = {Kind::Peak, Kind::Peak, Kind::LowShelf, Kind::HighShelf, Kind::LowPass, Kind::HighPass, Kind::Notch};

struct Parametric final : Effect {
	static constexpr std::string_view kId = "parametric", kCategory = "equalizer";
	static constexpr size_t kBands = 6;
	enum : size_t { kShape, kFreq, kGain, kQ, kPerBand };
#define BAND(n, shape, hz)                                                                                                                            \
	{"shape_" n, 0.f, 6.f, shape, Scale::Choice, Unit::None, kShapes, "band_" n}, {"freq_" n, 20.f, 20000.f, hz, Scale::Logarithmic, Unit::Hertz, {}, "band_" n}, \
		{"gain_" n, -24.f, 24.f, 0.f, Scale::Linear, Unit::Decibel, {}, "band_" n}, {"q_" n, 0.1f, 18.f, 0.8f, Scale::Logarithmic, Unit::None, {}, "band_" n}
	static constexpr Param kParams[] = {BAND("1", 2.f, 80.f), BAND("2", 1.f, 250.f), BAND("3", 1.f, 700.f), BAND("4", 1.f, 2000.f), BAND("5", 1.f, 5000.f), BAND("6", 3.f, 10000.f),
										{"output", -24.f, 24.f, 0.f, Scale::Linear, Unit::Decibel, {}, "output"}};
#undef BAND
	static constexpr std::span<const Output> kOutputs = kResponse;

	void Reset() noexcept override {
		for (SmoothFilter &f : m_filters)
			f.Reset();
	}
	void Process(float *l, float *r, size_t n) noexcept override {
		for (size_t b = 0; b < kBands; ++b) {
			const size_t at = b * kPerBand;
			const int shape = Int(at + kShape);
			// Coupée : la bande devient une cloche à 0 dB, transparente, au lieu d'interrompre le filtre.
			m_filters[b].Set(kKinds[size_t(shape)], Rate(), P(at + kFreq), P(at + kQ), shape == 0 ? 0.f : P(at + kGain));
			m_filters[b].Process(l, r, n);
		}
		m_output.Begin(audio::FromDb(P(kBands * kPerBand)), n, Rate());
		for (size_t i = 0; i < n; ++i) {
			const float g = m_output.Next();
			l[i] *= g;
			r[i] *= g;
		}
		m_curve.Write(Curve(0), [&](float hz) {
			float db = 0.f;
			for (const SmoothFilter &f : m_filters)
				db += f.ResponseDb(Rate(), hz);
			return db;
		});
	}

private:
	std::array<SmoothFilter, kBands> m_filters;
	CurveWriter m_curve;
	Ramp m_output;
};

struct Graphic final : Effect {
	static constexpr std::string_view kId = "graphic", kCategory = "equalizer";
	static constexpr size_t kBands = 10;
	static constexpr float kCenters[kBands] = {31.25f, 62.5f, 125.f, 250.f, 500.f, 1000.f, 2000.f, 4000.f, 8000.f, 16000.f};
#define BAND(id) {id, -12.f, 12.f, 0.f, Scale::Linear, Unit::Decibel}
	static constexpr Param kParams[] = {BAND("hz_31"), BAND("hz_62"), BAND("hz_125"), BAND("hz_250"), BAND("hz_500"), BAND("khz_1"), BAND("khz_2"), BAND("khz_4"), BAND("khz_8"), BAND("khz_16")};
#undef BAND
	static constexpr std::span<const Output> kOutputs = kResponse;

	void Reset() noexcept override {
		for (SmoothFilter &f : m_filters)
			f.Reset();
	}
	void Process(float *l, float *r, size_t n) noexcept override {
		for (size_t b = 0; b < kBands; ++b) {
			m_filters[b].Set(Kind::Peak, Rate(), kCenters[b], 1.41f, P(b));
			m_filters[b].Process(l, r, n);
		}
		m_curve.Write(Curve(0), [&](float hz) {
			float db = 0.f;
			for (const SmoothFilter &f : m_filters)
				db += f.ResponseDb(Rate(), hz);
			return db;
		}, 6);
	}

private:
	std::array<SmoothFilter, kBands> m_filters;
	CurveWriter m_curve;
};

/// Quatre bandes dont le gain suit le niveau du son autour de leur fréquence.
struct Dynamic final : Effect {
	static constexpr std::string_view kId = "dynamic", kCategory = "equalizer";
	static constexpr size_t kBands = 4;
	enum : size_t { kFreq, kQ, kThreshold, kRange, kPerBand };
	enum : size_t { kRatio = kBands * kPerBand, kAttack, kRelease };
#define BAND(n, hz)                                                                                                                                   \
	{"freq_" n, 20.f, 20000.f, hz, Scale::Logarithmic, Unit::Hertz, {}, "band_" n}, {"q_" n, 0.3f, 12.f, 1.2f, Scale::Logarithmic, Unit::None, {}, "band_" n}, \
		{"threshold_" n, -60.f, 0.f, -24.f, Scale::Linear, Unit::Decibel, {}, "band_" n}, {"range_" n, -18.f, 18.f, -6.f, Scale::Linear, Unit::Decibel, {}, "band_" n}
	static constexpr Param kParams[] = {BAND("1", 120.f), BAND("2", 400.f), BAND("3", 2500.f), BAND("4", 7000.f),
										{"ratio", 1.f, 20.f, 3.f, Scale::Logarithmic, Unit::Ratio, {}, "dynamics"},
										{"attack", 0.0005f, 0.2f, 0.01f, Scale::Logarithmic, Unit::Seconds, {}, "dynamics"},
										{"release", 0.01f, 2.f, 0.15f, Scale::Logarithmic, Unit::Seconds, {}, "dynamics"}};
#undef BAND
	static constexpr std::span<const Output> kOutputs = kResponse;

	void Reset() noexcept override {
		for (Band &b : m_bands) {
			b.shape.Reset();
			b.listen.Reset();
			b.level.Reset();
		}
	}
	void Process(float *l, float *r, size_t n) noexcept override {
		std::array<float, kBlock> mono;
		for (size_t i = 0; i < n; ++i)
			mono[i] = 0.5f * (l[i] + r[i]);
		for (size_t k = 0; k < kBands; ++k) {
			Band &b = m_bands[k];
			const size_t at = k * kPerBand;
			b.listen.Set(Kind::BandPass, Rate(), P(at + kFreq), P(at + kQ));
			b.level.Configure(Rate(), P(kAttack), P(kRelease));
			float level = 0.f;
			for (size_t i = 0; i < n; ++i)
				level = b.level.Next(std::fabs(b.listen.Left(mono[i])));
			const float range = P(at + kRange), amount = std::min(Compression(audio::ToDb(level * 1.5708f), P(at + kThreshold), P(kRatio)), std::fabs(range));
			b.shape.Set(Kind::Peak, Rate(), P(at + kFreq), P(at + kQ), range < 0.f ? -amount : amount);
			b.shape.Process(l, r, n);
		}
		m_curve.Write(Curve(0), [&](float hz) {
			float db = 0.f;
			for (const Band &b : m_bands)
				db += b.shape.ResponseDb(Rate(), hz);
			return db;
		}, 12);
	}

private:
	struct Band {
		SmoothFilter shape, listen;
		Follower level;
	};
	std::array<Band, kBands> m_bands;
	CurveWriter m_curve;
};

/// Même courbe qu'un égaliseur classique, sans décaler les phases : filtre à réponse symétrique calculé
/// par FFT, appliqué par convolution. Le retard est compensé par la table de mixage.
struct LinearPhase final : Effect {
	static constexpr std::string_view kId = "linear_phase", kCategory = "equalizer";
	enum : size_t { kLowCut, kLowFreq, kLowGain, kMidFreq1, kMidGain1, kMidQ1, kMidFreq2, kMidGain2, kMidQ2, kHighFreq, kHighGain, kHighCut, kCount };
	static constexpr Param kParams[kCount] = {
		{"low_cut", 10.f, 1000.f, 10.f, Scale::Logarithmic, Unit::Hertz, {}, "low"},
		{"low_freq", 40.f, 1000.f, 120.f, Scale::Logarithmic, Unit::Hertz, {}, "low"},
		{"low_gain", -18.f, 18.f, 0.f, Scale::Linear, Unit::Decibel, {}, "low"},
		{"freq_1", 60.f, 12000.f, 500.f, Scale::Logarithmic, Unit::Hertz, {}, "band_1"},
		{"gain_1", -18.f, 18.f, 0.f, Scale::Linear, Unit::Decibel, {}, "band_1"},
		{"q_1", 0.2f, 8.f, 0.9f, Scale::Logarithmic, Unit::None, {}, "band_1"},
		{"freq_2", 60.f, 16000.f, 3000.f, Scale::Logarithmic, Unit::Hertz, {}, "band_2"},
		{"gain_2", -18.f, 18.f, 0.f, Scale::Linear, Unit::Decibel, {}, "band_2"},
		{"q_2", 0.2f, 8.f, 0.9f, Scale::Logarithmic, Unit::None, {}, "band_2"},
		{"high_freq", 1500.f, 18000.f, 8000.f, Scale::Logarithmic, Unit::Hertz, {}, "high"},
		{"high_gain", -18.f, 18.f, 0.f, Scale::Linear, Unit::Decibel, {}, "high"},
		{"high_cut", 1000.f, 22000.f, 22000.f, Scale::Logarithmic, Unit::Hertz, {}, "high"},
	};
	static constexpr std::span<const Output> kOutputs = kResponse;

	void Prepare() override {
		m_conv.clear();
		std::vector<float> unit(kTaps, 0.f);
		unit[kTaps / 2] = 1.f;
		for (int c = 0; c < 2; ++c)
			m_conv.emplace_back(unit, 512, kTaps);
		m_work.resize(kTaps);
		m_response.resize(kTaps);
		m_bins.resize(kTaps / 2 + 1);
	}
	void Reset() noexcept override {
		for (audio::Convolver &c : m_conv)
			c.Clear();
	}
	[[nodiscard]] size_t Latency() const noexcept override { return m_conv.front().Latency() + kTaps / 2; }
	void Process(float *l, float *r, size_t n) noexcept override {
		Design();
		m_conv[0].Process({l, n});
		m_conv[1].Process({r, n});
		m_curve.Write(Curve(0), [&](float hz) { return Db(hz); }, 6);
	}

private:
	static constexpr size_t kTaps = 2048, kSlice = 128;

	[[nodiscard]] float Db(float hz) const noexcept {
		float db = m_filters[0].ResponseDb(Rate(), hz) + m_filters[1].ResponseDb(Rate(), hz) + m_filters[2].ResponseDb(Rate(), hz) + m_filters[3].ResponseDb(Rate(), hz);
		const float low = m_values[kLowCut] / std::max(hz, 1.f), high = hz / m_values[kHighCut];
		if (m_values[kLowCut] > 10.5f) // 24 dB par octave
			db -= 10.f * std::log10(1.f + low * low * low * low * low * low * low * low);
		if (m_values[kHighCut] < 21900.f)
			db -= 10.f * std::log10(1.f + high * high * high * high * high * high * high * high);
		return db;
	}
	/// Recalcule la réponse quand un réglage bouge, une tranche de fréquences par bloc.
	void Design() noexcept {
		if (m_bin == 0) {
			bool same = m_designed;
			for (size_t i = 0; i < kCount; ++i)
				same = same && m_values[i] == P(i);
			if (same)
				return;
			for (size_t i = 0; i < kCount; ++i)
				m_values[i] = P(i);
			m_filters[0].Design(Kind::LowShelf, Rate(), P(kLowFreq), 0.7071f, P(kLowGain));
			m_filters[1].Design(Kind::Peak, Rate(), P(kMidFreq1), P(kMidQ1), P(kMidGain1));
			m_filters[2].Design(Kind::Peak, Rate(), P(kMidFreq2), P(kMidQ2), P(kMidGain2));
			m_filters[3].Design(Kind::HighShelf, Rate(), std::min(P(kHighFreq), Rate() * 0.45f), 0.7071f, P(kHighGain));
		}
		const size_t end = std::min(m_bin + kSlice, m_bins.size());
		for (; m_bin < end; ++m_bin)
			m_bins[m_bin] = audio::FromDb(Db(std::max(float(m_bin), 0.25f) * Rate() / float(kTaps)));
		if (m_bin < m_bins.size())
			return;
		m_bin = 0;
		m_designed = true;
		// Spectre réel et pair : réponse symétrique, à recentrer puis à fenêtrer.
		for (size_t k = 0; k <= kTaps / 2; ++k)
			m_work[k] = m_bins[k];
		for (size_t k = 1; k < kTaps / 2; ++k)
			m_work[kTaps - k] = m_bins[k];
		m_plan.Inverse(m_work);
		for (size_t i = 0; i < kTaps; ++i)
			m_response[i] = m_work[(i + kTaps / 2) % kTaps].real() * (0.5f - 0.5f * std::cos(kTwoPi * float(i) / float(kTaps)));
		m_conv[0].SetResponse(m_response);
		m_conv[1].SetResponse(m_response);
	}

	audio::FftPlan m_plan{kTaps};
	std::vector<audio::Convolver> m_conv;
	std::vector<audio::Complex> m_work;
	std::vector<float> m_response, m_bins;
	std::array<audio::BiQuad, 4> m_filters;
	std::array<float, kCount> m_values{10.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 22000.f};
	size_t m_bin = 0;
	bool m_designed = false;
	CurveWriter m_curve;
};

} // namespace

DAW_PLUGIN(Parametric, Graphic, Dynamic, LinearPhase)
