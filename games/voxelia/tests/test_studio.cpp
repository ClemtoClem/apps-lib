// Studio : création d'un mod de départ complet et valide.
#include <cpp-maker/test.hpp>

#include <i18n/i18n.hpp>

#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string>

#include <unistd.h>

#include <dataio/json.hpp>
#include <jobs/jobs.hpp>
#include <script/script.hpp>
#include <voxel/voxel.hpp>

#include "voxelia/content/content.hpp"
#include "voxelia/studio/model_tools.hpp"
#include "voxelia/studio/panels.hpp"

using namespace voxelia;

namespace {
namespace fs = std::filesystem;

struct TempMods {
	fs::path root = fs::temp_directory_path() / std::format("voxelia-studio-{}", ::getpid());
	TempMods() {
		fs::remove_all(root);
		fs::create_directories(root);
	}
	~TempMods() { fs::remove_all(root); }
};
} // namespace

TEST(Studio_StarterModTemplate) {
	TempMods t;
	CHECK(!studio::ValidModId(""));
	CHECK(!studio::ValidModId("core"));
	CHECK(!studio::ValidModId("MonMod")); // majuscules refusées
	CHECK(!studio::ValidModId("../evade"));
	CHECK(!studio::ValidModId("a b"));
	CHECK(studio::ValidModId("mon-mod_1"));

	auto created = studio::CreateStarterMod(t.root, "mon-mod_1", "Mon mod", "Un mod de test", "Moi", "1.2.3");
	REQUIRE(created.IsOk());
	const fs::path dir = created.Value();
	CHECK(fs::exists(dir / "mod.json"));
	CHECK(fs::exists(dir / "config.json"));
	CHECK(fs::exists(dir / "textures" / "assets.json"));
	CHECK(fs::exists(dir / "blocks" / "starter_block.json"));
	CHECK(fs::exists(dir / "recipes" / "starter.json"));
	CHECK(fs::exists(dir / "init.script"));

	// Refus d'un doublon ou d'un identifiant invalide, sans rien écraser.
	CHECK(!studio::CreateStarterMod(t.root, "mon-mod_1", "Autre", "", "", "").IsOk());
	CHECK(!studio::CreateStarterMod(t.root, "Core", "Autre", "", "", "").IsOk());

	// Les fichiers JSON se relisent et le mod est découvert avec ses fichiers.
	for (const char *rel : {"mod.json", "config.json", "textures/assets.json", "blocks/starter_block.json", "recipes/starter.json"})
		CHECK(dataio::LoadJsonFile((dir / rel).string()).IsOk());
	voxel::ModManager mods;
	CHECK_EQ(mods.Discover(t.root, {}), size_t{1});
	const voxel::ModInfo *info = mods.Find("mon-mod_1");
	REQUIRE(info != nullptr);
	CHECK_EQ(info->name, std::string("Mon mod"));
	CHECK_EQ(info->author, std::string("Moi"));
	CHECK_EQ(info->version, std::string("1.2.3"));
	CHECK_EQ(info->scripts.size(), size_t{1});

	// Le bloc, sa texture procédurale et sa recette sont exploitables par le moteur.
	voxel::BlockRegistry blocks;
	CHECK_EQ(mods.LoadContent(blocks), size_t{1});
	const voxel::BlockId block = blocks.Find("mon-mod_1:starter_block");
	REQUIRE(block != voxel::kAir);
	CHECK_EQ(blocks.Get(block).displayName, std::string(i18n::Tr("studio.starter.block.name")));
	CHECK_EQ(blocks.Get(block).soundGroup, std::string("core:stone"));
	const auto texture = mods.ResolveTexture("mon-mod_1:starter_block");
	REQUIRE(texture.has_value());
	CHECK(texture->procedural);

	// Le script de départ s'analyse sans erreur.
	std::ifstream script(dir / "init.script", std::ios::binary);
	const std::string source((std::istreambuf_iterator<char>(script)), std::istreambuf_iterator<char>());
	script::Interpreter vm;
	CHECK(vm.Check(source, "init.script").IsOk());
}

