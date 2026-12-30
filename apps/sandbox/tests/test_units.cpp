// Tests du socle dimensionnel : quantités SI, unités d'affichage, parseur d'expressions à
// contrôle de dimension et table de paramètres transactionnelle.
#include <cpp-maker/test.hpp>

#include <cmath>
#include <numbers>

#include <sandbox/modeling/parametric/parameter.hpp>
#include <sandbox/modeling/units.hpp>

using namespace modeling;
using namespace modeling::parametric;

namespace {

} // namespace

TEST(Units, FactorsAndDisplayUnits) {
	CHECK_NEAR(ToMeters(LengthUnit::Millimeter, 100.0), 0.1, 1e-12);
	CHECK_NEAR(ToMeters(LengthUnit::Centimeter, 2.5), 0.025, 1e-12);
	CHECK_NEAR(ToMeters(LengthUnit::Inch, 1.0), 0.0254, 1e-12);
	CHECK_NEAR(ToMeters(LengthUnit::Foot, 1.0), 0.3048, 1e-12);
	CHECK_NEAR(FromMeters(LengthUnit::Millimeter, 0.1), 100.0, 1e-12);
	CHECK_NEAR(AngleFactor(AngleUnit::Degree) * 180.0, std::numbers::pi, 1e-12);
	CHECK(UnitSymbol(LengthUnit::Millimeter) == "mm");
	CHECK(AngleSymbol(AngleUnit::Degree) == "°");

	UnitSettings mm;
	mm.decimals = 2;
	CHECK(FormatQuantity(Quantity::Meters(0.1), mm) == "100,00 mm");
	CHECK(FormatQuantity(Quantity::Meters(-0.000001), mm) == "0,00 mm"); // jamais « -0,00 »
	mm.length = LengthUnit::Meter;
	mm.decimals = 1;
	CHECK(FormatQuantity(Quantity::Meters(0.1), mm) == "0,1 m");
	mm.length = LengthUnit::Inch;
	mm.decimals = 2;
	CHECK(FormatQuantity(Quantity::Meters(0.0254), mm) == "1,00 in");
	CHECK(FormatMeasurement(0.5, MeasureKind::Length, UnitSettings{}) == "500,00 mm");

	UnitSettings angles;
	angles.angle = AngleUnit::Degree;
	angles.decimals = 1;
	CHECK(FormatQuantity(Quantity::Radians(std::numbers::pi / 4.0), angles) == "45,0°");
	angles.angle = AngleUnit::Radian;
	angles.decimals = 3;
	CHECK(FormatQuantity(Quantity::Radians(0.5), angles) == "0,500 rad");

	UnitSettings areas;
	areas.length = LengthUnit::Centimeter;
	areas.decimals = 2;
	CHECK(FormatQuantity(Quantity::SquareMeters(0.01), areas) == "100,00 cm²");
	CHECK(FormatQuantity(Quantity::CubicMeters(0.001), areas) == "1000,00 cm³");
	CHECK(FormatQuantity(Quantity::Scalars(2.0), areas) == "2,00");
}

