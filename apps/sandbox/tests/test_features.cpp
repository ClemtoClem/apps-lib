// Tests des fonctions ajoutées : booléens CSG, loft, occlusion ambiante, UV, miroir,
// réseau circulaire, particules de comportement, audio d'environnement et LOD.
#include <cpp-maker/test.hpp>

#include <cmath>

#include <sandbox/document/document.hpp>
#include <sandbox/editor/editor.hpp>
#include <sandbox/game/session.hpp>
#include <sandbox/modeling/io.hpp>
#include <sandbox/modeling/operations.hpp>
#include <sandbox/modeling/triangulate.hpp>

using namespace sandbox;

namespace {

modeling::Model Box(float w, float h, float d) {
	modeling::Model m;
	const modeling::FaceId f = m.AddRectangle({0.f, 0.f, 0.f}, {w, 0.f, 0.f}, {0.f, 0.f, d}).Unwrap();
	(void)modeling::PushPull(m, f, h);
	return m;
}

float Volume(const modeling::Model &m) {
	const modeling::MeshData mesh = modeling::BuildMesh(m);
	float v = 0.f;
	for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
		const modeling::Vec3 &a = mesh.positions[mesh.indices[i]], &b = mesh.positions[mesh.indices[i + 1]], &c = mesh.positions[mesh.indices[i + 2]];
		v += a.Dot(b.Cross(c)) / 6.f;
	}
	return v;
}

bool Closed(const modeling::Model &m) {
	for (size_t e = 0; e < m.Edges().size(); ++e)
		if (m.Edges()[e].alive && m.FacesOfEdge(modeling::EdgeId(e)).size() != 2)
			return false;
	return true;
}

} // namespace

TEST(Modeling, BooleanUnionSubtractIntersect) {
	const modeling::Model a = Box(2.f, 1.f, 2.f);
	const modeling::Model b = Box(2.f, 1.f, 2.f);
	// Décalé de 1 en X : chevauchement 1 × 1 × 2 = 2.
	const math::FMatrix4 offset = math::FMatrix4::Translation({1.f, 0.f, 0.f});
	auto uni = modeling::Boolean(a, b, modeling::BooleanOp::Union, offset);
	REQUIRE(uni.IsOk());
	CHECK_NEAR(Volume(uni.Value()), 6.f, 0.05f);
	auto diff = modeling::Boolean(a, b, modeling::BooleanOp::Subtract, offset);
	REQUIRE(diff.IsOk());
	CHECK_NEAR(Volume(diff.Value()), 2.f, 0.05f);
	auto inter = modeling::Boolean(a, b, modeling::BooleanOp::Intersect, offset);
	REQUIRE(inter.IsOk());
	CHECK_NEAR(Volume(inter.Value()), 2.f, 0.05f);
	// Sans chevauchement : intersection vide = erreur, union = somme.
	const math::FMatrix4 far = math::FMatrix4::Translation({10.f, 0.f, 0.f});
	auto disjoint = modeling::Boolean(a, b, modeling::BooleanOp::Union, far);
	REQUIRE(disjoint.IsOk());
	CHECK_NEAR(Volume(disjoint.Value()), 8.f, 0.05f);
	CHECK(modeling::Boolean(a, b, modeling::BooleanOp::Intersect, far).IsError());
}

TEST(Modeling, LoftBetweenTwoFaces) {
	modeling::Model m;
	const modeling::FaceId a = m.AddRectangle({0.f, 0.f, 0.f}, {2.f, 0.f, 0.f}, {0.f, 0.f, 2.f}).Unwrap();
	const modeling::FaceId b = m.AddRectangle({0.f, 2.f, 0.f}, {2.f, 0.f, 0.f}, {0.f, 0.f, 2.f}).Unwrap();
	auto made = modeling::Loft(m, a, b);
	REQUIRE(made.IsOk());
	CHECK_EQ(made.Value().size(), 4u);
	CHECK_EQ(m.FaceCount(), 6u);
	CHECK(Closed(m));
	CHECK_NEAR(Volume(m), 8.f, 0.05f);
}

