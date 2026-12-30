// Congés et chanfreins : solides fermés, volumes comparés à la formule exacte, coins, onglets,
// arêtes rentrantes, tours de cercle et refus explicites.
#include <cpp-maker/test.hpp>

#include <cmath>
#include <numbers>
#include <vector>

#include <sandbox/modeling/bevel.hpp>
#include <sandbox/modeling/features/topology.hpp>
#include <sandbox/modeling/operations.hpp>
#include <sandbox/modeling/triangulate.hpp>

#include "shown.hpp"

using namespace modeling;

namespace {

Model Prism(const std::vector<Vec3> &outline, float height) {
	Model m;
	(void)Extrude(m, outline, {0.f, height, 0.f});
	return m;
}

Model Box(float w, float h, float d) { return Prism({{0.f, 0.f, 0.f}, {w, 0.f, 0.f}, {w, 0.f, d}, {0.f, 0.f, d}}, h); }

double Volume(const Model &m) {
	const MeshData mesh = BuildMesh(m);
	double v = 0.0;
	for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3)
		v += double(mesh.positions[mesh.indices[i]].Dot(
				 mesh.positions[mesh.indices[i + 1]].Cross(mesh.positions[mesh.indices[i + 2]]))) / 6.0;
	return v;
}

bool Closed(const Model &m) {
	const Model::TopologyInfo t = m.Topology();
	return m.FaceCount() > 0 && t.openEdges == 0 && t.nonManifoldEdges == 0;
}

EdgeId EdgeAt(const Model &m, const Vec3 &a, const Vec3 &b) { return m.FindEdge(m.FindVertex(a), m.FindVertex(b)); }

/// Aire entre un angle droit et la corde polygonale à `n` segments de l'arc de rayon `r`.
double CornerArea(double r, int n) {
	const double half = std::numbers::pi / 4.0;
	return r * r - 0.5 * r * r * n * std::sin(2.0 * half / n);
}

} // namespace

TEST(Bevel, ChamferAndFilletOneEdgeHaveExactVolume) {
	Model m = Box(2.f, 1.f, 1.f);
	const EdgeId e = EdgeAt(m, {0.f, 1.f, 0.f}, {2.f, 1.f, 0.f});
	REQUIRE(e != INVALID_ID);
	Model chamfer = m;
	auto made = BevelEdges(chamfer, std::vector{e}, {.size = 0.2f, .round = false});
	REQUIRE(made.IsOk());
	CHECK_EQ(made.Value().edges, 1u);
	CHECK_EQ(chamfer.FaceCount(), 7u);
	CHECK(Closed(chamfer));
	CHECK_NEAR(Volume(chamfer), 2.0 - 0.5 * 0.2 * 0.2 * 2.0, 1e-5);

	Model fillet = m;
	REQUIRE(BevelEdges(fillet, std::vector{e}, {.size = 0.2f, .segments = 8}).IsOk());
	CHECK_EQ(fillet.FaceCount(), 6u + 8u);
	CHECK(Closed(fillet));
	CHECK_NEAR(Volume(fillet), 2.0 - CornerArea(0.2, 8) * 2.0, 1e-5);
	// Tangence : le congé touche les deux faces à exactement 0,2 m de l'ancienne arête.
	CHECK(fillet.FindVertex({0.f, 1.f, 0.2f}) != INVALID_ID);
	CHECK(fillet.FindVertex({0.f, 0.8f, 0.f}) != INVALID_ID);
}

