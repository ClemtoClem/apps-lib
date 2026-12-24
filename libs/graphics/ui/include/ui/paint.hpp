#pragma once
/**
 * @file paint.hpp
 * @brief Dessin et géométrie communs des widgets : une seule implémentation par widget,
 *        utilisée par l'interface immédiate (`ui::Context`) et par l'interface retenue
 *        (`ui::WidgetBuilder` / `ui::Ui`). Même apparence et mêmes zones sensibles quel que
 *        soit le mode ; seule la gestion des entrées reste propre à chacun.
 *
 * Les couleurs arrivent résolues dans une `Palette` : celles du thème en mode immédiat, celles
 * du thème surchargées par le CSS (`accent-color`, `widget-color`…) en mode retenu.
 */
#include <string_view>

#include <sdl3/render/canvas.hpp>

namespace ui {

struct Theme;

namespace paint {

using Color = sdl3::Color;
using Rect = sdl3::FRect;

/// Couleurs résolues d'un widget.
struct Palette {
	Color text, textDim, accent, accentHover, accentText;
	Color widget, widgetHover, widgetActive, panelBorder, background;
	/// Couleurs du thème (mode immédiat, et défauts du mode retenu).
	[[nodiscard]] static Palette FromTheme(const Theme &theme) noexcept;
};

/// État d'interaction d'un widget au moment du dessin.
struct State {
	bool hovered = false;
	bool active = false; ///< appuyé / glissé en cours
	bool disabled = false;
};

// ── Dimensions communes ──────────────────────────────────────────────────────
inline constexpr float kCheckboxSize = 18.f;
inline constexpr float kSwitchW = 42.f, kSwitchH = 22.f;
inline constexpr float kSliderThumbRadius = 8.f;
inline constexpr float kSliderTrackH = 5.f;

/// Case de la case à cocher, centrée verticalement à gauche de `row`.
[[nodiscard]] Rect CheckboxBox(const Rect &row) noexcept;
/// Case à cocher (sans libellé : le texte est posé par l'appelant à droite de la case).
void Checkbox(sdl3::Canvas &c, const Palette &p, const Rect &box, bool checked, State s);

/// Piste de l'interrupteur, placée à gauche (`alignRight` : à droite) de `area`, centrée verticalement.
[[nodiscard]] Rect SwitchTrack(const Rect &area, bool alignRight = false) noexcept;
/// Interrupteur à glissière.
void Switch(sdl3::Canvas &c, const Palette &p, const Rect &track, bool on, State s);

/// Curseur : piste et bouton dans `area` (course rentrée du rayon du bouton, voir `MakeSliderTrack`).
void Slider(sdl3::Canvas &c, const Palette &p, const Rect &area, float fraction, State s);

/// Barre de progression (pilule) avec texte facultatif centré.
void ProgressBar(sdl3::Canvas &c, const Palette &p, const Rect &r, float fraction, std::string_view overlay, float fontSize);

/// Pastille : fond teinté, contour et texte de la couleur `color`.
void Badge(sdl3::Canvas &c, const Rect &r, std::string_view text, Color color, float fontSize = 12.f);

/// En-tête de section : icône facultative, titre (déjà en capitales) en couleur d'accent, filet.
void Section(sdl3::Canvas &c, const Palette &p, const Rect &row, char32_t icon, std::string_view title);

/// Courbe compacte : aire teintée + trait, valeurs bornées à [min, max].
void Sparkline(sdl3::Canvas &c, const Rect &r, const float *values, size_t count, Color color, float min, float max);

/// Géométrie d'une barre de défilement : flèches, piste restante, curseur.
struct ScrollbarLayout {
	Rect bar, back, forward, track, thumb;
	bool enabled = false; ///< contenu plus grand que la zone visible
};
[[nodiscard]] ScrollbarLayout ScrollbarGeometry(const Rect &bar, bool vertical, float offset, float content, float viewport, bool arrows = true,
												 float minThumb = 22.f) noexcept;
/// Barre de défilement : piste, flèches (`heldArrow` : −1 / +1 maintenue, 0 aucune) et curseur.
void Scrollbar(sdl3::Canvas &c, const Palette &p, const ScrollbarLayout &g, bool vertical, float mouseX, float mouseY, int heldArrow, bool thumbActive);

} // namespace paint
} // namespace ui