TEST(Studio_StarterModLoadsWithCore) {
	TempMods t;
	const fs::path repoMods = fs::path(__FILE__).parent_path().parent_path() / "mods";
	fs::create_directory_symlink(repoMods / "core", t.root / "core");
	REQUIRE(studio::CreateStarterMod(t.root, "starter_test", "Starter", "Mod de test", "Test", "0.1.0").IsOk());
	jobs::ThreadPool pool{4};
	Content content;
	REQUIRE(content.Load(t.root, {}, pool));
	CHECK(content.FindItem("starter_test:starter_block") != 0);
	CHECK(content.FindItem("starter_test:starter_block") < kItemBase);
	CHECK(std::ranges::any_of(content.recipes, [](const Recipe &r) { return r.id == "starter_test:starter_block"; }));
	const auto problems = content.Check();
	for (const std::string &p : problems)
		std::printf("    %s\n", p.c_str());
	CHECK(problems.empty());
}


namespace {
bool NearF(float a, float b, float eps = 1e-4f) { return std::abs(a - b) <= eps; }
voxel::Model OneBoxModel() {
	voxel::Model m;
	m.format = voxel::ModelFormat::Nodebox;
	voxel::ModelPart p;
	p.name = "base";
	voxel::ModelBox b;
	b.from = {0.f, 0.f, 0.f};
	b.size = {1.f, 1.f, 1.f};
	p.boxes.push_back(b);
	m.parts.push_back(std::move(p));
	return m;
}
} // namespace

TEST(Studio_ModelCollisionTemplates) {
	using namespace voxelia::studio;
	// Catalogue ordonné : libellés i18n présents et numérotation complète.
	const auto templates = CollisionTemplates();
	CHECK_EQ(templates.size(), size_t(CollisionTemplate::Count));
	for (size_t i = 0; i < templates.size(); ++i) {
		CHECK_EQ(int(templates[i].id), int(i));
		CHECK(templates[i].nameKey.starts_with("studio.collision.template."));
		CHECK(!templates[i].descriptionKey.empty());
	}
	voxel::Model model = OneBoxModel();
	// Cube plein centré, même en unités rig (la collision d'un bloc est en unités de bloc).
	model.unitsPerBlock = 16.f;
	const auto cube = MakeCollisionTemplate(CollisionTemplate::FullCube, model);
	REQUIRE(cube.size() == 1u);
	CHECK(NearF(cube[0].from.x, -0.5f) && NearF(cube[0].size.y, 1.f));
	CHECK(NearF(cube[0].from.x + cube[0].size.x, 0.5f));
	const auto slab = MakeCollisionTemplate(CollisionTemplate::Slab, model);
	REQUIRE(slab.size() == 1u);
	CHECK(NearF(slab[0].from.y, -0.5f) && NearF(slab[0].size.y, 0.5f));
	// Pente +Z : 4 boîtes en escalier montant vers +Z, volume d'un demi-bloc.
	const auto slope = MakeCollisionTemplate(CollisionTemplate::SlopePosZ, model);
	REQUIRE(slope.size() == 4u);
	float volume = 0.f, previousTop = -1.f;
	for (size_t i = 0; i < slope.size(); ++i) {
		const voxel::ModelBox &b = slope[i];
		CHECK(NearF(b.from.x, -0.5f) && NearF(b.size.x, 1.f));
		CHECK(NearF(b.from.z, -0.5f + 0.25f * float(i)) && NearF(b.size.z, 0.25f));
		const float top = b.from.y + b.size.y;
		CHECK(top > previousTop + 1e-4f); // marches croissantes
		previousTop = top;
		volume += b.size.x * b.size.y * b.size.z;
	}
	CHECK(NearF(volume, 0.625f)); // escalier de 4 marches : section pleine par quart de profondeur
	CHECK(NearF(previousTop, 0.5f));
	// Pente -Z : miroir de +Z (mêmes hauteurs, tranches de Z inversées) ; pentes X : montent selon X.
	const auto negZ = MakeCollisionTemplate(CollisionTemplate::SlopeNegZ, model);
	REQUIRE(negZ.size() == 4u);
	for (size_t i = 0; i < 4; ++i) {
		CHECK(NearF(negZ[i].from.y + negZ[i].size.y, slope[i].from.y + slope[i].size.y));
		CHECK(NearF(negZ[i].from.z, -slope[i].from.z - slope[i].size.z));
	}
	const auto posX = MakeCollisionTemplate(CollisionTemplate::SlopePosX, model);
	REQUIRE(posX.size() == 4u);
	CHECK(NearF(posX[0].from.x, -0.5f) && NearF(posX[3].from.x, 0.25f));
	CHECK(posX[3].from.y + posX[3].size.y > posX[0].from.y + posX[0].size.y);
	const auto negX = MakeCollisionTemplate(CollisionTemplate::SlopeNegX, model);
	REQUIRE(negX.size() == 4u);
	CHECK(negX[3].from.y + negX[3].size.y > negX[0].from.y + negX[0].size.y);
	CHECK(NearF(negX[3].from.y + negX[3].size.y, posX[3].from.y + posX[3].size.y));
	const auto pillar = MakeCollisionTemplate(CollisionTemplate::Pillar, model);
	REQUIRE(pillar.size() == 1u);
	CHECK(NearF(pillar[0].size.x, 0.5f) && NearF(pillar[0].size.z, 0.5f) && NearF(pillar[0].size.y, 1.f));

	// Collision depuis une box : mêmes coordonnées et dimensions.
	voxel::ModelBox source;
	source.from = {0.25f, 0.5f, -0.125f};
	source.size = {0.5f, 0.25f, 0.75f};
	const voxel::ModelBox copied = CollisionFromBox(source);
	CHECK(NearF(copied.from.x, 0.25f) && NearF(copied.from.y, 0.5f) && NearF(copied.from.z, -0.125f));
	CHECK(NearF(copied.size.x, 0.5f) && NearF(copied.size.y, 0.25f) && NearF(copied.size.z, 0.75f));
}

