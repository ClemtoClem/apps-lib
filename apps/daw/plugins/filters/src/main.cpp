// Filtres dédiés : passe-bas, passe-haut et passe-bande, de 6 à 96 dB par octave.
#include <daw/plugins/dsp.hpp>

using namespace daw::plugin;

namespace {

constexpr std::string_view kSlopes[] = {"6 dB/oct", "12 dB/oct", "18 dB/oct", "24 dB/oct", "36 dB/oct", "48 dB/oct", "72 dB/oct", "96 dB/oct"};
constexpr size_t kOrders[] = {1, 2, 3, 4, 6, 8, 12, 16};
constexpr Output kResponse[] = {{"response", View::Curve, -60.f, 24.f, Unit::Decibel, 96}};

template <bool High> struct Single : Effect {
	static constexpr std::string_view kCategory = "filter";
	enum : size_t { kCutoff, kSlope, kResonance };
	static constexpr Param kParams[] = {
		{"cutoff", 20.f, 20000.f, High ? 80.f : 12000.f, Scale::Logarithmic, Unit::Hertz},
		{"slope", 0.f, 7.f, 3.f, Scale::Choice, Unit::None, kSlopes},
		{"resonance", 0.5f, 8.f, 1.f, Scale::Logarithmic, Unit::None},
	};
	static constexpr std::span<const Output> kOutputs = kResponse;
	void Reset() noexcept override { m_filter.Reset(); }
	void Process(float *l, float *r, size_t n) noexcept override {
		m_filter.Set(High, kOrders[size_t(Int(kSlope))], Rate(), P(kCutoff), P(kResonance));
		m_filter.Process(l, r, n);
		m_curve.Write(Curve(0), [&](float hz) { return std::max(m_filter.ResponseDb(Rate(), hz), -120.f); });
	}

private:
	SlopeFilter m_filter;
	CurveWriter m_curve;
};
struct LowPass final : Single<false> {
	static constexpr std::string_view kId = "lowpass";
};
struct HighPass final : Single<true> {
	static constexpr std::string_view kId = "highpass";
};

struct BandPass final : Effect {
	static constexpr std::string_view kId = "bandpass", kCategory = "filter";
	enum : size_t { kCenter, kWidth, kSlope, kResonance };
	static constexpr Param kParams[] = {
		{"center", 20.f, 20000.f, 1000.f, Scale::Logarithmic, Unit::Hertz},
		{"width", 0.1f, 8.f, 2.f, Scale::Logarithmic, Unit::None}, // octaves
		{"slope", 0.f, 7.f, 3.f, Scale::Choice, Unit::None, kSlopes},
		{"resonance", 0.5f, 8.f, 1.f, Scale::Logarithmic, Unit::None},
	};
	static constexpr std::span<const Output> kOutputs = kResponse;
	void Reset() noexcept override {
		m_low.Reset();
		m_high.Reset();
	}
	void Process(float *l, float *r, size_t n) noexcept override {
		const size_t order = kOrders[size_t(Int(kSlope))];
		const float half = std::exp2(P(kWidth) * 0.5f);
		m_high.Set(true, order, Rate(), P(kCenter) / half, P(kResonance));
		m_low.Set(false, order, Rate(), P(kCenter) * half, P(kResonance));
		m_high.Process(l, r, n);
		m_low.Process(l, r, n);
		m_curve.Write(Curve(0), [&](float hz) { return std::max(m_low.ResponseDb(Rate(), hz) + m_high.ResponseDb(Rate(), hz), -120.f); });
	}

private:
	SlopeFilter m_low, m_high;
	CurveWriter m_curve;
};

} // namespace

DAW_PLUGIN(LowPass, HighPass, BandPass)
