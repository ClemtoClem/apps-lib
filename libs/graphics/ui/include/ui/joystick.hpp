#pragma once
/**
 * @file joystick.hpp
 * @brief Joystick virtuel réutilisable : conversion pointeur → axe normalisé, sortie 2D/3D
 *        et géométrie partagée par le dessin et la saisie.
 *
 * Convention de l'axe : `x` va vers la droite et `y` vers le haut (avant / haut de l'écran),
 * chacun dans [-1, 1]. Le pointeur écran ayant `y` vers le bas, `JoystickAxis` inverse
 * automatiquement `dy`. `JoystickTo3D` place cet axe sur le plan horizontal d'un monde 3D
 * usuels : X = droite, Z = avant (`v.y`), Y = composante verticale fournie (0 par défaut).
 */
#include <algorithm>
#include <cmath>

#include <sdl3/render/canvas.hpp>

namespace ui {

/// Valeur produite par un joystick virtuel.
struct JoystickValue {
	float x = 0.f;       ///< axe horizontal, -1 (gauche) … +1 (droite)
	float y = 0.f;       ///< axe avant/haut, -1 (bas) … +1 (haut de l'écran)
	bool active = false; ///< pointeur/maintenu ou déplacement hors zone morte
};

/// Composante 3D dérivée d'un joystick (plan XZ + verticale optionnelle).
struct JoyVec3 {
	float x = 0.f; ///< droite
	float y = 0.f; ///< verticale (fournie par l'appelant)
	float z = 0.f; ///< avant (correspond à `JoystickValue::y`)
};

/// Convertit un déplacement écran (`dx` vers la droite, `dy` vers le bas) en axe normalisé.
/// Le rayon `radius` correspond à la course maximale du bouton ; `deadzone` est la fraction
/// de cette course ignorée autour du centre (les valeurs hors zone morte sont ré-étalées
/// linéairement sur [0, 1] pour éviter un saut). Jamais de division par zéro.
[[nodiscard]] inline JoystickValue JoystickAxis(float dx, float dy, float radius,
											   float deadzone = 0.15f) noexcept {
	if (!(radius > 1e-4f) || !std::isfinite(dx) || !std::isfinite(dy))
		return {};
	float nx = dx / radius;
	float ny = -dy / radius; // écran y vers le bas → axe y vers le haut
	const float magnitude = std::hypot(nx, ny);
	if (magnitude > 1.f) {
		nx /= magnitude;
		ny /= magnitude;
	}
	const float dz = std::clamp(deadzone, 0.f, 0.95f);
	const float clampedMag = std::min(magnitude, 1.f);
	if (clampedMag <= dz)
		return {};
	const float scaled = (clampedMag - dz) / (1.f - dz);
	const float inv = clampedMag > 1e-6f ? 1.f / clampedMag : 0.f;
	JoystickValue v;
	v.x = nx * inv * scaled;
	v.y = ny * inv * scaled;
	v.active = true;
	return v;
}

/// Projette un axe de joystick sur un plan 3D : X = droite, Z = avant, Y = `vertical`.
[[nodiscard]] constexpr JoyVec3 JoystickTo3D(const JoystickValue &v, float vertical = 0.f) noexcept {
	return {v.x, vertical, v.y};
}

/// Géométrie du joystick pour un rectangle de contenu : disque de base, course du bouton
/// et position du bouton. Partagée par le rendu retenu et la lecture du pointeur, afin que
/// ce qui est dessiné corresponde exactement à ce qui est saisi. `baseCenter` permet une
/// base flottante (recentrée au point d'appui) ; `x`/`y` sont l'axe affiché [-1, 1].
struct JoystickGeometry {
	sdl3::FPoint base{};     ///< centre du disque de base
	sdl3::FPoint knob{};     ///< centre du bouton
	float radius = 0.f;      ///< rayon du disque de base
	float knobRadius = 0.f;  ///< rayon du bouton
	float travel = 0.f;      ///< course maximale du centre du bouton
};

/// Géométrie centrée dans `area` ; `displayX/displayY` suivent l'axe visuel (sans zone morte).
[[nodiscard]] inline JoystickGeometry MakeJoystickGeometry(const sdl3::FRect &area, float displayX, float displayY) noexcept {
	const float side = std::max(0.f, std::min(area.w, area.h));
	JoystickGeometry g;
	g.radius = side * 0.46f;
	g.knobRadius = g.radius * 0.38f;
	g.travel = std::max(0.f, g.radius - g.knobRadius);
	g.base = {area.x + area.w * 0.5f, area.y + area.h * 0.5f};
	const float ax = std::clamp(displayX, -1.f, 1.f);
	const float ay = std::clamp(displayY, -1.f, 1.f);
	g.knob = {g.base.x + ax * g.travel, g.base.y - ay * g.travel};
	return g;
}

/// Même géométrie avec une base explicite (joystick flottant) bornée au rectangle `area`.
[[nodiscard]] inline JoystickGeometry MakeJoystickGeometryAt(const sdl3::FRect &area, sdl3::FPoint base,
															 float displayX, float displayY) noexcept {
	JoystickGeometry g = MakeJoystickGeometry(area, displayX, displayY);
	g.base.x = std::clamp(base.x, area.x + g.radius * 0.35f, area.Right() - g.radius * 0.35f);
	g.base.y = std::clamp(base.y, area.y + g.radius * 0.35f, area.Bottom() - g.radius * 0.35f);
	const float ax = std::clamp(displayX, -1.f, 1.f);
	const float ay = std::clamp(displayY, -1.f, 1.f);
	g.knob = {g.base.x + ax * g.travel, g.base.y - ay * g.travel};
	return g;
}

} // namespace ui
