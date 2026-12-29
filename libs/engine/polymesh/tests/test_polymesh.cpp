// Tests d'engine.polymesh : formes, sélection, modification, sculpture, dépliage.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <cmath>
#include <numeric>

#include <polymesh/obj.hpp>
#include <polymesh/polymesh.hpp>

using namespace polymesh;

namespace {

float Volume(const Mesh &m) { // positif : faces tournées vers l'extérieur
	float v = 0.f;
	const auto t = m.Triangles();
	for (size_t i = 0; i < t.size(); i += 3)
		v += m.points[t[i]].Dot(m.points[t[i + 1]].Cross(m.points[t[i + 2]])) / 6.f;
	return v;
}
bool Sound(const Mesh &m) {
	for (Index f = 0; f < m.faces.size(); ++f) {
		const Face &x = m.faces[f];
		if (x.points.size() < 3 || x.uv.size() != x.points.size() || std::ranges::any_of(x.points, [&](Index p) { return p >= m.points.size(); }))
			return false;
	}
	return true;
}
std::vector<Index> All(size_t n) {
	std::vector<Index> v(n);
	std::iota(v.begin(), v.end(), Index(0));
	return v;
}
Index TopFace(const Mesh &m) {
	Index best = 0;
	for (Index f = 0; f < m.faces.size(); ++f)
		if (m.FaceNormal(f).y > 0.9f && m.FaceCenter(f).y >= m.FaceCenter(best).y)
			best = f;
	return best;
}

} // namespace

TEST(Polymesh_PrimitivesAreClosedAndFaceOutwards) {
	for (int k = 0; k < int(Primitive::Count); ++k) {
		const Mesh m = MakePrimitive(Primitive(k));
		CHECK(Sound(m) && !m.Empty());
		if (Primitive(k) == Primitive::Plane)
			continue;
		CHECK(m.OpenEdges().empty());
		CHECK(Volume(m) > 0.01f);
		const auto e = m.Bounds().Extent();
		CHECK(std::max({e.x, e.y, e.z}) < 0.5001f && std::max({e.x, e.y, e.z}) > 0.49f);
	}
	CHECK(std::abs(Volume(MakePrimitive(Primitive::Box)) - 1.f) < 1e-5f);
	CHECK(MakePrimitive(Primitive::Plane).FaceNormal(0).y > 0.99f);
}

TEST(Polymesh_ExtrudeAddsVolumeAndStaysClosed) {
	Mesh m = MakePrimitive(Primitive::Box);
	const Index top = TopFace(m);
	const auto made = Extrude(m, std::span(&top, 1), 0.5f);
	REQUIRE(made.size() == 1);
	CHECK(Sound(m) && m.OpenEdges().empty());
	CHECK_EQ(m.faces.size(), size_t{10});
	CHECK(std::abs(Volume(m) - 1.5f) < 1e-5f);
	const auto both = Subdivide(m, made); // un bloc de faces voisines n'a pas de cloison entre elles
	(void)Extrude(m, both, 0.25f);
	CHECK(m.OpenEdges().empty() && std::abs(Volume(m) - 1.75f) < 1e-4f);
}

TEST(Polymesh_InsetAndSubdivideKeepTheShape) {
	Mesh m = MakePrimitive(Primitive::Box);
	(void)Inset(m, All(6), 0.3f);
	CHECK(m.OpenEdges().empty() && m.faces.size() == 30 && std::abs(Volume(m) - 1.f) < 1e-5f);
	m = MakePrimitive(Primitive::Box);
	const Index one = 0;
	(void)Subdivide(m, std::span(&one, 1));
	CHECK(Sound(m) && m.OpenEdges().empty()); // les voisines gagnent les milieux : pas de fente
	CHECK(std::abs(Volume(m) - 1.f) < 1e-5f);
}

TEST(Polymesh_SmoothRoundsTheBox) {
	Mesh m = MakePrimitive(Primitive::Box);
	Smooth(m), Smooth(m);
	CHECK(m.OpenEdges().empty() && m.faces.size() == 96);
	CHECK(Volume(m) > 0.3f && Volume(m) < 0.8f);
	Mesh sheet = MakePrimitive(Primitive::Plane); // un bord ouvert garde ses coins
	Smooth(sheet);
	CHECK(sheet.points[0].Distance({-0.5f, 0.f, 0.5f}) < 1e-5f || sheet.points[0].LengthSq() < 0.51f);
	CHECK(Sound(sheet));
}

