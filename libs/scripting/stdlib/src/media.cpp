// Modules `image` (RGBA, platform.sdl3), `dsp` (engine.audio) et `noise` (foundation.math).
#include <algorithm>
#include <cmath>

#include <audio/dsp.hpp>
#include <math/noise.hpp>
#include <sdl3/render/image.hpp>
#include <sdl3/render/image_ops.hpp>

#include "internal.hpp"

namespace stdlib {

namespace {

// ── Images ──────────────────────────────────────────────────────────────────
struct Image {
	int w = 0, h = 0;
	std::vector<uint8_t> rgba;
	[[nodiscard]] bool Inside(int x, int y) const noexcept { return x >= 0 && y >= 0 && x < w && y < h; }
	uint8_t *At(int x, int y) noexcept { return &rgba[(static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4]; }
	void Put(int x, int y, math::Color c) noexcept {
		if (!Inside(x, y))
			return;
		uint8_t *p = At(x, y);
		if (c.a == 255) {
			p[0] = c.r, p[1] = c.g, p[2] = c.b, p[3] = 255;
			return;
		}
		const float k = static_cast<float>(c.a) / 255.f; // mélange « par-dessus »
		auto mix = [k](uint8_t dst, uint8_t src) { return static_cast<uint8_t>(static_cast<float>(dst) + (static_cast<float>(src) - static_cast<float>(dst)) * k + 0.5f); };
		p[0] = mix(p[0], c.r), p[1] = mix(p[1], c.g), p[2] = mix(p[2], c.b), p[3] = std::max(p[3], c.a);
	}
};

Result<std::shared_ptr<Image>, std::string> NewImage(double w, double h, math::Color fill) {
	if (!(w >= 1 && h >= 1 && w <= 16384 && h <= 16384))
		return Err(std::format("taille d'image invalide : {}×{}", w, h));
	auto img = std::make_shared<Image>();
	img->w = static_cast<int>(w);
	img->h = static_cast<int>(h);
	img->rgba.resize(static_cast<size_t>(img->w) * static_cast<size_t>(img->h) * 4);
	for (size_t i = 0; i < img->rgba.size(); i += 4) {
		img->rgba[i] = fill.r;
		img->rgba[i + 1] = fill.g;
		img->rgba[i + 2] = fill.b;
		img->rgba[i + 3] = fill.a;
	}
	return Ok(std::move(img));
}

// ── Signal ─────────────────────────────────────────────────────────────────
std::vector<float> Samples(const Value &list) {
	std::vector<float> s;
	if (const List *l = list.AsList()) {
		s.reserve(l->size());
		for (const Value &v : *l)
			s.push_back(static_cast<float>(v.AsNumber()));
	}
	return s;
}
template <typename V> Value ListOf(const V &v) {
	List l;
	l.reserve(v.size());
	for (const auto x : v)
		l.emplace_back(static_cast<double>(x));
	return Value(std::move(l));
}
audio::Waveform WaveOf(std::string_view s) {
	return s == "square" ? audio::Waveform::Square : s == "triangle" ? audio::Waveform::Triangle : s == "saw" || s == "sawtooth" ? audio::Waveform::Sawtooth : s == "noise" ? audio::Waveform::Noise : audio::Waveform::Sine;
}
audio::WindowFunction WindowOf(std::string_view s) {
	return s == "hann" ? audio::WindowFunction::Hann : s == "hamming" ? audio::WindowFunction::Hamming : s == "blackman" ? audio::WindowFunction::Blackman : audio::WindowFunction::Rectangular;
}

} // namespace

void RegisterMedia(Registrar &vm) {
	vm.RegisterNativeModule("image", [](script::Interpreter &) {
		auto cls = std::make_shared<NativeClass<Image>>("Image");
		const auto ref = std::make_shared<const ClassRef<Image>>(cls->Ref());
		cls->Method("width", [](Image &i) { return static_cast<double>(i.w); })
			.Method("height", [](Image &i) { return static_cast<double>(i.h); })
			.Method("get", [](Image &i, double x, double y) -> Value {
				if (!i.Inside(static_cast<int>(x), static_cast<int>(y)))
					return Value();
				const uint8_t *p = i.At(static_cast<int>(x), static_cast<int>(y));
				return Value(List{Value(p[0]), Value(p[1]), Value(p[2]), Value(p[3])});
			})
			.Method("set", [](Image &i, double x, double y, Value c) { i.Put(static_cast<int>(x), static_cast<int>(y), ColorOf(c)); })
			.Method("fill", [](Image &i, Value c) {
				const math::Color col = ColorOf(c);
				for (int y = 0; y < i.h; ++y)
					for (int x = 0; x < i.w; ++x)
						i.Put(x, y, col);
			})
			.Method("rect", [](Image &i, double x, double y, double w, double h, Value c) {
				const math::Color col = ColorOf(c);
				const int x0 = std::max(0, static_cast<int>(x)), y0 = std::max(0, static_cast<int>(y));
				const int x1 = std::min(i.w, static_cast<int>(x + w)), y1 = std::min(i.h, static_cast<int>(y + h));
				for (int py = y0; py < y1; ++py)
					for (int px = x0; px < x1; ++px)
						i.Put(px, py, col);
			})
			.Method("line", [](Image &i, double x0, double y0, double x1, double y1, Value c) {
				const math::Color col = ColorOf(c);
				const int n = static_cast<int>(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0))) + 1;
				for (int k = 0; k <= n; ++k) {
					const double t = static_cast<double>(k) / static_cast<double>(n);
					i.Put(static_cast<int>(std::lround(x0 + (x1 - x0) * t)), static_cast<int>(std::lround(y0 + (y1 - y0) * t)), col);
				}
			})
			.Method("circle", [](Image &i, double cx, double cy, double r, Value c) {
				const math::Color col = ColorOf(c);
				for (int y = std::max(0, static_cast<int>(cy - r)); y <= std::min(i.h - 1, static_cast<int>(cy + r)); ++y)
					for (int x = std::max(0, static_cast<int>(cx - r)); x <= std::min(i.w - 1, static_cast<int>(cx + r)); ++x)
						if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r)
							i.Put(x, y, col);
			})
			.Method("grayscale", [](Image &i) {
				for (size_t p = 0; p < i.rgba.size(); p += 4) {
					const auto g = static_cast<uint8_t>(0.299 * i.rgba[p] + 0.587 * i.rgba[p + 1] + 0.114 * i.rgba[p + 2] + 0.5);
					i.rgba[p] = i.rgba[p + 1] = i.rgba[p + 2] = g;
				}
			})
			// img.resize(w, h) → nouvelle image (bilinéaire).
			.Method("resize", [ref](Image &src, double w, double h) -> Result<Value, std::string> {
				auto out = NewImage(w, h, {0, 0, 0, 0});
				if (!out)
					return Err(out.Error());
				Image &d = *out.Value();
				for (int y = 0; y < d.h; ++y)
					for (int x = 0; x < d.w; ++x) {
						const double fx = (x + 0.5) * src.w / d.w - 0.5, fy = (y + 0.5) * src.h / d.h - 0.5;
						const int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, src.w - 1), y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, src.h - 1);
						const int x1 = std::min(x0 + 1, src.w - 1), y1 = std::min(y0 + 1, src.h - 1);
						const double tx = std::clamp(fx - x0, 0.0, 1.0), ty = std::clamp(fy - y0, 0.0, 1.0);
						uint8_t *o = d.At(x, y);
						for (int ch = 0; ch < 4; ++ch) {
							const double a = src.At(x0, y0)[ch] * (1 - tx) + src.At(x1, y0)[ch] * tx;
							const double b = src.At(x0, y1)[ch] * (1 - tx) + src.At(x1, y1)[ch] * tx;
							o[ch] = static_cast<uint8_t>(std::clamp(a * (1 - ty) + b * ty + 0.5, 0.0, 255.0));
						}
					}
				return Ok(ref->Wrap(std::move(out.Value())));
			})
			.Method("save", [](Image &i, std::string path) -> Result<Value, std::string> {
				auto s = sdl3::Surface::FromRgba8(i.rgba, i.w, i.h);
				if (!s)
					return Err(std::format("image : {}", std::string_view(s.Error())));
				auto r = sdl3::ImgSavePng(s.Value(), String(path));
				if (!r)
					return Err(std::format("écriture PNG impossible : {} ({})", path, std::string_view(r.Error())));
				return Ok(Value(true));
			});
		return Table("image")
			.Fn("new", [ref](double w, double h, Value fill) -> Result<Value, std::string> {
				auto img = NewImage(w, h, fill.IsNil() ? math::Color{0, 0, 0, 0} : ColorOf(fill));
				if (!img)
					return Err(img.Error());
				return Ok(ref->Wrap(std::move(img.Value())));
			})
			.Fn("load", [ref](std::string path) -> Result<Value, std::string> {
				auto s = sdl3::LoadImageRgba(path);
				if (!s)
					return Err(std::format("image illisible : {}", path));
				auto img = std::make_shared<Image>();
				img->w = s.Value().GetWidth();
				img->h = s.Value().GetHeight();
				img->rgba = s.Value().ToRgba8();
				return Ok(ref->Wrap(std::move(img)));
			})
			.Set("Image", Value(cls->Class()))
			.Build();
	});

	vm.RegisterNativeModule("dsp", [](script::Interpreter &) {
		return Table("dsp")
			// dsp.tone(forme, fréquence, durée [, taux, amplitude]) → échantillons.
			.Fn("tone", [](std::string shape, double freq, double seconds, std::optional<double> rate, std::optional<double> amp) {
				audio::Oscillator osc;
				osc.shape = WaveOf(shape);
				osc.frequency = static_cast<float>(freq);
				osc.amplitude = static_cast<float>(amp.value_or(0.5));
				const float sr = static_cast<float>(rate.value_or(44100.0));
				std::vector<float> out(static_cast<size_t>(std::clamp(seconds, 0.0, 600.0) * static_cast<double>(sr)));
				osc.Render(out, sr);
				return ListOf(out);
			})
			.Fn("window", [](Value samples, std::string kind) {
				std::vector<float> s = Samples(samples);
				audio::ApplyWindow(s, WindowOf(kind));
				return ListOf(s);
			})
			// dsp.spectrum(échantillons) → niveaux (dB) de la moitié utile d'une FFT (taille : puissance de 2).
			.Fn("spectrum", [](Value samples) -> Result<Value, std::string> {
				const std::vector<float> s = Samples(samples);
				if (!audio::IsPowerOfTwo(s.size()))
					return Err(std::format("spectrum : taille {} qui n'est pas une puissance de 2", s.size()));
				return Ok(ListOf(audio::MagnitudeDb(audio::Fft(s))));
			})
			.Fn("frequencies", [](double size, double rate) { return ListOf(audio::BinFrequencies(static_cast<size_t>(size), static_cast<float>(rate))); })
			// dsp.filter(échantillons, « lowpass » | « highpass » | « bandpass », coupure [, taux, q]).
			.Fn("filter", [](Value samples, std::string kind, double cutoff, std::optional<double> rate, std::optional<double> q) {
				std::vector<float> s = Samples(samples);
				audio::BiQuad f;
				f.Design(kind == "highpass" ? audio::BiQuadKind::HighPass : kind == "bandpass" ? audio::BiQuadKind::BandPass : audio::BiQuadKind::LowPass,
						 static_cast<float>(rate.value_or(44100.0)), static_cast<float>(cutoff), static_cast<float>(q.value_or(0.7071)));
				f.Process(s);
				return ListOf(s);
			})
			.Fn("rms", [](Value samples) { return static_cast<double>(audio::Rms(Samples(samples))); })
			.Fn("peak", [](Value samples) { return static_cast<double>(audio::Peak(Samples(samples))); })
			.Fn("db", [](double amplitude) { return static_cast<double>(audio::ToDb(static_cast<float>(amplitude))); })
			.Build();
	});

	vm.RegisterNativeModule("noise", [](script::Interpreter &) {
		auto gen = std::make_shared<math::SimplexNoise>(0);
		return Table("noise")
			.Fn("seed", [gen](double s) { *gen = math::SimplexNoise(static_cast<uint64_t>(s)); })
			.Fn("noise2", [gen](double x, double y) { return static_cast<double>(gen->Noise2(static_cast<float>(x), static_cast<float>(y))); })
			.Fn("noise3", [gen](double x, double y, double z) {
				return static_cast<double>(gen->Noise3(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)));
			})
			.Fn("fbm", [gen](double x, double y, std::optional<double> octaves) {
				return static_cast<double>(gen->Fbm2(static_cast<float>(x), static_cast<float>(y), static_cast<int>(octaves.value_or(4))));
			})
			.Fn("ridged", [gen](double x, double y, std::optional<double> octaves) {
				return static_cast<double>(gen->Ridged2(static_cast<float>(x), static_cast<float>(y), static_cast<int>(octaves.value_or(4))));
			})
			.Build();
	});
}

} // namespace stdlib