TEST(Units, ParseLengthsAnglesAndSurfaces) {
	UnitSettings mm;
	Result<Quantity, String> q = ParseQuantity("100mm", MeasureKind::Length, mm);
	REQUIRE(q.IsOk());
	CHECK(q.Value().kind == MeasureKind::Length);
	CHECK_NEAR(q.Value().si, 0.1, 1e-12);

	q = ParseQuantity("2,5 m", MeasureKind::Length, mm);
	REQUIRE(q.IsOk());
	CHECK_NEAR(q.Value().si, 2.5, 1e-12);

	q = ParseQuantity("2.5", MeasureKind::Length, mm); // nombre nu : unité d'affichage (mm)
	REQUIRE(q.IsOk());
	CHECK_NEAR(q.Value().si, 0.0025, 1e-12);
	UnitSettings m;
	m.length = LengthUnit::Meter;
	q = ParseQuantity("2.5", MeasureKind::Length, m);
	REQUIRE(q.IsOk());
	CHECK_NEAR(q.Value().si, 2.5, 1e-12);

	q = ParseQuantity("5 pieds", MeasureKind::Length, mm);
	REQUIRE(q.IsOk());
	CHECK_NEAR(q.Value().si, 1.524, 1e-12);

	q = ParseQuantity("5' 3\"", MeasureKind::Length, mm);
	REQUIRE(q.IsOk());
	CHECK_NEAR(q.Value().si, 1.6002, 1e-12);
	q = ParseQuantity("5 pieds 3 pouces", MeasureKind::Length, mm);
	REQUIRE(q.IsOk());
	CHECK_NEAR(q.Value().si, 1.6002, 1e-12);
	q = ParseQuantity("1.5 ft + 2 in", MeasureKind::Length, mm);
	REQUIRE(q.IsOk());
	CHECK_NEAR(q.Value().si, 0.508, 1e-12);

	q = ParseQuantity("45°", MeasureKind::Angle, mm);
	REQUIRE(q.IsOk());
	CHECK(q.Value().kind == MeasureKind::Angle);
	CHECK_NEAR(q.Value().si, std::numbers::pi / 4.0, 1e-12);
	q = ParseQuantity("45", MeasureKind::Angle, mm); // nombre nu : degrés par défaut
	REQUIRE(q.IsOk());
	CHECK_NEAR(q.Value().si, std::numbers::pi / 4.0, 1e-12);
	q = ParseQuantity("0.5rad", MeasureKind::Angle, mm);
	REQUIRE(q.IsOk());
	CHECK_NEAR(q.Value().si, 0.5, 1e-12);
	q = ParseQuantity("30 deg", MeasureKind::Angle, mm);
	REQUIRE(q.IsOk());
	CHECK_NEAR(q.Value().si, std::numbers::pi / 6.0, 1e-12);

	q = ParseQuantity("100 cm²", MeasureKind::Area, mm);
	REQUIRE(q.IsOk());
	CHECK(q.Value().kind == MeasureKind::Area);
	CHECK_NEAR(q.Value().si, 0.01, 1e-12);
	q = ParseQuantity("2 m * 3 m", MeasureKind::Area, mm);
	REQUIRE(q.IsOk());
	CHECK_NEAR(q.Value().si, 6.0, 1e-12);
	q = ParseQuantity("6 m² / 2 m", MeasureKind::Length, mm);
	REQUIRE(q.IsOk());
	CHECK_NEAR(q.Value().si, 3.0, 1e-12);
	q = ParseQuantity("10 m / 2 m", MeasureKind::Scalar, mm);
	REQUIRE(q.IsOk());
	CHECK_NEAR(q.Value().si, 5.0, 1e-12);
	q = ParseQuantity("2 * (3 m + 50 cm)", MeasureKind::Length, mm);
	REQUIRE(q.IsOk());
	CHECK_NEAR(q.Value().si, 7.0, 1e-12);
	q = ParseQuantity("2 + 3", MeasureKind::Length, mm); // calcul purement scalaire : mm d'affichage
	REQUIRE(q.IsOk());
	CHECK_NEAR(q.Value().si, 0.005, 1e-12);
	q = ParseQuantity("(2 m)^2", MeasureKind::Area, mm);
	REQUIRE(q.IsOk());
	CHECK_NEAR(q.Value().si, 4.0, 1e-12);
}

