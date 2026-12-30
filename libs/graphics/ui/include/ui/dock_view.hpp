#pragma once
/**
 * @file dock_view.hpp
 * @brief Vue retenue d'un `DockLayout` : régions, séparateurs et onglets glissables construits avec
 *        la fabrique. L'application ne fournit que le contenu de chaque onglet.
 *
 *   ui::DockView dock;
 *   dock.catalog = {{"mixer", "Mixage", icon}, …};
 *   dock.Reset(defaults);
 *   root.Child(dock.Build([&](std::string_view id) { return MakePanel(id); }));
 *   if (dock.TakeChanged()) // onglet choisi, déplacé, région repliée : reconstruire et enregistrer
 */
#include <filesystem>
#include <functional>
#include <string_view>
#include <vector>

#include "builder.hpp"
#include "dock.hpp"

namespace ui {

class DockView {
public:
	using Side = DockLayout::Side;
	DockLayout layout;
	std::vector<DockTab> catalog; ///< tous les onglets (titres traduits)
	/// Partage des séparateurs (0,1…0,9), modifié par l'utilisateur.
	float left = 0.18f, right = 0.78f, bottom = 0.62f;

	/// Applique une disposition (les titres viennent de `catalog`). Les tailles des régions latérales sont les positions des séparations en
	/// millièmes (180 à gauche : 18 % de la largeur ; 560 en bas : le bas commence à 56 %).
	void Reset(const DockState &state);
	/// Relit les titres du catalogue sans toucher à la disposition (langue changée).
	void Retitle() { layout.Apply(layout.Capture(), catalog); }
	/// `panel(id)` construit le contenu de l'onglet actif d'une région.
	[[nodiscard]] WidgetBuilder Build(const std::function<WidgetBuilder(std::string_view id)> &panel);
	/// Déplace un onglet vers une région et l'active.
	void Move(std::string_view id, Side to);
	/// Montre l'onglet `id` et sa région. Vrai s'il existe.
	bool Reveal(std::string_view id);
	/// Vrai si l'onglet `id` est à l'écran.
	[[nodiscard]] bool Shown(std::string_view id) const;
	/// Affiche l'onglet, ou replie sa région s'il est déjà à l'écran (jamais le centre).
	void Toggle(std::string_view id);
	/// Vrai une fois après chaque changement qui demande de reconstruire l'arbre.
	[[nodiscard]] bool TakeChanged() noexcept { return std::exchange(m_changed, false); }

	/// Disposition et partages (JSON) ; `Load` rend faux et ne change rien si le fichier manque.
	bool Load(const std::filesystem::path &file, int version);
	bool Save(const std::filesystem::path &file, int version) const;

private:
	[[nodiscard]] WidgetBuilder Region(Side side, const std::function<WidgetBuilder(std::string_view)> &panel);
	bool m_changed = false;
};

} // namespace ui
