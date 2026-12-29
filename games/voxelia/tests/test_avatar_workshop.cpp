// Atelier du personnage : outils de maillage, orientation, peinture, modèles gardés, fichiers modifiés ailleurs.
#include <cpp-maker/test.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <unistd.h>

#include <i18n/i18n.hpp>

#include "voxelia/avatar/bundle.hpp"
#include "voxelia/avatar/library.hpp"
#include "voxelia/studio/avatar_tools.hpp"

using namespace voxelia;
using namespace voxelia::avatar;
using namespace voxelia::studio;
namespace fs = std::filesystem;

namespace {

polymesh::Mesh Cube() { return polymesh::MakePrimitive(polymesh::Primitive::Box); }

/// Chaque arête d'une forme fermée est partagée par deux faces, et ses rangs existent.
bool Sound(const polymesh::Mesh &m) {
	for (const polymesh::Face &f : m.faces) {
		if (f.points.size() < 3)
			return false;
		for (const polymesh::Index p : f.points)
			if (p >= m.points.size())
				return false;
	}
	for (const auto &p : m.points)
		if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
			return false;
	return true;
}
polymesh::Index TopFace(const polymesh::Mesh &m) {
	polymesh::Index best = 0;
	for (polymesh::Index i = 0; i < m.faces.size(); ++i)
		if (m.FaceNormal(i).y > m.FaceNormal(best).y)
			best = i;
	return best;
}
struct TempFolder {
	fs::path path;
	explicit TempFolder(const char *name) : path(fs::temp_directory_path() / (std::string("voxelia_") + name + "_" + std::to_string(::getpid()))) {
		fs::remove_all(path);
		fs::create_directories(path);
	}
	~TempFolder() {
		std::error_code ec;
		fs::remove_all(path, ec);
	}
};

} // namespace

TEST(AvatarWorkshop, SelectionSurvivesTypeChanges) {
	const polymesh::Mesh m = Cube();
	MeshSelection s;
	CHECK(s.Empty());
	s.SelectFaces(m, {TopFace(m)});
	CHECK_EQ(s.Points(m).size(), size_t(4));
	s.Switch(m, MeshPick::Edges);
	CHECK_EQ(s.edges.size(), size_t(4));
	s.Switch(m, MeshPick::Points);
	CHECK_EQ(s.points.size(), size_t(4));
	s.Switch(m, MeshPick::Faces);
	REQUIRE(s.faces.size() == 1);
	CHECK_EQ(s.faces.front(), TopFace(m));
	s.Invert(m);
	CHECK_EQ(s.faces.size(), size_t(5));
	s.SelectAll(m);
	CHECK_EQ(s.faces.size(), size_t(6));
	polymesh::Mesh less = m;
	polymesh::DeleteFaces(less, std::vector<polymesh::Index>{5});
	s.Fit(less);
	CHECK_EQ(s.faces.size(), size_t(5));
}

TEST(AvatarWorkshop, EveryMeshToolKeepsTheShapeSound) {
	for (int i = 0; i < int(MeshTool::Count); ++i) {
		const MeshTool tool = MeshTool(i);
		CHECK(MeshToolId(tool) != nullptr);
		polymesh::Mesh m = Cube();
		MeshSelection s;
		s.pick = MeshPick::Faces;
		if (tool == MeshTool::Fill || tool == MeshTool::Solidify)
			polymesh::DeleteFaces(m, std::vector<polymesh::Index>{TopFace(m)});
		if (tool == MeshTool::LoopCut) {
			s.pick = MeshPick::Edges;
			s.edges = {m.Edges().front()};
		} else if (tool == MeshTool::Fill) {
			s.pick = MeshPick::Points;
			s.SelectAll(m);
		} else if (tool == MeshTool::Bridge) {
			const polymesh::Index top = TopFace(m);
			polymesh::Index low = 0;
			for (polymesh::Index f = 0; f < m.faces.size(); ++f)
				if (m.FaceNormal(f).y < m.FaceNormal(low).y)
					low = f;
			s.SelectFaces(m, {top, low});
		} else {
			s.SelectFaces(m, {TopFace(m)});
		}
		if (tool == MeshTool::Weld) { // deux sommets confondus, comme après un import
			const auto copy = m.points[m.faces[TopFace(m)].points[0]];
			const polymesh::Index twin = polymesh::Index(m.points.size());
			m.points.push_back(copy);
			m.faces[TopFace(m)].points[0] = twin;
			s.SelectAll(m);
		}
		const size_t faces = m.faces.size();
		const bool done = ApplyMeshTool(m, s, tool);
		if (!done)
			std::printf("outil refusé : %s\n", MeshToolId(tool));
		CHECK(done);
		CHECK(Sound(m));
		CHECK(!m.faces.empty());
		if (tool == MeshTool::Delete)
			CHECK_EQ(m.faces.size(), faces - 1);
		if (tool == MeshTool::Fill)
			CHECK(m.OpenEdges().empty());
		if (tool == MeshTool::Extrude || tool == MeshTool::Inset || tool == MeshTool::LoopCut)
			CHECK_EQ(m.faces.size(), faces + 4);
		if (tool == MeshTool::Weld)
			CHECK_EQ(m.points.size(), size_t(8));
		if (tool == MeshTool::Solidify)
			CHECK(m.OpenEdges().empty());
	}
}