TEST(Polymesh_LoopCutGoesAllTheWayRound) {
	Mesh m = MakePrimitive(Primitive::Cylinder, {.sides = 12});
	Edge upright{};
	for (const Edge &e : m.Edges())
		if (std::abs(m.points[e.first].y - m.points[e.second].y) > 0.9f)
			upright = m.points[e.first].y < m.points[e.second].y ? e : Edge{e.second, e.first};
	CHECK_EQ(EdgeRing(m, upright).size(), size_t{12});
	const auto made = LoopCut(m, upright, 0.25f);
	CHECK_EQ(made.size(), size_t{12});
	for (const Index i : made)
		CHECK(std::abs(m.points[i].y + 0.25f) < 1e-5f);
	CHECK(m.OpenEdges().empty() && Sound(m));
	Mesh sheet = MakePrimitive(Primitive::Plane); // d'un bord à l'autre
	CHECK_EQ(LoopCut(sheet, {0, 1}).size(), size_t{2});
	CHECK_EQ(sheet.faces.size(), size_t{2});
}

TEST(Polymesh_DeleteFillWeldAndMerge) {
	Mesh m = MakePrimitive(Primitive::Box);
	const Index top = TopFace(m);
	DeleteFaces(m, std::span(&top, 1));
	CHECK_EQ(m.OpenEdges().size(), size_t{4});
	const auto filled = FillHoles(m);
	CHECK(filled.size() == 1 && m.OpenEdges().empty() && std::abs(Volume(m) - 1.f) < 1e-5f);
	Mesh twice = m;
	(void)Append(twice, m);
	CHECK_EQ(twice.points.size(), size_t{16});
	CHECK_EQ(Weld(twice, {}, 1e-4f), size_t{8});
	const auto cap = m.faces[filled[0]].points;
	const Index tip = Merge(m, cap); // une boîte devient une pyramide
	CHECK(tip != UINT32_MAX && m.points.size() == 5 && m.OpenEdges().empty());
	DeletePoints(m, std::span(&tip, 1));
	CHECK_EQ(m.faces.size(), size_t{1});
}

TEST(Polymesh_BridgeMirrorAndSolidify) {
	Mesh m = MakePrimitive(Primitive::Box), other = m;
	Translate(other, All(8), {0.f, 3.f, 0.f});
	const Index a = TopFace(m);
	(void)Append(m, other);
	Index b = 0;
	for (Index f = 0; f < m.faces.size(); ++f)
		if (m.FaceNormal(f).y < -0.9f && m.FaceCenter(f).y > 2.f)
			b = f;
	CHECK(Bridge(m, a, b));
	CHECK(m.OpenEdges().empty() && std::abs(Volume(m) - 4.f) < 1e-4f);
	Mesh half = MakePrimitive(Primitive::Box);
	Translate(half, All(8), {0.5f, 0.f, 0.f});
	Mirror(half, 0);
	CHECK(half.OpenEdges().empty() && std::abs(Volume(half) - 2.f) < 1e-4f);
	Mesh sheet = MakePrimitive(Primitive::Plane);
	Solidify(sheet, 0.1f);
	CHECK(sheet.OpenEdges().empty() && std::abs(Volume(sheet) - 0.1f) < 1e-5f);
}

TEST(Polymesh_ConcaveFacesTriangulateInside) {
	Mesh m; // un « L »
	m.points = {{0, 0, 0}, {2, 0, 0}, {2, 1, 0}, {1, 1, 0}, {1, 2, 0}, {0, 2, 0}};
	m.faces.push_back({{0, 1, 2, 3, 4, 5}, std::vector<FVector2>(6), 0, true});
	const auto t = m.Triangles();
	CHECK_EQ(t.size(), size_t{12});
	float area = 0.f;
	for (size_t i = 0; i < t.size(); i += 3) {
		const FVector3 n = (m.points[t[i + 1]] - m.points[t[i]]).Cross(m.points[t[i + 2]] - m.points[t[i]]);
		CHECK(n.z >= 0.f);
		area += n.z * 0.5f;
	}
	CHECK(std::abs(area - 3.f) < 1e-5f);
}

