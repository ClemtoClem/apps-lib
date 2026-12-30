// Tests de l'esquisse 2D contrainte : solveur Levenberg–Marquardt, degrés de liberté, rejet
// des conflits sans mutation, dimensions pilotantes liées à la table de paramètres.
#include <cpp-maker/test.hpp>

#include <cmath>
#include <numbers>

#include <sandbox/modeling/parametric/parameter.hpp>
#include <sandbox/modeling/sketch/sketch.hpp>

#include "shown.hpp"

using namespace modeling;
using namespace modeling::sketch;

namespace {

Constraint Make(ConstraintKind kind, std::vector<PointId> points = {}, std::vector<CurveId> curves = {},
				double value = 0.0) {
	Constraint c;
	c.kind = kind;
	c.points = std::move(points);
	c.curves = std::move(curves);
	c.value = value;
	return c;
}

struct RectangleIds {
	PointId p0 = 0, p1 = 0, p2 = 0, p3 = 0;
	CurveId bottom = 0, right = 0, top = 0, left = 0;
	ConstraintId width = 0, height = 0;
};

/// Rectangle 100 × 60 mm en coordonnées initiales bruitées, p0 fixé à l'origine.
RectangleIds MakeRectangle(Sketch &s, double width = 0.1, double height = 0.06) {
	RectangleIds r;
	r.p0 = s.AddPoint({0.0, 0.0}, true);
	r.p1 = s.AddPoint({0.09, 0.01});
	r.p2 = s.AddPoint({0.11, 0.05});
	r.p3 = s.AddPoint({0.01, 0.07});
	r.bottom = s.AddLine(r.p0, r.p1);
	r.right = s.AddLine(r.p1, r.p2);
	r.top = s.AddLine(r.p2, r.p3);
	r.left = s.AddLine(r.p3, r.p0);
	(void)s.AddConstraint(Make(ConstraintKind::Horizontal, {}, {r.bottom}));
	(void)s.AddConstraint(Make(ConstraintKind::Horizontal, {}, {r.top}));
	(void)s.AddConstraint(Make(ConstraintKind::Vertical, {}, {r.right}));
	(void)s.AddConstraint(Make(ConstraintKind::Vertical, {}, {r.left}));
	r.width = s.AddConstraint(Make(ConstraintKind::Distance, {r.p0, r.p1}, {}, width));
	r.height = s.AddConstraint(Make(ConstraintKind::Distance, {r.p1, r.p2}, {}, height));
	return r;
}

} // namespace

TEST(Sketch, ConstrainedRectangleIsFullyConstrainedAndEditable) {
	Sketch s;
	RectangleIds r = MakeRectangle(s);
	SketchSolver solver;
	const SolveReport report = solver.Solve(s);
	REQUIRE(report.ok);
	CHECK(!report.inconsistent);
	CHECK_EQ(report.degreesOfFreedom, 0);
	CHECK_EQ(report.redundant, 0);
	CHECK(report.residual <= solver.Tolerance());
	CHECK_NEAR(s.points[r.p1].p.x, 0.1, 1e-7);
	CHECK_NEAR(s.points[r.p1].p.y, 0.0, 1e-7);
	CHECK_NEAR(s.points[r.p2].p.x, 0.1, 1e-7);
	CHECK_NEAR(s.points[r.p2].p.y, 0.06, 1e-7);
	CHECK_NEAR(s.points[r.p3].p.x, 0.0, 1e-7);
	CHECK_NEAR(s.points[r.p3].p.y, 0.06, 1e-7);

	// Changer la largeur pilotante déforme le rectangle sans repartir de zéro.
	s.constraints[r.width].value = 0.12;
	const SolveReport resized = solver.Solve(s);
	REQUIRE(resized.ok);
	CHECK_EQ(resized.degreesOfFreedom, 0);
	CHECK_NEAR(s.points[r.p1].p.x, 0.12, 1e-7);
	CHECK_NEAR(s.points[r.p2].p.x, 0.12, 1e-7);
	CHECK_NEAR(s.points[r.p2].p.y, 0.06, 1e-7);
	CHECK_NEAR(s.points[r.p3].p.x, 0.0, 1e-7);

	// Une contrainte redondante mais cohérente est signalée, pas refusée.
	(void)s.AddConstraint(Make(ConstraintKind::Distance, {r.p2, r.p3}, {}, 0.12));
	const SolveReport redundant = solver.Solve(s);
	REQUIRE(redundant.ok);
	CHECK_EQ(redundant.degreesOfFreedom, 0);
	CHECK_EQ(redundant.redundant, 1);
	CHECK_NEAR(s.points[r.p1].p.x, 0.12, 1e-7);
}

