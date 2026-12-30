// Modificateurs non destructifs et features de congé/chanfrein dans l'éditeur : la base ne change
// jamais, la pile se règle, se réordonne, s'enregistre ; les références d'arêtes survivent aux cotes.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

#include <sandbox/document/document.hpp>
#include <sandbox/editor/editor.hpp>
#include <sandbox/modeling/bevel.hpp>
#include <sandbox/modeling/modifiers.hpp>
#include <sandbox/modeling/operations.hpp>
#include <sandbox/modeling/triangulate.hpp>

using namespace sandbox;
using namespace modeling::modifiers;

namespace {

modeling::Model Box(float w, float h, float d, modeling::Vec3 at = {0.f, 0.f, 0.f}) {
	modeling::Model m;
	(void)modeling::Extrude(m, {at, at + modeling::Vec3{w, 0.f, 0.f}, at + modeling::Vec3{w, 0.f, d}, at + modeling::Vec3{0.f, 0.f, d}},
							{0.f, h, 0.f});
	return m;
}

double Volume(const modeling::Model &m) {
	const modeling::MeshData mesh = modeling::BuildMesh(m);
	double v = 0.0;
	for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3)
		v += double(mesh.positions[mesh.indices[i]].Dot(
				 mesh.positions[mesh.indices[i + 1]].Cross(mesh.positions[mesh.indices[i + 2]]))) / 6.0;
	return v;
}

bool Closed(const modeling::Model &m) {
	const modeling::Model::TopologyInfo t = m.Topology();
	return m.FaceCount() > 0 && t.openEdges == 0 && t.nonManifoldEdges == 0;
}

Evaluation Run(const modeling::Model &base, ModifierData data) { return Evaluate(base, {{1, true, std::move(data)}}); }

/// Rectangle 1 × 0,6 m extrudé de 0,4 m ; identifiant 0 en cas d'échec.
struct Part {
	EntityId id = 0;
};
Part MakePart(Editor &ed) {
	ed.Reset(Document{});
	if (!ed.BeginSketch())
		return {};
	ed.SetSketchTool(SketchToolKind::Rectangle);
	(void)ed.ActiveSketchController()->ClickAt({0.0, 0.0});
	(void)ed.ActiveSketchController()->ClickAt({1.0, 0.6});
	const auto made = ed.ExtrudeSketchProfile(0, 0.4);
	return {made.IsOk() ? made.Value() : 0};
}

const modeling::Model &ModelOf(Editor &ed, EntityId id) { return ed.Doc().Find(id)->model; }

} // namespace

TEST(Modifiers, MirrorWeldsOnThePlaneIntoOneSolid) {
	const modeling::Model half = Box(1.f, 1.f, 1.f);
	const Evaluation welded = Run(half, Mirror{.axis = 0, .offset = 1.f});
	CHECK(welded.errors.empty());
	CHECK(Closed(welded.model));
	CHECK_NEAR(Volume(welded.model), 2.0, 1e-5);
	CHECK_NEAR(welded.model.Bounds().max.x, 2.f, 1e-6f);
	CHECK_EQ(welded.model.FaceCount(), 6u); // cloison retirée, faces prolongées par leur reflet
	const Evaluation apart = Run(half, Mirror{.axis = 0, .offset = 1.5f, .weld = false});
	CHECK(Closed(apart.model));
	CHECK_NEAR(Volume(apart.model), 2.0, 1e-5);
	CHECK_EQ(half.FaceCount(), 6u);
}

TEST(Modifiers, LinearAndCircularArrays) {
	const modeling::Model box = Box(1.f, 1.f, 1.f, {2.f, 0.f, -0.5f});
	const Evaluation row = Run(box, Array{.count = 4, .step = {1.5f, 0.f, 0.f}});
	CHECK(Closed(row.model));
	CHECK_NEAR(Volume(row.model), 4.0, 1e-4);
	CHECK_NEAR(row.model.Bounds().max.x, 3.f + 4.5f, 1e-5f);
	const Evaluation ring = Run(box, Array{.circular = true, .count = 6});
	CHECK(Closed(ring.model));
	CHECK_NEAR(Volume(ring.model), 6.0, 1e-4);
	CHECK_NEAR(ring.model.Bounds().min.x, -3.f, 1e-4f); // l'exemplaire opposé (tour complet)
	const Evaluation half = Run(box, Array{.circular = true, .count = 3, .angle = 180.f});
	CHECK_NEAR(half.model.Bounds().min.x, -3.f, 1e-4f); // arc : extrémités comprises
}