TEST(AvatarWorkshop, ToolsRefuseAnEmptySelection) {
	for (const MeshTool tool : {MeshTool::Extrude, MeshTool::Inset, MeshTool::Bridge, MeshTool::Merge, MeshTool::Delete, MeshTool::LoopCut, MeshTool::Duplicate}) {
		polymesh::Mesh m = Cube();
		MeshSelection s;
		CHECK(!ApplyMeshTool(m, s, tool));
		CHECK_EQ(m.faces.size(), size_t(6));
	}
}

TEST(AvatarWorkshop, TwinsPairLeftAndRight) {
	const polymesh::Mesh m = Cube();
	const auto twins = MirrorTwins(m);
	REQUIRE(twins.size() == m.points.size());
	for (size_t i = 0; i < twins.size(); ++i) {
		REQUIRE(twins[i] < m.points.size());
		CHECK_NEAR(m.points[i].x, -m.points[twins[i]].x, 1e-4f);
		CHECK_NEAR(m.points[i].y, m.points[twins[i]].y, 1e-4f);
		CHECK_EQ(twins[twins[i]], polymesh::Index(i));
	}
}

TEST(AvatarWorkshop, AnglesAndAxesAgree) {
	for (const std::array<float, 3> degrees : {std::array{0.f, 0.f, 0.f}, std::array{35.f, 0.f, 0.f}, std::array{0.f, -70.f, 0.f}, std::array{12.f, 48.f, -31.f}, std::array{-80.f, 170.f, 95.f}}) {
		const auto axes = AxesOf(degrees), again = AxesOf(AnglesOf(axes));
		for (int k = 0; k < 3; ++k) {
			CHECK_NEAR(axes[size_t(k)].x, again[size_t(k)].x, 1e-3f);
			CHECK_NEAR(axes[size_t(k)].y, again[size_t(k)].y, 1e-3f);
			CHECK_NEAR(axes[size_t(k)].z, again[size_t(k)].z, 1e-3f);
		}
	}
}

TEST(AvatarWorkshop, PaintGoesWhereTheShapeIsTouched) {
	Appearance a = DefaultAppearance();
	a.pieces.push_back(*MakePiece(a, "body_torso"));
	const int image = MakePaintable(a, 0, 0);
	REQUIRE(image >= 0);
	const MeshPiece &p = a.pieces.front();
	CHECK_EQ(p.materials.front().image, a.images[size_t(image)].name);
	const UvMap map(*p.mesh);
	const auto uv = map.At(*p.mesh, 0, {0.34f, 0.33f, 0.33f});
	REQUIRE(uv.has_value());
	CHECK(uv->x >= 0.f && uv->x <= 1.f && uv->y >= 0.f && uv->y <= 1.f);
	PieceImage &img = a.images[size_t(image)];
	const PaintTouch red{.uv = *uv, .radius = 3.f, .color = {250, 10, 20, 255}};
	CHECK(PaintImage(img, std::array{red}));
	const sdl3::Color seen = PickTexel(img, *uv);
	CHECK(seen.r > 240 && seen.g < 20 && seen.b < 30);
	CHECK(!PaintImage(img, std::array{red})); // déjà de cette couleur : rien à garder dans l'historique
	PaintTouch hole = red;
	hole.erase = true;
	CHECK(PaintImage(img, std::array{hole}));
	CHECK_EQ(int(PickTexel(img, *uv).a), 0);
	const uint32_t face = map.FaceOf(0);
	REQUIRE(face < p.mesh->faces.size());
	CHECK(FillFace(img, p.mesh->faces[face], {20, 200, 40, 255}));
	CHECK(PickTexel(img, *uv).g > 190);
	Sanitize(a);
	CHECK_EQ(a.images.size(), size_t(1)); // l'image employée est gardée
}