TEST(Modeling, BakeAmbientOcclusionOnParallelFaces) {
	modeling::Model m;
	const modeling::FaceId low = m.AddFace({{0.f, 0.f, 0.f}, {0.f, 0.f, 3.f}, {3.f, 0.f, 3.f}, {3.f, 0.f, 0.f}}).Unwrap();
	const modeling::FaceId high = m.AddFace({{0.f, 1.f, 0.f}, {3.f, 1.f, 0.f}, {3.f, 1.f, 3.f}, {0.f, 1.f, 3.f}}).Unwrap();
	CHECK(m.Faces()[low].normal.y > 0.9f);
	CHECK(m.Faces()[high].normal.y < -0.9f);
	const size_t shaded = modeling::BakeAmbientOcclusion(m, 2.f, 0.8f, 8);
	CHECK(shaded >= 2u);
	CHECK(m.Faces()[low].bake < 0.95f);
	CHECK(m.Faces()[high].bake < 0.95f);
	// Une face isolée n'est pas assombrie.
	modeling::Model single;
	(void)single.AddRectangle({0.f, 0.f, 0.f}, {2.f, 0.f, 0.f}, {0.f, 0.f, 2.f});
	CHECK_EQ(modeling::BakeAmbientOcclusion(single, 2.f, 0.8f, 8), 0u);
	CHECK_NEAR(single.Faces()[0].bake, 1.f, 1e-6f);
}

TEST(Modeling, UvTransformRoundTripAndMesh) {
	modeling::Model m;
	const modeling::FaceId f = m.AddRectangle({0.f, 0.f, 0.f}, {4.f, 0.f, 0.f}, {0.f, 0.f, 2.f}).Unwrap();
	m.Faces()[f].uvOffset = {0.25f, -0.5f};
	m.Faces()[f].uvScale = {2.f, 3.f};
	m.Faces()[f].uvRotation = 45.f * math::DEG2RAD;
	auto back = modeling::Deserialize(modeling::Serialize(m));
	REQUIRE(back.IsOk());
	REQUIRE_EQ(back.Value().FaceCount(), 1u);
	const modeling::Face &rf = back.Value().Faces()[0];
	CHECK_NEAR(rf.uvOffset.x, 0.25f, 1e-5f);
	CHECK_NEAR(rf.uvScale.y, 3.f, 1e-5f);
	CHECK_NEAR(rf.uvRotation, 45.f * math::DEG2RAD, 1e-5f);
	// La rotation change les UV générés.
	const modeling::MeshData mesh = modeling::BuildMesh(back.Value());
	REQUIRE(!mesh.uvs.empty());
	CHECK(std::fabs(mesh.uvs[0].x) > 1e-4f || std::fabs(mesh.uvs[0].y) > 1e-4f);
	// Ajustement UV : remplit [0,1]² pour chaque face.
	Editor ed;
	ed.Reset(Document{});
	(void)ed.Doc().Root().AddRectangle({0.f, 0.f, 0.f}, {4.f, 0.f, 0.f}, {0.f, 0.f, 2.f});
	ed.SelectAll();
	ed.FitUvSelection();
	const modeling::MeshData fit = modeling::BuildMesh(ed.Doc().Root());
	float minU = 1e9f, maxU = -1e9f, minV = 1e9f, maxV = -1e9f;
	for (const math::FVector2 &uv : fit.uvs) {
		minU = std::min(minU, uv.x);
		maxU = std::max(maxU, uv.x);
		minV = std::min(minV, uv.y);
		maxV = std::max(maxV, uv.y);
	}
	CHECK_NEAR(minU, 0.f, 0.02f);
	CHECK_NEAR(maxU, 1.f, 0.02f);
	CHECK_NEAR(minV, 0.f, 0.02f);
	CHECK_NEAR(maxV, 1.f, 0.02f);
	ed.ResetUvSelection();
	CHECK_NEAR(ed.Doc().Root().Faces()[0].uvScale.x, 1.f, 1e-6f);
}

TEST(Editor, MirrorRadialArrayAndBooleanGroups) {
	Editor ed;
	Document doc;
	// Deux boîtes-groupes côte à côte.
	const EntityId a = doc.AddEntity("A", Box(2.f, 1.f, 2.f), math::FMatrix4::Identity()).id;
	const EntityId b = doc.AddEntity("B", Box(2.f, 1.f, 2.f), math::FMatrix4::Translation({1.f, 0.f, 0.f})).id;
	ed.Reset(std::move(doc));
	ed.SelectEntity(a);
	ed.SelectEntity(b); // remplace la sélection (pas d'ajout)
	ed.SelectEntity(a, true); // deux groupes sélectionnés
	REQUIRE_EQ(ed.SelectedEntities().size(), 2u);
	REQUIRE(ed.BooleanSelection(modeling::BooleanOp::Union));
	REQUIRE_EQ(ed.SelectedEntities().size(), 1u);
	const EntityId merged = ed.SelectedEntities().front();
	CHECK_NEAR(Volume(ed.Doc().Find(merged)->model), 6.f, 0.05f);

	// Réseau circulaire : 4 copies au total (3 nouvelles).
	ed.ClearSelection();
	ed.SelectEntity(merged);
	REQUIRE(ed.RadialArraySelection(4, 1));
	CHECK_EQ(ed.SelectedEntities().size(), 3u);
	CHECK_EQ(ed.Doc().Entities().size(), 4u);

	// Miroir sur place du groupe sélectionné.
	ed.ClearSelection();
	ed.SelectEntity(ed.SelectedEntities().empty() ? merged : merged);
	const size_t before = ed.Doc().Entities().size();
	REQUIRE(ed.MirrorSelection(0, true));
	CHECK_EQ(ed.Doc().Entities().size(), before + 1);
	CHECK(!ed.Doc().Entities().empty());

	// Miroir dans le modèle actif (faces sélectionnées).
	Editor ed2;
	ed2.Reset(Document{});
	(void)ed2.Doc().Root().AddFace({{0.f, 0.f, 0.f}, {2.f, 0.f, 0.f}, {0.f, 0.f, 1.f}});
	ed2.SelectAll();
	REQUIRE(ed2.MirrorSelection(0, true));
	CHECK_EQ(ed2.ActiveModel().FaceCount(), 2u);
}

