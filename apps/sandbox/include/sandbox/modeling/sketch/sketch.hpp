#pragma once
/**
 * @file sketch.hpp
 * @brief Esquisse 2D contrainte : points, lignes, cercles et arcs, contraintes géométriques et
 *        dimensions pilotantes résolues en `double` (mètres, radians).
 *
 * Les identifiants sont des index stables dans les tableaux de `Sketch` (comme les IDs de
 * `Model`) : `PointId` est l'index dans `points`, `CurveId` dans `curves`.
 *
 * Conventions des courbes :
 *  - Ligne  : `a` et `b` sont les extrémités ;
 *  - Cercle : `a` est le centre, `b` un point du rayon (le rayon vaut |b − a|) ;
 *  - Arc    : `a` est le centre, `b` le début, `c` la fin ; le solveur ajoute l'équation
 *             intrinsèque |b − a| = |c − a|.
 *
 * Toute dimension pilotante (`Distance`, `Radius`, `Diameter`, `Angle`) peut référencer un
 * `parametric::ParameterId` ; `SyncDrivingValues` recopie les valeurs résolues de la table de
 * paramètres dans `Constraint::value` avant résolution.
 */
#include <cstdint>
#include <span>
#include <vector>

#include <sandbox/modeling/parametric/parameter.hpp>

namespace modeling::sketch {

inline constexpr uint32_t kInvalidId = 0xFFFFFFFFu;
using PointId = uint32_t;
using CurveId = uint32_t;
using ConstraintId = uint32_t;

/// Point 2D en double précision (mètres dans le plan de l'esquisse).
struct Vec2d {
	double x = 0.0, y = 0.0;

	constexpr Vec2d() noexcept = default;
	constexpr Vec2d(double x_, double y_) noexcept : x(x_), y(y_) {}
	[[nodiscard]] constexpr Vec2d operator+(const Vec2d &o) const noexcept { return {x + o.x, y + o.y}; }
	[[nodiscard]] constexpr Vec2d operator-(const Vec2d &o) const noexcept { return {x - o.x, y - o.y}; }
	[[nodiscard]] constexpr Vec2d operator*(double s) const noexcept { return {x * s, y * s}; }
	[[nodiscard]] constexpr Vec2d operator/(double s) const noexcept { return {x / s, y / s}; }
	[[nodiscard]] constexpr Vec2d operator-() const noexcept { return {-x, -y}; }
	[[nodiscard]] constexpr double Dot(const Vec2d &o) const noexcept { return x * o.x + y * o.y; }
	[[nodiscard]] constexpr double Cross(const Vec2d &o) const noexcept { return x * o.y - y * o.x; }
	[[nodiscard]] constexpr double LengthSq() const noexcept { return Dot(*this); }
	[[nodiscard]] double Length() const noexcept;
	[[nodiscard]] constexpr bool operator==(const Vec2d &) const = default;
};

struct SketchPoint {
	PointId id = 0;
	Vec2d p;
	/// Point ancré : ses coordonnées ne sont pas des inconnues du solveur.
	bool fixed = false;
};

enum class CurveKind : uint8_t { Line, Circle, Arc };

struct Curve {
	CurveId id = 0;
	CurveKind kind = CurveKind::Line;
	PointId a = kInvalidId;
	PointId b = kInvalidId;
	PointId c = kInvalidId; ///< arc uniquement : fin de l'arc
	bool construction = false;
};

enum class ConstraintKind : uint8_t {
	Coincident,   ///< points[0] et points[1] confondus (2 équations)
	Horizontal,   ///< curves[0] (ligne) horizontale
	Vertical,     ///< curves[0] (ligne) verticale
	Parallel,     ///< curves[0] et curves[1] (lignes) parallèles
	Perpendicular,///< curves[0] et curves[1] (lignes) perpendiculaires
	Tangent,      ///< ligne/cercle ou cercle/cercle (tangence externe, ou interne si `tangentInternal`)
	Equal,        ///< deux lignes de même longueur, ou deux cercles/arcs de même rayon
	PointOnCurve, ///< points[0] appartient à curves[0] (ligne, cercle ou arc)
	Midpoint,     ///< points[0] est le milieu de la ligne curves[0] (2 équations)
	Symmetric,    ///< points[0] et points[1] symétriques par rapport à la ligne curves[0] (2 équations)
	Fix,          ///< fige les points listés (aucune équation, colonnes retirées)
	Distance,     ///< distance points[0]-points[1] (ou longueur de la ligne curves[0]) = value (m)
	Radius,       ///< rayon de curves[0] (cercle/arc) = value (m)
	Diameter,     ///< diamètre de curves[0] = value (m)
	Angle,        ///< angle orienté de curves[0] vers curves[1] (lignes) = value (rad)
};

struct Constraint {
	ConstraintId id = kInvalidId;
	ConstraintKind kind = ConstraintKind::Coincident;
	std::vector<PointId> points;
	std::vector<CurveId> curves;
	/// Dimensions : valeur résolue en SI (mètre ou radian), recopiée depuis le paramètre
	/// éventuel par `SyncDrivingValues`.
	double value = 0.0;
	/// Dimension de référence (non pilotante) : aucune équation n'est ajoutée.
	bool driving = true;
	/// Tangence interne (cercle dans cercle) au lieu d'externe.
	bool tangentInternal = false;
	parametric::ParameterId parameter = parametric::kNoParameter;
};

struct Sketch {
	std::vector<SketchPoint> points;
	std::vector<Curve> curves;
	std::vector<Constraint> constraints;

	[[nodiscard]] PointId AddPoint(Vec2d p, bool fixed = false);
	[[nodiscard]] CurveId AddLine(PointId a, PointId b, bool construction = false);
	[[nodiscard]] CurveId AddCircle(PointId center, PointId rim, bool construction = false);
	[[nodiscard]] CurveId AddArc(PointId center, PointId start, PointId end, bool construction = false);
	[[nodiscard]] ConstraintId AddConstraint(Constraint constraint);
};

struct SolveReport {
	bool ok = false;
	/// Degrés de liberté restants après résolution (`0` : esquisse entièrement contrainte).
	int degreesOfFreedom = 0;
	/// Résidu quadratique moyen (mètres / radians) au point retenu.
	double residual = 0.0;
	/// Contraintes incompatibles : l'esquisse n'a pas été modifiée.
	bool inconsistent = false;
	/// Équations linéairement dépendantes (contraintes redondantes mais cohérentes).
	int redundant = 0;
	String message;
};

/// Solveur de contraintes : Levenberg–Marquardt amorti sur un Jacobien en différences finies,
/// puis rang du Jacobien pour les degrés de liberté. En cas d'échec, `sketch` reste intact.
class SketchSolver {
public:
	explicit SketchSolver(double tolerance = 1e-9) : m_tolerance(tolerance) {}

	/// `held` : points temporairement figés (glisser à la souris) sans modifier `SketchPoint::fixed`.
	[[nodiscard]] SolveReport Solve(Sketch &sketch, std::span<const PointId> held = {}) const;
	[[nodiscard]] double Tolerance() const noexcept { return m_tolerance; }

private:
	double m_tolerance;
};

/// Recopie dans les contraintes dimensionnelles référençant un paramètre la valeur résolue de
/// `parameters` (longueur pour Distance/Radius/Diameter, angle pour Angle). NONE = succès.
[[nodiscard]] Option<String> SyncDrivingValues(Sketch &sketch, const parametric::ParameterTable &parameters);

} // namespace modeling::sketch