TEST(Studio_ModelBoxEditingTools) {
	using namespace voxelia::studio;
	// Extrusion : ajoute une boîte adjacente sur la face +X.
	voxel::Model m = OneBoxModel();
	int part = -1, box = -1;
	CHECK(ExtrudeFace(m, 0, 0, voxel::BoxFace::PosX, 0.25f, &part, &box));
	REQUIRE(m.parts[0].boxes.size() == 2u);
	CHECK(part == 0 && box == 1);
	CHECK(NearF(m.parts[0].boxes[1].from.x, 1.f) && NearF(m.parts[0].boxes[1].size.x, 0.25f));
	CHECK(NearF(m.parts[0].boxes[1].size.y, 1.f) && NearF(m.parts[0].boxes[1].size.z, 1.f));
	// Entrées invalides refusées.
	CHECK(!ExtrudeFace(m, 0, 0, voxel::BoxFace::PosX, 0.f));
	CHECK(!ExtrudeFace(m, 0, 99, voxel::BoxFace::PosX, 0.2f));
	CHECK(!ExtrudeFace(m, -1, 0, voxel::BoxFace::PosX, 0.2f));
	// Panneau en relief (marge) : section plus petite que la face source.
	CHECK(InsetExtrudeFace(m, 0, 0, voxel::BoxFace::PosX, 0.1f, 0.2f, &part, &box));
	REQUIRE(m.parts[0].boxes.size() == 3u);
	CHECK(NearF(m.parts[0].boxes[2].from.y, 0.1f) && NearF(m.parts[0].boxes[2].size.y, 0.8f));
	CHECK(NearF(m.parts[0].boxes[2].from.z, 0.1f) && NearF(m.parts[0].boxes[2].size.z, 0.8f));
	CHECK(NearF(m.parts[0].boxes[2].from.x, 1.f) && NearF(m.parts[0].boxes[2].size.x, 0.2f));
	// Push : enfonce la face -X d'une boîte sans l'inverser.
	voxel::Model p = OneBoxModel();
	CHECK(PushPullFace(p, 0, 0, voxel::BoxFace::NegX, -0.4f));
	CHECK(NearF(p.parts[0].boxes[0].from.x, 0.4f) && NearF(p.parts[0].boxes[0].size.x, 0.6f));
	CHECK(PushPullFace(p, 0, 0, voxel::BoxFace::NegX, -10.f)); // borné : la boîte garde une épaisseur positive
	CHECK(p.parts[0].boxes[0].size.x > 0.f && p.parts[0].boxes[0].size.x < 0.01f);
	// Division en deux le long de X.
	m = OneBoxModel();
	int secondPart = -1, secondBox = -1;
	CHECK(SplitBox(m, 0, 0, 0, 0.5f, &secondPart, &secondBox));
	REQUIRE(m.parts[0].boxes.size() == 2u);
	CHECK(secondPart == 0 && secondBox == 1);
	CHECK(NearF(m.parts[0].boxes[0].size.x, 0.5f) && NearF(m.parts[0].boxes[1].from.x, 0.5f));
	CHECK(NearF(m.parts[0].boxes[1].size.x, 0.5f));
	CHECK(!SplitBox(m, 0, 0, 3)); // axe invalide
	// Miroir : copie par rapport au plan X=0, puis retournement sur place.
	m = OneBoxModel();
	m.parts[0].boxes[0].from = {0.25f, 0.f, 0.f};
	m.parts[0].boxes[0].size = {0.5f, 1.f, 1.f};
	CHECK(MirrorBox(m, 0, 0, 0, true, &part, &box));
	REQUIRE(m.parts[0].boxes.size() == 2u);
	CHECK(NearF(m.parts[0].boxes[1].from.x, -0.75f) && NearF(m.parts[0].boxes[1].size.x, 0.5f));
	CHECK(MirrorBox(m, 0, 0, 0, false));
	CHECK(NearF(m.parts[0].boxes[0].from.x, -0.75f));
	// Réseau rectangulaire : 2×2×1 = 4 exemplaires, dont 3 copies.
	m = OneBoxModel();
	const int added = PatternBox(m, 0, 0, {2, 2, 1}, {2.f, 3.f, 0.f});
	CHECK_EQ(added, 3);
	CHECK_EQ(m.parts[0].boxes.size(), 4u);
	CHECK_EQ(PatternBox(m, 0, 0, {1, 1, 1}, {1.f, 1.f, 1.f}), 0);
}

