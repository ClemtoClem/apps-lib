#include "ui/timeline.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <utility>

#include "ui/meters.hpp"
#include "ui/ui.hpp"

namespace ui {

namespace {
constexpr float kEdge = 6.f; ///< poignée de redimensionnement (pixels)
using Kind = PointerEvent::Kind;
using sdl3::MouseButton;

[[nodiscard]] sdl3::FRect Between(sdl3::FPoint a, sdl3::FPoint b) noexcept { return {std::min(a.x, b.x), std::min(a.y, b.y), std::fabs(a.x - b.x), std::fabs(a.y - b.y)}; }
[[nodiscard]] bool Overlaps(const sdl3::FRect &a, const sdl3::FRect &b) noexcept { return a.x < b.Right() && b.x < a.Right() && a.y < b.Bottom() && b.y < a.Bottom(); }

void PaintPlayhead(sdl3::Canvas &c, const sdl3::FRect &r, const TimeAxis &axis, const std::function<double()> &playhead, Color color) {
	const double tick = playhead ? playhead() : -1.0;
	const float x = axis.X(tick, r);
	if (tick >= 0.0 && x >= r.x && x <= r.Right())
		c.Line(x, r.y, x, r.Bottom(), color, 1.5f);
}
void PaintBand(sdl3::Canvas &c, sdl3::FPoint a, sdl3::FPoint b, Color color) {
	const sdl3::FRect r = Between(a, b);
	c.FillRect(r, sdl3::WithAlpha(color, 40));
	c.StrokeRect(r, color);
}
} // namespace

// ── Axe ─────────────────────────────────────────────────────────────────────

int64_t TimeAxis::Snap(double tick) const noexcept {
	const int64_t s = Step();
	return std::max<int64_t>(0, int64_t(std::llround(tick / double(s))) * s);
}
int64_t TimeAxis::SnapDown(double tick) const noexcept {
	const int64_t s = Step();
	return std::max<int64_t>(0, int64_t(std::floor(tick / double(s))) * s);
}
std::string TimeAxis::Format(int64_t tick, int barDigits) const {
	const int64_t bar = std::max<int64_t>(TicksPerBar(), 1), beat = std::max<int64_t>(ticksPerBeat, 1);
	return std::format("{:0{}}.{}.{:02}", tick / bar + 1, std::max(barDigits, 1), tick % bar / beat + 1, tick % beat);
}
std::optional<int64_t> TimeAxis::Parse(std::string_view text) const {
	std::array<int64_t, 3> parts = {1, 1, 0};
	size_t count = 0;
	bool separated = true; // un nombre peut commencer ici
	for (size_t i = 0; i < text.size();) {
		if (const char c = text[i]; c == ' ') {
			++i;
			continue;
		} else if (c == '.' || c == ',' || c == ':') {
			if (separated) // rien entre deux séparateurs, ou séparateur en tête
				return std::nullopt;
			separated = true;
			++i;
			continue;
		}
		if ((!separated && text[i - 1] != ' ') || count == parts.size())
			return std::nullopt;
		const auto [end, error] = std::from_chars(text.data() + i, text.data() + text.size(), parts[count]);
		if (error != std::errc{} || parts[count] < (count < 2 ? 1 : 0) || parts[count] > 1'000'000)
			return std::nullopt;
		i = size_t(end - text.data());
		separated = false;
		++count;
	}
	if (count == 0 || separated)
		return std::nullopt;
	return (parts[0] - 1) * TicksPerBar() + (parts[1] - 1) * ticksPerBeat + parts[2];
}
void TimeAxis::Zoom(double factor, float x, const sdl3::FRect &area) noexcept {
	const double anchor = TickAt(x, area);
	scale = std::clamp(scale * factor, minScale, maxScale);
	scroll = std::max(0.0, anchor - double(x - area.x) / scale);
}
void TimeAxis::Pan(float pixels) noexcept { scroll = std::max(0.0, scroll + double(pixels) / scale); }
void TimeAxis::Follow(double tick, float width) noexcept {
	const double x = (tick - scroll) * scale;
	if (x < 0.0 || x > double(width) * 0.95)
		scroll = std::max(0.0, tick - double(width) * 0.05 / scale);
}
void TimeAxis::Fit(float width) noexcept {
	scale = std::clamp(double(width) * 0.96 / double(std::max<int64_t>(length, 1)), minScale, maxScale);
	scroll = 0.0;
}
bool TimeAxis::HandleWheel(const PointerEvent &e, const sdl3::FRect &area) noexcept {
	if (e.kind != Kind::Wheel)
		return false;
	if (e.wheelX != 0.f) {
		Pan(e.wheelX * 48.f);
		return true;
	}
	if (e.Ctrl()) {
		Zoom(std::pow(1.2, double(e.wheelY)), e.position.x, area);
		return true;
	}
	if (e.Shift()) {
		Pan(-e.wheelY * 72.f);
		return true;
	}
	return false;
}

void PaintTimeGrid(sdl3::Canvas &c, const sdl3::FRect &area, const TimeAxis &axis, const Theme &theme) {
	const int64_t bar = std::max<int64_t>(axis.TicksPerBar(), 1);
	const double first = axis.scroll, last = axis.TickAt(area.Right(), area);
	for (int64_t b = int64_t(first) / bar; double(b * bar) < last; ++b) // une mesure sur deux, plus claire
		if (b % 2 == 0) {
			const float x0 = std::max(area.x, axis.X(double(b * bar), area)), x1 = std::min(area.Right(), axis.X(double((b + 1) * bar), area));
			c.FillRect({x0, area.y, std::max(0.f, x1 - x0), area.h}, sdl3::WithAlpha(theme.text, 7));
		}
	const auto lines = [&](int64_t step, int64_t skip, uint8_t alpha) {
		if (step <= 0 || double(step) * axis.scale < 7.0)
			return;
		for (int64_t t = (int64_t(first) / step) * step; double(t) <= last; t += step) {
			const float x = axis.X(double(t), area);
			if (x >= area.x && (skip <= 0 || t % skip != 0))
				c.Line(x, area.y, x, area.Bottom(), sdl3::WithAlpha(theme.textDim, alpha));
		}
	};
	if (axis.snap > 1 && axis.snap < axis.ticksPerBeat)
		lines(axis.snap, axis.ticksPerBeat, 26);
	lines(axis.ticksPerBeat, bar, 52);
	int64_t major = bar;
	while (double(major) * axis.scale < 7.0)
		major *= 4;
	lines(major, 0, 110);
}

WidgetBuilder TimeRuler(TimeAxis &axis, TimeRulerOptions options) {
	struct Data {
		TimeRulerOptions o;
		sdl3::FRect area{};
		enum class Drag : uint8_t { None, Seek, Loop, Edge } drag = Drag::None; ///< `Edge` : marqueur pressé, pas encore tiré
		int64_t from = 0; ///< borne fixe pendant un geste de boucle
		float pressed = 0.f;
		bool changed = false;
	};
	using Drag = Data::Drag;
	const auto s = std::make_shared<Data>();
	s->o = std::move(options);
	/// Marqueur sous l'abscisse `x` : l'autre borne, qui resterait en place, ou rien.
	const auto opposite = [s, &axis](float x) -> std::optional<int64_t> {
		int64_t a = 0, b = 0;
		if (!s->o.loop || !s->o.onLoop)
			return std::nullopt;
		(void)s->o.loop(a, b);
		const float from = std::fabs(axis.X(double(a), s->area) - x), to = std::fabs(axis.X(double(b), s->area) - x);
		if (b <= a || x < s->area.x || std::min(from, to) > kEdge)
			return std::nullopt;
		return from < to ? b : a;
	};
	return Custom([s, &axis](Context &u) {
			   sdl3::FRect r = u.Remaining();
			   sdl3::Canvas &c = u.Canvas();
			   const Theme &t = u.Style();
			   c.FillRect(r, t.title);
			   r.x += s->o.inset;
			   r.w = std::max(1.f, r.w - s->o.inset);
			   s->area = r;
			   c.PushClip(r);
			   int64_t a = 0, b = 0;
			   if (s->o.loop) {
				   const bool on = s->o.loop(a, b);
				   if (b > a) {
					   const float x0 = axis.X(double(a), r), x1 = axis.X(double(b), r);
					   c.FillRect({x0, r.y, x1 - x0, r.h}, sdl3::WithAlpha(on ? t.accent : t.textDim, on ? 90 : 40));
					   c.Line(x0, r.y, x0, r.Bottom(), on ? t.accent : t.textDim, 2.f);
					   c.Line(x1, r.y, x1, r.Bottom(), on ? t.accent : t.textDim, 2.f);
					   if (s->o.onLoop) { // fanions tournés vers l'intérieur : ils se tirent
						   c.FillTriangle(x0, r.y, x0 + 7.f, r.y + 4.f, x0, r.y + 8.f, on ? t.accent : t.textDim);
						   c.FillTriangle(x1, r.y, x1 - 7.f, r.y + 4.f, x1, r.y + 8.f, on ? t.accent : t.textDim);
					   }
				   }
			   }
			   const int64_t bar = std::max<int64_t>(axis.TicksPerBar(), 1);
			   int64_t step = bar;
			   while (double(step) * axis.scale < 34.0)
				   step *= 2;
			   const double last = axis.TickAt(r.Right(), r);
			   if (double(axis.ticksPerBeat) * axis.scale >= 14.0)
				   for (int64_t k = (int64_t(axis.scroll) / axis.ticksPerBeat) * axis.ticksPerBeat; double(k) <= last; k += axis.ticksPerBeat) {
					   const float x = axis.X(double(k), r);
					   c.Line(x, r.Bottom() - 5.f, x, r.Bottom(), t.textDim);
				   }
			   for (int64_t k = (int64_t(axis.scroll) / step) * step; double(k) <= last; k += step) {
				   const float x = axis.X(double(k), r);
				   c.Line(x, r.y + r.h * 0.35f, x, r.Bottom(), t.textDim);
				   c.Text(x + 4.f, r.y + (r.h - c.LineHeight(11.f)) * 0.5f - 1.f, std::to_string(k / bar + 1), t.text, 11.f);
			   }
			   const double tick = s->o.playhead ? s->o.playhead() : -1.0;
			   if (tick >= 0.0) {
				   const float x = axis.X(tick, r);
				   c.FillTriangle(x - 6.f, r.Bottom() - 9.f, x + 6.f, r.Bottom() - 9.f, x, r.Bottom(), t.warning);
			   }
			   c.PopClip();
			   c.Line(r.x - s->o.inset, r.Bottom() - 0.5f, r.Right(), r.Bottom() - 0.5f, t.panelBorder);
		   })
		.Height(24.f)
		.CapturePointer()
		.CursorAt([s, opposite](sdl3::FPoint p) {
			if (s->drag == Drag::Loop || s->drag == Drag::Edge || (s->drag == Drag::None && opposite(p.x)))
				return sdl3::SystemCursor::SIZE_EW;
			return s->drag == Drag::Seek || (p.x >= s->area.x && s->o.onSeek) ? sdl3::SystemCursor::POINTER : sdl3::SystemCursor::DEFAULT;
		})
		.OnMouseEvent([s, &axis, opposite](const PointerEvent &e) {
			if (axis.HandleWheel(e, s->area))
				return;
			const double tick = std::max(0.0, axis.TickAt(e.position.x, s->area));
			int64_t start = 0, end = 0;
			if (s->o.loop)
				(void)s->o.loop(start, end);
			if (e.kind == Kind::Press && s->drag == Drag::None && e.position.x >= s->area.x) {
				if (e.button == MouseButton::Right && s->o.onLoop) {
					s->drag = Drag::Loop;
					// La borne la plus proche suit la souris, l'autre reste en place ; aucune zone : on en trace une.
					s->from = end <= start ? axis.Snap(tick) : std::fabs(tick - double(start)) < std::fabs(tick - double(end)) ? end : start;
				} else if (e.button == MouseButton::Left && e.Shift() && s->o.onLoop) {
					s->drag = Drag::Loop;
					s->from = axis.Snap(tick);
				} else if (const auto fixed = opposite(e.position.x); fixed && e.button == MouseButton::Left) {
					s->drag = Drag::Edge;
					s->from = *fixed;
					s->pressed = e.position.x;
				} else if (e.button == MouseButton::Left) {
					s->drag = Drag::Seek;
				}
			} else if (e.kind == Kind::Move && s->drag == Drag::Edge && std::fabs(e.position.x - s->pressed) >= 3.f) {
				s->drag = Drag::Loop;
			} else if (e.kind == Kind::Release) {
				if (std::exchange(s->drag, Drag::None) == Drag::Edge && s->o.onSeek) // simple clic sur un marqueur : comme ailleurs
					s->o.onSeek(axis.Snap(tick));
				if (std::exchange(s->changed, false) && s->o.onLoopDone)
					s->o.onLoopDone();
			}
			if (s->drag == Drag::Seek && s->o.onSeek) {
				s->o.onSeek(axis.Snap(tick));
			} else if (s->drag == Drag::Loop && (e.kind == Kind::Press || e.kind == Kind::Move)) {
				const int64_t to = axis.Snap(tick), low = std::min(s->from, to), high = std::max(s->from, to);
				if (low < high && (low != start || high != end)) {
					s->changed = true;
					s->o.onLoop(low, high);
				}
			}
		});
}

WidgetBuilder TimeScrollbar(TimeAxis &axis, float inset) {
	struct Data {
		sdl3::FRect area{};
		bool drag = false;
		float x = 0.f;
	};
	const auto s = std::make_shared<Data>();
	const auto extent = [&axis](float width) { return std::max(double(axis.length) + double(axis.TicksPerBar()) * 2.0, axis.scroll + double(width) / axis.scale); };
	return Custom([s, &axis, inset, extent](Context &u) {
			   sdl3::FRect r = u.Remaining();
			   r.x += inset;
			   r.w = std::max(1.f, r.w - inset);
			   s->area = r;
			   const Theme &t = u.Style();
			   u.Canvas().FillRect(r, t.widget);
			   const double total = extent(r.w);
			   const float w = std::clamp(float(double(r.w) / axis.scale / total) * r.w, 24.f, r.w), x = r.x + float(axis.scroll / total) * r.w;
			   u.Canvas().FillRoundRect({std::min(x, r.Right() - w), r.y + 2.f, w, r.h - 4.f}, (r.h - 4.f) * 0.5f, s->drag ? t.accent : t.widgetActive);
		   })
		.Height(12.f)
		.CapturePointer()
		.OnMouseEvent([s, &axis, extent](const PointerEvent &e) {
			if (axis.HandleWheel(e, s->area))
				return;
			if (e.kind == Kind::Press && e.button == MouseButton::Left) {
				s->drag = true;
				s->x = e.position.x;
				const double total = extent(s->area.w), at = double(e.position.x - s->area.x) / double(s->area.w) * total, view = double(s->area.w) / axis.scale;
				if (at < axis.scroll || at > axis.scroll + view) // hors du curseur : il vient sous la souris
					axis.scroll = std::max(0.0, at - view * 0.5);
			} else if (e.kind == Kind::Move && s->drag) {
				axis.scroll = std::max(0.0, axis.scroll + double(e.position.x - s->x) / double(s->area.w) * extent(s->area.w));
				s->x = e.position.x;
			} else if (e.kind == Kind::Release) {
				s->drag = false;
			}
		});
}

// ── Pistes d'extraits ───────────────────────────────────────────────────────

const ClipItem *ClipLanesModel::Find(uint64_t id) const noexcept {
	const auto it = std::ranges::find(clips, id, &ClipItem::id);
	return it == clips.end() ? nullptr : &*it;
}
void ClipLanesModel::SelectAll(bool on) noexcept {
	for (ClipItem &c : clips)
		c.selected = on;
}
std::vector<uint64_t> ClipLanesModel::Selection() const {
	std::vector<uint64_t> out;
	for (const ClipItem &c : clips)
		if (c.selected)
			out.push_back(c.id);
	return out;
}
int ClipLanesModel::LaneAt(sdl3::FPoint p) const noexcept {
	const int lane = int(std::floor((p.y - area.y) / laneHeight));
	return p.x >= area.x && p.x < area.Right() && lane >= 0 && lane < lanes ? lane : -1;
}
int64_t ClipLanesModel::TickAt(sdl3::FPoint p) const noexcept { return axis->SnapDown(axis->TickAt(p.x, area)); }

int ClipLanesModel::Hit(sdl3::FPoint p) const noexcept {
	const int lane = LaneAt(p);
	for (size_t i = clips.size(); i-- > 0;) // le dernier dessiné est au-dessus
		if (clips[i].lane == lane && p.x >= axis->X(double(clips[i].start), area) && p.x < std::max(axis->X(double(clips[i].start + clips[i].length), area), axis->X(double(clips[i].start), area) + 4.f))
			return int(i);
	return -1;
}

bool ClipLanesModel::OnEdge(const ClipItem &c, float x, bool right) const noexcept {
	const float x0 = axis->X(double(c.start), area), x1 = axis->X(double(c.start + c.length), area), edge = std::min(kEdge, (x1 - x0) * 0.25f);
	return right ? x > x1 - edge : x < x0 + edge;
}

sdl3::SystemCursor ClipLanesModel::CursorAt(sdl3::FPoint p) const noexcept {
	using sdl3::SystemCursor;
	switch (drag) {
	case Drag::Move: return SystemCursor::MOVE;
	case Drag::TrimLeft:
	case Drag::TrimRight: return SystemCursor::SIZE_EW;
	case Drag::Band: return SystemCursor::CROSSHAIR;
	case Drag::Erase: return SystemCursor::POINTER;
	case Drag::None: break;
	}
	const int hit = axis ? Hit(p) : -1;
	if (hit < 0)
		return SystemCursor::DEFAULT;
	if (tool == Tool::Split || tool == Tool::Erase)
		return tool == Tool::Split ? SystemCursor::CROSSHAIR : SystemCursor::POINTER;
	const ClipItem &c = clips[size_t(hit)];
	return OnEdge(c, p.x, true) || OnEdge(c, p.x, false) ? SystemCursor::SIZE_EW : SystemCursor::MOVE;
}

void ClipLanesModel::Handle(const PointerEvent &e) {
	if (!axis || axis->HandleWheel(e, area))
		return;
	const double tick = axis->TickAt(e.position.x, area);
	const int lane = std::clamp(int(std::floor((e.position.y - area.y) / laneHeight)), 0, std::max(0, lanes - 1));
	const auto selectionChanged = [&] {
		if (onSelect)
			onSelect();
	};
	if (e.kind == Kind::Press) {
		const int hit = Hit(e.position);
		if (onLane && LaneAt(e.position) >= 0)
			onLane(LaneAt(e.position));
		drag = Drag::None;
		dragMoved = false;
		if (e.button == MouseButton::Right) { // le menu contextuel vise l'extrait cliqué
			if (hit >= 0 && !clips[size_t(hit)].selected) {
				SelectAll(false);
				clips[size_t(hit)].selected = true;
				selectionChanged();
			}
			return;
		}
		if (e.button != MouseButton::Left)
			return;
		if (tool == Tool::Erase) {
			drag = Drag::Erase;
			if (hit >= 0 && onErase)
				onErase(clips[size_t(hit)].id);
			return;
		}
		if (hit < 0) {
			if (e.clicks % 2 == 0 && tool == Tool::Edit && onCreate && LaneAt(e.position) >= 0) {
				onCreate(LaneAt(e.position), axis->SnapDown(tick));
				return;
			}
			if (!e.Shift() && !e.Ctrl())
				SelectAll(false);
			drag = Drag::Band;
			bandFrom = bandTo = e.position;
			selectionChanged();
			return;
		}
		ClipItem &c = clips[size_t(hit)];
		if (tool == Tool::Split) {
			const int64_t at = axis->Snap(tick);
			if (onSplit && at > c.start && at < c.start + c.length)
				onSplit(c.id, at);
			return;
		}
		if (e.clicks % 2 == 0 && onOpen) { // deux doubles-clics rapprochés en font quatre
			onOpen(c.id);
			return;
		}
		if (e.Shift()) {
			c.selected = !c.selected;
			selectionChanged();
			return;
		}
		if (!c.selected) {
			SelectAll(false);
			c.selected = true;
			selectionChanged();
		}
		drag = OnEdge(c, e.position.x, true) ? Drag::TrimRight : OnEdge(c, e.position.x, false) ? Drag::TrimLeft : Drag::Move;
		dragCopies = drag == Drag::Move && e.Ctrl();
		dragId = c.id;
		dragTick = tick;
		dragLane = lane;
		origin = clips;
	} else if (e.kind == Kind::Move) {
		if (drag == Drag::Band) {
			bandTo = e.position;
			const sdl3::FRect band = Between(bandFrom, bandTo);
			for (ClipItem &c : clips)
				c.selected = Overlaps(band, {axis->X(double(c.start), area), area.y + float(c.lane) * laneHeight, float(double(c.length) * axis->scale), laneHeight});
			return;
		}
		if (drag == Drag::Erase) {
			if (const int hit = Hit(e.position); hit >= 0 && onErase)
				onErase(clips[size_t(hit)].id);
			return;
		}
		if (drag == Drag::None)
			return;
		const auto grabbed = std::ranges::find(origin, dragId, &ClipItem::id);
		if (grabbed == origin.end())
			return;
		// L'aimantation porte sur l'extrait saisi ; les autres gardent leur écart avec lui.
		const int64_t edge = drag == Drag::TrimRight ? grabbed->start + grabbed->length : grabbed->start;
		int64_t delta = axis->Snap(double(edge) + tick - dragTick) - edge;
		int rows = lane - dragLane;
		const int64_t minimum = axis->Step();
		for (const ClipItem &c : origin) {
			if (!c.selected)
				continue;
			if (drag == Drag::Move)
				delta = std::max(delta, -c.start);
			else if (drag == Drag::TrimLeft)
				delta = std::clamp(delta, -c.start, std::max<int64_t>(c.length - minimum, 0));
			else
				delta = std::max(delta, std::min<int64_t>(minimum - c.length, 0));
			if (drag != Drag::Move || c.lane + rows < 0 || c.lane + rows >= lanes || (accepts && !accepts(c, c.lane + rows)))
				rows = 0;
		}
		dragMoved = delta != 0 || rows != 0;
		clips = origin;
		const size_t count = clips.size();
		for (size_t i = 0; i < count; ++i) {
			if (!clips[i].selected)
				continue;
			ClipItem c = clips[i];
			if (drag == Drag::Move) {
				c.start += delta;
				c.lane += rows;
			} else if (drag == Drag::TrimLeft) {
				c.start += delta;
				c.length -= delta;
				c.trimmed = delta;
			} else {
				c.length += delta;
			}
			if (dragCopies) {
				clips[i].selected = false;
				clips.push_back(std::move(c));
			} else {
				clips[i] = std::move(c);
			}
		}
	} else if (e.kind == Kind::Release) {
		const Drag done = std::exchange(drag, Drag::None);
		if (done == Drag::Band)
			selectionChanged();
		if ((done == Drag::Move || done == Drag::TrimLeft || done == Drag::TrimRight) && dragMoved) {
			std::vector<ClipItem> changed;
			for (const ClipItem &c : clips)
				if (c.selected)
					changed.push_back(c);
			clips = origin; // l'application applique le changement et rend les nouveaux extraits
			if (onCommit)
				onCommit(changed, dragCopies);
		}
	}
}

void ClipLanesModel::Paint(Context &u) {
	if (!axis)
		return;
	area = u.Remaining();
	sdl3::Canvas &c = u.Canvas();
	const Theme &t = u.Style();
	const sdl3::FRect clip = c.ClipBounds();
	for (int i = 0; i < lanes; ++i) {
		const sdl3::FRect row{area.x, area.y + float(i) * laneHeight, area.w, laneHeight};
		if (row.Bottom() < clip.y || row.y > clip.Bottom())
			continue;
		if (i == activeLane)
			c.FillRect(row, sdl3::WithAlpha(t.accent, 18));
	}
	PaintTimeGrid(c, area, *axis, t);
	for (int i = 1; i <= lanes; ++i)
		c.Line(area.x, area.y + float(i) * laneHeight - 0.5f, area.Right(), area.y + float(i) * laneHeight - 0.5f, t.panelBorder);
	if (int64_t a = 0, b = 0; loop && loop(a, b) && b > a)
		c.FillRect({axis->X(double(a), area), area.y, float(double(b - a) * axis->scale), area.h}, sdl3::WithAlpha(t.accent, 14));
	for (const ClipItem &item : clips) {
		const sdl3::FRect r{axis->X(double(item.start), area), area.y + float(item.lane) * laneHeight + 1.f, std::max(3.f, float(double(item.length) * axis->scale) - 1.f), laneHeight - 3.f};
		if (!Overlaps(r, clip))
			continue;
		const Color base = item.muted ? sdl3::MixColor(item.color, t.widget, 0.7f) : item.color;
		constexpr float kTitle = 15.f;
		c.FillRoundRect(r, 4.f, sdl3::MixColor(base, t.background, 0.62f));
		c.FillRoundRect({r.x, r.y, r.w, kTitle}, 4.f, base);
		c.PushClip(r);
		const float left = std::max(r.x, area.x); // le titre reste lisible quand le début est hors champ
		if (r.Right() - left > 18.f) {
			const float luma = 0.299f * float(base.r) + 0.587f * float(base.g) + 0.114f * float(base.b);
			c.Text(left + 5.f, r.y + (kTitle - c.LineHeight(11.f)) * 0.5f, c.Ellipsize(item.label, r.Right() - left - 8.f, 11.f), luma > 140.f ? sdl3::Rgba(16, 18, 24) : sdl3::Rgba(244, 246, 250), 11.f);
		}
		if (paint) {
			const sdl3::FRect body{r.x, r.y + kTitle, r.w, r.h - kTitle};
			c.PushClip(body);
			paint(c, body, item);
			c.PopClip();
		}
		c.PopClip();
		c.StrokeRoundRect(r, 4.f, item.selected ? t.text : sdl3::WithAlpha(base, 200), item.selected ? 2.f : 1.f);
	}
	if (drag == Drag::Band)
		PaintBand(c, bandFrom, bandTo, t.accent);
	PaintPlayhead(c, area, *axis, playhead, t.warning);
}

WidgetBuilder ClipLanes(ClipLanesModel &model) {
	return Custom([&model](Context &u) { model.Paint(u); })
		.Height(std::max(1.f, float(model.lanes) * model.laneHeight))
		.CapturePointer()
		.CursorAt([&model](sdl3::FPoint p) { return model.CursorAt(p); })
		.OnMouseEvent([&model](const PointerEvent &e) { model.Handle(e); });
}

// ── Grille de notes ─────────────────────────────────────────────────────────

bool NoteGridModel::AnySelected() const noexcept { return std::ranges::any_of(notes, &NoteItem::selected); }
void NoteGridModel::SelectAll(bool on) noexcept {
	for (NoteItem &n : notes)
		n.selected = on;
}
void NoteGridModel::Commit() {
	std::ranges::stable_sort(notes, {}, &NoteItem::start);
	if (onCommit)
		onCommit();
}
void NoteGridModel::EraseSelection() {
	if (std::erase_if(notes, [](const NoteItem &n) { return n.selected; }) > 0)
		Commit();
}
void NoteGridModel::Quantize(int64_t grid_, bool lengths) {
	if (grid_ <= 1 || notes.empty())
		return;
	const bool some = AnySelected();
	const auto round = [&](int64_t v) { return (v + grid_ / 2) / grid_ * grid_; };
	for (NoteItem &n : notes)
		if (n.selected || !some) {
			n.start = round(n.start);
			if (lengths)
				n.length = std::max(grid_, round(n.length));
		}
	Commit();
}
void NoteGridModel::Transpose(int semitones) {
	const bool some = AnySelected();
	for (const NoteItem &n : notes) // tout l'accord ou rien : les intervalles ne s'écrasent pas aux bords
		if ((n.selected || !some) && (n.key + semitones < 0 || n.key + semitones > 127))
			return;
	if (notes.empty())
		return;
	for (NoteItem &n : notes)
		if (n.selected || !some)
			n.key += semitones;
	Commit();
}
void NoteGridModel::Nudge(int64_t ticks) {
	const bool some = AnySelected();
	for (const NoteItem &n : notes)
		if (n.selected || !some)
			ticks = std::max(ticks, -n.start);
	if (ticks == 0 || notes.empty())
		return;
	for (NoteItem &n : notes)
		if (n.selected || !some)
			n.start += ticks;
	Commit();
}
void NoteGridModel::ScaleVelocity(float factor) {
	if (notes.empty())
		return;
	const bool some = AnySelected();
	for (NoteItem &n : notes)
		if (n.selected || !some)
			n.velocity = std::clamp(n.velocity * factor, 0.02f, 1.f);
	Commit();
}
std::vector<NoteItem> NoteGridModel::Selection() const {
	std::vector<NoteItem> out;
	std::ranges::copy_if(notes, std::back_inserter(out), &NoteItem::selected);
	int64_t first = INT64_MAX;
	for (const NoteItem &n : out)
		first = std::min(first, n.start);
	for (NoteItem &n : out)
		n.start -= first;
	return out;
}
void NoteGridModel::Paste(std::span<const NoteItem> items, int64_t at) {
	if (items.empty())
		return;
	SelectAll(false);
	for (NoteItem n : items) {
		n.start += at;
		n.selected = true;
		notes.push_back(n);
	}
	Commit();
}
int64_t NoteGridModel::End() const noexcept {
	int64_t end = 0;
	for (const NoteItem &n : notes)
		end = std::max(end, n.start + n.length);
	return end;
}
int NoteGridModel::KeyAt(float y) const noexcept { return std::clamp(127 - int(std::floor((y - grid.y + scrollY) / keyHeight)), 0, 127); }

int NoteGridModel::Hit(sdl3::FPoint p) const noexcept {
	const int key = KeyAt(p.y);
	for (size_t i = notes.size(); i-- > 0;)
		if (notes[i].key == key && p.x >= axis->X(double(notes[i].start), grid) && p.x < std::max(axis->X(double(notes[i].start + notes[i].length), grid), axis->X(double(notes[i].start), grid) + 4.f))
			return int(i);
	return -1;
}

bool NoteGridModel::OnEnd(const NoteItem &n, float x) const noexcept {
	const float x0 = axis->X(double(n.start), grid), x1 = axis->X(double(n.start + n.length), grid);
	return x > x1 - std::min(kEdge, (x1 - x0) * 0.3f);
}

sdl3::SystemCursor NoteGridModel::CursorAt(sdl3::FPoint p) const noexcept {
	using sdl3::SystemCursor;
	if (!axis || !enabled)
		return SystemCursor::DEFAULT;
	switch (drag) {
	case Drag::Keys:
	case Drag::Erase: return SystemCursor::POINTER;
	case Drag::Velocity: return SystemCursor::SIZE_NS;
	case Drag::Band: return SystemCursor::CROSSHAIR;
	case Drag::Resize: return SystemCursor::SIZE_EW;
	case Drag::Move:
	case Drag::Copy: return SystemCursor::MOVE;
	case Drag::None: break;
	}
	if (keys.Contains(p.x, p.y))
		return SystemCursor::POINTER;
	if (velocity.Contains(p.x, p.y))
		return SystemCursor::SIZE_NS;
	if (!grid.Contains(p.x, p.y))
		return SystemCursor::DEFAULT;
	const int hit = Hit(p);
	if (tool == Tool::Erase)
		return hit >= 0 ? SystemCursor::POINTER : SystemCursor::DEFAULT;
	if (hit < 0)
		return tool == Tool::Select ? SystemCursor::DEFAULT : SystemCursor::CROSSHAIR; // sélection, ou nouvelle note
	return OnEnd(notes[size_t(hit)], p.x) ? SystemCursor::SIZE_EW : SystemCursor::MOVE;
}

void NoteGridModel::Sound(int key, float level) {
	if (sounding == key)
		return;
	if (sounding >= 0 && onPreviewEnd)
		onPreviewEnd(sounding);
	sounding = key;
	if (key >= 0 && onPreview)
		onPreview(key, level);
}

void NoteGridModel::Handle(const PointerEvent &e) {
	if (!axis || !enabled)
		return;
	if (e.kind == Kind::Wheel) {
		if (e.Alt()) {
			const float anchor = (e.position.y - grid.y + scrollY) / keyHeight;
			keyHeight = std::clamp(keyHeight + e.wheelY * 2.f, 8.f, 32.f);
			scrollY = anchor * keyHeight - (e.position.y - grid.y);
		} else if (!axis->HandleWheel(e, grid)) {
			scrollY -= e.wheelY * keyHeight * 3.f;
		}
		return;
	}
	const double tick = axis->TickAt(e.position.x, grid);
	const int key = KeyAt(e.position.y);
	const auto setVelocity = [&] {
		const float v = std::clamp((velocity.Bottom() - e.position.y) / std::max(1.f, velocity.h - 6.f), 0.02f, 1.f);
		const bool some = AnySelected();
		int best = -1;
		float nearest = 9.f;
		for (size_t i = 0; i < notes.size(); ++i)
			if (const float d = std::fabs(axis->X(double(notes[i].start), grid) - e.position.x); d < nearest && (!some || notes[i].selected)) {
				nearest = d;
				best = int(i);
			}
		if (best < 0)
			return;
		for (NoteItem &n : notes) // toutes les notes de l'accord
			if (n.start == notes[size_t(best)].start && (!some || n.selected))
				n.velocity = v;
		dragMoved = true;
	};
	const auto erase = [&] {
		if (const int hit = Hit(e.position); hit >= 0) {
			notes.erase(notes.begin() + hit);
			dragMoved = true;
		}
	};
	if (e.kind == Kind::Press) {
		drag = Drag::None;
		dragMoved = false;
		if (keys.Contains(e.position.x, e.position.y)) {
			if (e.button == MouseButton::Left) {
				drag = Drag::Keys;
				Sound(key, 0.8f);
			}
			return;
		}
		if (velocity.Contains(e.position.x, e.position.y)) {
			if (e.button == MouseButton::Left) {
				drag = Drag::Velocity;
				setVelocity();
			}
			return;
		}
		if (!grid.Contains(e.position.x, e.position.y))
			return;
		if (e.button == MouseButton::Right || (e.button == MouseButton::Left && tool == Tool::Erase)) {
			drag = Drag::Erase;
			erase();
			return;
		}
		if (e.button != MouseButton::Left)
			return;
		int hit = Hit(e.position);
		if (hit < 0) {
			if (tool == Tool::Select || e.Shift()) {
				if (!e.Shift())
					SelectAll(false);
				drag = Drag::Band;
				bandFrom = bandTo = e.position;
				return;
			}
			SelectAll(false);
			notes.push_back({.start = axis->SnapDown(tick), .length = std::max<int64_t>(newLength, 1), .key = key, .selected = true});
			hit = int(notes.size()) - 1;
			drag = Drag::Resize; // tenir et tirer règle la durée
			dragMoved = true;
		} else {
			NoteItem &n = notes[size_t(hit)];
			if (e.Shift()) {
				n.selected = !n.selected;
				return;
			}
			if (!n.selected) {
				SelectAll(false);
				n.selected = true;
			}
			drag = OnEnd(n, e.position.x) ? Drag::Resize : e.Ctrl() ? Drag::Copy : Drag::Move;
		}
		dragNote = size_t(hit);
		dragTick = tick;
		dragKey = key;
		origin = notes;
		Sound(notes[dragNote].key, notes[dragNote].velocity);
	} else if (e.kind == Kind::Move) {
		switch (drag) {
		case Drag::Keys: Sound(key, 0.8f); return;
		case Drag::Velocity: setVelocity(); return;
		case Drag::Erase: erase(); return;
		case Drag::Band: {
			bandTo = e.position;
			const sdl3::FRect band = Between(bandFrom, bandTo);
			for (NoteItem &n : notes)
				n.selected = Overlaps(band, {axis->X(double(n.start), grid), KeyY(n.key), float(double(n.length) * axis->scale), keyHeight});
			return;
		}
		case Drag::Resize: {
			const NoteItem &from = origin[dragNote];
			const int64_t delta = std::max(axis->Snap(double(from.start + from.length) + tick - dragTick), from.start + axis->Step()) - (from.start + from.length);
			if (std::fabs(tick - dragTick) * axis->scale < 3.0) // la main tremble : rien
				return;
			notes = origin;
			for (NoteItem &n : notes)
				if (n.selected)
					n.length = std::max<int64_t>(n.length + delta, std::max<int64_t>(std::min(axis->Step(), n.length), 1));
			newLength = notes[dragNote].length;
			dragMoved = true;
			return;
		}
		case Drag::Move:
		case Drag::Copy: {
			int64_t delta = axis->Snap(double(origin[dragNote].start) + tick - dragTick) - origin[dragNote].start;
			int rows = key - dragKey;
			for (const NoteItem &n : origin)
				if (n.selected) {
					delta = std::max(delta, -n.start);
					rows = std::clamp(rows, -n.key, 127 - n.key);
				}
			notes = origin;
			for (size_t i = 0, count = origin.size(); i < count; ++i) {
				if (!origin[i].selected)
					continue;
				NoteItem moved = origin[i];
				moved.start += delta;
				moved.key += rows;
				if (drag == Drag::Copy) {
					notes[i].selected = false;
					notes.push_back(moved);
				} else {
					notes[i] = moved;
				}
			}
			dragMoved = delta != 0 || rows != 0;
			Sound(origin[dragNote].key + rows, origin[dragNote].velocity);
			return;
		}
		case Drag::None: return;
		}
	} else if (e.kind == Kind::Release) {
		const Drag done = std::exchange(drag, Drag::None);
		Sound(-1, 0.f);
		if (done == Drag::None || done == Drag::Band || done == Drag::Keys)
			return;
		if (!dragMoved) {
			if (done == Drag::Copy)
				notes = origin; // copie posée sur l'original : rien
			else if (done == Drag::Move && dragNote < notes.size())
				newLength = notes[dragNote].length;
			return;
		}
		Commit();
	}
}

void NoteGridModel::Paint(Context &u) {
	if (!axis)
		return;
	const sdl3::FRect r = u.Remaining();
	sdl3::Canvas &c = u.Canvas();
	const Theme &t = u.Style();
	const float band = std::min(velocityHeight, r.h * 0.4f);
	keys = {r.x, r.y, kKeyColumnWidth, r.h - band};
	grid = {r.x + kKeyColumnWidth, r.y, std::max(1.f, r.w - kKeyColumnWidth), r.h - band};
	velocity = {grid.x, grid.Bottom() + 1.f, grid.w, band - 1.f};
	if (!enabled) {
		c.TextCentered(r, placeholder, t.textDim, 14.f);
		return;
	}
	if (scrollY < 0.f && grid.h > 1.f) {
		int low = 127, high = 0;
		for (const NoteItem &n : notes) {
			low = std::min(low, n.key);
			high = std::max(high, n.key);
		}
		const float middle = notes.empty() ? 60.f : float(low + high) * 0.5f;
		scrollY = std::max(0.f, (127.f - middle) * keyHeight - grid.h * 0.5f);
	}
	scrollY = std::clamp(scrollY, 0.f, std::max(0.f, 128.f * keyHeight - grid.h));
	const Color tint = color.a ? color : t.accent;

	c.PushClip(grid);
	const int top = KeyAt(grid.y), bottom = KeyAt(grid.Bottom());
	for (int k = bottom; k <= top; ++k) {
		const float y = KeyY(k);
		if (IsBlackKey(k))
			c.FillRect({grid.x, y, grid.w, keyHeight}, sdl3::Rgba(0, 0, 0, 46));
		c.Line(grid.x, y + keyHeight, grid.Right(), y + keyHeight, sdl3::WithAlpha(t.textDim, k % 12 == 0 ? 80 : 22));
	}
	PaintTimeGrid(c, grid, *axis, t);
	if (clipLength > 0) {
		const float x = std::max(grid.x, axis->X(double(clipLength), grid));
		c.FillRect({x, grid.y, std::max(0.f, grid.Right() - x), grid.h}, sdl3::Rgba(0, 0, 0, 70));
	}
	const auto rect = [&](const NoteItem &n) { return sdl3::FRect{axis->X(double(n.start), grid), KeyY(n.key) + 1.f, std::max(3.f, float(double(n.length) * axis->scale) - 1.f), keyHeight - 1.f}; };
	for (const NoteItem &n : ghosts)
		c.FillRoundRect(rect(n), 2.f, sdl3::WithAlpha(t.textDim, 60));
	for (const NoteItem &n : notes) {
		const sdl3::FRect box = rect(n);
		if (!Overlaps(box, grid))
			continue;
		c.FillRoundRect(box, 2.f, sdl3::MixColor(t.widgetActive, n.selected ? t.warning : tint, 0.35f + 0.65f * n.velocity));
		c.StrokeRoundRect(box, 2.f, n.selected ? t.text : sdl3::WithAlpha(sdl3::Rgba(0, 0, 0), 120));
		if (box.w > 26.f && keyHeight >= 12.f)
			c.Text(box.x + 3.f, box.y + (box.h - c.LineHeight(9.f)) * 0.5f, KeyName(n.key), sdl3::Rgba(12, 14, 18, 210), 9.f);
	}
	if (drag == Drag::Band)
		PaintBand(c, bandFrom, bandTo, t.accent);
	PaintPlayhead(c, grid, *axis, playhead, t.warning);
	c.PopClip();

	c.PushClip(keys);
	for (int k = bottom; k <= top; ++k) {
		const float y = KeyY(k);
		const bool black = IsBlackKey(k), on = k == sounding || (held && held(k));
		c.FillRect({keys.x, y, keys.w, keyHeight - 0.5f}, on ? t.accent : black ? sdl3::Rgba(34, 36, 42) : sdl3::Rgba(226, 229, 234));
		std::string label = keyLabel ? keyLabel(k) : std::string{};
		if (label.empty() && k % 12 == 0)
			label = KeyName(k);
		if (!label.empty() && keyHeight >= 9.f)
			c.Text(keys.x + 4.f, y + (keyHeight - c.LineHeight(9.f)) * 0.5f, c.Ellipsize(label, keys.w - 6.f, 9.f), black ? sdl3::Rgba(220, 224, 230) : sdl3::Rgba(50, 54, 62), 9.f);
	}
	c.PopClip();

	c.FillRect({r.x, velocity.y, r.w, velocity.h}, t.title);
	c.Line(r.x, velocity.y, r.Right(), velocity.y, t.panelBorder);
	c.PushClip(velocity);
	for (const NoteItem &n : notes) {
		const float x = axis->X(double(n.start), grid), h = (velocity.h - 6.f) * n.velocity;
		const Color shade = n.selected ? t.warning : tint;
		c.FillRect({x, velocity.Bottom() - h, 3.f, h}, shade);
		c.FillCircle(x + 1.5f, velocity.Bottom() - h, 3.5f, shade);
	}
	c.PopClip();
}

WidgetBuilder NoteGrid(NoteGridModel &model) {
	return Custom([&model](Context &u) { model.Paint(u); }).CapturePointer().CursorAt([&model](sdl3::FPoint p) { return model.CursorAt(p); }).OnMouseEvent([&model](const PointerEvent &e) { model.Handle(e); });
}

// ── Courbe ──────────────────────────────────────────────────────────────────

math::RepeatZone CurveModel::Motif() const {
	math::RepeatZone zone;
	return loop && loop(zone.from, zone.to) ? zone : math::RepeatZone{};
}
float CurveModel::ValueAt(double tick) const noexcept {
	tick = Motif().Fold(tick);
	if (evaluate)
		return evaluate(tick);
	math::Curve curve;
	for (const CurvePoint &p : points)
		curve.keys.push_back({float(p.tick), p.value, p.kind});
	return curve.ValueAt(float(tick));
}
void CurveModel::SelectAll(bool on) noexcept {
	for (CurvePoint &p : points)
		p.selected = on;
}
namespace {
/// Durée d'un groupe de points, menée à la graduation qui suit le dernier (au temps si la grille est libre).
[[nodiscard]] int64_t SpanFrom(std::span<const CurvePoint> items, const TimeAxis &axis) noexcept {
	const int64_t step = axis.Step() > 1 ? axis.Step() : std::max<int64_t>(axis.ticksPerBeat, 1);
	return (items.back().tick / step + 1) * step;
}
} // namespace

std::vector<CurvePoint> CurveModel::Selection() const {
	std::vector<CurvePoint> out;
	std::ranges::copy_if(points, std::back_inserter(out), &CurvePoint::selected);
	const int64_t first = out.empty() ? 0 : out.front().tick;
	for (CurvePoint &p : out)
		p.tick -= first;
	return out;
}
void CurveModel::Paste(std::span<const CurvePoint> items, int64_t at) {
	if (items.empty())
		return;
	SelectAll(false);
	const int64_t end = at + std::ranges::max(items, {}, &CurvePoint::tick).tick;
	std::erase_if(points, [&](const CurvePoint &p) { return p.tick >= at && p.tick <= end; });
	for (CurvePoint p : items) {
		p.tick += at;
		p.selected = true;
		points.push_back(p);
	}
	std::ranges::stable_sort(points, {}, &CurvePoint::tick);
	if (onCommit)
		onCommit();
}
void CurveModel::DuplicateSelection() {
	const std::vector<CurvePoint> items = Selection();
	if (items.empty() || !axis)
		return;
	const int64_t first = std::ranges::find_if(points, &CurvePoint::selected)->tick;
	Paste(items, first + SpanFrom(items, *axis));
}
std::pair<int64_t, int64_t> CurveModel::SelectionSpan() const {
	const std::vector<CurvePoint> items = Selection();
	if (items.size() < 2 || !axis)
		return {};
	const int64_t first = std::ranges::find_if(points, &CurvePoint::selected)->tick;
	return {first, first + SpanFrom(items, *axis)};
}
bool CurveModel::Place(int index, int64_t tick, float value) {
	if (index < 0 || size_t(index) >= points.size() || tick < 0)
		return false;
	CurvePoint &p = points[size_t(index)];
	if (std::ranges::any_of(points, [&](const CurvePoint &q) { return &q != &p && q.tick == tick; }))
		return false;
	p.tick = tick;
	p.value = std::clamp(value, 0.f, 1.f);
	std::ranges::stable_sort(points, {}, &CurvePoint::tick);
	if (onCommit)
		onCommit();
	return true;
}
void CurveModel::EraseSelection() {
	if (std::erase_if(points, [](const CurvePoint &p) { return p.selected; }) > 0 && onCommit)
		onCommit();
}
void CurveModel::SetKind(math::CurveKeyKind kind) {
	newKind = kind;
	if (points.empty())
		return;
	const bool some = std::ranges::any_of(points, &CurvePoint::selected);
	for (CurvePoint &p : points)
		if (p.selected || !some)
			p.kind = kind;
	if (onCommit)
		onCommit();
}

sdl3::FPoint CurveModel::At(const CurvePoint &p) const noexcept { return {axis->X(double(p.tick), area), area.Bottom() - p.value * area.h}; }

int CurveModel::Hit(sdl3::FPoint p) const noexcept {
	int best = -1;
	float nearest = 9.f;
	for (size_t i = 0; i < points.size(); ++i)
		if (const sdl3::FPoint at = At(points[i]); std::hypot(at.x - p.x, at.y - p.y) < nearest) {
			nearest = std::hypot(at.x - p.x, at.y - p.y);
			best = int(i);
		}
	return best;
}

sdl3::SystemCursor CurveModel::CursorAt(sdl3::FPoint p) const noexcept {
	using sdl3::SystemCursor;
	if (!axis || !enabled)
		return SystemCursor::DEFAULT;
	if (drag >= 0)
		return SystemCursor::MOVE;
	if (banding)
		return SystemCursor::CROSSHAIR;
	if (erasing)
		return SystemCursor::POINTER;
	if (Hit(p) >= 0)
		return SystemCursor::MOVE;
	return p.x >= area.x ? SystemCursor::CROSSHAIR : SystemCursor::DEFAULT; // un clic pose un point
}

void CurveModel::Handle(const PointerEvent &e) {
	if (!axis || !enabled || axis->HandleWheel(e, area))
		return;
	mouse = e.position;
	const float value = std::clamp((area.Bottom() - e.position.y) / std::max(1.f, area.h), 0.f, 1.f);
	const double tick = axis->TickAt(e.position.x, area);
	const auto snapped = [&](double t) { return e.Alt() ? std::max<int64_t>(0, std::llround(t)) : axis->Snap(t); };
	const auto erase = [&] {
		if (const int hit = Hit(e.position); hit >= 0) {
			points.erase(points.begin() + hit);
			moved = true;
		}
	};
	if (e.kind == Kind::Press) {
		drag = -1;
		moved = erasing = banding = sliding = false;
		if (e.button == MouseButton::Right) {
			erasing = true;
			erase();
			return;
		}
		if (e.button != MouseButton::Left)
			return;
		pressed = e.position;
		const int hit = Hit(e.position);
		if (e.Shift()) {
			if (hit >= 0)
				points[size_t(hit)].selected = !points[size_t(hit)].selected;
			banding = hit < 0;
			return;
		}
		if (hit >= 0 && e.clicks % 2 == 0 && onEdit) {
			SelectAll(false);
			points[size_t(hit)].selected = true;
			const sdl3::FPoint at = At(points[size_t(hit)]);
			onEdit(hit, {at.x - 6.f, at.y - 6.f, 12.f, 12.f});
			return;
		}
		drag = hit;
		if (hit < 0) {
			SelectAll(false);
			const int64_t at = snapped(tick);
			std::erase_if(points, [&](const CurvePoint &p) { return p.tick == at; });
			drag = int(std::ranges::lower_bound(points, at, {}, &CurvePoint::tick) - points.begin());
			points.insert(points.begin() + drag, {at, value, newKind, true});
			moved = true;
		} else if (!points[size_t(hit)].selected) {
			SelectAll(false);
			points[size_t(hit)].selected = true;
		}
		origin = points;
	} else if (e.kind == Kind::Move && banding) {
		const sdl3::FRect band = Between(pressed, mouse);
		for (CurvePoint &p : points) {
			const sdl3::FPoint at = At(p);
			p.selected = band.Contains(at.x, at.y);
		}
	} else if (e.kind == Kind::Move && erasing) {
		erase();
	} else if (e.kind == Kind::Move && drag >= 0 && size_t(drag) < origin.size()) {
		// À la verticale près, le point garde sa position : hors de la grille, il n'y saute pas.
		const float across = e.position.x - pressed.x, down = e.position.y - pressed.y;
		sliding = sliding || std::fabs(across) >= 3.f;
		if (!moved && std::hypot(across, down) < 2.f) // la main tremble : rien
			return;
		const CurvePoint &from = origin[size_t(drag)];
		int64_t delta = sliding && !e.Ctrl() ? snapped(double(from.tick) + double(across) / axis->scale) - from.tick : 0; // Ctrl : hauteur seule
		float rise = -down / std::max(1.f, area.h);
		// Les points restent entre leurs voisins : la courbe ne revient jamais en arrière.
		int64_t low = INT64_MIN, high = INT64_MAX;
		for (size_t i = 0; i < origin.size(); ++i) {
			if (!origin[i].selected)
				continue;
			const int64_t at = origin[i].tick;
			if (i == 0)
				low = std::max(low, -at);
			else if (!origin[i - 1].selected)
				low = std::max(low, origin[i - 1].tick + 1 - at);
			if (i + 1 < origin.size() && !origin[i + 1].selected)
				high = std::min(high, origin[i + 1].tick - 1 - at);
			rise = std::clamp(rise, -origin[i].value, 1.f - origin[i].value);
		}
		delta = std::clamp(delta, low, std::max(low, high));
		points = origin;
		for (CurvePoint &p : points)
			if (p.selected) {
				p.tick += delta;
				p.value += rise;
			}
		moved = true;
	} else if (e.kind == Kind::Release) {
		if (drag >= 0 && !moved && size_t(drag) < points.size()) { // simple clic : ce point seul
			SelectAll(false);
			points[size_t(drag)].selected = true;
		}
		drag = -1;
		erasing = banding = false;
		if (std::exchange(moved, false) && onCommit)
			onCommit();
	}
}

void CurveModel::Paint(Context &u) {
	if (!axis)
		return;
	const sdl3::FRect r = u.Remaining();
	sdl3::Canvas &c = u.Canvas();
	const Theme &t = u.Style();
	if (!enabled) {
		c.TextCentered(r, placeholder, t.textDim, 14.f);
		return;
	}
	area = {r.x + kKeyColumnWidth, r.y + 8.f, std::max(1.f, r.w - kKeyColumnWidth), std::max(1.f, r.h - 16.f)};
	const Color tint = color.a ? color : t.accent;
	for (int i = 0; i <= 4; ++i) {
		const float v = float(i) / 4.f, y = area.Bottom() - v * area.h;
		c.Line(area.x, y, area.Right(), y, sdl3::WithAlpha(t.textDim, 50));
		if (format)
			c.Text(r.x + 4.f, std::clamp(y - 6.f, r.y, r.Bottom() - 14.f), c.Ellipsize(format(v), kKeyColumnWidth - 6.f, 10.f), t.textDim, 10.f);
	}
	const sdl3::FRect full{area.x, r.y, area.w, r.h};
	c.PushClip(full);
	PaintTimeGrid(c, full, *axis, t);
	if (clipLength > 0) {
		const float x = std::max(full.x, axis->X(double(clipLength), full));
		c.FillRect({x, full.y, std::max(0.f, full.Right() - x), full.h}, sdl3::Rgba(0, 0, 0, 70));
	}
	const math::RepeatZone motif = Motif();
	const float joint = motif.Active() ? axis->X(double(motif.to), area) : area.Right() + 1.f; // au-delà : les reprises
	if (!points.empty()) {
		std::vector<float> own, again;
		for (float x = area.x; x <= area.Right(); x += 2.f) {
			const float y = area.Bottom() - std::clamp(ValueAt(std::max(0.0, axis->TickAt(x, area))), 0.f, 1.f) * area.h;
			std::vector<float> &xy = x < joint ? own : again;
			xy.push_back(x);
			xy.push_back(y);
			c.FillRect({x, y, 2.f, area.Bottom() - y}, sdl3::WithAlpha(tint, x < joint ? 34 : 14));
		}
		c.Polyline(own.data(), own.size() / 2, tint, 2.f);
		c.Polyline(again.data(), again.size() / 2, sdl3::WithAlpha(tint, 110), 1.5f);
		for (const CurvePoint &p : points) {
			const float x = axis->X(double(p.tick), area), y = area.Bottom() - p.value * area.h;
			const bool heard = !motif.Active() || p.tick <= motif.to;
			c.FillCircle(x, y, 5.5f, sdl3::WithAlpha(p.selected ? t.warning : tint, heard ? 255 : 90));
			c.FillCircle(x, y, 2.5f, t.background);
		}
	}
	if (motif.Active())
		for (const int64_t edge : {motif.from, motif.to})
			if (const float x = axis->X(double(edge), full); x >= full.x)
				c.Line(x, full.y, x, full.Bottom(), sdl3::WithAlpha(t.accent, 170), 1.5f);
	if (const int near = drag >= 0 ? drag : full.Contains(mouse.x, mouse.y) ? Hit(mouse) : -1; near >= 0 && size_t(near) < points.size() && format) {
		const CurvePoint &p = points[size_t(near)];
		const std::string text = std::format("{} · {}", format(p.value), axis->Format(p.tick));
		const float w = c.MeasureText(text, 11.f) + 12.f;
		const sdl3::FRect tip{std::min(axis->X(double(p.tick), area) + 10.f, area.Right() - w), std::clamp(area.Bottom() - p.value * area.h - 24.f, r.y, r.Bottom() - 20.f), w, 18.f};
		c.FillRoundRect(tip, 4.f, t.title);
		c.StrokeRoundRect(tip, 4.f, t.panelBorder);
		c.TextCentered(tip, text, t.text, 11.f);
	}
	PaintPlayhead(c, full, *axis, playhead, t.warning);
	if (banding)
		PaintBand(c, pressed, mouse, t.accent);
	c.PopClip();
}

WidgetBuilder CurveEditor(CurveModel &model) {
	return Custom([&model](Context &u) { model.Paint(u); }).CapturePointer().CursorAt([&model](sdl3::FPoint p) { return model.CursorAt(p); }).OnMouseEvent([&model](const PointerEvent &e) { model.Handle(e); });
}

} // namespace ui