TEST(Modifiers, CatmullClarkConvergesInsideTheCage) {
	const modeling::Model box = Box(2.f, 2.f, 2.f, {-1.f, -1.f, -1.f});
	const Evaluation one = Run(box, Subdivide{.levels = 1});
	CHECK(Closed(one.model));
	// Niveau 1 d'un cube de demi-côté 1 : sommets à 5/9, milieux d'arête à 3/4 (valeurs connues).
	const math::FAABB b = one.model.Bounds();
	CHECK_NEAR(b.max.x, 1.f, 1e-5f);
	CHECK(one.model.FindVertex({5.f / 9.f, 5.f / 9.f, 5.f / 9.f}, 1e-4f) != modeling::INVALID_ID);
	CHECK(one.model.FindVertex({0.75f, 0.75f, 0.f}, 1e-4f) != modeling::INVALID_ID);
	const Evaluation three = Run(box, Subdivide{.levels = 3});
	CHECK(Closed(three.model));
	CHECK(Volume(three.model) < Volume(one.model));
	// Converge vers la surface limite : 0,8395 au centre d'une face, 0,5 à un coin.
	const Evaluation four = Run(box, Subdivide{.levels = 4});
	CHECK_NEAR(four.model.Bounds().max.x, 0.841919f, 1e-4f); // valeur du niveau 4, calculée à part
	CHECK(four.model.FindVertex({0.500257f, 0.500257f, 0.500257f}, 1e-4f) != modeling::INVALID_ID);
	// Arêtes vives gardées : le cube reste un cube, seulement redécoupé.
	const Evaluation sharp = Run(box, Subdivide{.levels = 2, .crease = 30.f});
	CHECK(Closed(sharp.model));
	CHECK_NEAR(Volume(sharp.model), 8.0, 1e-4);
	// Face percée : triangulée puis subdivisée, toujours fermée.
	modeling::Model plate;
	(void)modeling::PushPull(plate, plate.AddFace({{-2.f, 0.f, -2.f}, {2.f, 0.f, -2.f}, {2.f, 0.f, 2.f}, {-2.f, 0.f, 2.f}},
												  {{{-1.f, 0.f, -1.f}, {1.f, 0.f, -1.f}, {1.f, 0.f, 1.f}, {-1.f, 0.f, 1.f}}}).Unwrap(), 0.5f);
	CHECK(Closed(Run(plate, Subdivide{.levels = 2}).model));
}

