// Tests d'engine.physics : surfaces (distance signée, intérieur, recouvrement, sortie, aimant, habillage).
#include <cpp-maker/test.hpp>

#include <cmath>
#include <numbers>
#include <vector>

#include <physics/surface.hpp>

using namespace physics;
using math::FVector3;

namespace {

Surface Cube(const FVector3 &c, const FVector3 &half) {
	std::vector<FVector3> v;
	for (int i = 0; i < 8; ++i)
		v.push_back(c + FVector3{i & 1 ? half.x : -half.x, i & 2 ? half.y : -half.y, i & 4 ? half.z : -half.z});
	return Surface(std::move(v), {0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6, 0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5, 0, 1, 5, 0, 5, 4, 2, 6, 7, 2, 7, 3});
}

Surface Ball(const FVector3 &c, float r, uint32_t rings = 16, uint32_t sides = 24) {
	std::vector<FVector3> v;
	std::vector<uint32_t> t;
	for (uint32_t i = 0; i <= rings; ++i)
		for (uint32_t k = 0; k < sides; ++k) {
			const float a = std::numbers::pi_v<float> * float(i) / float(rings), b = 2.f * std::numbers::pi_v<float> * float(k) / float(sides);
			v.push_back(c + FVector3{std::sin(a) * std::cos(b), std::cos(a), -std::sin(a) * std::sin(b)} * r);
		}
	for (uint32_t i = 0; i < rings; ++i)
		for (uint32_t k = 0; k < sides; ++k) {
			const uint32_t p = i * sides + k, q = i * sides + (k + 1) % sides;
			t.insert(t.end(), {p, p + sides, q + sides, p, q + sides, q});
		}
	return Surface(std::move(v), std::move(t));
}

} // namespace

TEST(Surface_SignedDistanceOfACube) {
	const Surface cube = Cube({}, FVector3(1.f));
	CHECK(cube.Contains({0.2f, -0.3f, 0.9f}));
	CHECK(!cube.Contains({1.1f, 0.f, 0.f}));
	CHECK(std::abs(cube.SignedDistance({0.f, 3.f, 0.f}) - 2.f) < 1e-4f);
	CHECK(std::abs(cube.SignedDistance({0.f, 0.75f, 0.f}) + 0.25f) < 1e-4f);
	const auto near = cube.Closest({2.f, 0.5f, 0.25f});
	REQUIRE(near.has_value());
	CHECK(near->normal.x > 0.99f && near->point.Distance({1.f, 0.5f, 0.25f}) < 1e-4f);
	CHECK(!cube.Closest({5.f, 0.f, 0.f}, 1.f));
	CHECK(Surface{}.Empty() && !Surface{}.Closest({}) && !Surface{}.Contains({}));
}

TEST(Surface_WindingMatchesTheBallEverywhere) {
	const Surface ball = Ball({}, 1.f);
	int wrong = 0;
	for (int i = 0; i < 4000; ++i) {
		const auto at = [i](int k) { return float((i * (7919 + k * 104729)) % 2000) / 1000.f * 1.4f - 1.4f; };
		const FVector3 p{at(1), at(2), at(3)};
		if (const float r = p.Length(); std::abs(r - 1.f) > 0.03f)
			wrong += ball.Contains(p) != (r < 1.f);
	}
	CHECK_EQ(wrong, 0);
}

TEST(Surface_ContainsSurvivesOverlappingVolumes) { // un corps est fait de plusieurs volumes qui se recouvrent
	const Surface a = Cube({}, FVector3(1.f)), b = Cube({1.f, 0.f, 0.f}, FVector3(1.f));
	std::vector<FVector3> v(a.Vertices().begin(), a.Vertices().end());
	std::vector<uint32_t> t(a.Indices().begin(), a.Indices().end());
	v.insert(v.end(), b.Vertices().begin(), b.Vertices().end());
	for (const uint32_t i : b.Indices())
		t.push_back(i + 8);
	const Surface both(std::move(v), std::move(t));
	CHECK(both.Contains({0.5f, 0.f, 0.f})); // la parité répondrait « dehors »
	CHECK(both.Winding({0.5f, 0.f, 0.f}) > 1.5f);
	CHECK(both.Contains({1.8f, 0.f, 0.f}) && !both.Contains({2.2f, 0.f, 0.f}));
}

