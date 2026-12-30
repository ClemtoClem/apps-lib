// Tests de l'extrusion des profils d'esquisse : solides fermés, trous, hauteur négative,
// plans inclinés et volumes.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

#include <sandbox/modeling/sketch/extrude.hpp>
#include <sandbox/modeling/sketch/profile.hpp>
#include <sandbox/modeling/triangulate.hpp>

using namespace modeling;
using namespace modeling::sketch;

namespace {

std::vector<CurveId> AddRectangle(Sketch &s, double x, double y, double width, double height) {
	const PointId a = s.AddPoint({x, y});
	const PointId b = s.AddPoint({x + width, y});
	const PointId c = s.AddPoint({x + width, y + height});
	const PointId d = s.AddPoint({x, y + height});
	return {s.AddLine(a, b), s.AddLine(b, c), s.AddLine(c, d), s.AddLine(d, a)};
}

std::vector<CurveId> AddPolygon(Sketch &s, const std::vector<Vec2d> &points) {
	std::vector<PointId> ids;
	for (const Vec2d &p : points)
		ids.push_back(s.AddPoint(p));
	std::vector<CurveId> lines;
	for (size_t i = 0; i < ids.size(); ++i)
		lines.push_back(s.AddLine(ids[i], ids[(i + 1) % ids.size()]));
	return lines;
}

double Volume(const Model &m) {
	const MeshData mesh = BuildMesh(m);
	double v = 0.0;
	for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
		const Vec3 &a = mesh.positions[mesh.indices[i]], &b = mesh.positions[mesh.indices[i + 1]],
				   &c = mesh.positions[mesh.indices[i + 2]];
		v += static_cast<double>(a.Dot(b.Cross(c))) / 6.0;
	}
	return v;
}

bool Closed(const Model &m) {
	for (size_t e = 0; e < m.Edges().size(); ++e)
		if (m.Edges()[e].alive && m.FacesOfEdge(EdgeId(e)).size() != 2)
			return false;
	return m.FaceCount() > 0;
}

} // namespace