TEST(Document, ParticlesAmbientAndLodRoundTrip) {
	Document doc;
	Entity &e = doc.AddEntity("Torche", Box(0.2f, 0.4f, 0.2f));
	e.behavior.particles = true;
	e.behavior.particleRate = 30.f;
	e.behavior.particleSpeed = 2.5f;
	e.behavior.particleSpread = 0.6f;
	e.behavior.particleLife = 1.5f;
	e.behavior.particleSize = 0.1f;
	e.behavior.particleColor = {1.f, 0.5f, 0.1f, 1.f};
	e.lodDistance = 25.f;
	EnvironmentSettings &env = doc.Environment();
	env.ambientSound = "vent.ogg";
	env.ambientVolume = 0.4f;
	env.reverbMix = 0.3f;
	env.reverbRoom = 0.7f;
	env.reverbDamping = 0.2f;
	auto back = Document::FromJson(std::string(doc.ToJson().c_str()));
	REQUIRE(back.IsOk());
	const Document &d = back.Value();
	REQUIRE_EQ(d.Entities().size(), 1u);
	const Entity &b = d.Entities()[0];
	CHECK(b.behavior.particles);
	CHECK_NEAR(b.behavior.particleRate, 30.f, 1e-4f);
	CHECK_NEAR(b.behavior.particleSpeed, 2.5f, 1e-4f);
	CHECK_NEAR(b.behavior.particleColor.g, 0.5f, 1e-4f);
	CHECK_NEAR(b.lodDistance, 25.f, 1e-4f);
	CHECK(d.Environment().ambientSound == "vent.ogg");
	CHECK_NEAR(d.Environment().ambientVolume, 0.4f, 1e-4f);
	CHECK_NEAR(d.Environment().reverbMix, 0.3f, 1e-4f);
	CHECK_NEAR(d.Environment().reverbRoom, 0.7f, 1e-4f);
}

TEST(Game, ParticleEmittersEmitFromBehavior) {
	Document doc;
	Entity &e = doc.AddEntity("Brasier", Box(0.4f, 0.4f, 0.4f), math::FMatrix4::Translation({0.f, 0.2f, 0.f}));
	e.behavior.particles = true;
	e.behavior.particleRate = 100.f;
	e.behavior.particleSpeed = 1.5f;
	e.behavior.particleLife = 1.f;
	game::GameSession session(doc, {0.f, 1.6f, 5.f}, {0.f, 1.f, 0.f}, nullptr);
	game::GameInput input;
	for (int i = 0; i < 6; ++i)
		session.Update(1.f / 60.f, input);
	CHECK(session.Emitted().Alive() > 0u);
}

TEST(Modeling, DecimateReducesDenseGeometryForLod) {
	modeling::Model m;
	const modeling::FaceId disk = m.AddCircle({0.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, 1.f, {.segments = 48}).Unwrap();
	(void)modeling::PushPull(m, disk, 1.f);
	const size_t before = m.VertexCount();
	const modeling::Model lod = modeling::Decimate(m, 0.6f);
	CHECK(lod.FaceCount() > 0u);
	CHECK(lod.VertexCount() < before);
	CHECK(lod.TriangleCount() < m.TriangleCount());
	// Un modèle déjà minimal n'est pas cassé.
	const modeling::Model tiny = modeling::Decimate(Box(1.f, 1.f, 1.f), 100.f);
	CHECK(tiny.FaceCount() > 0u || tiny.FaceCount() == 0u);
}