TEST(Surface_OverlapNamesTheTrianglesInside) {
	const Surface cube = Cube({}, FVector3(1.f));
	CHECK(!Overlap(cube, Cube({3.f, 0.f, 0.f}, FVector3(1.f))).Any());
	CHECK(!Overlap(cube, Cube({2.f, 0.f, 0.f}, FVector3(1.f))).Any()); // posés l'un contre l'autre
	const SurfaceOverlap deep = Overlap(cube, Ball({1.3f, 0.f, 0.f}, 0.5f));
	CHECK(deep.Any() && deep.depth > 0.1f && deep.depth < 0.25f);
	CHECK(deep.b.size() < Ball({}, 0.5f).TriangleCount()); // la moitié restée dehors n'est pas citée
	const SurfaceOverlap rod = Overlap(cube, Cube({}, {0.05f, 4.f, 0.05f})); // une tige traverse sans sommet dedans
	CHECK(!rod.a.empty() && !rod.b.empty());
	CHECK(Overlap(cube, Cube({}, FVector3(0.2f))).Any()); // entièrement avalé
	CHECK(!Overlap(cube, Ball({1.495f, 0.f, 0.f}, 0.5f), 0.01f).Any()); // effleuré : sous la tolérance
	CHECK(Overlap(cube, Ball({1.47f, 0.f, 0.f}, 0.5f), 0.01f).Any());
}

TEST(Surface_SeparationTakesTheShortWayOut) {
	const Surface cube = Cube({}, FVector3(1.f));
	const auto none = Separation(Cube({3.f, 0.f, 0.f}, FVector3(0.5f)), cube);
	REQUIRE(none.has_value());
	CHECK(none->Length() == 0.f);
	const Surface ear = Cube({0.1f, 1.3f, 0.f}, FVector3(0.4f));
	const auto out = Separation(ear, cube);
	REQUIRE(out.has_value());
	CHECK(out->y > 0.08f && out->Length() < 0.12f);
	CHECK(!Separation(ear, cube, 1e-3f, 0.02f)); // trop loin pour cette limite
}

TEST(Surface_PushOutKeepsTheMargin) {
	const Surface ball = Ball({}, 1.f);
	std::vector<FVector3> cloth{{0.5f, 0.f, 0.f}, {1.005f, 0.f, 0.f}, {1.5f, 0.f, 0.f}};
	CHECK_EQ(PushOut(cloth, ball, 0.02f), size_t{2});
	CHECK(ball.SignedDistance(cloth[0]) > 0.019f && ball.SignedDistance(cloth[1]) > 0.019f);
	CHECK(cloth[2].x == 1.5f);
}

TEST(Surface_SnapStandsOnTheFace) {
	const Surface cube = Cube({}, FVector3(1.f));
	const auto f = SnapTo(cube, {0.3f, 1.2f, -0.2f}, 0.5f);
	REQUIRE(f.has_value());
	CHECK(f->up.y > 0.99f && f->forward.z > 0.99f && f->right.x > 0.99f);
	CHECK(f->Place({0.f, 0.5f, 0.f}).Distance({0.3f, 1.5f, -0.2f}) < 1e-4f);
	CHECK(!SnapTo(cube, {0.f, 2.f, 0.f}, 0.5f));
	const auto side = SnapTo(cube, {0.f, 0.f, 1.1f}, 0.5f); // la direction voulue sort de la face
	REQUIRE(side.has_value());
	CHECK(std::abs(side->forward.Dot(side->up)) < 1e-4f && std::abs(side->right.Length() - 1.f) < 1e-4f);
}

TEST(Surface_ClothFollowsTheBody) {
	const Surface body = Ball({}, 1.f);
	const std::vector<FVector3> cloth{{1.05f, 0.1f, 0.f}, {0.f, 1.1f, 0.2f}, {-0.7f, -0.8f, 0.1f}};
	const auto bound = BindTo(cloth, body);
	std::vector<FVector3> placed(cloth.size());
	FollowSurface(bound, body.Vertices(), placed);
	for (size_t i = 0; i < cloth.size(); ++i)
		CHECK(placed[i].Distance(cloth[i]) < 1e-3f);
	std::vector<FVector3> moved(body.Vertices().begin(), body.Vertices().end());
	for (FVector3 &p : moved) // un quart de tour autour de Z, et le corps enfle
		p = FVector3{-p.y, p.x, p.z} * 1.5f;
	FollowSurface(bound, moved, placed);
	const Surface swollen(moved, {body.Indices().begin(), body.Indices().end()});
	for (size_t i = 0; i < cloth.size(); ++i) {
		CHECK(!swollen.Contains(placed[i]));
		CHECK(std::abs(swollen.SignedDistance(placed[i]) - body.SignedDistance(cloth[i])) < 0.02f);
	}
}