TEST(Polymesh_SculptMovesOnlyUnderTheBrush) {
	for (int k = 0; k < int(BrushKind::Count); ++k) {
		Mesh m = MakePrimitive(Primitive::Sphere, {.sides = 32, .rings = 24});
		const Mesh before = m;
		CHECK(Sculpt(m, {.kind = BrushKind(k), .center = {0.f, 0.5f, 0.f}, .normal = {0, 1, 0}, .delta = {0, 0.1f, 0}, .radius = 0.2f, .strength = 0.8f}) > 0);
		bool moved = false;
		for (size_t i = 0; i < m.points.size(); ++i) {
			const bool changed = m.points[i].DistanceSq(before.points[i]) > 1e-12f;
			moved |= changed;
			CHECK(!changed || before.points[i].Distance({0.f, 0.5f, 0.f}) < 0.2f);
		}
		CHECK(moved && m.OpenEdges().empty());
	}
}

TEST(Polymesh_UnwrapFillsTheSquare) {
	for (int k = 0; k < int(Unwrap::Count); ++k) {
		Mesh m = MakePrimitive(Primitive::Capsule);
		UnwrapFaces(m, Unwrap(k));
		float lo = 1.f, hi = 0.f;
		for (const Face &f : m.faces)
			for (const FVector2 &t : f.uv)
				lo = std::min({lo, t.x, t.y}), hi = std::max({hi, t.x, t.y});
		CHECK(lo >= 0.f && hi <= 1.001f && hi > 0.9f);
	}
}

TEST(Polymesh_CleanRemovesNonsense) {
	Mesh m = MakePrimitive(Primitive::Box);
	m.points.push_back({NAN, 0.f, 0.f});
	m.faces.push_back({{0, 1, 99}, {}, 0, true});
	m.faces.push_back({{0, 0, 1}, {}, 0, true});
	Clean(m);
	CHECK(Sound(m) && m.faces.size() == 6 && m.points.size() == 8);
}

TEST(Polymesh_NormalsKeepSharpEdges) {
	Mesh m = MakePrimitive(Primitive::Cylinder, {.sides = 24});
	const auto n = m.CornerNormals(50.f);
	for (Index f = 0; f < m.faces.size(); ++f)
		for (const FVector3 &c : n[f])
			CHECK(std::abs(c.Length() - 1.f) < 1e-4f && c.Dot(m.FaceNormal(f)) > 0.97f);
}

TEST(Polymesh_ObjKeepsPolygonsMaterialsAndUv) {
	Mesh m = MakePrimitive(Primitive::Capsule);
	UnwrapFaces(m, Unwrap::Box);
	for (size_t i = 0; i < m.faces.size(); ++i)
		m.faces[i].material = uint16_t(i % 3), m.faces[i].smooth = i % 2;
	const std::vector<std::string> names{"cloth", "metal", "glass"};
	std::vector<std::string> known = names;
	const auto back = ReadObj(WriteObj(m, "capsule", names), &known);
	CHECK(back && known == names && back->points.size() == m.points.size() && back->faces.size() == m.faces.size());
	for (size_t i = 0; back && i < m.faces.size(); ++i) {
		const Face &a = m.faces[i], &b = back->faces[i];
		CHECK(a.points == b.points && a.material == b.material && a.smooth == b.smooth);
		for (size_t k = 0; k < a.uv.size(); ++k)
			CHECK(std::abs(a.uv[k].x - b.uv[k].x) < 1e-5f && std::abs(a.uv[k].y - b.uv[k].y) < 1e-5f);
	}
}

TEST(Polymesh_ObjFromOtherProgramsAndDamagedFiles) {
	const auto quad = ReadObj("# fichier\r\nv 0 0 0\r\nv 1 0 0\r\nv 1 1 0\r\nv 0 1 0\r\nvn 0 0 1\r\nusemtl Rouge\r\ns off\r\nf -4//1 -3//1 -2//1 -1//1\r\n");
	CHECK(quad && quad->faces.size() == 1 && quad->faces[0].points.size() == 4 && !quad->faces[0].smooth);
	CHECK(!ReadObj("v 0 0 0\nf 1 2 3\n") && !ReadObj("") && !ReadObj("f 0 0 0\nv nan inf 1e999\n"));
	CHECK(!ReadObj("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\nf 1 2 3\n", nullptr, {.points = 3, .faces = 1}));
}
