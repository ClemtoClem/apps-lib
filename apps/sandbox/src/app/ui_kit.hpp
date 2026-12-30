#pragma once
// Petites compositions communes aux panneaux : lignes de réglage liées au document, boutons, couleurs.
#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <string>

#include <i18n/i18n.hpp>

#include "sandbox/app/sandbox_app.hpp"

namespace sandbox {

using MI = ui::icons::MaterialIcons;
[[nodiscard]] constexpr char32_t Ico(MI icon) noexcept { return ui::icons::Codepoint(icon); }

[[nodiscard]] inline sdl3::Color ToGfx(const modeling::Color &c) {
	const auto byte = [](float v) { return uint8_t(std::lround(std::clamp(v, 0.f, 1.f) * 255.f)); };
	return sdl3::Rgba(byte(c.r), byte(c.g), byte(c.b));
}
[[nodiscard]] inline modeling::Color ToModel(sdl3::Color c, float alpha = 1.f) { return {float(c.r) / 255.f, float(c.g) / 255.f, float(c.b) / 255.f, alpha}; }

/// Texte affiché d'une clé, d'un message `i18n::Msg` ou d'un texte déjà en clair.
[[nodiscard]] inline std::string Shown(std::string_view text) { return i18n::Localize(ui::Tr(text)); }

inline constexpr float kControlWidth = 158.f;
inline constexpr sdl3::Color kAxisInk[3] = {{226, 72, 72, 255}, {76, 140, 236, 255}, {86, 196, 92, 255}}; ///< X, Y (hauteur), Z

[[nodiscard]] inline ui::WidgetBuilder Hint(std::string_view text) { return ui::Label(text).Class("muted").FontSize(12.f).WordWrap(); }
[[nodiscard]] inline ui::WidgetBuilder BarLine() { return ui::Box().Class("bar-separator").Width(1.f).Height(18.f).Shrink(0.f).Margin(math::Sides{5.f, 0.f, 5.f, 0.f}); }
/// Bouton d'icône discret (en-tête de carte, ligne de liste).
[[nodiscard]] inline ui::WidgetBuilder MiniButton(MI icon, std::string_view tip, std::function<void()> run) {
	return ui::ToolButton(Ico(icon)).Width(24.f).Height(24.f).Shrink(0.f).Tooltip(tip).OnClick(std::move(run));
}
[[nodiscard]] inline ui::WidgetBuilder SmallButton(std::string_view label, std::function<void()> run) { return ui::Button(label).Class("small").OnClick(std::move(run)); }

/// Choix d'un menu contextuel ; `key` : clé ou texte.
[[nodiscard]] inline ui::MenuItem Action(std::string_view key, std::function<void()> run, bool enabled = true) {
	ui::MenuItem m;
	m.label = Shown(key);
	m.action = std::move(run);
	m.enabled = enabled;
	return m;
}
[[nodiscard]] inline ui::MenuItem Separation() {
	ui::MenuItem m;
	m.separator = true;
	return m;
}
/// Ligne de liste : icône, texte ; on y ajoute des boutons.
[[nodiscard]] inline ui::WidgetBuilder ListRow(char32_t icon, std::string_view text, sdl3::Color ink = {0, 0, 0, 0}) {
	ui::WidgetBuilder image = ui::ImageView(icon).Width(16.f).Height(16.f).Shrink(0.f).PassThrough();
	if (ink.a)
		image.Color(ink);
	else
		image.Class("muted");
	return ui::Row().Class("list-row").Height(28.f).Shrink(0.f).Gap(7.f).Padding(math::Sides{8.f, 0.f, 4.f, 0.f}).AlignItems(ui::Align::Center).Cursor(sdl3::SystemCursor::POINTER).Children({std::move(image), ui::Text(text).FontSize(12.5f).Ellipsis().Grow().MinWidth(0.f).PassThrough()});
}
/// Zone qui défile de haut en bas ; en largeur, le contenu se plie à la place offerte.
[[nodiscard]] inline ui::WidgetBuilder Scrolling(std::string id) { return ui::Scroll().Id(std::move(id)).Grow().MinHeight(0.f).OverflowX(ui::Overflow::Hidden); }
/// Panneau : barre fixe en haut, contenu qui défile dessous.
[[nodiscard]] inline ui::WidgetBuilder Sheet(ui::WidgetBuilder bar, ui::WidgetBuilder body, std::string scroll) {
	return ui::Column().Grow().MinHeight(0.f).Children({std::move(bar), Scrolling(std::move(scroll)).Child(std::move(body))});
}
[[nodiscard]] inline ui::WidgetBuilder PanelBar() { return ui::Row().Class("toolbar").Height(38.f).Shrink(0.f).Gap(4.f).Padding(math::Sides{8.f, 0.f, 8.f, 0.f}).AlignItems(ui::Align::Center); }
[[nodiscard]] inline std::string Lower(std::string_view s) {
	std::string out(s);
	std::ranges::transform(out, out.begin(), [](unsigned char c) { return char(c >= 'A' && c <= 'Z' ? c + 32 : c); });
	return out;
}

/// Champ numérique d'un axe : légende au-dessus, glisser pour ajuster, cliquer pour taper.
[[nodiscard]] inline ui::WidgetBuilder AxisField(std::string_view caption, sdl3::Color ink, float step, int decimals, std::string_view suffix, float lo, float hi, std::function<float()> get, std::function<void(float)> set) {
	return ui::Column().Gap(3.f).Grow().MinWidth(0.f).Children({
		ui::Label(caption).FontSize(11.f).Color(ink).Ellipsis(),
		ui::SpinBox(lo, hi, step).BindValue(std::move(get), std::move(set)).ShowValue(decimals, suffix).Height(26.f),
	});
}

/// Proportions liées : la cote modifiée entraîne les autres dans le même rapport.
[[nodiscard]] inline math::FVector3 KeepRatio(const math::FVector3 &before, const math::FVector3 &after) {
	for (int i = 0; i < 3; ++i)
		if (std::abs(after[i] - before[i]) > 1e-7f && before[i] > 1e-6f)
			return before * (after[i] / before[i]);
	return after;
}

} // namespace sandbox