TEST(Bevel, WholeTopContourMitersAndBoxRoundsWithSphereCorners) {
	Model top = Box(2.f, 1.f, 1.f);
	std::vector<EdgeId> contour;
	for (size_t e = 0; e < top.Edges().size(); ++e)
		if (top.Position(top.Edges()[e].a).y > 0.5f && top.Position(top.Edges()[e].b).y > 0.5f)
			contour.push_back(EdgeId(e));
	REQUIRE_EQ(contour.size(), 4u);
	REQUIRE(BevelEdges(top, contour, {.size = 0.1f, .round = false}).IsOk());
	CHECK(Closed(top));
	// Tronc : section 2×1 en bas du chanfrein, 1,8×0,8 en haut (formule du prismatoïde).
	CHECK_NEAR(Volume(top), 2.0 * 0.9 + 0.1 / 6.0 * (2.0 + 4.0 * 1.9 * 0.9 + 1.8 * 0.8), 1e-5);

	Model box = Box(2.f, 1.f, 1.f);
	const std::vector<EdgeId> all = SharpEdges(box);
	CHECK_EQ(all.size(), 12u);
	REQUIRE(BevelEdges(box, all, {.size = 0.2f, .segments = 16}).IsOk());
	CHECK(Closed(box));
	// Boîte arrondie = somme de Minkowski du noyau (1,6 × 0,6 × 0,6) et d'une boule de rayon 0,2.
	const double a = 1.6, b = 0.6, c = 0.6, r = 0.2, pi = std::numbers::pi;
	const double exact = a * b * c + 2.0 * r * (a * b + b * c + a * c) + pi * r * r * (a + b + c) + 4.0 / 3.0 * pi * r * r * r;
	CHECK_NEAR(Volume(box), exact, 1.5e-3);
	CHECK(Volume(box) < exact); // facettes inscrites
	const math::FAABB bounds = box.Bounds();
	CHECK_NEAR(bounds.max.x, 2.f, 1e-6f);
	CHECK_NEAR(bounds.max.y, 1.f, 1e-6f);

	Model cut = Box(1.f, 1.f, 1.f);
	REQUIRE(BevelEdges(cut, SharpEdges(cut), {.size = 0.25f, .round = false}).IsOk());
	CHECK(Closed(cut));
	CHECK_EQ(cut.FaceCount(), 6u + 12u + 8u);
}

TEST(Bevel, ReentrantEdgeAddsMatterAndMixedCornerIsExplained) {
	// L : 2 × 2 moins un carré 1 × 1, hauteur 1.
	const std::vector<Vec3> l{{0.f, 0.f, 0.f}, {2.f, 0.f, 0.f}, {2.f, 0.f, 1.f}, {1.f, 0.f, 1.f}, {1.f, 0.f, 2.f}, {0.f, 0.f, 2.f}};
	Model m = Prism(l, 1.f);
	REQUIRE(Closed(m));
	const EdgeId inner = EdgeAt(m, {1.f, 0.f, 1.f}, {1.f, 1.f, 1.f});
	REQUIRE(inner != INVALID_ID);
	REQUIRE(BevelEdges(m, std::vector{inner}, {.size = 0.3f, .segments = 6}).IsOk());
	CHECK(Closed(m));
	CHECK_NEAR(Volume(m), 3.0 + CornerArea(0.3, 6), 1e-5);

	// Le contour du dessus suit ensuite l'arrondi (chaîne tangente) en une seule opération.
	const EdgeId rim = EdgeAt(m, {0.f, 1.f, 0.f}, {2.f, 1.f, 0.f});
	const EdgeId side = EdgeAt(m, {2.f, 1.f, 0.f}, {2.f, 1.f, 1.f});
	const EdgeId far = EdgeAt(m, {1.f, 1.f, 2.f}, {0.f, 1.f, 2.f});
	const EdgeId back = EdgeAt(m, {0.f, 1.f, 2.f}, {0.f, 1.f, 0.f});
	const EdgeId stepX = EdgeAt(m, {2.f, 1.f, 1.f}, {1.3f, 1.f, 1.f});
	REQUIRE(stepX != INVALID_ID);
	const std::vector<EdgeId> chain = TangentChain(m, std::vector{stepX});
	CHECK_EQ(chain.size(), 2u + 6u); // deux droites et six facettes
	REQUIRE(BevelEdges(m, std::vector{rim, side, far, back, stepX}, {.size = 0.1f, .segments = 4}).IsOk());
	CHECK(Closed(m));

	Model mixed = Prism(l, 1.f);
	auto refused = BevelEdges(mixed, SharpEdges(mixed), {.size = 0.1f});
	REQUIRE(refused.IsError());
	CHECK(Shown(refused.Error()).find("rentrante") != std::string::npos);
	// Un chanfrein, lui, accepte ce coin.
	REQUIRE(BevelEdges(mixed, SharpEdges(mixed), {.size = 0.1f, .round = false}).IsOk());
	CHECK(Closed(mixed));
}