TEST(Sketch, UnderConstrainedReportsDegreesOfFreedom) {
	Sketch s;
	const PointId a = s.AddPoint({0.0, 0.0}, true);
	const PointId b = s.AddPoint({0.5, 0.2});
	const CurveId line = s.AddLine(a, b);
	(void)s.AddConstraint(Make(ConstraintKind::Horizontal, {}, {line}));
	SketchSolver solver;
	const SolveReport report = solver.Solve(s);
	REQUIRE(report.ok);
	CHECK_EQ(report.degreesOfFreedom, 1); // b.y est fixé, b.x reste libre
	CHECK_NEAR(s.points[b].p.y, 0.0, 1e-9);
	CHECK_NEAR(s.points[b].p.x, 0.5, 1e-7);

	// Contrainte Fix : retire les colonnes du sommet sans équation supplémentaire.
	Sketch fixed;
	const PointId p = fixed.AddPoint({1.0, 2.0});
	const PointId q = fixed.AddPoint({0.0, 0.0});
	(void)fixed.AddConstraint(Make(ConstraintKind::Fix, {p}));
	(void)fixed.AddConstraint(Make(ConstraintKind::Horizontal, {}, {fixed.AddLine(p, q)}));
	const SolveReport fixedReport = solver.Solve(fixed);
	REQUIRE(fixedReport.ok);
	CHECK_EQ(fixedReport.degreesOfFreedom, 1);
	CHECK_NEAR(fixed.points[p].p.x, 1.0, 1e-12);
	CHECK_NEAR(fixed.points[p].p.y, 2.0, 1e-12);
	CHECK_NEAR(fixed.points[q].p.y, 2.0, 1e-9);
}

