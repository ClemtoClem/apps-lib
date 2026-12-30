// Tests de la révolution de profils d'esquisse autour de l'axe local v (u = 0).
#include <cpp-maker/test.hpp>

#include <cmath>
#include <numbers>
#include <vector>

#include <sandbox/modeling/sketch/revolve.hpp>
#include <sandbox/modeling/triangulate.hpp>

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
	if (m.FaceCount() == 0)
		return false;
	for (size_t e = 0; e < m.Edges().size(); ++e)
		if (m.Edges()[e].alive && m.FacesOfEdge(EdgeId(e)).size() != 2)
			return false;
	return true;
}

} // namespace

TEST(Revolve, RectangleTouchingAxisBecomesClosedCylinder) {
	const PlaneFrame ground = PlaneFrame::FromOriginNormal({0.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
	Sketch sketch;
	(void)AddPolygon(sketch, {{0.0, 0.0}, {0.05, 0.0}, {0.05, 0.1}, {0.0, 0.1}});
	const ProfileSet profiles = FindProfiles(sketch);
	REQUIRE_EQ(profiles.profiles.size(), 1u);

	Result<Model, String> solid = RevolveProfile(profiles.profiles[0], ground, {.segments = 48});
	REQUIRE(solid.IsOk());
	CHECK(Closed(solid.Value()));
	const double expected = std::numbers::pi * 0.05 * 0.05 * 0.1;
	CHECK_NEAR(Volume(solid.Value()), expected, 2e-5);
	CHECK(Volume(solid.Value()) > 0.0); // orientation extérieure
}

TEST(Revolve, PartialAngleClosesWithEndCaps) {
	const PlaneFrame ground = PlaneFrame::FromOriginNormal({0.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
	Sketch sketch;
	(void)AddPolygon(sketch, {{0.0, 0.0}, {0.05, 0.0}, {0.05, 0.1}, {0.0, 0.1}});
	const ProfileSet profiles = FindProfiles(sketch);
	REQUIRE_EQ(profiles.profiles.size(), 1u);
	const double full = std::numbers::pi * 0.05 * 0.05 * 0.1;
	for (const double fraction : {0.5, 0.25}) {
		RevolveProfileOptions options;
		options.segments = 32;
		options.angle = 2.0 * std::numbers::pi * fraction;
		Result<Model, String> solid = RevolveProfile(profiles.profiles[0], ground, options);
		REQUIRE(solid.IsOk());
		CHECK(Closed(solid.Value()));
		CHECK_NEAR(Volume(solid.Value()), full * fraction, 3e-5);
	}
	RevolveProfileOptions invalid;
	invalid.angle = 0.0;
	CHECK(RevolveProfile(profiles.profiles[0], ground, invalid).IsError());
}

TEST(Revolve, DetachedProfileBecomesTorusAndInvalidProfilesAreRejected) {
	const PlaneFrame ground = PlaneFrame::FromOriginNormal({0.0, 0.0, 0.0}, {0.0, 1.0, 0.0});
	Sketch sketch;
	(void)AddPolygon(sketch, {{0.2, 0.0}, {0.25, 0.0}, {0.25, 0.05}, {0.2, 0.05}});
	const ProfileSet profiles = FindProfiles(sketch);
	REQUIRE_EQ(profiles.profiles.size(), 1u);
	Result<Model, String> solid = RevolveProfile(profiles.profiles[0], ground, {.segments = 64});
	REQUIRE(solid.IsOk());
	CHECK(Closed(solid.Value()));
	// Anneau à section rectangulaire : volume = 2π R × aire de la section (R = rayon moyen 0,225).
	const double expected = 2.0 * std::numbers::pi * 0.225 * (0.05 * 0.05);
	CHECK_NEAR(Volume(solid.Value()), expected, 4e-4);

	Sketch negative;
	(void)AddPolygon(negative, {{-0.2, 0.0}, {-0.1, 0.0}, {-0.1, 0.05}, {-0.2, 0.05}});
	const ProfileSet negativeProfiles = FindProfiles(negative);
	REQUIRE_EQ(negativeProfiles.profiles.size(), 1u);
	CHECK(RevolveProfile(negativeProfiles.profiles[0], ground).IsError());

	// Profil à trous refusé pour l'instant.
	Sketch holed;
	(void)AddPolygon(holed, {{0.0, 0.0}, {0.2, 0.0}, {0.2, 0.1}, {0.0, 0.1}});
	const PointId center = holed.AddPoint({0.1, 0.05});
	const PointId rim = holed.AddPoint({0.12, 0.05});
	(void)holed.AddCircle(center, rim);
	const ProfileSet holedProfiles = FindProfiles(holed);
	REQUIRE(!holedProfiles.profiles.empty());
	CHECK(RevolveProfile(holedProfiles.profiles[0], ground).IsError());
}
