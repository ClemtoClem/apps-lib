#pragma once
/// Style unique de Voxelia et de son Studio, repris du menu principal : palette (fond
/// sombre translucide, cartes, bordures, accent bleu, titre vert), thème des interfaces
/// immédiates (`ui::Context`) et feuille CSS des interfaces retenues (`ui::Ui`), générée
/// à partir de ce même thème. Toute couleur d'interface passe par ici.
#include <memory>
#include <string>

#include <ui/retained.hpp>
#include <ui/ui.hpp>

namespace voxelia::style {

// ── Palette (menu principal) ─────────────────────────────────────────────────
inline constexpr sdl3::Color kBackdrop{10, 12, 16, 255};	  ///< fond : panneau du menu, fond du Studio
inline constexpr sdl3::Color kCanvas{14, 16, 21, 255};	  ///< zones de travail (éditeur, console, aperçus)
inline constexpr sdl3::Color kSurface{18, 21, 28, 255};	  ///< cartes, barres d'outils, panneaux
inline constexpr sdl3::Color kSurfaceRaised{24, 28, 36, 255}; ///< surfaces en relief (en-têtes, coins)
inline constexpr sdl3::Color kBorder{52, 58, 72, 255};	  ///< bordures des cartes et des panneaux
inline constexpr sdl3::Color kAccent{74, 144, 255, 255};	  ///< accent (bouton principal, sélection)
inline constexpr sdl3::Color kAccentHover{110, 168, 255, 255};
inline constexpr sdl3::Color kSelection{38, 92, 170, 255};	  ///< fond d'un élément sélectionné
inline constexpr sdl3::Color kBrand{160, 214, 92, 255};	  ///< titre « VOXELIA »

/// Thème des interfaces immédiates (jeu et Studio), bâti sur la palette.
[[nodiscard]] ui::Theme Theme();
/// Feuille CSS des interfaces retenues, aux couleurs de `theme`.
[[nodiscard]] std::string Css(const ui::Theme &theme);
/// Donne à une interface retenue le style Voxelia (thème + feuille CSS).
void Apply(ui::Ui &ui, const ui::Theme &theme);
/// Interface retenue au style Voxelia, traduite, sur le canvas et les entrées de `immediate` ;
/// `window` : fenêtre dont elle reçoit les entrées (0 : toutes).
[[nodiscard]] std::unique_ptr<ui::Ui> MakeUi(ui::Context &immediate, sdl3::WindowID window = 0);
/// Variante dense des outils (Studio) : textes et champs plus petits, beaucoup de réglages à la fois.
[[nodiscard]] std::unique_ptr<ui::Ui> MakeToolUi(ui::Context &immediate, sdl3::WindowID window = 0);

} // namespace voxelia::style
