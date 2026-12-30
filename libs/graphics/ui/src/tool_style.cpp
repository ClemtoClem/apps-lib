// Style d'atelier, cartes et choix segmentés (tool_style.hpp).
#include "ui/tool_style.hpp"

#include <format>

#include "ui/icons.hpp"

namespace ui {

namespace {

constexpr std::string_view kCss = R"css(
:root {
  font-size: 13px;
  accent-color: @accent@;
  widget-color: @widget@;
  widget-hover-color: @widget-hover@;
  widget-active-color: @widget-active@;
  titlebar-color: @surface@;
}
.muted { color: @dim@; }
.heading { font-size: 13px; font-weight: 700; color: @accent-hover@; }

/* Contrôles denses */
button { padding: 6px 12px; border-radius: 7px; font-weight: 500; }
button.small { padding: 4px 10px; font-size: 12px; border-radius: 6px; }
button.primary { background-color: @accent@; color: @accent-text@; font-weight: 700; }
button.primary:hover { background-color: @accent-hover@; }
button.danger { background-color: @danger@; color: #ffffff; }
button.success { background-color: @success@; color: #ffffff; font-weight: 700; }
lineedit { padding: 3px 7px; border-radius: 6px; }
combobox { padding: 3px 6px; border-radius: 6px; }
spinbox { border-radius: 6px; }
textarea { border-radius: 6px; }
selectable { border-radius: 6px; }
toolbutton { background-color: transparent; border-radius: 7px; }
toolbutton:hover { background-color: rgba(255, 255, 255, 0.09); }
toolbutton:checked { background-color: @selection@; color: #ffffff; }
menubutton {
  background-color: rgba(255, 255, 255, 0.04);
  border: 1px rgba(255, 255, 255, 0.06);
  border-radius: 10px;
  padding: 4px 2px;
}
menubutton:hover { background-color: rgba(255, 255, 255, 0.085); border: 1px @accent-soft@; }

/* Coquille */
.titlebar { background-color: @backdrop@; border-bottom: 1px @border@; }
.titlebar .title { color: #aab3c2; }
.window-control { background-color: transparent; }
.window-control:hover { background-color: rgba(255, 255, 255, 0.09); }
.window-control.close:hover { background-color: @danger@; }
.toolbar { background-color: @surface@; border-bottom: 1px @border@; }
.tool-rail { background-color: @surface@; border-right: 1px @border@; }
.drop-button { border-radius: 6px; }
.drop-button:hover { background-color: rgba(255, 255, 255, 0.08); }
.activities { background-color: @backdrop@; border-right: 1px @border@; }
.activity { border-radius: 9px; color: @dim@; padding: 0px 2px; }
.activity:hover { background-color: rgba(255, 255, 255, 0.06); color: #e8ecf3; }
.activity.selected { background-color: @selection@; color: #ffffff; }
.dock-region { background-color: @surface@; }
.dock-tabs { background-color: @backdrop@; }
.dock-tab { background-color: transparent; border-radius: 7px 7px 0px 0px; color: @dim@; }
.dock-tab:hover { background-color: rgba(255, 255, 255, 0.06); color: #e8ecf3; }
.dock-tab.selected { background-color: @surface@; color: #ffffff; border-top: 2px @accent@; }
.dirty-dot { background-color: @warning@; border-radius: 4px; }
.bar-separator { background-color: rgba(255, 255, 255, 0.14); }
.statusbar { background-color: @backdrop@; border-top: 1px @border@; }
.status-item { border-radius: 5px; }
.status-item:hover { background-color: rgba(255, 255, 255, 0.08); }

/* Inspecteurs et listes */
.card { background-color: rgba(255, 255, 255, 0.030); border: 1px rgba(255, 255, 255, 0.060); border-radius: 9px; }
.card-head { border-radius: 8px; }
.card-head:hover { background-color: rgba(255, 255, 255, 0.045); }
.list-row { border-radius: 6px; }
.list-row:hover { background-color: rgba(255, 255, 255, 0.055); }
.list-row.active { background-color: rgba(255, 255, 255, 0.045); border-left: 2px @accent@; }
.list-row.selected { background-color: @selection@; }
.tile { border-radius: 8px; border: 1px rgba(255, 255, 255, 0.05); background-color: rgba(255, 255, 255, 0.025); }
.tile:hover { background-color: rgba(255, 255, 255, 0.075); }
.tile.selected { background-color: @selection@; border: 1px @accent@; }
.segments { background-color: rgba(0, 0, 0, 0.25); border-radius: 8px; padding: 3px; }
.segment { border-radius: 6px; color: @dim@; }
.segment:hover { background-color: rgba(255, 255, 255, 0.07); color: #ffffff; }
.segment.selected { background-color: @selection@; color: #ffffff; }
.chip { background-color: rgba(255, 255, 255, 0.06); border-radius: 10px; }
.notice { background-color: rgba(255, 255, 255, 0.04); border-left: 3px @accent@; border-radius: 6px; }
.notice.warning { border-left: 3px @warning@; }

/* Palette de commandes */
.scrim { background-color: rgba(0, 0, 0, 0.45); }
.palette { background-color: @surface@; border: 1px @border@; border-radius: 12px; }
)css";

std::string Hex(Color c) { return std::format("#{:02x}{:02x}{:02x}", c.r, c.g, c.b); }
std::string Rgba(Color c, float alpha) { return std::format("rgba({}, {}, {}, {:.2f})", c.r, c.g, c.b, alpha); }

} // namespace

Theme ToolTheme(const ToolPalette &p) {
	Theme t = MidnightTheme();
	t.background = p.backdrop;
	t.panel = sdl3::WithAlpha(p.surface, 245);
	t.panelBorder = p.border;
	t.title = p.surface;
	t.accent = p.accent;
	t.accentHover = p.accentHover;
	t.accentText = sdl3::Rgba(255, 255, 255);
	t.widget = sdl3::Rgba(34, 39, 50);
	t.widgetHover = sdl3::Rgba(46, 52, 66);
	t.widgetActive = sdl3::Rgba(60, 68, 86);
	t.row = sdl3::WithAlpha(p.raised, 170);
	return t;
}

std::string ToolCss(const Theme &t, const ToolPalette &p) {
	std::string out(kCss);
	const std::pair<std::string_view, std::string> vars[] = {
		{"@accent-hover@", Hex(t.accentHover)}, {"@accent-text@", Hex(t.accentText)}, {"@accent-soft@", Rgba(t.accent, 0.55f)}, {"@accent@", Hex(t.accent)},
		{"@widget-hover@", Hex(t.widgetHover)}, {"@widget-active@", Hex(t.widgetActive)}, {"@widget@", Hex(t.widget)}, {"@dim@", Hex(t.textDim)},
		{"@border@", Hex(p.border)}, {"@backdrop@", Hex(p.backdrop)}, {"@surface@", Hex(p.surface)}, {"@selection@", Rgba(p.selection, 0.60f)},
		{"@warning@", Hex(t.warning)}, {"@danger@", Hex(t.danger)}, {"@success@", Hex(sdl3::MixColor(t.success, sdl3::Rgba(0, 0, 0), 0.25f))},
	};
	for (const auto &[name, value] : vars)
		for (size_t at = out.find(name); at != std::string::npos; at = out.find(name, at + value.size()))
			out.replace(at, name.size(), value);
	return out;
}

void ApplyToolStyle(Ui &ui, const ToolPalette &palette) {
	const Theme theme = ToolTheme(palette);
	ui.SetTheme(theme);
	ui.ClearSheets();
	ui.Sheet(StyleSheet::Parse(ToolCss(theme, palette), "tool-style"));
}

WidgetBuilder Card(CardOptions o, WidgetBuilder body) {
	using MI = icons::MaterialIcons;
	WidgetBuilder head = Row().Id(o.id + ".head").Class("card-head").Gap(6.f).Padding(math::Sides{8.f, 0.f, 5.f, 0.f}).MinHeight(30.f).Shrink(0.f).AlignItems(Align::Center);
	if (o.onToggle)
		head.Cursor(sdl3::SystemCursor::POINTER).OnClick(o.onToggle).Child(ImageView(icons::Codepoint(o.open ? MI::EXPAND_MORE : MI::CHEVRON_RIGHT)).Class("muted").Width(16.f).Height(16.f).Shrink(0.f).PassThrough());
	if (o.icon) {
		WidgetBuilder icon = ImageView(o.icon).Width(16.f).Height(16.f).Shrink(0.f).PassThrough();
		if (o.iconColor.a)
			icon.Color(o.iconColor);
		head.Child(std::move(icon));
	}
	WidgetBuilder title = Text(o.title).Bold().FontSize(12.5f).Ellipsis().Grow().MinWidth(0.f).PassThrough();
	if (o.dim)
		title.Class("muted");
	head.Child(std::move(title));
	if (!o.detail.empty())
		head.Child(Text(o.detail).Class("muted").FontSize(11.5f).Shrink(0.f).PassThrough());
	for (WidgetBuilder &action : o.actions)
		head.Child(std::move(action));
	WidgetBuilder card = Column().Id(o.id).Class("card").Shrink(0.f).Child(std::move(head));
	if (o.open)
		card.Child(Column().Gap(6.f).Padding(math::Sides{10.f, 4.f, 10.f, 10.f}).Child(std::move(body)));
	return card;
}

WidgetBuilder Segments(std::string id, std::vector<Segment> items, int selected, std::function<void(int)> onSelect) {
	WidgetBuilder bar = Row().Id(id).Class("segments").Gap(2.f).Shrink(0.f).AlignItems(Align::Center);
	for (size_t i = 0; i < items.size(); ++i) {
		Segment &s = items[i];
		WidgetBuilder cell = Row().Id(std::format("{}.{}", id, i)).Class("segment").Gap(5.f).Grow().MinWidth(0.f).Height(26.f).Padding(math::Sides{6.f, 0.f, 6.f, 0.f})
								 .Justify(Justify::Center).AlignItems(Align::Center).Cursor(sdl3::SystemCursor::POINTER).OnClick([onSelect, i] { onSelect(int(i)); });
		if (int(i) == selected)
			cell.Class("selected");
		if (s.icon)
			cell.Child(ImageView(s.icon).Width(16.f).Height(16.f).Shrink(0.f).PassThrough());
		if (!s.label.empty())
			cell.Child(Text(s.label).FontSize(12.f).Ellipsis().MinWidth(0.f).PassThrough());
		if (!s.tooltip.empty())
			cell.Tooltip(s.tooltip);
		bar.Child(std::move(cell));
	}
	return bar;
}

} // namespace ui