TEST(Sketch, CoincidentRadiusAndDrivingParameters) {
	Sketch s;
	const PointId center = s.AddPoint({0.0, 0.0}, true);
	const PointId rim = s.AddPoint({0.02, 0.01});
	const CurveId circle = s.AddCircle(center, rim);

	parametric::ParameterTable parameters;
	const Result<parametric::ParameterId, String> radius = parameters.Add("rayon", "50 mm", MeasureKind::Length);
	REQUIRE(radius.IsOk());
	const Result<parametric::ParameterId, String> diameter =
		parameters.Add("diametre", "2 * rayon", MeasureKind::Length);
	REQUIRE(diameter.IsOk());
	// La contrainte Référence : rayon piloté par le paramètre.
	Constraint radiusConstraint = Make(ConstraintKind::Radius, {}, {circle});
	radiusConstraint.parameter = radius.Value();
	(void)s.AddConstraint(radiusConstraint);
	CHECK(SyncDrivingValues(s, parameters).IsNone());
	CHECK_NEAR(s.constraints[0].value, 0.05, 1e-12);

	SketchSolver solver;
	SolveReport report = solver.Solve(s);
	REQUIRE(report.ok);
	CHECK_EQ(report.degreesOfFreedom, 1); // le point du rayon peut tourner autour du centre
	CHECK_NEAR((s.points[rim].p - s.points[center].p).Length(), 0.05, 1e-8);

	// Le diamètre (2 * rayon) pilote la même contrainte après changement du paramètre.
	CHECK(s.constraints[0].kind == ConstraintKind::Radius);
	CHECK(parameters.Set(radius.Value(), "80 mm").IsNone());
	CHECK_NEAR(parameters.Get(diameter.Value())->si, 0.16, 1e-12);
	CHECK(SyncDrivingValues(s, parameters).IsNone());
	report = solver.Solve(s);
	REQUIRE(report.ok);
	CHECK_NEAR((s.points[rim].p - s.points[center].p).Length(), 0.08, 1e-8);

	// Coïncidence : q doit rejoindre p (deux équations, zéro degré de liberté).
	Sketch coincident;
	const PointId p = coincident.AddPoint({1.0, 2.0}, true);
	const PointId q = coincident.AddPoint({0.0, 0.0});
	(void)coincident.AddConstraint(Make(ConstraintKind::Coincident, {p, q}));
	report = solver.Solve(coincident);
	REQUIRE(report.ok);
	CHECK_EQ(report.degreesOfFreedom, 0);
	CHECK_NEAR(coincident.points[q].p.x, 1.0, 1e-9);
	CHECK_NEAR(coincident.points[q].p.y, 2.0, 1e-9);

	// Une dimension d'une autre nature que le paramètre est refusée.
	Sketch mismatch;
	const PointId a = mismatch.AddPoint({0.0, 0.0}, true);
	const PointId b = mismatch.AddPoint({1.0, 0.0});
	Constraint distance = Make(ConstraintKind::Distance, {a, b});
	const Result<parametric::ParameterId, String> angle = parameters.Add("angle", "30°", MeasureKind::Angle);
	REQUIRE(angle.IsOk());
	distance.parameter = angle.Value();
	(void)mismatch.AddConstraint(distance);
	CHECK(SyncDrivingValues(mismatch, parameters).IsSome());
}

