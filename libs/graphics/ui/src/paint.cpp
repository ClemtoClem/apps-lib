// Définitions de ui/paint.hpp — dessin commun des widgets (modes immédiat et retenu).
#include "ui/paint.hpp"

#include <algorithm>
#include <vector>

#include "ui/icons.hpp"
#include "ui/layout.hpp"
#include "ui/ui.hpp"

namespace ui::paint {

Palette Palette::FromTheme(const Theme &t) noexcept {
	return {t.text, t.textDim, t.accent, t.accentHover, t.accentText, t.widget, t.widgetHover, t.widgetActive, t.panelBorder, t.background};
}

namespace {
[[nodiscard]] Color Dim(Color c, bool disabled) { return disabled ? sdl3::WithAlpha(c, uint8_t(c.a * 45 / 100)) : c; }
} // namespace

Rect CheckboxBox(const Rect &row) noexcept {
	const float s = std::min(kCheckboxSize, row.h);
	return {row.x, row.y + (row.h - s) * 0.5f, s, s};
}

void Checkbox(sdl3::Canvas &c, const Palette &p, const Rect &box, bool checked, State s) {
	const Color fill = checked ? (s.hovered ? p.accentHover : p.accent) : (s.hovered ? p.widgetHover : p.widget);
	c.FillRoundRect(box, 4.f, Dim(fill, s.disabled));
	c.StrokeRoundRect(box, 4.f, Dim(checked ? p.accent : p.panelBorder, s.disabled));
	if (checked)
		c.Icon(box, icons::Codepoint(icons::MaterialIcons::CHECK), Dim(p.accentText, s.disabled), box.h - 2.f);
}

Rect SwitchTrack(const Rect &area, bool alignRight) noexcept {
	const float h = std::min(kSwitchH, area.h), w = std::min(kSwitchW, area.w);
	return {alignRight ? area.Right() - w : area.x, area.y + (area.h - h) * 0.5f, w, h};
}

void Switch(sdl3::Canvas &c, const Palette &p, const Rect &track, bool on, State s) {
	const float r = track.h * 0.5f;
	const Color fill = on ? (s.hovered ? p.accentHover : p.accent) : (s.hovered ? p.widgetActive : p.widgetHover);
	c.FillRoundRect(track, r, Dim(fill, s.disabled));
	const float knob = r - 3.f;
	c.FillCircle(on ? track.Right() - r : track.x + r, track.y + r, knob, Dim(on ? p.accentText : sdl3::Rgba(214, 220, 230), s.disabled));
}

void Slider(sdl3::Canvas &c, const Palette &p, const Rect &area, float fraction, State s) {
	const SliderTrack course = MakeSliderTrack(area, std::min(kSliderThumbRadius, area.h * 0.5f));
	const float t = std::clamp(fraction, 0.f, 1.f), cy = area.y + area.h * 0.5f;
	const float th = std::min(kSliderTrackH, area.h * 0.5f);
	c.FillRoundRect({course.x0, cy - th * 0.5f, course.width, th}, th * 0.5f, Dim(p.widgetHover, s.disabled));
	if (t > 0.f)
		c.FillRoundRect({course.x0, cy - th * 0.5f, course.width * t, th}, th * 0.5f, Dim(p.accent, s.disabled));
	c.FillCircle(course.Position(t), cy, course.radius - (s.hovered || s.active ? 0.f : 1.f), Dim(sdl3::Rgba(236, 240, 246), s.disabled));
}

void ProgressBar(sdl3::Canvas &c, const Palette &p, const Rect &r, float fraction, std::string_view overlay, float fontSize) {
	const float rad = r.h * 0.5f;
	c.FillRoundRect(r, rad, p.widget);
	const float t = std::clamp(fraction, 0.f, 1.f);
	if (t > 0.f)
		c.FillRoundRect({r.x, r.y, std::max(r.h, r.w * t), r.h}, rad, p.accent);
	if (!overlay.empty())
		c.TextCentered(r, overlay, p.text, fontSize);
}

void Badge(sdl3::Canvas &c, const Rect &r, std::string_view text, Color color, float fontSize) {
	c.FillRoundRect(r, r.h * 0.5f, sdl3::WithAlpha(color, 40));
	c.StrokeRoundRect(r, r.h * 0.5f, sdl3::WithAlpha(color, 200));
	c.TextCentered(r, text, color, fontSize, sdl3::CanvasFont::Bold);
}

void Section(sdl3::Canvas &c, const Palette &p, const Rect &row, char32_t icon, std::string_view title) {
	float x = row.x;
	if (icon && c.Icon({x, row.y, 18.f, row.h}, icon, p.accent, 17.f))
		x += 24.f;
	const float w = c.Text(x, row.y + (row.h - c.LineHeight(13.f, sdl3::CanvasFont::Bold)) * 0.5f, title, p.accent, 13.f, sdl3::CanvasFont::Bold);
	c.FillRect({x + w + 10.f, row.y + row.h * 0.5f, std::max(0.f, row.Right() - x - w - 10.f), 1.f}, p.panelBorder);
}

void Sparkline(sdl3::Canvas &c, const Rect &r, const float *values, size_t count, Color color, float min, float max) {
	c.FillRoundRect(r, 6.f, sdl3::WithAlpha(color, 14));
	if (count < 2 || r.w <= 2.f || r.h <= 2.f)
		return;
	const float span = std::max(1e-6f, max - min), step = (r.w - 2.f) / float(count - 1);
	std::vector<float> line;
	line.reserve(count * 2);
	for (size_t i = 0; i < count; ++i) {
		const float t = std::clamp((values[i] - min) / span, 0.f, 1.f);
		line.insert(line.end(), {r.x + 1.f + step * float(i), r.Bottom() - 2.f - t * (r.h - 4.f)});
	}
	const Color fill = sdl3::WithAlpha(color, 60); // aire : un trapèze (convexe) par segment
	for (size_t i = 0; i + 1 < count; ++i) {
		const float quad[8] = {line[2 * i], line[2 * i + 1], line[2 * i + 2], line[2 * i + 3], line[2 * i + 2], r.Bottom(), line[2 * i], r.Bottom()};
		c.FillPolygon(quad, 4, fill);
	}
	c.Polyline(line.data(), count, color, 1.5f);
}

ScrollbarLayout ScrollbarGeometry(const Rect &bar, bool vertical, float offset, float content, float viewport, bool arrows, float minThumb) noexcept {
	ScrollbarLayout g;
	g.bar = bar;
	const float length = vertical ? bar.h : bar.w, thick = vertical ? bar.w : bar.h;
	const float arrow = arrows ? std::min(thick, length / 3.f) : 0.f;
	const auto along = [&](float pos, float len) { return vertical ? Rect{bar.x, pos, bar.w, len} : Rect{pos, bar.y, len, bar.h}; };
	const float start = (vertical ? bar.y : bar.x) + arrow, trackLen = std::max(0.f, length - 2.f * arrow);
	g.back = along(start - arrow, arrow);
	g.forward = along(start + trackLen, arrow);
	g.track = along(start, trackLen);
	const float maxOffset = std::max(0.f, content - viewport);
	g.enabled = maxOffset > 0.f;
	const float thumbLen = g.enabled ? std::clamp(trackLen * viewport / std::max(content, 1.f), std::min(minThumb, trackLen), trackLen) : trackLen;
	const float t = maxOffset > 0.f ? std::clamp(offset / maxOffset, 0.f, 1.f) : 0.f;
	g.thumb = along(start + (trackLen - thumbLen) * t, thumbLen);
	return g;
}

void Scrollbar(sdl3::Canvas &c, const Palette &p, const ScrollbarLayout &g, bool vertical, float mouseX, float mouseY, int heldArrow, bool thumbActive) {
	const float thick = vertical ? g.bar.w : g.bar.h;
	c.FillRect(g.bar, sdl3::MixColor(p.background, p.widget, 0.4f));
	const auto arrow = [&](const Rect &r, char32_t icon, int dir) {
		if (r.w <= 0.f || r.h <= 0.f)
			return;
		const bool held = heldArrow == dir, over = g.enabled && r.Contains(mouseX, mouseY);
		if (over || held)
			c.FillRect(r, held ? p.widgetActive : p.widgetHover);
		const Color col = !g.enabled ? sdl3::WithAlpha(p.textDim, 80) : (held ? p.accent : (over ? p.text : p.textDim));
		c.Icon(r, icon, col, thick + 8.f);
	};
	arrow(g.back, vertical ? icons::Codepoint(icons::MaterialIcons::ARROW_DROP_UP) : icons::Codepoint(icons::MaterialIcons::ARROW_LEFT), -1);
	arrow(g.forward, vertical ? icons::Codepoint(icons::MaterialIcons::ARROW_DROP_DOWN) : icons::Codepoint(icons::MaterialIcons::ARROW_RIGHT), +1);
	if (!g.enabled)
		return;
	const bool over = g.thumb.Contains(mouseX, mouseY);
	const float inset = std::max(2.f, thick * 0.2f);
	const Rect thumb = vertical ? Rect{g.thumb.x + inset, g.thumb.y + 1.f, g.thumb.w - 2.f * inset, g.thumb.h - 2.f}
								: Rect{g.thumb.x + 1.f, g.thumb.y + inset, g.thumb.w - 2.f, g.thumb.h - 2.f * inset};
	c.FillRoundRect(thumb, (vertical ? thumb.w : thumb.h) * 0.5f,
					thumbActive ? p.accent : sdl3::MixColor(p.widget, p.textDim, over ? 0.75f : 0.4f));
}

} // namespace ui::paint