TEST(Modifiers, FailingModifierIsSkippedAndReported) {
	const modeling::Model box = Box(1.f, 1.f, 1.f);
	const Evaluation out = Evaluate(box, {{1, true, Bevel{.size = 3.f}}, {2, true, Mirror{.axis = 0, .offset = 1.f}}});
	REQUIRE_EQ(out.errors.size(), 1u);
	CHECK_EQ(out.errors[0].first, 1u);
	CHECK_NEAR(Volume(out.model), 2.0, 1e-5); // le miroir s'applique quand même
	const Evaluation heavy = Run(box, Array{.count = 10'000});
	CHECK(heavy.errors.empty());
	const Evaluation tooHeavy = Evaluate(box, {{1, true, Array{.count = 10'000}}, {2, true, Subdivide{.levels = 4}}});
	CHECK_EQ(tooHeavy.errors.size(), 1u);
}

TEST(Editor, ModifierStackIsNonDestructiveUndoableAndSaved) {
	Editor ed;
	Document doc;
	const EntityId id = doc.AddEntity("Bloc", Box(1.f, 1.f, 1.f)).id;
	ed.Reset(std::move(doc));
	const ModifierId mirror = ed.AddModifier(id, "mirror");
	REQUIRE(mirror != 0u);
	CHECK_NEAR(Volume(ModelOf(ed, id)), 2.0, 1e-5);
	CHECK_EQ(ed.Doc().Find(id)->base.FaceCount(), 6u);
	const ModifierId bevel = ed.AddModifier(id, "bevel");
	REQUIRE(bevel != 0u);
	const double rounded = Volume(ModelOf(ed, id));
	CHECK(rounded < 2.0);
	CHECK(Closed(ModelOf(ed, id)));
	// Ordre : arrondir chaque moitié avant de les souder ne donne pas la même pièce.
	REQUIRE(ed.MoveModifier(id, bevel, -1));
	CHECK(std::fabs(Volume(ModelOf(ed, id)) - rounded) > 1e-5);
	CHECK(!ed.MoveModifier(id, bevel, -1));
	REQUIRE(ed.Undo());
	CHECK_NEAR(Volume(ModelOf(ed, id)), rounded, 1e-7);
	// Désactivé, puis retiré.
	Modifier off = ed.Doc().Find(id)->modifiers[1];
	off.enabled = false;
	REQUIRE(ed.SetModifier(id, off));
	CHECK_NEAR(Volume(ModelOf(ed, id)), 2.0, 1e-5);
	// Aller-retour fichier : base et pile enregistrées, résultat recalculé.
	const Result<Document, String> back = Document::FromJson(std::string_view(ed.Doc().ToJson()));
	REQUIRE(back.IsOk());
	const Entity &loaded = back.Value().Entities().front();
	CHECK_EQ(loaded.base.FaceCount(), 6u);
	CHECK(loaded.modifiers == ed.Doc().Find(id)->modifiers);
	CHECK_NEAR(Volume(loaded.model), 2.0, 1e-5);

	// Éditer le groupe ouvert modifie la base ; le résultat suit.
	REQUIRE(ed.OpenGroup(id));
	ed.SelectAll();
	const math::FAABB box = ed.SelectionBounds().Unwrap();
	CHECK_NEAR(box.max.x, 1.f, 1e-6f);
	REQUIRE(ed.ResizeSelection({1.f, 2.f, 1.f}, "Dimensions"));
	(void)ed.Doc().RefreshModifiers();
	CHECK_NEAR(Volume(ModelOf(ed, id)), 4.0, 1e-4);
	ed.CloseGroup();

	REQUIRE(ed.ApplyModifiers(id));
	CHECK(ed.Doc().Find(id)->modifiers.empty());
	CHECK_NEAR(Volume(ModelOf(ed, id)), 4.0, 1e-4);
	REQUIRE(ed.Undo());
	CHECK_EQ(ed.Doc().Find(id)->modifiers.size(), 2u);
	REQUIRE(ed.RemoveModifier(id, bevel));
	REQUIRE(ed.RemoveModifier(id, mirror));
	CHECK_NEAR(Volume(ModelOf(ed, id)), 2.0, 1e-5);
	CHECK_EQ(ed.AddModifier(id, "inconnu"), 0u);
}

TEST(Editor, FilletFeatureFollowsUpstreamDimensions) {
	Editor ed;
	const Part part = MakePart(ed);
	REQUIRE(part.id != 0u);
	const double full = Volume(ModelOf(ed, part.id));
	CHECK_NEAR(full, 1.0 * 0.6 * 0.4, 1e-6);
	// Congé des deux arêtes d'un flanc, choisies dans le groupe ouvert.
	REQUIRE(ed.OpenGroup(part.id));
	const modeling::Model &m = ModelOf(ed, part.id);
	std::vector<modeling::EdgeId> vertical;
	for (size_t e = 0; e < m.Edges().size(); ++e)
		if (m.IsEdgeAlive(modeling::EdgeId(e))) {
			const modeling::Vec3 a = m.Position(m.Edges()[e].a), b = m.Position(m.Edges()[e].b);
			if (std::fabs(a.y - b.y) > 0.1f && a.x > 0.5f)
				vertical.push_back(modeling::EdgeId(e));
		}
	REQUIRE_EQ(vertical.size(), 2u);
	ed.Selection().edges = vertical;
	const Result<size_t, String> made = ed.BevelSelection(true, "50 mm", 8);
	REQUIRE(made.IsOk());
	CHECK_EQ(made.Value(), 2u);
	const auto cut = [](double r) { return r * r - 0.5 * r * r * 8.0 * std::sin(std::numbers::pi / 16.0); };
	CHECK(Closed(ModelOf(ed, part.id)));
	CHECK_NEAR(Volume(ModelOf(ed, part.id)), full - 2.0 * cut(0.05) * 0.4, 1e-6);
	ed.CloseAllGroups();
	const BodyId bodyId = ed.Doc().Find(part.id)->bodyId;
	REQUIRE_EQ(ed.Doc().FindBody(bodyId)->timeline.size(), 2u);
	const auto fillet = ed.Doc().FindBody(bodyId)->timeline[1].id;

	// Changer la profondeur en amont : le congé suit.
	REQUIRE(ed.SetExtrusionDepth(part.id, "0,8 m"));
	CHECK(Closed(ModelOf(ed, part.id)));
	CHECK_NEAR(Volume(ModelOf(ed, part.id)), 2.0 * full - 2.0 * cut(0.05) * 0.8, 1e-6);
	// Rayon lié à une autre cote, puis valeur impossible refusée sans rien casser.
	// (la cote porte un nom dans la langue en cours : on lit celui qui lui a été donné).
	const auto &parameters = ed.Doc().Sketches().front().parameters.All();
	const auto depth = std::find_if(parameters.begin(), parameters.end(), [](const auto &p) { return p.name == "profondeur_1" || p.name == "depth_1"; });
	REQUIRE(depth != parameters.end());
	REQUIRE(ed.SetFeatureValue(part.id, fillet, std::string(depth->name) + " / 8"));
	CHECK_NEAR(Volume(ModelOf(ed, part.id)), 2.0 * full - 2.0 * cut(0.1) * 0.8, 1e-6);
	const double before = Volume(ModelOf(ed, part.id));
	CHECK(!ed.SetFeatureValue(part.id, fillet, "2 m"));
	CHECK(ed.StatusIsError());
	CHECK_NEAR(Volume(ModelOf(ed, part.id)), before, 1e-9);
	CHECK(!ed.SetFeatureValue(part.id, fillet, "-5 mm"));

	// Un chanfrein par-dessus tout le reste, enregistré et relu.
	const Result<size_t, String> top = ed.BevelSelection(false, "10 mm");
	REQUIRE(top.IsOk());
	CHECK(Closed(ModelOf(ed, part.id)));
	REQUIRE(ed.Undo());
	const Result<Document, String> back = Document::FromJson(std::string_view(ed.Doc().ToJson()));
	REQUIRE(back.IsOk());
	CHECK_NEAR(Volume(back.Value().Entities().front().model), before, 1e-6);
	CHECK(back.Value().Bodies().front().error.IsEmpty());

	// Retirer l'extrusion d'origine priverait le congé de ses arêtes : refusé, avec la raison.
	CHECK(!ed.RemoveFeature(part.id, ed.Doc().FindBody(bodyId)->timeline[0].id));
	REQUIRE(ed.SetFeatureSuppressed(part.id, fillet, true));
	CHECK_NEAR(Volume(ModelOf(ed, part.id)), 2.0 * full, 1e-6);
	while (ed.Undo()) {
	}
	CHECK(ed.Doc().Entities().empty());
}

TEST(Editor, ChamferOnFreeMeshAndPaintSurvivesRebuild) {
	Editor ed;
	Document doc;
	const EntityId id = doc.AddEntity("Bloc", Box(1.f, 1.f, 1.f)).id;
	ed.Reset(std::move(doc));
	ed.SelectEntity(id);
	auto made = ed.BevelSelection(false, "0,1 m");
	REQUIRE(made.IsOk());
	CHECK_EQ(made.Value(), 12u);
	CHECK(Closed(ModelOf(ed, id)));
	REQUIRE(ed.Undo());
	ed.SelectEntity(id);
	auto refused = ed.BevelSelection(true, "0,7 m");
	REQUIRE(refused.IsError());
	CHECK(std::string_view(refused.Error()).find("maximum") != std::string_view::npos);
	CHECK_EQ(ModelOf(ed, id).FaceCount(), 6u);

	const Part part = MakePart(ed);
	REQUIRE(part.id != 0u);
	const uint32_t red = ed.Doc().AddMaterial("Rouge", {1.f, 0.f, 0.f});
	REQUIRE(ed.OpenGroup(part.id));
	modeling::FaceId top = modeling::INVALID_ID;
	for (size_t f = 0; f < ModelOf(ed, part.id).Faces().size(); ++f)
		if (ModelOf(ed, part.id).Faces()[f].normal.y > 0.9f)
			top = modeling::FaceId(f);
	ed.Selection().faces = {top};
	ed.PaintSelection(red);
	ed.CloseAllGroups();
	REQUIRE(ed.SetExtrusionDepth(part.id, "0,7 m"));
	const auto painted = [&](const Document &d) {
		size_t n = 0;
		for (const modeling::Face &f : std::as_const(d.Entities().front().model).Faces())
			n += f.alive && f.material == red && f.normal.y > 0.9f ? 1u : 0u;
		return n;
	};
	CHECK_EQ(painted(ed.Doc()), 1u);
	const Result<Document, String> back = Document::FromJson(std::string_view(ed.Doc().ToJson()));
	REQUIRE(back.IsOk());
	CHECK_EQ(painted(back.Value()), 1u);
	// Le corps peut quitter la timeline sans changer de forme.
	const double volume = Volume(ModelOf(ed, part.id));
	REQUIRE(ed.ConvertToMesh(part.id));
	CHECK_EQ(ed.Doc().Find(part.id)->bodyId, 0u);
	CHECK_NEAR(Volume(ModelOf(ed, part.id)), volume, 1e-9);
}