TEST(Sketch, AngleDistanceTangentEqualMidpointAndSymmetry) {
	SketchSolver solver;

	// Angle orienté + distance depuis un sommet fixe.
	Sketch angle;
	const PointId a0 = angle.AddPoint({0.0, 0.0}, true);
	const PointId a1 = angle.AddPoint({1.0, 0.0}, true);
	const PointId b0 = angle.AddPoint({0.0, 0.0}, true);
	const PointId b1 = angle.AddPoint({0.5, 0.5});
	const CurveId base = angle.AddLine(a0, a1);
	const CurveId arm = angle.AddLine(b0, b1);
	(void)angle.AddConstraint(Make(ConstraintKind::Distance, {b0, b1}, {}, 1.0));
	(void)angle.AddConstraint(Make(ConstraintKind::Angle, {}, {base, arm}, std::numbers::pi / 3.0));
	SolveReport report = solver.Solve(angle);
	REQUIRE(report.ok);
	CHECK_EQ(report.degreesOfFreedom, 0);
	CHECK_NEAR(angle.points[b1].p.x, 0.5, 1e-7);
	CHECK_NEAR(angle.points[b1].p.y, std::sqrt(3.0) / 2.0, 1e-7);

	// Tangente ligne/cercle : une ligne horizontale mobile vient toucher un cercle de rayon 1.
	Sketch tangent;
	const PointId c = tangent.AddPoint({0.0, 0.0}, true);
	const PointId rim = tangent.AddPoint({1.0, 0.0}, true);
	const CurveId circle = tangent.AddCircle(c, rim);
	const PointId la = tangent.AddPoint({-2.0, 0.8});
	const PointId lb = tangent.AddPoint({2.0, 0.8});
	const CurveId line = tangent.AddLine(la, lb);
	(void)tangent.AddConstraint(Make(ConstraintKind::Horizontal, {}, {line}));
	(void)tangent.AddConstraint(Make(ConstraintKind::Tangent, {}, {line, circle}));
	report = solver.Solve(tangent);
	REQUIRE(report.ok);
	CHECK_EQ(report.degreesOfFreedom, 2); // les abscisses des deux extrémités restent libres
	CHECK_NEAR(std::fabs(tangent.points[la].p.y), 1.0, 1e-7);
	CHECK_NEAR(tangent.points[la].p.y, tangent.points[lb].p.y, 1e-9);

	// Tangente externe entre deux cercles : le rayon du second s'ajuste à la distance des centres.
	Sketch tangentCircles;
	const PointId c1 = tangentCircles.AddPoint({0.0, 0.0}, true);
	const PointId r1 = tangentCircles.AddPoint({1.0, 0.0}, true);
	const PointId c2 = tangentCircles.AddPoint({2.5, 0.0}, true);
	const PointId r2 = tangentCircles.AddPoint({3.0, 0.0});
	const CurveId circle1 = tangentCircles.AddCircle(c1, r1);
	const CurveId circle2 = tangentCircles.AddCircle(c2, r2);
	(void)tangentCircles.AddConstraint(Make(ConstraintKind::Tangent, {}, {circle1, circle2}));
	report = solver.Solve(tangentCircles);
	REQUIRE(report.ok);
	CHECK_NEAR((tangentCircles.points[r2].p - tangentCircles.points[c2].p).Length(), 1.5, 1e-7);

	// Égalité de longueur entre deux lignes.
	Sketch equal;
	const PointId e0 = equal.AddPoint({0.0, 0.0}, true);
	const PointId e1 = equal.AddPoint({1.0, 0.0}, true);
	const PointId e2 = equal.AddPoint({0.0, 1.0}, true);
	const PointId e3 = equal.AddPoint({0.7, 1.0});
	const CurveId l1 = equal.AddLine(e0, e1);
	const CurveId l2 = equal.AddLine(e2, e3);
	(void)equal.AddConstraint(Make(ConstraintKind::Horizontal, {}, {l2}));
	(void)equal.AddConstraint(Make(ConstraintKind::Equal, {}, {l1, l2}));
	report = solver.Solve(equal);
	REQUIRE(report.ok);
	CHECK_EQ(report.degreesOfFreedom, 0);
	CHECK_NEAR(equal.points[e3].p.x, 1.0, 1e-7);

	// Milieu d'un segment.
	Sketch midpoint;
	const PointId m0 = midpoint.AddPoint({0.0, 0.0}, true);
	const PointId m1 = midpoint.AddPoint({2.0, 0.0}, true);
	const PointId mid = midpoint.AddPoint({0.3, 0.4});
	const CurveId segment = midpoint.AddLine(m0, m1);
	(void)midpoint.AddConstraint(Make(ConstraintKind::Midpoint, {mid}, {segment}));
	report = solver.Solve(midpoint);
	REQUIRE(report.ok);
	CHECK_EQ(report.degreesOfFreedom, 0);
	CHECK_NEAR(midpoint.points[mid].p.x, 1.0, 1e-9);
	CHECK_NEAR(midpoint.points[mid].p.y, 0.0, 1e-9);

	// Point sur une ligne : un seul degré de liberté reste (glissement le long de la ligne).
	Sketch onLine;
	const PointId s0 = onLine.AddPoint({0.0, 0.0}, true);
	const PointId s1 = onLine.AddPoint({1.0, 0.0}, true);
	const PointId freePoint = onLine.AddPoint({0.5, 0.3});
	const CurveId axis = onLine.AddLine(s0, s1);
	(void)onLine.AddConstraint(Make(ConstraintKind::PointOnCurve, {freePoint}, {axis}));
	report = solver.Solve(onLine);
	REQUIRE(report.ok);
	CHECK_EQ(report.degreesOfFreedom, 1);
	CHECK_NEAR(onLine.points[freePoint].p.y, 0.0, 1e-9);

	// Symétrie par rapport à un axe vertical.
	Sketch symmetric;
	const PointId sy0 = symmetric.AddPoint({0.0, 0.0}, true);
	const PointId sy1 = symmetric.AddPoint({0.0, 1.0}, true);
	const PointId sp = symmetric.AddPoint({1.0, 2.0}, true);
	const PointId sq = symmetric.AddPoint({0.5, -0.3});
	const CurveId symmetryAxis = symmetric.AddLine(sy0, sy1);
	(void)symmetric.AddConstraint(Make(ConstraintKind::Symmetric, {sp, sq}, {symmetryAxis}));
	report = solver.Solve(symmetric);
	REQUIRE(report.ok);
	CHECK_EQ(report.degreesOfFreedom, 0);
	CHECK_NEAR(symmetric.points[sq].p.x, -1.0, 1e-9);
	CHECK_NEAR(symmetric.points[sq].p.y, 2.0, 1e-9);
}

