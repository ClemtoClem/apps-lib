// Registre des effets et instruments, mesures publiées, convolution et suréchantillonnage.
#include <cmath>
#include <cpp-maker/test.hpp>
#include <cstdio>
#include <numbers>
#include <numeric>
#include <vector>

#include "audio/convolution.hpp"
#include "audio/engine.hpp"

namespace {

constexpr float kRate = 48000.f;

/// Gain fixe d'un seul réglage : le plus petit effet possible.
class Scale final : public audio::Effect {
public:
	Scale(audio::EffectKind kind, std::span<const audio::ParamInfo> infos, std::span<const audio::OutputInfo> outputs, float factor) : Effect(kind, infos, kRate, 0, outputs), m_factor(factor) {}

protected:
	void Run(float *l, float *r, size_t frames, const audio::Transport &transport) noexcept override {
		for (size_t i = 0; i < frames; ++i) {
			l[i] *= P(kFirstOwn) * m_factor;
			r[i] *= P(kFirstOwn) * m_factor;
		}
		Outputs()->Set(0, float(transport.beat));
	}
	void Clear() noexcept override {}

private:
	float m_factor;
};

audio::EffectFactory ScaleFactory(float factor) {
	return [factor](audio::EffectKind kind, std::span<const audio::ParamInfo> params, std::span<const audio::OutputInfo> outputs, float, std::span<const audio::SamplePtr>) {
		return std::make_unique<Scale>(kind, params, outputs, factor);
	};
}

float Sent(audio::EffectKind kind) {
	const auto fx = audio::MakeEffect(kind, kRate);
	std::vector<float> l(256, 0.25f), r = l;
	fx->Process(l.data(), r.data(), l.size());
	return l.back();
}

std::vector<float> Tone(float hz, size_t frames) {
	std::vector<float> out(frames);
	for (size_t i = 0; i < frames; ++i)
		out[i] = std::sin(2.f * std::numbers::pi_v<float> * hz * float(i) / kRate);
	return out;
}

} // namespace

/// Registre : un type ajouté, rechargé, modifié puis retiré.
TEST(Registry_AddReloadChangeRemove) {
	const size_t before = audio::EffectKinds().size();
	auto params = audio::CommonEffectParams();
	std::vector<audio::ParamInfo> table(params.begin(), params.end());
	std::string id = "test_scale", own = "amount"; // textes éphémères : le registre les copie
	table.push_back({own, 0.f, 4.f, 2.f, audio::ParamScale::Linear, audio::ParamUnit::None, {}, "main"});
	const audio::OutputInfo outputs[] = {{"beat", audio::OutputView::Value, 0.f, 1e6f}};
	const audio::NodeInfo info{.id = id, .category = "test", .params = table, .outputs = outputs};
	const audio::EffectKind kind = audio::RegisterEffect(info, ScaleFactory(1.f));
	id = "xxxxxxxxxx";
	own = "yyyyyy";
	CHECK(audio::EffectKinds().size() == before + 1);
	CHECK(audio::EffectId(kind) == "test_scale");
	CHECK(audio::EffectParams(kind)[2].id == "amount");
	CHECK(audio::EffectParams(kind)[2].group == "main");
	CHECK(std::abs(Sent(kind) - 0.5f) < 1e-3f);

	// Même fiche : même rang, nouveau code, génération suivante.
	id = "test_scale";
	own = "amount";
	const uint32_t generation = audio::EffectInfo(kind).generation;
	CHECK(audio::RegisterEffect(info, ScaleFactory(0.5f)) == kind);
	CHECK(audio::EffectInfo(kind).generation > generation);
	CHECK(std::abs(Sent(kind) - 0.25f) < 1e-3f);

	// Retiré : connu, mais laisse passer le signal.
	CHECK(audio::RegisterEffect({.id = "test_scale", .params = {}}, {}) == kind);
	CHECK(!audio::EffectInfo(kind).available);
	CHECK(audio::EffectParams(kind).size() == 3);
	CHECK(std::abs(Sent(kind) - 0.25f) < 1e-3f);

	// Fiche différente : un autre rang prend la suite, l'ancien reste lisible.
	const std::span<const audio::ParamInfo> old = audio::EffectParams(kind);
	table.push_back({"offset", -1.f, 1.f, 0.f});
	const audio::EffectKind next = audio::RegisterEffect({.id = "test_scale", .category = "test", .params = table, .outputs = outputs}, ScaleFactory(1.f));
	CHECK(next != kind);
	CHECK(audio::CurrentEffect(kind) == next);
	CHECK(audio::CurrentEffect(audio::EffectKind::Reverb) == audio::EffectKind::Reverb);
	CHECK(old[2].id == "amount");
	audio::EffectKind found{};
	CHECK(audio::EffectFromId("test_scale", found) && found == next);
	CHECK(audio::EffectKinds().size() == before + 1);
	(void)audio::RegisterEffect({.id = "test_scale"}, {});
}

