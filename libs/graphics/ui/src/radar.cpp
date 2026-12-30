// Définitions de ui/radar.hpp
#include "ui/radar.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "ui/ui.hpp"

namespace ui {

namespace {

constexpr float kGrab = 12.f;	   ///< autour du centre, la branche visée est indécise (px)
constexpr float kLabelSize = 13.f, kValueSize = 11.f;

struct Radar {
	RadarChartOptions o;
	size_t axes = 0;
	sdl3::FPoint center{};
	float radius = 1.f;
	int hover = -1, held = -1;
	bool pressed = false;

	/// Direction d'une branche : la première vers le haut, puis dans le sens horaire.
	[[nodiscard]] sdl3::FPoint Direction(size_t axis) const {
		const float a = 2.f * std::numbers::pi_v<float> * float(axis) / float(axes);
		return {std::sin(a), -std::cos(a)};
	}
	[[nodiscard]] sdl3::FPoint At(size_t axis, float t) const {
		const sdl3::FPoint d = Direction(axis);
		return {center.x + d.x * radius * t, center.y + d.y * radius * t};
	}
	[[nodiscard]] float Fraction(float value) const { return std::clamp((value - o.min) / std::max(1e-6f, o.max - o.min), 0.f, 1.f); }

	/// Branche la plus proche de la direction du pointeur, -1 trop près du centre ou hors du graphique.
	[[nodiscard]] int AxisAt(sdl3::FPoint p) const {
		const float dx = p.x - center.x, dy = p.y - center.y, away = std::hypot(dx, dy);
		if (axes == 0 || away < kGrab || (!pressed && away > radius + 2.f * kGrab))
			return -1;
		size_t best = 0;
		float most = -2.f;
		for (size_t i = 0; i < axes; ++i)
			if (const sdl3::FPoint d = Direction(i); d.x * dx + d.y * dy > most) {
				most = d.x * dx + d.y * dy;
				best = i;
			}
		return int(best);
	}
	void Pull(sdl3::FPoint p) {
		if (held < 0 && (held = AxisAt(p)) < 0)
			return;
		const sdl3::FPoint d = Direction(size_t(held));
		const float t = std::clamp(((p.x - center.x) * d.x + (p.y - center.y) * d.y) / radius, 0.f, 1.f);
		const float step = o.step > 0.f ? o.step : 1e-3f;
		o.onChange(size_t(held), std::clamp(o.min + std::round(t * (o.max - o.min) / step) * step, o.min, o.max));
	}
	void Paint(Context &u);
};

void Radar::Paint(Context &u) {
	const sdl3::FRect r = u.Remaining();
	sdl3::Canvas &c = u.Canvas();
	const Theme &t = u.Style();
	const bool labelled = !o.labels.empty();
	float side = 4.f;
	for (const std::string &l : o.labels)
		side = std::max(side, c.MeasureText(l, kLabelSize, o.font) + 12.f);
	side = std::min(side, r.w * 0.3f);
	const float line = c.LineHeight(kLabelSize) + (o.value ? c.LineHeight(kValueSize) : 0.f), edge = labelled ? line + 10.f : 4.f;
	center = {r.x + r.w * 0.5f, r.y + r.h * 0.5f};
	radius = std::max(6.f, std::min(r.w * 0.5f - side, r.h * 0.5f - edge));
	if (axes < 3)
		return;

	std::vector<float> xy(axes * 2);
	const auto outline = [&](auto &&fraction) {
		for (size_t i = 0; i < axes; ++i) {
			const sdl3::FPoint p = At(i, fraction(i));
			xy[i * 2] = p.x;
			xy[i * 2 + 1] = p.y;
		}
	};
	// Toile.
	for (int ring = o.rings; ring >= 1; --ring) {
		const float f = float(ring) / float(o.rings);
		outline([&](size_t) { return f; });
		if (ring == o.rings)
			c.FillPolygon(xy.data(), axes, sdl3::WithAlpha(t.widget, 110));
		c.StrokePolygon(xy.data(), axes, sdl3::WithAlpha(t.panelBorder, ring == o.rings ? 255 : 150), 1.f);
	}
	const int lit = held >= 0 ? held : hover;
	for (size_t i = 0; i < axes; ++i) {
		const sdl3::FPoint end = At(i, 1.f);
		c.Line(center.x, center.y, end.x, end.y, int(i) == lit ? t.textDim : sdl3::WithAlpha(t.panelBorder, 200), 1.f);
	}
	// Séries : un éventail de triangles, car la figure n'est pas forcément convexe.
	for (size_t s = o.series.size(); s-- > 0;) {
		const RadarSeries &series = o.series[s];
		const Color color = series.color.a == 0 ? t.accent : series.color;
		outline([&](size_t i) { return Fraction(series.get(i)); });
		if (series.filled)
			for (size_t i = 0; i < axes; ++i) {
				const size_t next = (i + 1) % axes;
				c.FillTriangle(center.x, center.y, xy[i * 2], xy[i * 2 + 1], xy[next * 2], xy[next * 2 + 1], sdl3::WithAlpha(color, 60));
			}
		c.StrokePolygon(xy.data(), axes, color, series.filled && labelled ? 2.f : 1.f);
		if (s == 0 && labelled)
			for (size_t i = 0; i < axes; ++i) {
				if (o.onChange && int(i) == lit)
					c.FillCircle(xy[i * 2], xy[i * 2 + 1], 8.f, sdl3::WithAlpha(color, 90));
				c.FillCircle(xy[i * 2], xy[i * 2 + 1], o.onChange ? 4.5f : 2.5f, color);
			}
	}
	// Libellés, à l'extérieur de chaque branche.
	for (size_t i = 0; i < o.labels.size() && i < axes; ++i) {
		const sdl3::FPoint d = Direction(i), p = At(i, 1.f);
		const std::string text = c.Ellipsize(o.labels[i], side - 4.f, kLabelSize, o.font), value = o.value ? o.value(i) : std::string();
		const auto put = [&](const std::string &what, float y, Color color, float size) {
			const float w = c.MeasureText(what, size, o.font);
			c.Text(p.x + d.x * 10.f + (d.x > 0.2f ? 0.f : d.x < -0.2f ? -w : -w * 0.5f), y, what, color, size, o.font);
		};
		const float top = p.y + d.y * 6.f + (d.y < -0.8f ? -line : d.y > 0.8f ? 0.f : -line * 0.5f);
		put(text, top, int(i) == lit ? t.accent : t.text, kLabelSize);
		if (!value.empty())
			put(value, top + c.LineHeight(kLabelSize), t.textDim, kValueSize);
	}
}

} // namespace

WidgetBuilder RadarChart(RadarChartOptions options) {
	const auto s = std::make_shared<Radar>();
	s->o = std::move(options);
	s->axes = s->o.labels.empty() ? s->o.axes : s->o.labels.size();
	s->o.rings = std::max(1, s->o.rings);
	WidgetBuilder made = Custom([s](Context &u) { s->Paint(u); });
	if (!s->o.onChange)
		return made;
	return std::move(made)
		.CapturePointer()
		.CursorAt([s](sdl3::FPoint p) { return s->pressed || s->AxisAt(p) >= 0 ? sdl3::SystemCursor::MOVE : sdl3::SystemCursor::DEFAULT; })
		.OnMouseEvent([s](const PointerEvent &e) {
			using K = PointerEvent::Kind;
			if (e.kind == K::Press && e.button == sdl3::MouseButton::Left) {
				const int axis = s->AxisAt(e.position);
				if (e.clicks == 2 && s->o.onReset && axis >= 0) {
					s->o.onReset(size_t(axis));
					return;
				}
				if (axis < 0 && std::hypot(e.position.x - s->center.x, e.position.y - s->center.y) > kGrab)
					return; // à côté du graphique
				s->pressed = true;
				s->held = axis;
				if (axis >= 0)
					s->Pull(e.position);
			} else if (e.kind == K::Move) {
				if (s->pressed)
					s->Pull(e.position);
				else
					s->hover = s->AxisAt(e.position);
			} else if (e.kind == K::Release && e.button == sdl3::MouseButton::Left) {
				s->pressed = false;
				s->held = -1;
			} else if (e.kind == K::Leave) {
				s->hover = -1;
			}
		});
}

} // namespace ui
