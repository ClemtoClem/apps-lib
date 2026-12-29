// Définitions de ui_style.hpp — style unique de Voxelia (thème + feuille CSS générée).
#include "voxelia/ui/style.hpp"

#include <format>
#include <string_view>

#include <app/application.hpp>
#include <ui/i18n.hpp>

namespace voxelia::style {

namespace {

constexpr std::string_view kCss = R"css(
:root {
  font-size: 15px;
  accent-color: @accent@;
  widget-color: @widget@;
  widget-hover-color: @widget-hover@;
  widget-active-color: @widget-active@;
  titlebar-color: @title@;
}

/* Textes secondaires */
.muted { color: #8a93a5; }

/* Titres de section (Heading) */
.heading {
  font-size: 14px;
  font-weight: 700;
  color: @accent-hover@;
}

/* Cartes : un groupe de réglages sur un fond légèrement relevé */
.card {
  background-color: rgba(255, 255, 255, 0.035);
  border: 1px rgba(255, 255, 255, 0.06);
  border-radius: 12px;
  padding: 4px;
}

/* Lignes de réglage : titre et description à gauche, contrôle à droite */
.settingrow {
  padding: 10px 12px;
  border-radius: 9px;
}
.settingrow:hover { background-color: rgba(255, 255, 255, 0.045); }

/* Raccourcis clavier (Paramètres › Commandes) */
.keyrow { padding: 8px 12px; }
.key { color: #e8ecf3; font-weight: 600; }

/* Navigation latérale des paramètres */
.nav selectable { border-radius: 9px; padding: 0px 6px; }
selectable { border-radius: 8px; }

/* Page défilante : un peu d'air avant la barre de défilement */
.page { padding: 2px 14px 12px 2px; }

/* Grandes entrées (listes des mondes et des plugins, pause) */
menubutton {
  background-color: rgba(255, 255, 255, 0.04);
  border: 1px rgba(255, 255, 255, 0.06);
  border-radius: 11px;
  padding: 4px 2px;
}
menubutton:hover { background-color: rgba(255, 255, 255, 0.085); border: 1px @accent-soft@; }

/* Champs */
lineedit { padding: 6px 10px; border-radius: 8px; }
combobox { padding: 6px 8px; border-radius: 8px; }
spinbox { border-radius: 8px; }

/* Boutons */
button {
  padding: 9px 18px;
  border-radius: 9px;
  font-weight: 500;
}

/* Action principale */
button.primary { background-color: @accent@; color: @accent-text@; font-weight: 700; }
button.primary:hover { background-color: @accent-hover@; }
button.danger { background-color: @danger@; color: #ffffff; }
button.danger:hover { background-color: @danger-hover@; }

/* Pied de formulaire */
.footer { padding: 4px 0px 0px 0px; }

/* Tuiles de statistiques (Studio : plugins, performances) */
.stat-tile {
  background-color: rgba(255, 255, 255, 0.04);
  border: 1px rgba(255, 255, 255, 0.06);
  border-radius: 10px;
  padding: 8px 12px;
  min-width: 110px;
}

/* Sous-carte (un joint dans l'inspecteur) */
.subcard {
  background-color: rgba(0, 0, 0, 0.18);
  border: 1px rgba(255, 255, 255, 0.05);
  border-radius: 9px;
}

/* État vide d'un panneau */
.empty-state { color: #aab3c2; }

/* Petits boutons (fichiers d'un plugin) */
button.small { padding: 4px 10px; font-size: 12px; border-radius: 7px; }

/* Tableaux (World Outliner) */
tableview { border-radius: 8px; }

/* ── Menu principal ── */
.menu-side {
  background-color: @backdrop-glass@;
  border: 1px @border@;
  padding: 56px 44px 24px 44px;
}
.menu-title { font-size: 56px; font-weight: 700; color: @brand@; }
.menu-subtitle { font-size: 15px; color: #c4cedc; }
.menu-card {
  background-color: @surface-glass@;
  border: 1px @border@;
  border-radius: 12px;
  padding: 12px 14px;
}
menubutton.primary { background-color: @accent@; border: 1px @accent-soft@; color: @accent-text@; }
menubutton.primary:hover { background-color: @accent-hover@; }

/* Sélecteur de skin : vignettes */
.skin-cell {
  background-color: rgba(28, 32, 41, 0.92);
  border: 1px rgba(54, 60, 74, 1);
  border-radius: 8px;
  padding: 6px 5px;
}
.skin-cell:hover { background-color: rgba(40, 46, 58, 0.95); border: 1px rgba(86, 96, 118, 1); }
.skin-cell.selected { background-color: @selection@; border: 2px @accent@; }

/* Console du jeu et barre d'état */
.console { background-color: @backdrop-glass@; border: 1px @border@; border-radius: 12px; }
.statusbar { background-color: @backdrop@; padding: 0px 10px; }

/* Onglets (TabBar) */
tabbar { gap: 4px; }

/* Panneau des paramètres */
.settings-panel { padding: 4px 6px; }

/* ── Fenêtre des serveurs (src/servers/window.cpp) ── */
.srv-side { background-color: rgba(20, 23, 31, 1); border: 1px rgba(52, 58, 72, 1); border-radius: 12px; }
.srv-main { background-color: rgba(23, 27, 36, 1); border: 1px rgba(52, 58, 72, 1); border-radius: 12px; }
.srv-header { background-color: rgba(30, 35, 45, 1); border: 1px rgba(64, 72, 90, 1); border-radius: 12px; }
.srv-card { background-color: rgba(30, 35, 45, 1); border: 1px rgba(64, 72, 90, 1); border-radius: 10px; padding: 2px 4px; }
.srv-card:hover { background-color: rgba(38, 44, 57, 1); border: 1px rgba(74, 144, 255, 0.6); }
.srv-card.selected { background-color: rgba(38, 92, 170, 0.45); border: 1px rgba(74, 144, 255, 1); }
.srv-stat { background-color: rgba(30, 35, 45, 1); border: 1px rgba(64, 72, 90, 1); border-radius: 10px; padding: 8px 12px; }
.srv-console { background-color: rgba(11, 13, 18, 1); border: 1px rgba(52, 58, 72, 1); border-radius: 10px; }

/* ── Studio : coquille (src/studio/shell.cpp) ── */
.titlebar { background-color: @backdrop@; border-bottom: 1px @border@; }
.titlebar .title { color: #aab3c2; }
.toolbar { background-color: @surface@; border-bottom: 1px @border@; }
.window-control { background-color: transparent; }
.window-control:hover { background-color: rgba(255, 255, 255, 0.09); }
.window-control.close:hover { background-color: @danger@; }
.activities { background-color: @backdrop@; border-right: 1px @border@; }
.activity { border-radius: 9px; color: #8a93a5; }
.activity:hover { background-color: rgba(255, 255, 255, 0.06); color: #e8ecf3; }
.activity.selected { background-color: @selection@; color: #ffffff; }
.dock-region { background-color: transparent; }
.dock-tabs { background-color: @backdrop@; }
.dock-tab { background-color: transparent; border-radius: 7px 7px 0px 0px; color: #8a93a5; }
.dock-tab:hover { background-color: rgba(255, 255, 255, 0.06); color: #e8ecf3; }
.dock-tab.selected { background-color: @surface@; color: #ffffff; border-top: 2px @accent@; }
.dirty-dot { background-color: @warning@; border-radius: 4px; }
.studio-status { background-color: @backdrop@; border-top: 1px @border@; }
.status-item { border-radius: 5px; }
.status-item:hover { background-color: rgba(255, 255, 255, 0.08); }
.scrim { background-color: rgba(0, 0, 0, 0.45); }
.palette { background-color: @surface@; border: 1px @border@; border-radius: 12px; }

/* Formulaires des panneaux (ui::Form) */
.form { background-color: @surface@; }
.form-bar { background-color: @raised@; border-bottom: 1px @border@; }
.form-side { background-color: @surface@; border-left: 1px @border@; border-right: 1px @border@; }
.form-section { border-radius: 8px; }
.form-group { border-left: 1px rgba(255, 255, 255, 0.12); }
.form-item { border-radius: 6px; }
.form-item:hover { background-color: rgba(255, 255, 255, 0.06); }
.form-item.selected { background-color: @selection@; }
.bar-separator { background-color: rgba(255, 255, 255, 0.14); }
.picker { background-color: @backdrop@; border: 1px @border@; border-radius: 8px; padding: 3px; }

/* Onglets de fichiers */
.file-tabs { background-color: @backdrop@; }
.file-tab { color: #8a93a5; background-color: transparent; }
.file-tab:hover { background-color: rgba(255, 255, 255, 0.05); }
.file-tab.selected { background-color: @raised@; color: #ffffff; border-top: 2px @accent@; }

/* ── Studio d'avatar (src/avatar/studio_panels.cpp) ── */
.avatar-studio { background-color: @backdrop@; }
.avatar-topbar { background-color: @surface@; border-bottom: 1px @border@; }
.avatar-topbar lineedit { padding: 4px 9px; border-radius: 8px; }
.avatar-rail { background-color: rgba(13, 16, 23, 0.9); border-right: 1px @border@; }
.avatar-rail-item { border-radius: 10px; padding: 0px 6px; color: #8a93a5; }
.avatar-rail-item:hover { background-color: rgba(255, 255, 255, 0.06); color: #ffffff; }
.avatar-rail-item.selected { background-color: @selection@; color: #ffffff; }
.avatar-tabs { background-color: rgba(0, 0, 0, 0.22); border-radius: 9px; padding: 3px; }
.avatar-tab { background-color: transparent; border: none; color: #8a93a5; padding: 5px 4px; border-radius: 7px; font-size: 12px; }
.avatar-tab:hover { background-color: rgba(255, 255, 255, 0.07); color: #ffffff; }
.avatar-tab.selected { background-color: @accent@; color: @accent-text@; font-weight: 700; }
.avatar-chip { background-color: rgba(255, 255, 255, 0.05); border: 1px rgba(255, 255, 255, 0.08); border-radius: 12px; padding: 3px 10px; font-size: 12px; }
.avatar-viewbar button.avatar-chip { padding: 3px 8px; }
button.avatar-pad { font-size: 12px; padding: 7px 4px; }
.avatar-chip:hover { background-color: rgba(255, 255, 255, 0.11); }
.avatar-chip.selected { background-color: @selection@; border: 1px @accent@; color: #ffffff; }
.avatar-center { background-color: rgba(18, 22, 31, 0.92); }
.avatar-viewbar { background-color: @surface-glass@; border: 1px @border@; border-radius: 12px; }
.avatar-inspector { background-color: rgba(16, 19, 27, 0.96); border-left: 1px @border@; }
.avatar-panel { background-color: rgba(255, 255, 255, 0.032); border: 1px rgba(255, 255, 255, 0.055); border-radius: 10px; padding: 7px; }
.avatar-panel:hover { background-color: rgba(255, 255, 255, 0.05); }
.avatar-panel.selected { background-color: @selection@; border: 1px @accent-soft@; }
.avatar-thumb { background-color: rgba(28, 32, 42, 0.9); border: 1px rgba(58, 66, 82, 1); border-radius: 8px; }
.avatar-thumb:hover { background-color: rgba(42, 49, 64, 0.96); border-color: @accent-soft@; }
.avatar-thumb.selected { background-color: @selection@; border: 1px @accent@; }
button.selected { background-color: @accent@; color: @accent-text@; font-weight: 700; }
button.selected:hover { background-color: @accent-hover@; }
.avatar-inspector button { font-size: 12.5px; padding: 6px 9px; }
.avatar-inspector button.avatar-chip { font-size: 12px; padding: 3px 9px; }
.avatar-inspector button.avatar-tab { font-size: 12px; padding: 5px 4px; }
.avatar-inspector slider { min-height: 22px; }
.avatar-inspector combobox { padding: 4px 7px; }
.avatar-inspector lineedit { padding: 5px 8px; }
.avatar-inspector checkbox { font-size: 12px; }
)css";

[[nodiscard]] std::string Hex(sdl3::Color c) { return std::format("#{:02x}{:02x}{:02x}", c.r, c.g, c.b); }
[[nodiscard]] std::string Rgba(sdl3::Color c, float alpha) { return std::format("rgba({}, {}, {}, {:.2f})", c.r, c.g, c.b, alpha); }

} // namespace

ui::Theme Theme() {
	ui::Theme t = app::MidnightTheme(); // tailles et textes ; surfaces et accent : palette du menu
	t.background = kBackdrop;
	t.panel = sdl3::WithAlpha(kSurface, 245);
	t.panelBorder = kBorder;
	t.title = kSurface;
	t.accent = kAccent;
	t.accentHover = kAccentHover;
	t.accentText = sdl3::Rgba(255, 255, 255);
	t.widget = sdl3::Rgba(34, 39, 50);
	t.widgetHover = sdl3::Rgba(46, 52, 66);
	t.widgetActive = sdl3::Rgba(60, 68, 86);
	t.row = sdl3::WithAlpha(kSurfaceRaised, 170);
	return t;
}

std::string Css(const ui::Theme &t) {
	std::string out(kCss);
	const std::pair<std::string_view, std::string> vars[] = {
		{"@accent-hover@", Hex(t.accentHover)},
		{"@accent-text@", Hex(t.accentText)},
		{"@accent-soft@", Rgba(t.accent, 0.55f)},
		{"@accent@", Hex(t.accent)},
		{"@widget-hover@", Hex(t.widgetHover)},
		{"@widget-active@", Hex(t.widgetActive)},
		{"@widget@", Hex(t.widget)},
		{"@title@", Hex(t.title)},
		{"@border@", Hex(t.panelBorder)},
		{"@backdrop-glass@", Rgba(t.background, 0.86f)},
		{"@backdrop@", Hex(t.background)},
		{"@surface@", Hex(kSurface)},
		{"@raised@", Hex(kSurfaceRaised)},
		{"@warning@", Hex(t.warning)},
		{"@surface-glass@", Rgba(kSurface, 0.88f)},
		{"@selection@", Rgba(kSelection, 0.55f)},
		{"@brand@", Hex(kBrand)},
		{"@danger-hover@", Hex(sdl3::MixColor(t.danger, sdl3::Rgba(255, 255, 255), 0.12f))},
		{"@danger@", Hex(t.danger)},
	};
	for (const auto &[name, value] : vars)
		for (size_t at = out.find(name); at != std::string::npos; at = out.find(name, at + value.size()))
			out.replace(at, name.size(), value);
	return out;
}

void Apply(ui::Ui &ui, const ui::Theme &theme) {
	ui.SetTheme(theme);
	ui.ClearSheets();
	ui.Sheet(ui::StyleSheet::Parse(Css(theme), "voxelia-ui"));
}

std::unique_ptr<ui::Ui> MakeUi(ui::Context &immediate, sdl3::WindowID window) {
	auto made = std::make_unique<ui::Ui>(immediate.Canvas(), immediate.Events());
	made->SetImmediateContext(&immediate);
	made->SetTranslator(&ui::I18n());
	made->SetWindow(window);
	Apply(*made, immediate.Style());
	return made;
}

std::unique_ptr<ui::Ui> MakeToolUi(ui::Context &immediate, sdl3::WindowID window) {
	auto made = MakeUi(immediate, window);
	made->Sheet(ui::StyleSheet::Parse(R"css(
:root { font-size: 13px; }
lineedit { padding: 3px 7px; border-radius: 6px; }
combobox { padding: 3px 6px; border-radius: 6px; }
spinbox { border-radius: 6px; }
textarea { border-radius: 6px; }
button { padding: 6px 12px; border-radius: 7px; }
.activity { padding: 0px 2px; }
)css", "voxelia-tools"));
	return made;
}

} // namespace voxelia::style