TEST(Sketch, IncompatibleConstraintLeavesSketchUnchanged) {
	Sketch s;
	RectangleIds r = MakeRectangle(s);
	SketchSolver solver;
	REQUIRE(solver.Solve(s).ok);

	const std::vector<SketchPoint> before = s.points;
	// Largeur contradictoire : 200 mm alors que la cote existante impose 100 mm.
	(void)s.AddConstraint(Make(ConstraintKind::Distance, {r.p0, r.p1}, {}, 0.2));
	const SolveReport conflict = solver.Solve(s);
	CHECK(!conflict.ok);
	CHECK(conflict.inconsistent);
	CHECK(conflict.residual > solver.Tolerance());
	CHECK(Shown(conflict.message).Contains("incompatibles"));
	for (size_t i = 0; i < before.size(); ++i) {
		CHECK_NEAR(s.points[i].p.x, before[i].p.x, 1e-12);
		CHECK_NEAR(s.points[i].p.y, before[i].p.y, 1e-12);
	}

	// Contrainte mal formée : signalée, esquisse intacte.
	Sketch invalid;
	const PointId c = invalid.AddPoint({0.0, 0.0}, true);
	const PointId rim = invalid.AddPoint({0.1, 0.0});
	const CurveId circle = invalid.AddCircle(c, rim);
	(void)invalid.AddConstraint(Make(ConstraintKind::Horizontal, {}, {circle}));
	const SolveReport malformed = solver.Solve(invalid);
	CHECK(!malformed.ok);
	CHECK(Shown(malformed.message).Contains("ligne attendue"));
	CHECK_NEAR(invalid.points[rim].p.x, 0.1, 1e-12);
}

TEST(Sketch, HeldPointsAreFrozenDuringDrag) {
	Sketch s;
	const PointId a = s.AddPoint({0.0, 0.0}, true);
	const PointId b = s.AddPoint({0.5, 0.2});
	const CurveId line = s.AddLine(a, b);
	(void)s.AddConstraint(Make(ConstraintKind::Horizontal, {}, {line}));
	SketchSolver solver;
	// Glisser b le long de la ligne : le point est figé à la cible pendant la résolution.
	s.points[b].p = {0.8, 0.0};
	const PointId held = b;
	const SolveReport dragged = solver.Solve(s, std::span<const PointId>(&held, 1));
	REQUIRE(dragged.ok);
	CHECK_NEAR(s.points[b].p.x, 0.8, 1e-12);
	CHECK_NEAR(s.points[b].p.y, 0.0, 1e-12);
	CHECK_EQ(dragged.degreesOfFreedom, 0); // figé temporairement : aucune inconnue restante

	// Cible incompatible avec l'horizontale : le solveur refuse, sans réécrire l'esquisse.
	s.points[b].p = {0.8, 0.2};
	const SolveReport conflict = solver.Solve(s, std::span<const PointId>(&held, 1));
	CHECK(!conflict.ok);
	CHECK(conflict.inconsistent);
	CHECK_NEAR(s.points[b].p.y, 0.2, 1e-12); // état laissé par l'appelant, pas corrigé en silence
}