TEST(ModelTools_FaceUvMoveAndMirror) {
	const voxel::FaceUv f{{8, 4, 16, 12}, 0};
	CHECK(studio::MoveFaceUv(f, -1, 100, -100, 64, 32).rect == (voxel::UvRect{56, 0, 64, 8}));
	CHECK(studio::MoveFaceUv(f, 3, 2, 3, 64, 32).rect == (voxel::UvRect{8, 4, 18, 15}));
	CHECK(studio::MoveFaceUv(f, 0, 100, 1, 64, 32).rect == (voxel::UvRect{15, 5, 16, 12})); // au moins un texel
	CHECK(studio::MoveFaceUv({{16, 4, 8, 12}, 0}, 1, 4, 0, 64, 32).rect == (voxel::UvRect{20, 4, 8, 12})); // reste retournée
	// Symétrie : la face garde le même dessin, vu dans un miroir ; deux symétries redonnent la boîte.
	for (int axis = 0; axis < 3; ++axis)
		for (uint8_t turns = 0; turns < 4; ++turns)
			for (size_t face = 0; face < 6; ++face) {
				voxel::Model m;
				m.boxUv = true;
				m.unitsPerBlock = 16.f;
				m.textureWidth = m.textureHeight = 64;
				voxel::ModelBox box;
				box.from = {2, 3, 4};
				box.size = {5, 6, 7};
				box.faces[face] = voxel::FaceUv{{8, 4, 16, 12}, turns};
				m.parts.push_back({});
				m.parts[0].boxes = {box};
				std::vector<voxel::ModelQuad> before, after;
				voxel::BuildQuads(m, {}, before);
				REQUIRE(studio::MirrorBox(m, 0, 0, axis, false));
				voxel::BuildQuads(m, {}, after);
				const size_t other = face / 2 == size_t(axis) ? face ^ 1 : face;
				for (const math::FVector3 &p : before[face].p) {
					const size_t k = size_t(&p - before[face].p);
					math::FVector3 mirrored = p;
					mirrored[axis] = -mirrored[axis];
					bool same = false;
					for (size_t j = 0; j < 4; ++j)
						if ((after[other].p[j] - mirrored).Length() < 1e-4f)
							same = std::fabs(after[other].uv[j].x - before[face].uv[k].x) < 1e-5f && std::fabs(after[other].uv[j].y - before[face].uv[k].y) < 1e-5f;
					if (!same) {
						std::printf("  axe %d, face %zu, quarts %d\n", axis, face, int(turns));
						CHECK(false);
						break;
					}
				}
				REQUIRE(studio::MirrorBox(m, 0, 0, axis, false));
				CHECK(m.parts[0].boxes[0].faces == box.faces);
			}
}

