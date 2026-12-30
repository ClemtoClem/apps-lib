#include "ui/meters.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include "ui/ui.hpp"

namespace ui {

namespace {

[[nodiscard]] float Db(float amplitude) noexcept { return amplitude > 1e-6f ? 20.f * std::log10(amplitude) : -120.f; }

} // namespace

// ── Fader ───────────────────────────────────────────────────────────────────

WidgetBuilder Fader(FaderOptions options) {
	struct Data {
		FaderOptions o;
		sdl3::FRect track{};
		bool drag = false;
		float y = 0.f, value = 0.f;
	};
	const auto s = std::make_shared<Data>(Data{std::move(options), {}, false, 0.f, 0.f});
	return Custom([s](Context &u) {
			   const sdl3::FRect r = u.Remaining();
			   sdl3::Canvas &c = u.Canvas();
			   const Theme &t = u.Style();
			   constexpr float kCap = 22.f;
			   const bool scale = !s->o.ticks.empty();
			   const float cx = scale ? r.Right() - 14.f : r.x + r.w * 0.5f;
			   s->track = {cx - 2.f, r.y + kCap * 0.5f, 4.f, std::max(1.f, r.h - kCap)};
			   const auto y = [&](float v) { return s->track.Bottom() - std::clamp(v, 0.f, 1.f) * s->track.h; };
			   float last = 1e9f;
			   for (const auto &[at, text] : s->o.ticks) {
				   const float ty = y(at);
				   c.Line(cx - 11.f, ty, cx - 5.f, ty, sdl3::WithAlpha(t.textDim, 140));
				   if (std::fabs(ty - last) < 11.f)
					   continue;
				   last = ty;
				   const float w = c.MeasureText(text, 9.f);
				   c.Text(cx - 13.f - w, ty - c.LineHeight(9.f) * 0.5f, text, t.textDim, 9.f);
			   }
			   c.FillRoundRect(s->track, 2.f, t.widgetActive);
			   const float v = s->o.get(), ky = y(v);
			   c.FillRoundRect({s->track.x, ky, s->track.w, s->track.Bottom() - ky}, 2.f, sdl3::WithAlpha(t.accent, 170));
			   const sdl3::FRect cap{cx - 11.f, ky - kCap * 0.5f, 22.f, kCap};
			   c.FillRoundRect({cap.x, cap.y + 2.f, cap.w, cap.h}, 4.f, sdl3::Rgba(0, 0, 0, 90));
			   c.FillRoundRect(cap, 4.f, s->drag ? t.widgetActive : t.widgetHover);
			   c.StrokeRoundRect(cap, 4.f, t.panelBorder);
			   c.Line(cap.x + 3.f, ky, cap.Right() - 3.f, ky, t.accent, 2.f);
		   })
		.CapturePointer()
		.CursorAt([](sdl3::FPoint) { return sdl3::SystemCursor::SIZE_NS; })
		.OnMouseEvent([s](const PointerEvent &e) {
			if (e.kind == PointerEvent::Kind::Press && e.button == sdl3::MouseButton::Left) {
				if (e.clicks == 2) {
					s->o.set(s->o.defaultValue);
					return;
				}
				s->drag = true;
				s->y = e.position.y;
				s->value = s->o.get();
			} else if (e.kind == PointerEvent::Kind::Move && s->drag) {
				s->value = std::clamp(s->value + (s->y - e.position.y) / std::max(1.f, s->track.h) * (e.Shift() ? 0.1f : 1.f), 0.f, 1.f);
				s->y = e.position.y;
				s->o.set(s->value);
			} else if (e.kind == PointerEvent::Kind::Release && e.button == sdl3::MouseButton::Left) {
				s->drag = false;
			}
		});
}

// ── Vumètre ─────────────────────────────────────────────────────────────────

WidgetBuilder LevelMeter(LevelMeterOptions options) {
	const auto o = std::make_shared<LevelMeterOptions>(std::move(options));
	return Custom([o](Context &u) {
			   const sdl3::FRect r = u.Remaining();
			   sdl3::Canvas &c = u.Canvas();
			   const Theme &t = u.Style();
			   const LevelReading level = o->read();
			   constexpr float kFloor = -60.f, kTop = 6.f, kLamp = 5.f;
			   const auto at = [](float db) { return std::clamp((db - kFloor) / (kTop - kFloor), 0.f, 1.f); };
			   const float length = std::max(1.f, (o->horizontal ? r.w : r.h) - kLamp - 1.f), thick = std::max(1.f, ((o->horizontal ? r.h : r.w) - 1.f) * 0.5f);
			   for (int channel = 0; channel < 2; ++channel) {
				   const float offset = float(channel) * (thick + 1.f);
				   const auto part = [&](float a, float b, Color color) { // de `a` à `b` (0…1) le long du vumètre
					   if (b <= a)
						   return;
					   if (o->horizontal)
						   c.FillRect({r.x + a * length, r.y + offset, (b - a) * length, thick}, color);
					   else
						   c.FillRect({r.x + offset, r.Bottom() - b * length, thick, (b - a) * length}, color);
				   };
				   part(0.f, 1.f, t.widget);
				   const float rms = at(Db(channel ? level.rmsRight : level.rmsLeft)), peak = at(Db(channel ? level.peakRight : level.peakLeft));
				   const struct {
					   float from, to;
					   Color color;
				   } zones[] = {{0.f, at(-12.f), t.success}, {at(-12.f), at(-3.f), t.warning}, {at(-3.f), 1.f, t.danger}};
				   for (const auto &z : zones) {
					   part(z.from, std::min(z.to, peak), sdl3::WithAlpha(z.color, 90));
					   part(z.from, std::min(z.to, rms), z.color);
					   if (peak > z.from && peak <= z.to)
						   part(std::max(0.f, peak - 1.5f / length), peak, z.color);
				   }
				   const Color lamp = level.clipped ? t.danger : t.widget;
				   if (o->horizontal)
					   c.FillRect({r.x + length + 1.f, r.y + offset, kLamp, thick}, lamp);
				   else
					   c.FillRect({r.x + offset, r.y, thick, kLamp}, lamp);
			   }
			   const float zero = at(0.f) * length;
			   if (o->horizontal)
				   c.Line(r.x + zero, r.y, r.x + zero, r.Bottom(), sdl3::WithAlpha(t.text, 90));
			   else
				   c.Line(r.x, r.Bottom() - zero, r.Right(), r.Bottom() - zero, sdl3::WithAlpha(t.text, 90));
		   })
		.OnButtonLeft([o] {
			if (o->onResetClip)
				o->onResetClip();
		});
}

// ── Analyse ─────────────────────────────────────────────────────────────────

WidgetBuilder Oscilloscope(std::function<void(std::span<float>)> fill, size_t samples) {
	const auto buffer = std::make_shared<std::vector<float>>(samples * 2);
	return Custom([fill = std::move(fill), buffer](Context &u) {
		fill(*buffer);
		const size_t shown = buffer->size() / 2;
		size_t start = 0;
		for (size_t i = 1; i < shown; ++i)
			if ((*buffer)[i - 1] <= 0.f && (*buffer)[i] > 0.f) {
				start = i;
				break;
			}
		u.Scope(u.Remaining(), std::span<const float>(*buffer).subspan(start, shown));
	});
}

WidgetBuilder SpectrumAnalyzer(std::function<void(std::vector<float> &, std::vector<float> &)> read, float minDb, float maxDb) {
	struct Data {
		std::vector<float> hz, db;
	};
	const auto s = std::make_shared<Data>();
	return Custom([read = std::move(read), s, minDb, maxDb](Context &u) {
		read(s->hz, s->db);
		u.SpectrumView(u.Remaining(), s->hz, s->db, 20.f, 20000.f, minDb, maxDb);
	});
}

WidgetBuilder Gauge(GaugeOptions options) {
	return Custom([o = std::move(options)](Context &u) {
		const sdl3::FRect r = u.Remaining();
		sdl3::Canvas &c = u.Canvas();
		const Theme &t = u.Style();
		const float value = o.read(), span = std::max(o.max - o.min, 1e-9f), at = std::clamp((value - o.min) / span, 0.f, 1.f);
		c.FillRoundRect(r, 3.f, t.widget);
		const sdl3::FRect bar = o.fromRight ? sdl3::FRect{r.x + at * r.w, r.y, (1.f - at) * r.w, r.h} : sdl3::FRect{r.x, r.y, at * r.w, r.h};
		if (bar.w >= 1.f)
			c.FillRoundRect(bar, 3.f, sdl3::WithAlpha(o.fromRight ? t.warning : at > 0.92f ? t.danger : t.accent, 190));
		if (o.text) {
			const std::string text = o.text(value);
			c.Text(r.x + 6.f, r.y + (r.h - c.LineHeight(10.f)) * 0.5f, text, t.text, 10.f);
		}
	});
}

WidgetBuilder PhaseScope(std::function<void(std::span<float>)> read, size_t pairs) {
	return Custom([read = std::move(read), points = std::make_shared<std::vector<float>>(pairs * 2)](Context &u) {
		const sdl3::FRect r = u.Remaining();
		sdl3::Canvas &c = u.Canvas();
		const Theme &t = u.Style();
		read(*points);
		c.FillRoundRect(r, t.radius, t.widget);
		const float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f, radius = std::min(r.w, r.h) * 0.5f - 4.f;
		const sdl3::Color guide = sdl3::WithAlpha(t.panelBorder, 170);
		c.Line(cx, cy - radius, cx, cy + radius, guide); // mono
		c.Line(cx - radius, cy, cx + radius, cy, guide); // opposition
		c.Line(cx - radius * 0.7f, cy - radius * 0.7f, cx + radius * 0.7f, cy + radius * 0.7f, guide);
		c.Line(cx + radius * 0.7f, cy - radius * 0.7f, cx - radius * 0.7f, cy + radius * 0.7f, guide);
		for (size_t i = 0; i + 1 < points->size(); i += 2)
			c.FillRect({cx + (*points)[i] * radius - 1.f, cy - (*points)[i + 1] * radius - 1.f, 2.f, 2.f}, sdl3::WithAlpha(t.accent, 200));
	});
}

WidgetBuilder ResponseCurve(std::function<float(float)> gainDb, float rangeDb) {
	return Custom([gainDb = std::move(gainDb), rangeDb](Context &u) {
		const sdl3::FRect r = u.Remaining();
		sdl3::Canvas &c = u.Canvas();
		const Theme &t = u.Style();
		c.FillRoundRect(r, t.radius, t.widget);
		const float mid = r.y + r.h * 0.5f;
		for (const float hz : {100.f, 1000.f, 10000.f}) {
			const float x = r.x + r.w * std::log10(hz / 20.f) / 3.f;
			c.Line(x, r.y, x, r.Bottom(), sdl3::WithAlpha(t.panelBorder, 150));
		}
		c.Line(r.x, mid, r.Right(), mid, t.panelBorder);
		const size_t n = size_t(std::max(2.f, r.w / 2.f));
		std::vector<float> xy(n * 2);
		for (size_t i = 0; i < n; ++i) {
			const float f = float(i) / float(n - 1), hz = 20.f * std::pow(1000.f, f);
			xy[i * 2] = r.x + f * r.w;
			xy[i * 2 + 1] = std::clamp(mid - gainDb(hz) / rangeDb * r.h * 0.5f, r.y + 1.f, r.Bottom() - 1.f);
			if (i)
				c.Line(xy[i * 2], mid, xy[i * 2], xy[i * 2 + 1], sdl3::WithAlpha(t.accent, 50), 2.f);
		}
		c.Polyline(xy.data(), n, t.accent, 2.f);
	});
}

// ── Forme d'onde ────────────────────────────────────────────────────────────

void PaintWaveform(sdl3::Canvas &c, const sdl3::FRect &r, std::span<const float> low, std::span<const float> high, float from, float to, Color color) {
	const size_t n = std::min(low.size(), high.size());
	const sdl3::FRect clip = c.ClipBounds();
	const float mid = r.y + r.h * 0.5f, half = r.h * 0.5f;
	if (n == 0 || r.w <= 0.f)
		return;
	const float first = std::max(r.x, clip.x), last = std::min(r.Right(), clip.Right()); // seulement ce qui se voit
	for (float x = std::floor(first); x < last; x += 1.f) {
		const auto index = [&](float px) { return double(from) + double(to - from) * double((px - r.x) / r.w); };
		double a = index(x) * double(n), b = index(x + 1.f) * double(n);
		if (a > b)
			std::swap(a, b);
		if (b <= 0.0 || a >= double(n))
			continue;
		const size_t i0 = size_t(std::max(a, 0.0)), i1 = std::clamp<size_t>(size_t(std::ceil(b)), i0 + 1, n);
		float lo = 1.f, hi = -1.f;
		for (size_t i = i0; i < i1; ++i) {
			lo = std::min(lo, low[i]);
			hi = std::max(hi, high[i]);
		}
		const float y0 = mid - std::clamp(hi, -1.f, 1.f) * half, y1 = mid - std::clamp(lo, -1.f, 1.f) * half;
		c.FillRect({x, y0, 1.f, std::max(1.f, y1 - y0)}, color);
	}
}

WidgetBuilder WaveformView(WaveformOptions options) {
	struct Data {
		WaveformOptions o;
		sdl3::FRect area{};
		int drag = 0; ///< 1 : début, 2 : fin
	};
	const auto s = std::make_shared<Data>(Data{std::move(options), {}, 0});
	return Custom([s](Context &u) {
			   const sdl3::FRect r = s->area = u.Remaining();
			   sdl3::Canvas &c = u.Canvas();
			   const Theme &t = u.Style();
			   c.FillRoundRect(r, t.radius, t.widget);
			   const auto [low, high] = s->o.peaks();
			   if (low.empty()) {
				   c.TextCentered(r, c.Ellipsize(s->o.placeholder, r.w - 8.f, 12.f), t.textDim, 12.f);
				   return;
			   }
			   PaintWaveform(c, r, low, high, 0.f, 1.f, t.accent);
			   if (s->o.range) {
				   const auto [a, b] = s->o.range();
				   const float x0 = r.x + a * r.w, x1 = r.x + b * r.w;
				   const Color shade = sdl3::WithAlpha(t.background, 170);
				   c.FillRect({r.x, r.y, x0 - r.x, r.h}, shade);
				   c.FillRect({x1, r.y, r.Right() - x1, r.h}, shade);
				   for (const float x : {x0, x1})
					   c.Line(x, r.y, x, r.Bottom(), t.warning, 2.f);
			   }
			   if (const float p = s->o.playhead ? s->o.playhead() : -1.f; p >= 0.f && p <= 1.f)
				   c.Line(r.x + p * r.w, r.y, r.x + p * r.w, r.Bottom(), t.text);
		   })
		.CapturePointer()
		.CursorAt([s](sdl3::FPoint) { return s->o.range && s->o.onRange ? sdl3::SystemCursor::SIZE_EW : sdl3::SystemCursor::DEFAULT; }) // un appui prend la borne la plus proche
		.OnMouseEvent([s](const PointerEvent &e) {
			if (!s->o.range || !s->o.onRange)
				return;
			const float at = std::clamp((e.position.x - s->area.x) / std::max(1.f, s->area.w), 0.f, 1.f);
			auto [a, b] = s->o.range();
			if (e.kind == PointerEvent::Kind::Press && e.button == sdl3::MouseButton::Left)
				s->drag = std::fabs(at - a) <= std::fabs(at - b) ? 1 : 2;
			else if (e.kind == PointerEvent::Kind::Release)
				s->drag = 0;
			if (s->drag && (e.kind == PointerEvent::Kind::Press || e.kind == PointerEvent::Kind::Move)) {
				(s->drag == 1 ? a : b) = at;
				if (a > b) {
					std::swap(a, b);
					s->drag = 3 - s->drag;
				}
				s->o.onRange(a, b);
			}
		});
}

// ── Clavier ─────────────────────────────────────────────────────────────────

std::string KeyName(int key) {
	constexpr const char *kNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
	return std::format("{}{}", kNames[((key % 12) + 12) % 12], key / 12 - 1);
}

WidgetBuilder PianoKeyboard(PianoKeyboardOptions options) {
	struct Data {
		PianoKeyboardOptions o;
		sdl3::FRect area{};
		int pressed = -1;

		[[nodiscard]] int Whites(int until) const {
			int n = 0;
			for (int k = o.firstKey; k < until; ++k)
				n += IsBlackKey(k) ? 0 : 1;
			return n;
		}
		[[nodiscard]] sdl3::FRect KeyRect(int key) const {
			const float w = area.w / float(std::max(1, Whites(o.lastKey + 1)));
			const float x = area.x + w * float(Whites(key));
			return IsBlackKey(key) ? sdl3::FRect{x - w * 0.3f, area.y, w * 0.6f, area.h * 0.62f} : sdl3::FRect{x, area.y, w, area.h};
		}
		[[nodiscard]] int KeyAt(sdl3::FPoint p) const {
			if (!area.Contains(p.x, p.y))
				return -1;
			for (const bool black : {true, false}) // les noires sont au-dessus
				for (int k = o.firstKey; k <= o.lastKey; ++k)
					if (IsBlackKey(k) == black && KeyRect(k).Contains(p.x, p.y))
						return k;
			return -1;
		}
		void Move(int key, float y) {
			if (key == pressed)
				return;
			if (pressed >= 0 && o.onRelease)
				o.onRelease(pressed);
			pressed = key;
			if (key >= 0 && o.onNote) {
				const sdl3::FRect r = KeyRect(key);
				o.onNote(key, std::clamp(0.35f + 0.65f * (y - r.y) / std::max(1.f, r.h), 0.1f, 1.f));
			}
		}
	};
	const auto s = std::make_shared<Data>(Data{std::move(options), {}, -1});
	return Custom([s](Context &u) {
			   s->area = u.Remaining();
			   sdl3::Canvas &c = u.Canvas();
			   const Theme &t = u.Style();
			   for (const bool black : {false, true})
				   for (int k = s->o.firstKey; k <= s->o.lastKey; ++k) {
					   if (IsBlackKey(k) != black)
						   continue;
					   const sdl3::FRect r = s->KeyRect(k);
					   const bool on = k == s->pressed || (s->o.held && s->o.held(k));
					   const Color base = black ? sdl3::Rgba(28, 30, 36) : sdl3::Rgba(232, 234, 238);
					   c.FillRect({r.x + 0.5f, r.y, r.w - 1.f, r.h - 1.f}, on ? t.accent : base);
					   if (!black && k % 12 == 0 && r.w > 11.f)
						   c.Text(r.x + 2.f, r.Bottom() - 14.f, KeyName(k), sdl3::Rgba(90, 96, 108), std::min(10.f, r.w * 0.6f));
				   }
		   })
		.CapturePointer()
		.CursorAt([](sdl3::FPoint) { return sdl3::SystemCursor::POINTER; })
		.OnMouseEvent([s](const PointerEvent &e) {
			if (e.kind == PointerEvent::Kind::Press && e.button == sdl3::MouseButton::Left)
				s->Move(s->KeyAt(e.position), e.position.y);
			else if (e.kind == PointerEvent::Kind::Move && s->pressed >= 0)
				s->Move(s->KeyAt(e.position), e.position.y);
			else if (e.kind == PointerEvent::Kind::Release && e.button == sdl3::MouseButton::Left)
				s->Move(-1, 0.f);
		});
}

// ── Pas ─────────────────────────────────────────────────────────────────────

WidgetBuilder StepRow(StepRowOptions options) {
	struct Data {
		StepRowOptions o;
		sdl3::FRect area{};
		int hover = -1, last = -1;
		bool drag = false, velocity = false;
		float value = 0.f, startY = 0.f, startValue = 0.f;

		[[nodiscard]] sdl3::FRect Cell(int step) const {
			const int n = std::max(1, o.steps());
			const float w = std::min(area.w / float(n), 44.f);
			return {area.x + w * float(step) + 1.f, area.y + 2.f, w - 2.f, area.h - 4.f};
		}
		[[nodiscard]] int StepAt(float x) const {
			const int n = std::max(1, o.steps());
			const float w = std::min(area.w / float(n), 44.f);
			const int i = int(std::floor((x - area.x) / w));
			return i >= 0 && i < n ? i : -1;
		}
	};
	const auto s = std::make_shared<Data>();
	s->o = std::move(options);
	return Custom([s](Context &u) {
			   s->area = u.Remaining();
			   sdl3::Canvas &c = u.Canvas();
			   const Theme &t = u.Style();
			   const Color on = s->o.color.a ? s->o.color : t.accent;
			   const int playing = s->o.playing ? s->o.playing() : -1;
			   for (int i = 0; i < s->o.steps(); ++i) {
				   const sdl3::FRect r = s->Cell(i);
				   const bool strong = (i / std::max(1, s->o.group)) % 2 == 0;
				   c.FillRoundRect(r, 3.f, strong ? t.widgetActive : t.widget);
				   if (const float v = std::clamp(s->o.get(i), 0.f, 1.f); v > 0.f) {
					   c.FillRoundRect(r, 3.f, sdl3::WithAlpha(on, 90));
					   const float h = std::max(4.f, r.h * v);
					   c.FillRoundRect({r.x, r.Bottom() - h, r.w, h}, 3.f, on);
				   }
				   if (i == playing)
					   c.StrokeRoundRect(r, 3.f, t.text, 2.f);
				   else if (i == s->hover)
					   c.StrokeRoundRect(r, 3.f, sdl3::WithAlpha(t.text, 120));
			   }
		   })
		.CapturePointer()
		.CursorAt([s](sdl3::FPoint p) {
			if (s->drag && s->velocity)
				return sdl3::SystemCursor::SIZE_NS;
			return s->drag || s->StepAt(p.x) >= 0 ? sdl3::SystemCursor::POINTER : sdl3::SystemCursor::DEFAULT;
		})
		.OnMouseLeave([s] { s->hover = -1; })
		.OnMouseEvent([s](const PointerEvent &e) {
			const int step = s->StepAt(e.position.x);
			s->hover = step;
			if (e.kind == PointerEvent::Kind::Press && step >= 0 && (e.button == sdl3::MouseButton::Left || e.button == sdl3::MouseButton::Right)) {
				const float now = s->o.get(step);
				s->drag = true;
				s->velocity = e.button == sdl3::MouseButton::Left && e.Shift() && now > 0.f;
				s->last = step;
				s->startY = e.position.y;
				s->startValue = now;
				s->value = e.button == sdl3::MouseButton::Right || now > 0.f ? 0.f : 0.8f;
				if (!s->velocity)
					s->o.set(step, s->value);
			} else if (e.kind == PointerEvent::Kind::Move && s->drag) {
				if (s->velocity) {
					s->o.set(s->last, std::clamp(s->startValue + (s->startY - e.position.y) / 80.f, 0.05f, 1.f));
				} else if (step >= 0 && step != s->last) {
					s->last = step;
					s->o.set(step, s->value); // le glissé peint le même état
				}
			} else if (e.kind == PointerEvent::Kind::Release && s->drag) {
				s->drag = false;
				if (s->o.onCommit)
					s->o.onCommit();
			} else if (e.kind == PointerEvent::Kind::Wheel && e.Ctrl() && step >= 0 && e.wheelY != 0.f) {
				if (const float now = s->o.get(step); now > 0.f) {
					s->o.set(step, std::clamp(now + e.wheelY * 0.05f, 0.05f, 1.f));
					if (s->o.onCommit)
						s->o.onCommit();
				}
			}
		});
}

} // namespace ui
