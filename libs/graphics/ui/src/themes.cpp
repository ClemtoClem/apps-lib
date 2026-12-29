// Thèmes prêts à l'emploi des applications (voir ui.hpp).
#include "ui/ui.hpp"

namespace ui {

Theme MidnightTheme() {
	Theme theme;
	theme.background = sdl3::Rgba(15, 19, 30);
	theme.panel = sdl3::Rgba(24, 30, 46, 245);
	theme.panelBorder = sdl3::Rgba(48, 58, 84);
	theme.title = sdl3::Rgba(20, 25, 38);
	theme.accent = sdl3::Rgba(74, 144, 255);
	theme.accentHover = sdl3::Rgba(110, 168, 255);
	theme.accentText = sdl3::Rgba(255, 255, 255);
	theme.widget = sdl3::Rgba(36, 44, 66);
	theme.widgetHover = sdl3::Rgba(48, 58, 86);
	theme.widgetActive = sdl3::Rgba(62, 74, 108);
	theme.row = sdl3::Rgba(28, 35, 54, 170);
	return theme;
}

Theme LightTheme() {
	Theme t;
	t.background = sdl3::Rgba(240, 243, 248);
	t.panel = sdl3::Rgba(255, 255, 255, 250);
	t.panelBorder = sdl3::Rgba(207, 215, 227);
	t.title = sdl3::Rgba(226, 232, 241);
	t.text = sdl3::Rgba(31, 38, 51);
	t.textDim = sdl3::Rgba(98, 108, 126);
	t.accent = sdl3::Rgba(47, 111, 208);
	t.accentHover = sdl3::Rgba(61, 127, 224);
	t.accentText = sdl3::Rgba(255, 255, 255);
	t.widget = sdl3::Rgba(228, 233, 241);
	t.widgetHover = sdl3::Rgba(214, 223, 236);
	t.widgetActive = sdl3::Rgba(190, 208, 236);
	t.row = sdl3::Rgba(232, 237, 245, 200);
	t.info = sdl3::Rgba(47, 111, 208);
	return t;
}

Theme ContrastTheme() {
	Theme t;
	t.background = sdl3::Rgba(0, 0, 0);
	t.panel = sdl3::Rgba(0, 0, 0, 255);
	t.panelBorder = sdl3::Rgba(255, 255, 255);
	t.title = sdl3::Rgba(0, 0, 0);
	t.text = sdl3::Rgba(255, 255, 255);
	t.textDim = sdl3::Rgba(220, 220, 220);
	t.accent = sdl3::Rgba(255, 255, 0);
	t.accentHover = sdl3::Rgba(255, 255, 140);
	t.accentText = sdl3::Rgba(0, 0, 0);
	t.widget = sdl3::Rgba(40, 40, 40);
	t.widgetHover = sdl3::Rgba(70, 70, 0);
	t.widgetActive = sdl3::Rgba(110, 110, 0);
	t.row = sdl3::Rgba(25, 25, 25, 255);
	t.info = sdl3::Rgba(255, 255, 0);
	return t;
}

Theme CasualTheme() {
	Theme t;
	t.background = sdl3::Rgba(27, 16, 53);
	t.panel = sdl3::Rgba(42, 27, 74, 245);
	t.panelBorder = sdl3::Rgba(107, 79, 160);
	t.title = sdl3::Rgba(58, 35, 96);
	t.text = sdl3::Rgba(255, 244, 230);
	t.textDim = sdl3::Rgba(185, 168, 214);
	t.accent = sdl3::Rgba(255, 122, 89);
	t.accentHover = sdl3::Rgba(255, 154, 122);
	t.accentText = sdl3::Rgba(255, 255, 255);
	t.widget = sdl3::Rgba(59, 42, 99);
	t.widgetHover = sdl3::Rgba(75, 55, 120);
	t.widgetActive = sdl3::Rgba(93, 69, 146);
	t.row = sdl3::Rgba(51, 35, 84, 170);
	t.danger = sdl3::Rgba(232, 93, 117);
	t.success = sdl3::Rgba(95, 208, 160);
	t.warning = sdl3::Rgba(255, 200, 87);
	t.info = sdl3::Rgba(122, 184, 255);
	t.fontSize = 17.f;
	t.rowHeight = 36.f;
	t.spacing = 8.f;
	t.padding = 16.f;
	t.radius = 18.f;
	return t;
}

} // namespace ui
