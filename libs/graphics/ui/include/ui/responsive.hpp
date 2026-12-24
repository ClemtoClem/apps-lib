#pragma once
/**
 * @file responsive.hpp
 * @brief Adaptation de l'interface à la taille, au DPI, à l'orientation et à la safe-area.
 *
 * Le modèle reste volontairement simple : une échelle dérivée de la taille logique, des
 * breakpoints fondés sur le plus petit côté, et un rectangle utile qui exclut l'encoche et
 * les barres système. Les jeux calculent leurs marges et tailles de contrôles à partir de
 * `Viewport` à chaque image ; rien n'est mis en cache entre deux redimensionnements.
 */
#include <cstdint>

#include <sdl3/render/render.hpp>
#include <ui/layout.hpp>

namespace ui {

/// Classe de largeur, indépendante de l'orientation (basée sur le plus petit côté).
enum class Breakpoint : uint8_t { Compact, Medium, Expanded };

/// Orientation logique de la surface (portrait = hauteur ≥ largeur).
enum class Orientation : uint8_t { Portrait, Landscape };

/// Marges de safe-area (encoche, barres système) en coordonnées logiques.
struct SafeInsets {
	float left = 0.f;
	float top = 0.f;
	float right = 0.f;
	float bottom = 0.f;
};

struct ViewportConfig {
	float portraitWidth = 360.f;   ///< largeur de référence en portrait (dp)
	float portraitHeight = 800.f;  ///< hauteur de référence en portrait
	float landscapeWidth = 800.f;  ///< largeur de référence en paysage
	float landscapeHeight = 360.f; ///< hauteur de référence en paysage
	float minScale = 0.75f;
	float maxScale = 2.0f;
	float compactMax = 600.f;  ///< plus petit côté < 600 : téléphone
	float mediumMax = 840.f;   ///< < 840 : petite tablette / pliable
};

/// Vue logique de l'écran : tailles, échelle, orientation, zone sûre.
struct Viewport {
	float width = 1.f;       ///< largeur logique (points)
	float height = 1.f;      ///< hauteur logique (points)
	float pixelWidth = 1.f;  ///< largeur physique (pixels)
	float pixelHeight = 1.f; ///< hauteur physique (pixels)
	float dpiScale = 1.f;    ///< densité (SDL_GetWindowDisplayScale)
	float scale = 1.f;       ///< échelle UI (tailles de référence)
	bool portrait = true;
	Breakpoint breakpoint = Breakpoint::Compact;
	sdl3::FRect safeArea{};  ///< zone utile en coordonnées logiques

	[[nodiscard]] float ShortSide() const noexcept { return width < height ? width : height; }
	[[nodiscard]] float Scaled(float value) const noexcept { return value * scale; }
	/// Cible tactile minimale (44 dp, jamais moins de 44 points logiques).
	[[nodiscard]] float TouchTarget() const noexcept { return Scaled(44.f) < 44.f ? 44.f : Scaled(44.f); }
	[[nodiscard]] bool IsCompact() const noexcept { return breakpoint == Breakpoint::Compact; }
	[[nodiscard]] bool IsExpanded() const noexcept { return breakpoint == Breakpoint::Expanded; }
	[[nodiscard]] Orientation GetOrientation() const noexcept {
		return portrait ? Orientation::Portrait : Orientation::Landscape;
	}
	[[nodiscard]] bool IsPortrait() const noexcept { return portrait; }
	[[nodiscard]] bool IsLandscape() const noexcept { return !portrait; }

	/// Rectangle de travail : la safe-area si elle est valide, sinon tout l'écran.
	[[nodiscard]] sdl3::FRect Bounds() const noexcept;
	/// Marges entre le bord de la surface et la safe-area.
	[[nodiscard]] SafeInsets Insets() const noexcept;
	/// Rectangle centré de taille bornée à `maxWidth` × `maxHeight` dans `Bounds()`.
	/// Une valeur ≤ 0 pour `maxHeight` signifie « toute la hauteur utile ».
	[[nodiscard]] sdl3::FRect BoundedContent(float maxWidth, float maxHeight = 0.f) const noexcept;
	/// Choix de valeur selon l'orientation (portrait prioritaire, sinon paysage).
	template <typename T> [[nodiscard]] T Choose(const T &portraitValue, const T &landscapeValue) const noexcept {
		return portrait ? portraitValue : landscapeValue;
	}
	/// Nombre de colonnes adapté au breakpoint (compact / moyen / étendu).
	[[nodiscard]] int Columns(int compact, int medium, int expanded) const noexcept {
		return breakpoint == Breakpoint::Compact ? compact : breakpoint == Breakpoint::Medium ? medium : expanded;
	}
	/// Marge de référence selon le breakpoint (compact : plus serrée).
	[[nodiscard]] float Gutter(float compact, float regular) const noexcept {
		return Scaled(IsCompact() ? compact : regular);
	}
};

/// Classe un écran d'après son plus petit côté logique.
[[nodiscard]] Breakpoint ClassifyBreakpoint(float width, float height, const ViewportConfig &config = {});

/// Construit une vue à partir de valeurs explicites (tests, outils, émulateur).
[[nodiscard]] Viewport MakeViewport(float width, float height, float dpiScale, sdl3::FRect safeArea,
									const ViewportConfig &config = {});

/// Détecte la vue de la fenêtre : taille logique, pixels physiques, DPI, safe-area.
[[nodiscard]] Viewport DetectViewport(const sdl3::Window &window, const ViewportConfig &config = {});

} // namespace ui
