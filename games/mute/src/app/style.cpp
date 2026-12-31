// Définitions de mute/app/style.hpp
#include "mute/app/style.hpp"

#include <algorithm>
#include <format>

#include <ui/i18n.hpp>

namespace mute::style {

namespace {

constexpr std::string_view kCss = R"css(
:root {
  font-family: mono;
  font-size: 14px;
  color: #d6dcd4;
  accent-color: #8fc9ae;
  widget-color: #1f2625;
  widget-hover-color: #2b3432;
  widget-active-color: #374340;
}
.dim { color: #88938d; }
.accent { color: #8fc9ae; }
.amber { color: #e2a84a; }
.rust { color: #d1543c; }
.small { font-size: 12px; }

.plate { background-color: rgba(13, 16, 16, 0.90); border: 1px #3a4240; border-radius: 2px; }
.bar { background-color: rgba(9, 11, 11, 0.94); }
.rule { background-color: #3a4240; }

button { background-color: #1f2625; border: 1px #3a4240; border-radius: 2px; padding: 9px 16px; }
button:hover { background-color: #2b3432; border: 1px #8fc9ae; }
button.primary { background-color: #8fc9ae; border: 1px #8fc9ae; color: #0b1210; }
button.primary:hover { background-color: #b2e0ca; }
button.danger { background-color: transparent; border: 1px #d1543c; color: #e8836e; }
button.danger:hover { background-color: #d1543c; color: #ffffff; }
toolbutton { background-color: transparent; border-radius: 2px; }
toolbutton:hover { background-color: #2b3432; }
lineedit { background-color: #0b0e0e; border: 1px #3a4240; border-radius: 2px; padding: 7px 9px; }
combobox { background-color: #0b0e0e; border: 1px #3a4240; border-radius: 2px; padding: 6px 9px; }
spinbox { background-color: #0b0e0e; border: 1px #3a4240; border-radius: 2px; padding: 7px 4px; }
settingrow { padding: 9px 4px; border-bottom: 1px rgba(58, 66, 64, 0.55); }

/* Entrée du menu principal */
.entry { border-left: 3px transparent; border-radius: 0px; color: #b9c2ba; }
.entry:hover, .entry:focus { border-left: 3px #8fc9ae; background-color: rgba(143, 201, 174, 0.10); color: #ffffff; }
button:focus, toolbutton:focus, toggle:focus, switchbox:focus, combobox:focus, spinbox:focus, lineedit:focus, selectable:focus, menubutton:focus { border-color: #8fc9ae; background-color: #2b3432; }
.segment:focus, .pick:focus, .tile:focus, .control-key:focus { border: 1px #8fc9ae; background-color: rgba(143, 201, 174, 0.16); color: #ffffff; }

/* Listes à choix (lieux, parties, joueurs) */
.pick { border-left: 3px transparent; }
.pick:hover { background-color: rgba(255, 255, 255, 0.05); }
.pick.selected { border-left: 3px #8fc9ae; background-color: rgba(143, 201, 174, 0.13); }

.tile { border: 1px transparent; border-bottom: 2px transparent; border-radius: 2px; background-color: rgba(11, 14, 14, 0.55); color: #88938d; }
.tile:hover { background-color: rgba(255, 255, 255, 0.06); color: #ffffff; }
.tile.selected { border-bottom: 2px #8fc9ae; background-color: rgba(143, 201, 174, 0.13); color: #ffffff; }

.segments { background-color: #0b0e0e; border: 1px #3a4240; border-radius: 2px; padding: 2px; }
.segment { border-radius: 1px; color: #88938d; }
.segment:hover { background-color: rgba(255, 255, 255, 0.07); color: #ffffff; }
.segment.selected { background-color: #2f4a40; color: #ffffff; }
.control-key { border: 1px #3a4240; border-radius: 2px; background-color: #141918; padding: 5px 8px; justify-content: center; }

/* HUD */
.hud { background-color: rgba(9, 11, 11, 0.58); border-radius: 2px; }
.key { background-color: rgba(214, 220, 212, 0.14); border: 1px rgba(214, 220, 212, 0.45); border-radius: 3px; }
.alarm { background-color: rgba(209, 84, 60, 0.86); color: #ffffff; border-radius: 2px; }
)css";

} // namespace

sdl3::Color Gauge(float danger) noexcept {
	const float t = std::clamp(danger, 0.f, 1.f) * 2.f;
	return t < 1.f ? sdl3::MixColor(kAccent, kAmber, t) : sdl3::MixColor(kAmber, kRust, t - 1.f);
}

ui::Theme Theme() {
	ui::Theme t = ui::MidnightTheme();
	t.background = kInk;
	t.panel = kPlate;
	t.panelBorder = kEdge;
	t.title = kPlate;
	t.text = kText;
	t.textDim = kDim;
	t.accent = kAccent;
	t.accentHover = sdl3::MixColor(kAccent, kText, 0.45f);
	t.accentText = kInk;
	t.widget = {31, 38, 37, 255};
	t.widgetHover = {43, 52, 50, 255};
	t.widgetActive = {55, 67, 64, 255};
	t.row = sdl3::WithAlpha(kPlate, 170);
	t.warning = kAmber;
	t.danger = kRust;
	t.success = kAccent;
	return t;
}

std::unique_ptr<ui::Ui> MakeUi(ui::Context &immediate, sdl3::WindowID window) {
	auto made = std::make_unique<ui::Ui>(immediate.Canvas(), immediate.Events());
	immediate.Style() = Theme(); // les widgets dessinés (graphiques, jauges) prennent leurs couleurs là
	made->SetImmediateContext(&immediate);
	made->SetTranslator(&ui::I18n(), true);
	made->SetWindow(window);
	made->SetTheme(Theme());
	made->Sheet(ui::StyleSheet::Parse(std::string(kCss), "mute"));
	return made;
}

std::string Number(uint32_t value) {
	std::string digits = std::to_string(value);
	for (size_t at = digits.size(); at > 3; at -= 3)
		digits.insert(at - 3, "\u00a0");
	return digits;
}

std::string Clock(float seconds) {
	const int s = std::max(0, int(seconds));
	return std::format("{:02}:{:02}", s / 60, s % 60);
}

} // namespace mute::style
