#pragma once
/**
 * @file inspect.hpp
 * @brief Parties d'un widget composé (onglets, lignes, menus, options) vues de l'extérieur : lecteur
 *        d'écran, essais automatiques, pilotage à distance.
 *
 * Un `Node` décrit un widget entier ; une barre de menus ou un tableau contient pourtant plusieurs
 * cibles de clic, dessinées sans nœud propre. `Ui::Parts` et `Ui::PopupParts` les énumèrent avec
 * leur texte, leur état et leur place, d'après la même géométrie que le dessin et la saisie.
 */
#include <cstdint>
#include <string>

#include <sdl3/render/canvas.hpp>

namespace ui {

struct WidgetPart {
	enum class Kind : uint8_t {
		Tab,	///< onglet (TabBar, TabWidget)
		Title,	///< titre d'un menu (MenuBar)
		Row,	///< ligne (ListView, TreeView, TableView)
		Header, ///< en-tête de colonne (TableView) : un clic trie
		Option, ///< choix d'une liste déroulante ouverte
		Item,	///< élément d'un menu ouvert
		Close,	///< bouton de fermeture d'une SubWindow
	};
	Kind kind = Kind::Row;
	int index = 0;	 ///< rang : onglet, menu, ligne affichée, colonne, option ou élément
	int parent = -1; ///< `Item` d'un sous-menu : rang de l'élément qui l'ouvre
	int depth = 0;	 ///< ligne d'arbre : profondeur
	std::string text; ///< texte affiché ; colonnes d'un tableau séparées par « | »
	std::string id;	  ///< ligne d'arbre : identifiant de l'élément
	std::string shortcut;
	sdl3::FRect bounds{}; ///< repère de la fenêtre, défilement compris
	bool shown = true;	  ///< au moins en partie dans la zone visible du widget
	bool enabled = true;
	bool selected = false;
	bool checkable = false, checked = false;
	bool expandable = false, expanded = false; ///< branche d'arbre, élément qui ouvre un sous-menu
};

} // namespace ui