/// Transport : les effets reçoivent la position, avancée à chaque bloc.
TEST(Transport_AdvancesPerBlock) {
	auto params = audio::CommonEffectParams();
	std::vector<audio::ParamInfo> table(params.begin(), params.end());
	table.push_back({"amount", 0.f, 4.f, 1.f});
	const audio::OutputInfo outputs[] = {{"beat", audio::OutputView::Value, 0.f, 1e6f}};
	const audio::EffectKind kind = audio::RegisterEffect({.id = "test_beat", .params = table, .outputs = outputs}, ScaleFactory(1.f));
	const auto fx = audio::MakeEffect(kind, kRate);
	std::vector<float> l(24000 + 64), r = l;
	fx->Process(l.data(), r.data(), l.size(), {.bpm = 120.f, .beat = 8.0, .playing = true});
	CHECK(std::abs(fx->Outputs()->Get(0) - 9.f) < 1e-3f); // 24 000 trames : une noire à 120
}

/// Mesures : le compresseur publie sa réduction.
TEST(Outputs_CompressorReduction) {
	const auto fx = audio::MakeEffect(audio::EffectKind::Compressor, kRate);
	std::vector<float> l = Tone(220.f, 24000), r = l;
	fx->Process(l.data(), r.data(), l.size());
	REQUIRE(fx->Outputs()->Infos().size() == 1);
	CHECK(fx->Outputs()->Get(0) < -1.f);
}

/// Réglage à pas : motif de bits exact.
TEST(Param_StepsAreExactBits) {
	const audio::ParamInfo info{"steps", 0.f, 65535.f, 0.f, audio::ParamScale::Steps};
	CHECK(audio::StepCount(info) == 16);
	CHECK(audio::ClampParam(info, 34952.f) == 34952.f);
	CHECK(audio::ClampParam(info, 1e9f) == 65535.f);
	CHECK(audio::FormatParam(info, 34952.f) == "4/16");
	using Unit = audio::ParamUnit;
	const auto text = [](Unit unit, float v) { return audio::FormatParam({.id = "x", .min = -100.f, .max = 100.f, .unit = unit}, v); };
	CHECK_EQ(text(Unit::Decibel, -0.01f), std::string("+0.0 dB")); // pas de zéro négatif
	CHECK_EQ(text(Unit::Cents, -0.2f), std::string("+0 ct"));
	CHECK_EQ(text(Unit::Percent, -0.001f), std::string("0 %"));
	CHECK_EQ(text(Unit::None, -0.001f), std::string("0.00"));
	CHECK_EQ(text(Unit::Count, 12.f), std::string("12"));
}