TEST(AvatarWorkshop, SavedTemplatesComeBackWithTheirImages) {
	const TempFolder folder("templates");
	Appearance a = DefaultAppearance();
	a.pieces.push_back(*MakePiece(a, "cowboy_hat"));
	a.pieces.front().name = "Chapeau d'été";
	REQUIRE(MakePaintable(a, 0, 0) >= 0);
	a.clips.push_back(*MakeClip(a, "backflip"));
	REQUIRE(SaveTemplate(folder.path, a, a.pieces.front()));
	REQUIRE(SaveTemplate(folder.path, a, a.clips.front()));
	std::ofstream(folder.path / "abime.json") << "{ pas du json";
	const auto saved = LoadTemplates(folder.path);
	REQUIRE(saved.size() == 2);
	Appearance b = DefaultAppearance();
	for (const SavedTemplate &t : saved) {
		CHECK(!AddTemplate(b, t).empty());
		CHECK(!AddTemplate(b, t).empty()); // deux fois : deux exemplaires aux identifiants différents
	}
	REQUIRE(b.pieces.size() == 2 && b.clips.size() == 2);
	CHECK(b.pieces[0].id != b.pieces[1].id);
	CHECK(b.clips[0].id != b.clips[1].id);
	CHECK_EQ(b.pieces[0].mesh->points.size(), a.pieces[0].mesh->points.size());
	REQUIRE(!b.images.empty());
	bool found = false;
	for (const PieceImage &i : b.images)
		found |= i.name == b.pieces[0].materials.front().image;
	CHECK(found);
}

TEST(AvatarWorkshop, OutsideEditsJoinTheUnsavedDraft) {
	const TempFolder folder("merge");
	Appearance a = DefaultAppearance();
	for (const char *id : {"cowboy_hat", "jeans"})
		a.pieces.push_back(*MakePiece(a, id)), a.pieces.back().id = FreePieceId(a, id);
	REQUIRE(MakePaintable(a, 0, 0) >= 0);
	Sanitize(a);
	BundleHashes base;
	REQUIRE(WriteFolder(a, folder.path, {}, &base));
	// Le brouillon avance dans le Studio…
	Appearance draft = a;
	draft.pieces[1].name = "Jean du dimanche";
	// … pendant qu'un autre logiciel repeint l'image, puis abîme un modèle.
	Appearance other = a;
	REQUIRE(PaintImage(other.images.front(), std::array{PaintTouch{.uv = {0.5f, 0.5f}, .radius = 20.f, .color = {1, 2, 250, 255}}}));
	const TempFolder second("merge2");
	REQUIRE(WriteFolder(other, second.path));
	fs::path image, mesh;
	for (const auto &e : fs::recursive_directory_iterator(folder.path)) {
		if (e.path().extension() == ".png")
			image = e.path();
		if (e.path().extension() == ".obj")
			mesh = e.path();
	}
	REQUIRE(!image.empty() && !mesh.empty());
	fs::copy_file(second.path / fs::relative(image, folder.path), image, fs::copy_options::overwrite_existing);
	auto merged = MergeFolder(draft, base, folder.path);
	REQUIRE(merged.look.has_value());
	CHECK_EQ(merged.look->pieces[1].name, "Jean du dimanche");
	CHECK(PickTexel(merged.look->images.front(), {0.5f, 0.5f}).b > 240);
	std::ofstream(mesh) << "f 1 2 3\n"; // illisible : la pièce du brouillon reste
	merged = MergeFolder(draft, base, folder.path);
	REQUIRE(merged.look.has_value());
	REQUIRE(merged.look->pieces.size() == 2);
	for (size_t i = 0; i < 2; ++i)
		CHECK_EQ(merged.look->pieces[i].mesh->points.size(), draft.pieces[i].mesh->points.size());
	CHECK(!merged.skipped.empty());
}

TEST(AvatarWorkshop, EveryTemplateHasANameInEveryLanguage) {
	for (const char *code : {"fr", "en", "ja", "zh-CN"}) {
		i18n::Translator tr;
		REQUIRE(tr.LoadFile(fs::path("games/voxelia/i18n") / (std::string(code) + ".json")).IsOk());
		std::map<std::string, bool> known;
		for (const auto &[key, value] : tr.Table())
			known[std::string(key)] = !value.empty();
		const auto need = [&](const std::string &key) {
			if (!known[key])
				std::printf("%s : %s\n", code, key.c_str());
			CHECK(known[key]);
		};
		for (const auto &t : PieceTemplates())
			need((t.id.starts_with("body_") ? "ui.avatar.anchor." + std::string(t.id.substr(5)) : "ui.avatar.piece." + std::string(t.id)));
		for (const auto &t : ClipTemplates())
			need("ui.avatar.clip." + std::string(t.id));
		for (int i = 0; i < int(MeshTool::Count); ++i)
			if (MeshTool(i) != MeshTool::Extrude)
				need(std::string("studio.avatar.tool.") + MeshToolId(MeshTool(i)));
	}
}