TEST(Units, FunctionsAndDimensionErrors) {
	UnitSettings mm;
	Result<Quantity, String> q = ParseQuantity("sqrt(4 m²)", MeasureKind::Length, mm);
	REQUIRE(q.IsOk());
	CHECK_NEAR(q.Value().si, 2.0, 1e-12);
	q = ParseQuantity("sin(30°)", MeasureKind::Scalar, mm);
	REQUIRE(q.IsOk());
	CHECK_NEAR(q.Value().si, 0.5, 1e-12);
	q = ParseQuantity("cos(1 rad)", MeasureKind::Scalar, mm);
	REQUIRE(q.IsOk());
	CHECK_NEAR(q.Value().si, std::cos(1.0), 1e-12);
	q = ParseQuantity("abs(-5 mm)", MeasureKind::Length, mm);
	REQUIRE(q.IsOk());
	CHECK_NEAR(q.Value().si, 0.005, 1e-12);

	CHECK(ParseQuantity("3 mm + 2°", MeasureKind::Length, mm).IsError());
	CHECK(ParseQuantity("3 mm + 2", MeasureKind::Length, mm).IsError()); // + exige la même dimension
	CHECK(ParseQuantity("2 m", MeasureKind::Angle, mm).IsError());
	CHECK(ParseQuantity("2", MeasureKind::Scalar, mm).IsError() == false); // scalaire nu valide
	CHECK(ParseQuantity("2 m", MeasureKind::Scalar, mm).IsError());
	CHECK(ParseQuantity("abc", MeasureKind::Length, mm).IsError());
	CHECK(ParseQuantity("2 +", MeasureKind::Length, mm).IsError());
	CHECK(ParseQuantity("1 / 0", MeasureKind::Scalar, mm).IsError());
	CHECK(ParseQuantity("2 m * 3 m * 4 m", MeasureKind::Area, mm).IsError()); // volume, pas surface
	CHECK(ParseQuantity("sqrt(-1 m²)", MeasureKind::Length, mm).IsError());
	CHECK(ParseQuantity("2 m ^ 0,5", MeasureKind::Length, mm).IsError());
	CHECK(ParseQuantity("", MeasureKind::Length, mm).IsError());
	// Un scalaire obtenu avec des unités ou des paramètres n'est pas converti implicitement.
	CHECK(ParseQuantity("sin(30°)", MeasureKind::Length, mm).IsError());
	CHECK(ParseQuantity("(3 m) / (1 m)", MeasureKind::Length, mm).IsError());
	CHECK(ParseQuantity("(3 m) / (1 m)", MeasureKind::Scalar, mm).IsOk());
}

TEST(Units, LiteralExpressionKeepsBareNumbersDimensionless) {
	Result<Quantity, String> q = EvaluateLiteralExpression("45");
	REQUIRE(q.IsOk());
	CHECK(q.Value().kind == MeasureKind::Scalar);
	CHECK_NEAR(q.Value().si, 45.0, 1e-12);

	q = EvaluateLiteralExpression("45°");
	REQUIRE(q.IsOk());
	CHECK(q.Value().kind == MeasureKind::Angle);
	CHECK_NEAR(q.Value().si, std::numbers::pi / 4.0, 1e-12);

	q = EvaluateLiteralExpression("120cm");
	REQUIRE(q.IsOk());
	CHECK(q.Value().kind == MeasureKind::Length);
	CHECK_NEAR(q.Value().si, 1.2, 1e-12);

	q = EvaluateLiteralExpression("2 + 3");
	REQUIRE(q.IsOk());
	CHECK(q.Value().kind == MeasureKind::Scalar);
	CHECK_NEAR(q.Value().si, 5.0, 1e-12);
}

