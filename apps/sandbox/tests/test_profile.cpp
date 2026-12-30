// Tests de la détection de profils fermés : faces élémentaires, intersections, trous,
// courbes ouvertes et courbes de construction.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

#include <sandbox/modeling/sketch/profile.hpp>
#include <sandbox/modeling/sketch/sketch.hpp>

using namespace modeling;
using namespace modeling::sketch;

namespace {

std::vector<CurveId> AddPolygon(Sketch &s, const std::vector<Vec2d> &points) {
	std::vector<PointId> ids;
	for (const Vec2d &p : points)
		ids.push_back(s.AddPoint(p));
	std::vector<CurveId> lines;
	for (size_t i = 0; i < ids.size(); ++i)
		lines.push_back(s.AddLine(ids[i], ids[(i + 1) % ids.size()]));
	return lines;
}

std::vector<CurveId> AddRectangle(Sketch &s, double x, double y, double width, double height) {
	return AddPolygon(s, {{x, y}, {x + width, y}, {x + width, y + height}, {x, y + height}});
}

double PolygonArea(const Vec2d &center, double radius, int segments) {
	ProfileLoop loop;
	for (int i = 0; i < segments; ++i) {
		const double angle = 2.0 * std::numbers::pi * static_cast<double>(i) / static_cast<double>(segments);
		loop.points.push_back(center + Vec2d{std::cos(angle), std::sin(angle)} * radius);
	}
	return loop.Area();
}

} // namespace

TEST(Profile, RectangleWithDanglingTailAndConstructionLine) {
	Sketch s;
	(void)AddRectangle(s, 0.0, 0.0, 0.1, 0.06);
	const PointId tailEnd = s.AddPoint({0.15, 0.1});
	const CurveId tail = s.AddLine(s.points[1].id, tailEnd); // partir du coin (0.1, 0)
	const PointId c0 = s.AddPoint({0.02, 0.02});
	const PointId c1 = s.AddPoint({0.08, 0.02});
	const CurveId construction = s.AddLine(c0, c1, true);

	const ProfileSet set = FindProfiles(s);
	REQUIRE_EQ(set.profiles.size(), 1u);
	const Profile &profile = set.profiles[0];
	CHECK(profile.holes.empty());
	CHECK_EQ(profile.outer.points.size(), 4u);
	CHECK_NEAR(profile.area, 0.006, 1e-9);
	CHECK(profile.outer.SignedArea() > 0.0); // extérieur en sens trigonométrique
	CHECK(std::find(set.openCurves.begin(), set.openCurves.end(), tail) != set.openCurves.end());
	CHECK(std::find(set.openCurves.begin(), set.openCurves.end(), construction) == set.openCurves.end());
}

TEST(Profile, CircleInsideRectangleBecomesHoleAndRemainsAProfile) {
	Sketch s;
	(void)AddRectangle(s, 0.0, 0.0, 0.2, 0.1);
	const PointId center = s.AddPoint({0.1, 0.05});
	const PointId rim = s.AddPoint({0.13, 0.05});
	const CurveId circle = s.AddCircle(center, rim);

	const ProfileSet set = FindProfiles(s);
	REQUIRE_EQ(set.profiles.size(), 2u);
	const double radius = 0.03;
	const double circleArea = PolygonArea({0.1, 0.05}, radius, 48);

	// Le plus grand profil est le rectangle percé ; le second est le disque intérieur.
	const Profile &outer = set.profiles[0];
	CHECK(outer.holes.size() == 1u);
	CHECK_EQ(outer.outer.points.size(), 4u);
	CHECK(outer.holes[0].SignedArea() < 0.0); // trou en sens horaire
	CHECK_NEAR(outer.area, 0.02 - circleArea, 1e-9);
	CHECK(std::find(outer.sources.begin(), outer.sources.end(), circle) != outer.sources.end());
	const Profile &inner = set.profiles[1];
	CHECK(inner.holes.empty());
	CHECK_NEAR(inner.area, circleArea, 1e-9);
	// Les deux faces partitionnent le rectangle : la somme des aires nettes le retrouve.
	CHECK_NEAR(outer.area + inner.area, 0.02, 1e-9);
}

TEST(Profile, CrossingLinesSplitTheFaceIntoRegions) {
	Sketch s;
	(void)AddRectangle(s, 0.0, 0.0, 0.1, 0.1);
	const PointId h0 = s.AddPoint({0.0, 0.05});
	const PointId h1 = s.AddPoint({0.1, 0.05});
	(void)s.AddLine(h0, h1);
	const PointId v0 = s.AddPoint({0.05, 0.0});
	const PointId v1 = s.AddPoint({0.05, 0.1});
	(void)s.AddLine(v0, v1);

	const ProfileSet set = FindProfiles(s);
	REQUIRE_EQ(set.profiles.size(), 4u);
	double total = 0.0;
	for (const Profile &profile : set.profiles) {
		CHECK(profile.holes.empty());
		CHECK_NEAR(profile.area, 0.0025, 1e-9);
		total += profile.area;
	}
	CHECK_NEAR(total, 0.01, 1e-9);
	CHECK(set.openCurves.empty());
}

TEST(Profile, ConcavePolygonAndNestedDisconnectedRectangles) {
	Sketch concave;
	(void)AddPolygon(concave, {{0.0, 0.0}, {0.2, 0.0}, {0.2, 0.1}, {0.1, 0.1}, {0.1, 0.2}, {0.0, 0.2}});
	ProfileSet set = FindProfiles(concave);
	REQUIRE_EQ(set.profiles.size(), 1u);
	CHECK_EQ(set.profiles[0].outer.points.size(), 6u);
	CHECK_NEAR(set.profiles[0].area, 0.03, 1e-9);

	Sketch nested;
	(void)AddRectangle(nested, 0.0, 0.0, 0.3, 0.2);
	(void)AddRectangle(nested, 0.1, 0.05, 0.1, 0.1);
	set = FindProfiles(nested);
	REQUIRE_EQ(set.profiles.size(), 2u);
	const Profile &outer = set.profiles[0];
	CHECK_EQ(outer.outer.points.size(), 4u);
	REQUIRE_EQ(outer.holes.size(), 1u);
	CHECK_NEAR(outer.area, 0.06 - 0.01, 1e-9);
	CHECK_NEAR(set.profiles[1].area, 0.01, 1e-9);
	CHECK(set.profiles[1].holes.empty());
}

TEST(Profile, OpenCurvesProduceNoProfile) {
	Sketch s;
	const PointId a = s.AddPoint({0.0, 0.0});
	const PointId b = s.AddPoint({1.0, 0.0});
	const CurveId line = s.AddLine(a, b);
	const PointId c = s.AddPoint({0.2, 0.0});
	const PointId rim = s.AddPoint({0.3, 0.0});
	const CurveId circle = s.AddCircle(c, rim, true); // construction : ignoré
	ProfileSet set = FindProfiles(s);
	CHECK(set.profiles.empty());
	REQUIRE_EQ(set.openCurves.size(), 1u);
	CHECK_EQ(set.openCurves[0], line);
	CHECK(std::find(set.openCurves.begin(), set.openCurves.end(), circle) == set.openCurves.end());
}