/// Valeur tapée : tout ce que l'affichage écrit se relit, avec ou sans unité.
TEST(Param_TypedValues) {
	using Unit = audio::ParamUnit;
	using Scale = audio::ParamScale;
	const auto near = [](std::optional<float> v, float expected) {
		if (!v || std::abs(*v - expected) > std::max(1e-4f, std::abs(expected) * 1e-4f)) {
			std::printf("lu %f, attendu %f\n", v ? double(*v) : -9999.0, double(expected));
			return false;
		}
		return true;
	};
	const audio::ParamInfo gain{.id = "g", .max = 2.f, .def = 1.f, .scale = Scale::Fader, .unit = Unit::Gain};
	CHECK(near(audio::ParseParam(gain, "-6,0206 dB", 1.f), 0.5f));
	CHECK(near(audio::ParseParam(gain, " −6.0206", 1.f), 0.5f)); // signe moins typographique
	CHECK(near(audio::ParseParam(gain, "42 %", 1.f), 0.42f));
	CHECK(near(audio::ParseParam(gain, "−∞ dB", 1.f), 0.f));
	CHECK(near(audio::ParseParam(gain, "+90", 1.f), 2.f)); // borné
	const audio::ParamInfo cutoff{.id = "f", .min = 20.f, .max = 20000.f, .def = 1000.f, .scale = Scale::Logarithmic, .unit = Unit::Hertz};
	CHECK(near(audio::ParseParam(cutoff, "1,5 kHz", 440.f), 1500.f));
	CHECK(near(audio::ParseParam(cutoff, "1.5k", 440.f), 1500.f));
	CHECK(near(audio::ParseParam(cutoff, "3", 2500.f), 3000.f));  // « 2.50 kHz » affiché : des kHz
	CHECK(near(audio::ParseParam(cutoff, "800", 2500.f), 800.f)); // 800 kHz n'existe pas ici
	CHECK(near(audio::ParseParam(cutoff, "800", 440.f), 800.f));
	const audio::ParamInfo time{.id = "t", .min = 0.001f, .max = 10.f, .def = 0.1f, .scale = Scale::Logarithmic, .unit = Unit::Seconds};
	CHECK(near(audio::ParseParam(time, "250", 0.12f), 0.25f));
	CHECK(near(audio::ParseParam(time, "2", 1.5f), 2.f));
	CHECK(near(audio::ParseParam(time, "250", 1.5f), 0.25f));
	CHECK(near(audio::ParseParam(time, "0.5 s", 0.12f), 0.5f));
	const audio::ParamInfo pan{.id = "p", .min = -1.f, .max = 1.f, .unit = Unit::Pan};
	CHECK(near(audio::ParseParam(pan, "30 L", 0.f), -0.3f));
	CHECK(near(audio::ParseParam(pan, "r30", 0.f), 0.3f));
	CHECK(near(audio::ParseParam(pan, "-30", 0.f), -0.3f));
	CHECK(near(audio::ParseParam(pan, "C", 0.5f), 0.f));
	const audio::ParamInfo key{.id = "k", .min = -1.f, .max = 127.f, .scale = Scale::Integer, .unit = Unit::Key};
	CHECK(near(audio::ParseParam(key, "C#4", 0.f), 61.f));
	CHECK(near(audio::ParseParam(key, "Bb3", 0.f), 58.f));
	CHECK(near(audio::ParseParam(key, "72", 0.f), 72.f));
	// Refusés : autre unité, texte, rien.
	for (const char *text : {"", " ", "abc", "12 kHz", "--3", "3 dB dB", "nan", "inf"})
		CHECK(!audio::ParseParam(gain, text, 1.f));
	CHECK(!audio::ParseParam(cutoff, "-3 dB", 440.f));
	CHECK(!audio::ParseParam({.id = "s", .max = 15.f, .scale = Scale::Steps}, "3", 0.f));

	// Aller-retour : relire l'affichage redonne le même affichage, pour chaque unité.
	for (const Unit unit : {Unit::None, Unit::Decibel, Unit::Gain, Unit::Hertz, Unit::Seconds, Unit::Percent, Unit::Semitones, Unit::Cents, Unit::Ratio, Unit::Bpm, Unit::Pan, Unit::Key, Unit::Degrees, Unit::Count})
		for (const float v : {0.f, 0.0042f, 0.3f, 1.f, 3.7f, 60.f, 440.f, 2500.f}) {
			const audio::ParamInfo info{.id = "x", .max = unit == Unit::Pan ? 1.f : unit == Unit::Key ? 127.f : 5000.f, .unit = unit};
			const std::string shown = audio::FormatParam(info, v);
			const auto read = audio::ParseParam(info, shown, v);
			CHECK(read.has_value());
			CHECK_EQ(audio::FormatParam(info, read.value_or(-1.f)), shown);
		}
}

