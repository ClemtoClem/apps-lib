#pragma once
/**
 * @file tool_style.hpp
 * @brief Style des applications d'atelier (éditeurs, studios) : thème sombre dense et feuille CSS de
 *        leur coquille — barre de titre, barre d'activités, onglets du dock, barres d'outils, cartes
 *        d'inspecteur, listes, barre d'état, palette de commandes.
 *
 * Classes : `titlebar`, `toolbar`, `drop-button`, `tool-rail`, `activities` / `activity`, `dock-region`, `dock-tabs` /
 * `dock-tab`, `dirty-dot`, `bar-separator`, `statusbar` / `status-item`, `card` / `card-head`,
 * `list-row`, `tile`, `segments` / `segment`, `chip`, `scrim`, `palette`, `muted`, `small`.
 * `.selected` marque l'élément choisi.
 */
#include <string>

#include "retained.hpp"

namespace ui {

/// Surfaces d'un atelier, du fond vers le relief.
struct ToolPalette {
	Color backdrop{10, 12, 16, 255};
	Color canvas{14, 16, 21, 255};
	Color surface{18, 21, 28, 255};
	Color raised{24, 28, 36, 255};
	Color border{52, 58, 72, 255};
	Color accent{74, 144, 255, 255};
	Color accentHover{110, 168, 255, 255};
	Color selection{38, 92, 170, 255};
};

[[nodiscard]] Theme ToolTheme(const ToolPalette &palette = {});
[[nodiscard]] std::string ToolCss(const Theme &theme, const ToolPalette &palette = {});
/// Donne ce style à une interface retenue (thème et feuille, à la place des précédents).
void ApplyToolStyle(Ui &ui, const ToolPalette &palette = {});

/// Carte repliable d'un inspecteur : en-tête (icône, titre, boutons) et corps.
struct CardOptions {
	std::string id;
	std::string title;
	char32_t icon = 0;
	Color iconColor{0, 0, 0, 0};
	std::string detail{};		///< texte discret à droite du titre
	bool open = true;
	bool dim = false;			///< contenu désactivé : titre estompé
	std::vector<WidgetBuilder> actions{}; ///< boutons de l'en-tête, à droite
	std::function<void()> onToggle{};	  ///< clic sur l'en-tête ; absent : la carte ne se replie pas
};
/// `body` n'est monté que si la carte est ouverte. Identifiants : `<id>`, `<id>.head`.
[[nodiscard]] WidgetBuilder Card(CardOptions options, WidgetBuilder body);

/// Choix exclusif sur une ligne (onglets d'un inspecteur, mode d'un outil). Identifiants : `<id>.<rang>`.
struct Segment {
	std::string label;
	char32_t icon = 0;
	std::string tooltip{};
};
[[nodiscard]] WidgetBuilder Segments(std::string id, std::vector<Segment> items, int selected, std::function<void(int)> onSelect);

} // namespace ui