TEST(ModelTools_AutoCollisionCoversTheShape) {
	voxel::Model stairs;
	stairs.unitsPerBlock = 16.f;
	voxel::ModelBox low, high;
	low.from = {-8, -8, -8};
	low.size = {16, 8, 16};
	high.from = {-8, 0, 0};
	high.size = {16, 8, 8};
	stairs.parts.push_back({});
	stairs.parts[0].boxes = {low, high};
	const auto boxes = studio::AutoCollision(stairs);
	REQUIRE(boxes.size() == 2);
	CHECK(boxes[0].from == low.from && boxes[0].size == low.size);
	CHECK(boxes[1].from == high.from && boxes[1].size == high.size);
	const auto one = studio::AutoCollision(stairs, 1); // une seule boîte : tout le volume
	REQUIRE(one.size() == 1);
	CHECK(one[0].size == (math::FVector3{16, 16, 16}));
	// Barre tournée de 45° : couverte par peu de boîtes, sans remplir tout son cadre.
	voxel::Model bar;
	bar.unitsPerBlock = 16.f;
	voxel::ModelBox b;
	b.from = {-8, -1, -1};
	b.size = {16, 2, 2};
	bar.parts.push_back({});
	bar.parts[0].rotation = {0, 0, 45};
	bar.parts[0].boxes = {b};
	const auto cover = studio::AutoCollision(bar, 12);
	CHECK(cover.size() > 2 && cover.size() <= 12);
	std::vector<voxel::ModelQuad> quads;
	voxel::BuildQuads(bar, {}, quads);
	float volume = 0;
	for (const auto &c : cover)
		volume += c.size.x * c.size.y * c.size.z;
	const auto bounds = bar.Bounds().Size() * 16.f;
	CHECK(volume < bounds.x * bounds.y * bounds.z * 0.6f);
	for (const auto &q : quads)
		for (const auto &p : q.p)
			CHECK(std::ranges::any_of(cover, [&](const voxel::ModelBox &c) {
				const math::FVector3 u = p * 16.f, to = c.To();
				return u.x >= c.from.x - 1e-3f && u.y >= c.from.y - 1e-3f && u.z >= c.from.z - 1e-3f && u.x <= to.x + 1e-3f && u.y <= to.y + 1e-3f && u.z <= to.z + 1e-3f;
			}));
}

TEST(ModelTools_SketchSnapsCutsAndTransforms) {
	voxel::Model m;
	m.unitsPerBlock = 16.f;
	m.parts.push_back({});
	m.parts[0].pivot = {1, 2, 3};
	m.parts[0].rotation = {20, -35, 50};
	voxel::ModelBox cube;
	cube.from = {0, 0, 0};
	cube.size = {16, 16, 16};
	m.parts[0].boxes = {cube};
	// Le repère d'une partie tournée est bien l'inverse de celui du dessin.
	std::vector<voxel::ModelQuad> quads;
	voxel::BuildQuads(m, {}, quads);
	CHECK((studio::ToPartSpace(m, 0, quads[0].p[0]) - math::FVector3{16, 16, 16}).Length() < 1e-3f);
	const math::FVector3 p{3, -7, 11};
	CHECK((studio::ToPartSpace(m, 0, studio::FromPartSpace(m, 0, p)) - p).Length() < 1e-3f);
	// Accrochage : bord, milieu, repère, sinon grille.
	const std::vector<math::FVector3> guides{{5.3f, 0, 0}};
	const auto lines = studio::SnapLines(m, 0, 0, guides);
	CHECK(studio::SnapValue(15.8f, 1.f, 0.4f, lines).kind == studio::SnapKind::Edge);
	CHECK(studio::SnapValue(8.1f, 1.f, 0.4f, lines).kind == studio::SnapKind::Middle);
	CHECK_EQ(studio::SnapValue(5.2f, 1.f, 0.4f, lines).value, 5.3f);
	CHECK_EQ(studio::SnapValue(3.4f, 1.f, 0.4f, lines).value, 3.f);
	CHECK_EQ(studio::SnapValue(3.4f, 0.f, 0.4f, lines).value, 3.4f);
	// Percer : le volume retiré est exact, les morceaux ne se recouvrent pas.
	const auto volume = [](const std::vector<voxel::ModelBox> &boxes) {
		float v = 0;
		for (const auto &b : boxes)
			v += b.size.x * b.size.y * b.size.z;
		return v;
	};
	const auto check = [&](const math::FVector3 &lo, const math::FVector3 &hi, float removed, size_t pieces) {
		const auto out = studio::SubtractBox(cube, lo, hi);
		CHECK_EQ(out.size(), pieces);
		CHECK(std::fabs(volume(out) - (4096.f - removed)) < 1e-2f);
		for (size_t i = 0; i < out.size(); ++i)
			for (size_t j = i + 1; j < out.size(); ++j) {
				bool apart = false;
				for (int k = 0; k < 3; ++k)
					apart = apart || out[i].To()[k] <= out[j].from[k] + 1e-4f || out[j].To()[k] <= out[i].from[k] + 1e-4f;
				CHECK(apart);
			}
	};
	check({4, 4, 4}, {12, 12, 12}, 512.f, 6); // cavité
	check({4, -5, 4}, {12, 30, 12}, 1024.f, 4); // trou traversant
	check({0, 12, 0}, {16, 16, 16}, 1024.f, 1); // face enfoncée
	check({20, 0, 0}, {30, 16, 16}, 0.f, 1); // à côté : intacte
	check({-1, -1, -1}, {17, 17, 17}, 4096.f, 0); // tout
	CHECK(!studio::CutVolume(m, 0, {20, 0, 0}, {30, 1, 1}));
	CHECK(studio::CutVolume(m, 0, {4, 8, 4}, {12, 16, 12}));
	CHECK_EQ(m.parts[0].boxes.size(), size_t{5});
	CHECK_EQ(studio::AddVolume(m, 0, {4, 16, 4}, {12, 20, 12}, 0), 5);
	CHECK_EQ(studio::AddVolume(m, 0, {4, 16, 4}, {4, 20, 12}, 0), -1);
}