TEST(Parameters, TableComputesDependentsAndIsTransactional) {
	ParameterTable table; // mm / degrés par défaut
	Result<ParameterId, String> largeur = table.Add("largeur", "120 mm", MeasureKind::Length);
	REQUIRE(largeur.IsOk());
	const ParameterId l = largeur.Value();
	CHECK_NEAR(table.Get(l)->si, 0.12, 1e-12);

	Result<ParameterId, String> hauteur = table.Add("hauteur", "2 * largeur + 5 mm", MeasureKind::Length);
	REQUIRE(hauteur.IsOk());
	const ParameterId h = hauteur.Value();
	CHECK_NEAR(table.Get(h)->si, 0.245, 1e-12);

	CHECK(table.Add("ratio", "largeur / largeur", MeasureKind::Length).IsError());
	Result<ParameterId, String> diagonale = table.Add("diagonale", "sqrt(largeur^2 + hauteur^2)", MeasureKind::Length);
	REQUIRE(diagonale.IsOk());
	const ParameterId d = diagonale.Value();
	CHECK_NEAR(table.Get(d)->si, std::hypot(0.12, 0.245), 1e-12);

	// Modifier la largeur met à jour toute la chaîne de dépendants.
	const uint64_t generation = table.Generation();
	CHECK(table.Set(l, "100").IsNone()); // nombre nu : 100 mm
	CHECK(table.Generation() == generation + 1);
	CHECK_NEAR(table.Get(l)->si, 0.1, 1e-12);
	CHECK_NEAR(table.Get(h)->si, 0.205, 1e-12);
	CHECK_NEAR(table.Get(d)->si, std::hypot(0.1, 0.205), 1e-12);

	const std::vector<ParameterId> dependents = table.DependentsOf(l);
	REQUIRE_EQ(dependents.size(), 2u);
	CHECK(dependents[0] == h);
	CHECK(dependents[1] == d);
	CHECK(table.DependentsOf(d).empty());

	// Expression invalide : rien ne bouge.
	const Quantity beforeH = table.Get(h).Unwrap();
	const String beforeExpr = table.All()[l].expression;
	CHECK(table.Set(l, "3°").IsSome());
	CHECK(table.All()[l].expression == beforeExpr);
	CHECK_NEAR(table.Get(l)->si, 0.1, 1e-12);
	CHECK_NEAR(table.Get(h)->si, beforeH.si, 1e-12);

	// Cycle : refusé, tout reste intact.
	CHECK(table.Set(l, "hauteur / 2").IsSome());
	CHECK(table.All()[l].expression == beforeExpr);
	CHECK_NEAR(table.Get(h)->si, beforeH.si, 1e-12);

	// Référence inconnue, nom invalide, doublon.
	CHECK(table.Set(h, "inconnue + 1 mm").IsSome());
	CHECK(table.Add("x", "1 m", MeasureKind::Length).IsOk());
	CHECK(table.Add("x", "2 m", MeasureKind::Length).IsError());
	CHECK(table.Add("2x", "1 m", MeasureKind::Length).IsError());
	CHECK(table.Add("y", "x + 1 m", MeasureKind::Length).IsOk());
	CHECK(table.Set(table.Find("y").Unwrap(), "z + 1 m").IsSome());
	CHECK(table.Find("z").IsNone());
	CHECK(table.Get(table.Find("y").Unwrap())->si == 2.0);
}

TEST(Parameters, UnitsAnglesAndDisplaySettings) {
	UnitSettings meters;
	meters.length = LengthUnit::Meter;
	ParameterTable table(meters);
	Result<ParameterId, String> p = table.Add("portee", "2,5", MeasureKind::Length);
	REQUIRE(p.IsOk());
	CHECK_NEAR(table.Get(p.Value())->si, 2.5, 1e-12);

	Result<ParameterId, String> angle = table.Add("inclinaison", "90°", MeasureKind::Angle);
	REQUIRE(angle.IsOk());
	CHECK_NEAR(table.Get(angle.Value())->si, std::numbers::pi / 2.0, 1e-12);
	CHECK(table.Set(angle.Value(), "45").IsNone()); // degrés par défaut
	CHECK_NEAR(table.Get(angle.Value())->si, std::numbers::pi / 4.0, 1e-12);
	CHECK(table.Set(angle.Value(), "0.5 rad").IsNone());
	CHECK_NEAR(table.Get(angle.Value())->si, 0.5, 1e-12);

	Result<ParameterId, String> area = table.Add("aire", "portee * largeur", MeasureKind::Area);
	CHECK(area.IsError()); // largeur n'existe pas dans cette table
	Result<ParameterId, String> cote = table.Add("cote", "300 mm", MeasureKind::Length);
	REQUIRE(cote.IsOk());
	area = table.Add("aire", "portee * cote", MeasureKind::Area);
	REQUIRE(area.IsOk());
	CHECK_NEAR(table.Get(area.Value())->si, 2.5 * 0.3, 1e-12);

	CHECK(table.Set(cote.Value(), "400 mm").IsNone());
	CHECK_NEAR(table.Get(area.Value())->si, 1.0, 1e-12);
	CHECK(table.Get(ParameterId(999)).IsNone());
	CHECK(table.Set(ParameterId(999), "1 m").IsSome());
	CHECK(table.Find("inconnu").IsNone());
}