/// FFT en place : aller-retour et raie unique.
TEST(FftPlan_RoundTrip) {
	const audio::FftPlan plan(256);
	std::vector<audio::Complex> data(256), copy;
	for (size_t i = 0; i < data.size(); ++i)
		data[i] = {std::cos(2.f * std::numbers::pi_v<float> * 8.f * float(i) / 256.f), 0.f};
	copy = data;
	plan.Forward(data);
	CHECK(std::abs(data[8].real() - 128.f) < 1e-2f);
	CHECK(std::abs(data[9]) < 1e-2f);
	plan.Inverse(data);
	float error = 0.f;
	for (size_t i = 0; i < data.size(); ++i)
		error = std::max(error, std::abs(data[i] - copy[i]));
	CHECK(error < 1e-5f);
}

/// Convolution partitionnée : égale à la convolution directe, quel que soit le découpage.
TEST(Convolver_MatchesDirect) {
	std::vector<float> response(700), input(3000);
	audio::Noise noise;
	for (float &v : response)
		v = noise.Next() * 0.1f;
	for (float &v : input)
		v = noise.Next();
	for (const size_t block : {size_t{64}, size_t{37}, size_t{1000}}) {
		audio::Convolver conv(response, 128);
		std::vector<float> out = input;
		for (size_t i = 0; i < out.size(); i += block)
			conv.Process(std::span(out).subspan(i, std::min(block, out.size() - i)));
		float error = 0.f;
		for (size_t i = conv.Latency(); i < out.size(); ++i) {
			const size_t at = i - conv.Latency();
			float sum = 0.f;
			for (size_t k = 0; k < response.size() && k <= at; ++k)
				sum += response[k] * input[at - k];
			error = std::max(error, std::abs(out[i] - sum));
		}
		CHECK(error < 1e-3f);
	}
}

/// Convolution : changer de réponse ne claque pas.
TEST(Convolver_ResponseChangeIsSmooth) {
	std::vector<float> one(300, 0.f), two(300, 0.f);
	one[0] = 1.f;
	two[0] = 0.25f;
	audio::Convolver conv(one, 64, 300);
	std::vector<float> s = Tone(100.f, 4800);
	conv.Process(std::span(s).first(2400));
	conv.SetResponse(two);
	conv.Process(std::span(s).subspan(2400));
	float jump = 0.f;
	for (size_t i = 200; i < s.size(); ++i)
		jump = std::max(jump, std::abs(s[i] - s[i - 1]));
	CHECK(jump < 0.03f); // pente naturelle : 0,013
	CHECK(audio::Peak(std::span(s).last(1000)) < 0.26f);
	CHECK(audio::Peak(std::span(s).last(1000)) > 0.24f);
}

/// Suréchantillonnage : transparent dans la bande, retard annoncé, repliement réduit.
TEST(Oversampler_TransparentAndClean) {
	for (const size_t stages : {size_t{1}, size_t{2}}) {
		audio::Oversampler over(stages);
		const std::vector<float> in = Tone(1000.f, 4800);
		float error = 0.f;
		for (size_t i = 0; i < in.size(); ++i) {
			const float y = over.Process(in[i], [](float v) { return v; });
			if (i > 300)
				error = std::max(error, std::abs(y - in[i - over.Latency()]));
		}
		CHECK(error < 0.01f);
	}
	// 9 kHz écrêté : l'harmonique 3 (27 kHz) se replierait à 21 kHz.
	const auto folded = [](bool clean) {
		audio::Oversampler over(2);
		std::vector<float> s = Tone(9000.f, 8192);
		const auto shape = [](float v) { return std::clamp(v * 4.f, -1.f, 1.f); };
		for (float &v : s)
			v = clean ? over.Process(v, shape) : shape(v);
		audio::ApplyWindow(std::span(s).last(4096), audio::WindowFunction::Blackman);
		const std::vector<float> db = audio::MagnitudeDb(audio::Fft(std::span(s).last(4096)));
		return db[size_t(21000.f / kRate * 4096.f)];
	};
	CHECK(folded(true) < folded(false) - 15.f);
}