TEST(ModelTools_ShapesMergeAndSeries) {
	using studio::SketchShape;
	const auto volume = [](const auto &list) {
		float v = 0;
		for (const auto &b : list) {
			const math::FVector3 d = b.hi - b.lo;
			v += d.x * d.y * d.z;
		}
		return v;
	};
	const auto valid = [](const std::vector<studio::Volume> &list, float size) { // dans la boîte, sans recouvrement
		for (size_t i = 0; i < list.size(); ++i) {
			for (int k = 0; k < 3; ++k)
				if (list[i].lo[k] < -1e-4f || list[i].hi[k] > size + 1e-4f || list[i].hi[k] <= list[i].lo[k])
					return false;
			for (size_t j = i + 1; j < list.size(); ++j) {
				bool apart = false;
				for (int k = 0; k < 3; ++k)
					apart = apart || list[i].hi[k] <= list[j].lo[k] + 1e-4f || list[j].hi[k] <= list[i].lo[k] + 1e-4f;
				if (!apart)
					return false;
			}
		}
		return true;
	};
	const math::FVector3 lo{0, 0, 0}, hi{16, 16, 16};
	for (int axis = 0; axis < 3; ++axis) {
		const auto cylinder = studio::ShapeVolumes(SketchShape::Cylinder, lo, hi, axis, 1.f);
		CHECK(valid(cylinder, 16.f));
		CHECK(cylinder.size() <= 16);
		CHECK_NEAR(volume(cylinder) / (3.14159f * 64.f * 16.f), 1.f, 0.04f);
		const auto sphere = studio::ShapeVolumes(SketchShape::Sphere, lo, hi, axis, 1.f);
		CHECK(valid(sphere, 16.f));
		CHECK_NEAR(volume(sphere) / (4.f / 3.f * 3.14159f * 512.f), 1.f, 0.08f);
	}
	const auto ramp = studio::ShapeVolumes(SketchShape::Ramp, lo, hi, 1, 4.f, false, 0, true);
	CHECK_EQ(ramp.size(), size_t{4});
	CHECK_EQ(ramp.front().hi.y, 4.f);
	CHECK_EQ(ramp.back().hi.y, 16.f);
	const auto hung = studio::ShapeVolumes(SketchShape::Ramp, lo, hi, 1, 4.f, true, 0, false); // suspendue, descend vers x = 0
	CHECK_EQ(hung.front().lo.y, 0.f);
	CHECK_EQ(hung.back().lo.y, 12.f);
	CHECK_EQ(studio::ShapeVolumes(SketchShape::Sphere, lo, {1, 1, 1}, 1, 1.f).size(), size_t{1}); // une seule case

	// Percer un cylindre : volume exact, morceaux réunis.
	voxel::Model m;
	m.parts.push_back({});
	m.parts[0].name = "corps";
	voxel::ModelBox cube;
	cube.size = {16, 16, 16};
	m.parts[0].boxes = {cube};
	const auto hole = studio::ShapeVolumes(SketchShape::Cylinder, {4, 0, 4}, {12, 16, 12}, 1, 1.f);
	CHECK(studio::CutVolumes(m, 0, hole));
	float left = 0;
	for (const auto &b : m.parts[0].boxes)
		left += b.size.x * b.size.y * b.size.z;
	CHECK_NEAR(left, 4096.f - volume(hole), 0.05f);
	CHECK(m.parts[0].boxes.size() <= hole.size() * 2 + 2);
	std::vector<voxel::ModelBox> halves{cube, cube, cube};
	halves[1].from.x = 16;
	halves[2].from.x = 40; // disjointe
	studio::MergeBoxes(halves);
	CHECK_EQ(halves.size(), size_t{2});
	CHECK_EQ(halves[0].size.x, 32.f);

	// Copies en série : boîte, partie (noms uniques), collision, élément absent.
	m.parts[0].boxes = {cube};
	CHECK_EQ(studio::CopyShifted(m, 0, 0, {20, 0, 0}, 3), 1);
	CHECK_EQ(m.parts[0].boxes.size(), size_t{4});
	CHECK_EQ(m.parts[0].boxes[3].from.x, 60.f);
	CHECK_EQ(studio::CopyShifted(m, 0, -1, {0, 5, 0}, 2), 1);
	CHECK_EQ(m.parts[2].name, std::string("corps 3"));
	CHECK_EQ(m.parts[2].pivot.y, 10.f);
	CHECK_EQ(m.parts[2].boxes[0].from.y, 10.f);
	m.collision = {cube};
	CHECK_EQ(studio::CopyShifted(m, -1, 0, {0, 0, 16}, 1), 1);
	CHECK_EQ(m.collision[1].from.z, 16.f);
	CHECK_EQ(studio::CopyShifted(m, 7, 0, {}, 1), -1);
	CHECK_EQ(studio::CopyShifted(m, 0, 99, {}, 1), -1);
}