TEST(Bevel, CircleRimIsOneChainAndHolesWork) {
	Model m;
	const FaceId disc = m.AddCircle({0.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, 1.f, {.segments = 48}).Unwrap();
	(void)PushPull(m, disc, 1.f);
	EdgeId rim = INVALID_ID;
	for (size_t e = 0; e < m.Edges().size() && rim == INVALID_ID; ++e)
		if (m.IsEdgeAlive(EdgeId(e)) && m.Position(m.Edges()[e].a).y > 0.5f && m.Position(m.Edges()[e].b).y > 0.5f)
			rim = EdgeId(e);
	REQUIRE(rim != INVALID_ID);
	CHECK_EQ(TangentChain(m, std::vector{rim}).size(), 48u);
	auto made = BevelEdges(m, std::vector{rim}, {.size = 0.2f, .segments = 8});
	REQUIRE(made.IsOk());
	CHECK_EQ(made.Value().edges, 48u);
	CHECK(Closed(m));
	// Cylindre à dessus arrondi : disque réduit + quart de tore (rayon moyen 0,8), facettes comprises.
	const double pi = std::numbers::pi, r = 0.2, big = 0.8;
	const double exact = pi * 0.8 + pi * (big * big * r + big * pi * r * r / 2.0 + 2.0 / 3.0 * r * r * r);
	CHECK_NEAR(Volume(m), exact, 0.02);

	// Plaque percée : chanfrein du bord du trou.
	Model plate;
	const std::vector<Vec3> outer{{-1.f, 0.f, -1.f}, {1.f, 0.f, -1.f}, {1.f, 0.f, 1.f}, {-1.f, 0.f, 1.f}};
	const std::vector<Vec3> hole{{-0.5f, 0.f, -0.5f}, {0.5f, 0.f, -0.5f}, {0.5f, 0.f, 0.5f}, {-0.5f, 0.f, 0.5f}};
	(void)PushPull(plate, plate.AddFace(outer, {hole}).Unwrap(), 0.5f);
	const math::FAABB b = plate.Bounds();
	const float top = b.max.y;
	std::vector<EdgeId> lip;
	for (size_t e = 0; e < plate.Edges().size(); ++e) {
		const Vec3 p = plate.Position(plate.Edges()[e].a), q = plate.Position(plate.Edges()[e].b);
		if (plate.IsEdgeAlive(EdgeId(e)) && std::fabs(p.y - top) < 1e-5f && std::fabs(q.y - top) < 1e-5f && std::fabs(p.x) < 0.6f && std::fabs(q.x) < 0.6f)
			lip.push_back(EdgeId(e));
	}
	REQUIRE_EQ(lip.size(), 4u);
	const double before = Volume(plate);
	REQUIRE(BevelEdges(plate, lip, {.size = 0.1f, .round = false}).IsOk());
	CHECK(Closed(plate));
	CHECK_NEAR(Volume(plate), before - (0.1 / 6.0 * (1.0 + 4.0 * 1.1 * 1.1 + 1.2 * 1.2) - 0.1), 1e-5);
	// Au-delà de la largeur de la plaque, le chanfrein mangerait le bord extérieur.
	Model wide;
	(void)PushPull(wide, wide.AddFace(outer, {hole}).Unwrap(), 2.f);
	CHECK(MaxBevelSize(wide, SharpEdges(wide), {.round = false}) < 0.26f);
}

TEST(Bevel, RefusalsLeaveTheModelUntouched) {
	Model m = Box(1.f, 1.f, 1.f);
	const uint64_t revision = m.Revision();
	const EdgeId e = EdgeAt(m, {0.f, 1.f, 0.f}, {1.f, 1.f, 0.f});
	CHECK(BevelEdges(m, std::vector{e}, {.size = 1.f}).IsError());
	CHECK(BevelEdges(m, std::vector{e}, {.size = 0.f}).IsError());
	CHECK(BevelEdges(m, std::vector<EdgeId>{}, {.size = 0.1f}).IsError());
	CHECK(BevelEdges(m, SharpEdges(m), {.size = 0.5f}).IsError());
	CHECK_EQ(m.Revision(), revision);
	CHECK_EQ(m.FaceCount(), 6u);
	CHECK_NEAR(MaxBevelSize(m, std::vector{e}, {}), 1.f, 1e-3f);
	CHECK_NEAR(MaxBevelSize(m, SharpEdges(m), {}), 0.5f, 1e-3f);
	// Face seule : pas de solide, pas de congé.
	Model open;
	(void)open.AddRectangle({0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, {0.f, 0.f, 1.f});
	CHECK(BevelEdges(open, std::vector<EdgeId>{0u}, {.size = 0.1f}).IsError());
}

TEST(Bevel, EdgeCrossingCoplanarSeamsStaysStraight) {
	// Deux boîtes soudées bout à bout, faces non fusionnées : l'arête longue traverse la couture.
	Model m = Box(1.f, 1.f, 1.f);
	for (size_t f = 0; f < m.Faces().size(); ++f)
		if (m.IsAlive(FaceId(f)) && m.Faces()[f].normal.x > 0.9f)
			m.RemoveFace(FaceId(f));
	Model other = Box(1.f, 1.f, 1.f);
	for (size_t f = 0; f < other.Faces().size(); ++f)
		if (other.IsAlive(FaceId(f)) && other.Faces()[f].normal.x < -0.9f)
			other.RemoveFace(FaceId(f));
	(void)m.Append(other, math::FMatrix4::Translation({1.f, 0.f, 0.f}));
	REQUIRE(Closed(m));
	const EdgeId e = EdgeAt(m, {0.f, 1.f, 0.f}, {1.f, 1.f, 0.f});
	auto made = BevelEdges(m, std::vector{e}, {.size = 0.2f, .round = false});
	REQUIRE(made.IsOk());
	CHECK_EQ(made.Value().edges, 2u);
	CHECK(Closed(m));
	CHECK_NEAR(Volume(m), 2.0 - 0.5 * 0.2 * 0.2 * 2.0, 1e-5);
}

TEST(Bevel, SmallFilletStaysExact) {
	Model m = Box(0.02f, 0.01f, 0.01f); // pièce de 20 × 10 × 10 mm, congé de 0,5 mm
	REQUIRE(BevelEdges(m, SharpEdges(m), {.size = 0.0005f, .segments = 8}).IsOk());
	CHECK(Closed(m));
	const math::FAABB b = m.Bounds();
	CHECK_NEAR(b.max.x - b.min.x, 0.02f, 1e-7f);
}

TEST(Topology, FaceAndEdgeNamesRoundTrip) {
	using namespace modeling::features;
	const FaceName n{3u, FaceRole::Side, 12u, 47u};
	CHECK(UnpackFaceName(PackFaceName(n)) == n);
	CHECK_EQ(PackFaceName({}), 0u);
	CHECK_EQ(FormatFaceName(PackFaceName(n)), String("3.side.12.47"));
	const EdgeName e{PackFaceName({1u, FaceRole::EndCap, 0u, 0u}), PackFaceName(n)};
	const Option<EdgeName> back = ParseEdgeName(std::string_view(FormatEdgeName(e)));
	REQUIRE(back.IsSome());
	const EdgeName sorted{std::min(e.a, e.b), std::max(e.a, e.b)};
	CHECK(*back == sorted);
	CHECK(ParseEdgeName("1.side.0").IsNone());
	CHECK(ParseEdgeName("1.side.0.0|x.end.0.0").IsNone());
}

TEST(Modeling, BooleanResultsAreClosedAndKeepFaceNames) {
	Model a = Box(2.f, 1.f, 2.f);
	for (size_t f = 0; f < a.Faces().size(); ++f)
		a.Faces()[f].tag = features::PackFaceName({1u, features::FaceRole::Side, uint32_t(f), 0u});
	const Model tool = Box(0.7f, 1.f, 0.7f);
	auto cut = Boolean(a, tool, BooleanOp::Subtract, math::FMatrix4::Translation({0.6f, 0.4f, 0.55f}));
	REQUIRE(cut.IsOk());
	CHECK(Closed(cut.Value()));
	CHECK_NEAR(Volume(cut.Value()), 4.0 - 0.7 * 0.7 * 0.6, 1e-4);
	size_t named = 0;
	for (const Face &f : std::as_const(cut.Value()).Faces())
		named += f.alive && f.tag != 0 ? 1u : 0u;
	CHECK_EQ(named, 6u);
	auto joined = Boolean(a, tool, BooleanOp::Union, math::FMatrix4::Translation({0.6f, 0.4f, 0.55f}));
	REQUIRE(joined.IsOk());
	CHECK(Closed(joined.Value()));
}
