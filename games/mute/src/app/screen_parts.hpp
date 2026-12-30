#pragma once
/// @file screen_parts.hpp
/// @brief Éléments communs aux écrans : textes, titres, bandeau supérieur, message.
#include <string>
#include <string_view>

#include <i18n/i18n.hpp>
#include <ui/icons.hpp>
#include <ui/retained.hpp>

#include "mute/app/screens.hpp"

namespace mute {

/// Écran des modes de difficulté (`modes_screen.cpp`).
[[nodiscard]] ui::WidgetBuilder BuildModes(Shell &shell);

} // namespace mute

namespace mute::parts {

using MI = ui::icons::MaterialIcons;
using Kind = Command::Kind;
using ui::WidgetBuilder;

[[nodiscard]] inline std::string T(std::string_view key) { return std::string(i18n::Tr(key)); }
[[nodiscard]] inline std::string Key(std::string_view prefix, std::string_view id) { return std::string(prefix) + std::string(id); }

[[nodiscard]] inline WidgetBuilder Icon(MI icon, float size = 18.f) { return ui::ImageView(ui::icons::Codepoint(icon)).Width(size).Height(size).Shrink(0.f).PassThrough(); }
[[nodiscard]] inline WidgetBuilder Dim(std::string_view text) { return ui::Text(text).Class("dim").FontSize(12.f).PassThrough(); }
[[nodiscard]] inline WidgetBuilder Divider() { return ui::Box().Class("rule").Height(1.f).Shrink(0.f); }

/// Titre de section : petites lettres, filet.
[[nodiscard]] inline WidgetBuilder Heading(std::string_view key) {
	return ui::Row().Gap(10.f).AlignItems(ui::Align::Center).Shrink(0.f).Children({ui::Text(T(key)).Class("accent").FontSize(12.f), Divider().Grow()});
}

/// Bandeau supérieur commun : retour, titre, puis ce que l'écran ajoute.
[[nodiscard]] inline WidgetBuilder TopBar(Shell &s, std::string_view titleKey, std::string_view backTip) {
	return ui::Row().Class("bar").Height(58.f).Shrink(0.f).Padding(math::Sides{18.f, 0.f, 18.f, 0.f}).Gap(12.f).AlignItems(ui::Align::Center).Children({
		ui::ToolButton(ui::icons::Codepoint(MI::ARROW_BACK)).Id("back").Tooltip(backTip).OnClick([&s] { s.Do(Kind::Back); }),
		ui::Text(titleKey).FontSize(20.f),
		ui::Spacer(),
	});
}

[[nodiscard]] inline WidgetBuilder Notice(Shell &s) {
	return ui::Text("").Id("notice").WordWrap().Class(s.noticeBad ? "rust" : "accent").FontSize(13.f).BindText([&s] { return s.notice; }).BindShown([&s] { return !s.notice.empty(); });
}

} // namespace mute::parts