TEST(Extrude, RectangleProfileBecomesClosedSolidBothDirections) {
	const PlaneFrame ground = PlaneFrame::FromOriginNormal({0.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
	Sketch sketch;
	(void)AddRectangle(sketch, 0.0, 0.0, 0.1, 0.06);
	const ProfileSet profiles = FindProfiles(sketch);
	REQUIRE_EQ(profiles.profiles.size(), 1u);

	Result<Model, String> up = ExtrudeProfile(profiles.profiles[0], ground, 0.2);
	REQUIRE(up.IsOk());
	CHECK(Closed(up.Value()));
	CHECK_EQ(up.Value().FaceCount(), 6u);
	CHECK_NEAR(Volume(up.Value()), 0.1 * 0.06 * 0.2, 1e-7);
	const math::FAABB upBox = up.Value().Bounds();
	CHECK_NEAR(upBox.min.y, 0.0, 1e-6f);
	CHECK_NEAR(upBox.max.y, 0.2, 1e-6f);
	CHECK_NEAR(upBox.min.x, 0.0, 1e-6f);
	CHECK_NEAR(upBox.max.x, 0.1, 1e-6f);
	CHECK_NEAR(upBox.min.z, -0.06, 1e-6f); // v = −Z pour le plan au sol
	CHECK_NEAR(upBox.max.z, 0.0, 1e-6f);
	// Le solide est bien orienté vers l'extérieur (volume signé positif).
	CHECK(Volume(up.Value()) > 0.0);

	Result<Model, String> down = ExtrudeProfile(profiles.profiles[0], ground, -0.2);
	REQUIRE(down.IsOk());
	CHECK(Closed(down.Value()));
	CHECK_NEAR(Volume(down.Value()), 0.1 * 0.06 * 0.2, 1e-7);
	const math::FAABB downBox = down.Value().Bounds();
	CHECK_NEAR(downBox.min.y, -0.2, 1e-6f);
	CHECK_NEAR(downBox.max.y, 0.0, 1e-6f);

	CHECK(ExtrudeProfile(profiles.profiles[0], ground, 0.0).IsError());
	CHECK(ExtrudeProfile(Profile{}, ground, 1.0).IsError());
}

TEST(Extrude, RingProfileHoleBecomesSolidWithInnerWalls) {
	const PlaneFrame ground = PlaneFrame::FromOriginNormal({0.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
	Sketch sketch;
	(void)AddRectangle(sketch, 0.0, 0.0, 0.2, 0.1);
	const PointId center = sketch.AddPoint({0.1, 0.05});
	const PointId rim = sketch.AddPoint({0.13, 0.05});
	const CurveId circle = sketch.AddCircle(center, rim);
	const ProfileSet profiles = FindProfiles(sketch);
	REQUIRE_EQ(profiles.profiles.size(), 2u);
	const Profile &ring = profiles.profiles[0]; // rectangle percé du cercle
	REQUIRE_EQ(ring.holes.size(), 1u);
	REQUIRE(std::find(ring.sources.begin(), ring.sources.end(), circle) != ring.sources.end());

	const double height = 0.1;
	Result<Model, String> solid = ExtrudeProfile(ring, ground, height);
	REQUIRE(solid.IsOk());
	CHECK(Closed(solid.Value()));
	// 2 faces (fond, dessus) + 4 flancs extérieurs + 48 flancs du trou.
	CHECK_EQ(solid.Value().FaceCount(), 2u + 4u + 48u);
	const double expected = ring.area * height;
	CHECK_NEAR(Volume(solid.Value()), expected, 1e-7);
	CHECK(Volume(solid.Value()) < 0.2 * 0.1 * height); // le trou retire bien de la matière
	// Le profil circulaire intérieur reste extrudable séparément (bossage).
	REQUIRE_EQ(profiles.profiles.size(), 2u);
	Result<Model, String> boss = ExtrudeProfile(profiles.profiles[1], ground, height);
	REQUIRE(boss.IsOk());
	CHECK(Closed(boss.Value()));
	const double expectedCircle = std::numbers::pi * 0.03 * 0.03 * height;
	CHECK_NEAR(Volume(boss.Value()), profiles.profiles[1].area * height, 1e-8);
	CHECK_NEAR(Volume(boss.Value()), expectedCircle, 2e-5);
}

TEST(Extrude, TiltedPlaneConcaveProfileKeepsPrecisionAndClosure) {
	// Mur vertical : normale +Z, u = +X, v = +Y ; origine décalée.
	const PlaneFrame wall = PlaneFrame::FromOriginNormal({1.0, 2.0, 3.0}, {0.0, 0.0, 1.0});
	Sketch sketch;
	// Polygone en L (concave), 0,4 × 0,3 moins un coin de 0,2 × 0,1 → aire 0,10 m².
	(void)AddPolygon(sketch, {{0.0, 0.0}, {0.4, 0.0}, {0.4, 0.2}, {0.2, 0.2}, {0.2, 0.3}, {0.0, 0.3}});
	const ProfileSet profiles = FindProfiles(sketch);
	REQUIRE_EQ(profiles.profiles.size(), 1u);
	CHECK_NEAR(profiles.profiles[0].area, 0.1, 1e-12);

	Result<Model, String> solid = ExtrudeProfile(profiles.profiles[0], wall, 0.25);
	REQUIRE(solid.IsOk());
	CHECK(Closed(solid.Value()));
	CHECK_NEAR(Volume(solid.Value()), 0.1 * 0.25, 1e-7);
	const math::FAABB box = solid.Value().Bounds();
	CHECK_NEAR(box.min.x, 1.0, 1e-6f);
	CHECK_NEAR(box.max.x, 1.4, 1e-6f);
	CHECK_NEAR(box.min.y, 2.0, 1e-6f);
	CHECK_NEAR(box.max.y, 2.3, 1e-6f);
	CHECK_NEAR(box.min.z, 3.0, 1e-6f);
	CHECK_NEAR(box.max.z, 3.25, 1e-6f);
}