TEST(ModelTools_BoxGroups) {
	voxel::Model m;
	m.unitsPerBlock = 16.f;
	m.parts.resize(2);
	m.parts[1].pivot = {4, 0, 0};
	m.parts[1].rotation = {0, 90, 0};
	voxel::ModelBox a, b;
	a.size = {2, 2, 2};
	b.from = {5, 0, 0};
	b.size = {1, 1, 1};
	m.parts[0].boxes = {a, b, a};
	m.parts[1].boxes = {b};
	const std::vector<studio::BoxRef> group{{0, 1}, {1, 0}};
	// Les deux boîtes se déplacent du même vecteur dans le monde, malgré la rotation de la seconde partie.
	const math::FVector3 before0 = studio::FromPartSpace(m, 0, m.parts[0].boxes[1].from), before1 = studio::FromPartSpace(m, 1, m.parts[1].boxes[0].from);
	studio::MoveBoxes(m, group, 0, {16, 0, 0});
	CHECK((studio::FromPartSpace(m, 0, m.parts[0].boxes[1].from) - before0 - math::FVector3{1, 0, 0}).Length() < 1e-4f);
	CHECK((studio::FromPartSpace(m, 1, m.parts[1].boxes[0].from) - before1 - math::FVector3{1, 0, 0}).Length() < 1e-4f);
	const auto copies = studio::CopyBoxes(m, group, 0, {0, 16, 0}, 3);
	REQUIRE(copies.size() == 2);
	CHECK(copies[0] == (studio::BoxRef{0, 5}));
	CHECK(copies[1] == (studio::BoxRef{1, 3}));
	CHECK_NEAR(studio::FromPartSpace(m, 1, m.parts[1].boxes[3].from).y - before1.y, 3.f, 1e-4f);
	// Suppression dans le désordre, doublons et rangs invalides compris.
	const std::vector<studio::BoxRef> gone{{0, 0}, {0, 4}, {1, 1}, {0, 0}, {0, 99}, {7, 0}, {0, 2}};
	studio::EraseBoxes(m, gone);
	CHECK_EQ(m.parts[0].boxes.size(), size_t{3});
	CHECK_EQ(m.parts[0].boxes[0].size.x, 1.f);
	CHECK_EQ(m.parts[1].boxes.size(), size_t{3});
}
