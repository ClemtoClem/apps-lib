// Studio : création d'un plugin de départ complet et valide.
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
#include <voxel/voxel.hpp>

#include "voxelia/content/content.hpp"
#include "voxelia/studio/model_tools.hpp"
#include "voxelia/studio/panels.hpp"
#include "voxelia/studio/translation_store.hpp"

using namespace voxelia;

namespace {
namespace fs = std::filesystem;

struct TempPlugins {
	fs::path root = fs::temp_directory_path() / std::format("voxelia-studio-{}", ::getpid());
	TempPlugins() {
		fs::remove_all(root);
		fs::create_directories(root);
	}
	~TempPlugins() { fs::remove_all(root); }
};
} // namespace

TEST(Studio_StarterPluginTemplate) {
	i18n::SetupOptions texts; // le plugin de départ reprend les textes du jeu dans chaque langue
	texts.appName = "voxelia";
	texts.directory = fs::path(__FILE__).parent_path().parent_path() / "i18n";
	texts.language = "fr";
	REQUIRE(i18n::Setup(texts).ok);
	TempPlugins t;
	CHECK(!studio::ValidPluginId(""));
	CHECK(!studio::ValidPluginId("vanilla"));
	CHECK(!studio::ValidPluginId("MonPlugin")); // majuscules refusées
	CHECK(!studio::ValidPluginId("../evade"));
	CHECK(!studio::ValidPluginId("a b"));
	CHECK(studio::ValidPluginId("mon-mod_1"));

	auto created = studio::CreateStarterPlugin(t.root, "mon-mod_1", "Mon plugin", "Un plugin de test", "Moi", "1.2.3");
	REQUIRE(created.IsOk());
	const fs::path dir = created.Value();
	CHECK(fs::exists(dir / "plugin.json"));
	CHECK(fs::exists(dir / "config.json"));
	CHECK(fs::exists(dir / "textures" / "assets.json"));
	CHECK(fs::exists(dir / "blocks" / "starter_block.json"));
	CHECK(fs::exists(dir / "recipes" / "starter.json"));
	CHECK(fs::exists(dir / "src" / "main.cpp"));
	CHECK(fs::exists(dir / "plugin.toml"));
	// Aucun texte en dur : tout ce que le code affiche a sa clé dans chaque langue du jeu.
	for (const i18n::LanguageInfo &language : i18n::Languages()) {
		i18n::Translator catalog;
		REQUIRE(catalog.LoadFile(dir / "i18n" / (language.code + ".json")).IsOk());
		for (const std::string &key : studio::CodeTextKeys(dir / "src"))
			CHECK(catalog.Contains(key));
		CHECK(catalog.Contains("block.mon-mod_1.starter_block.name"));
	}

	// Refus d'un doublon ou d'un identifiant invalide, sans rien écraser.
	CHECK(!studio::CreateStarterPlugin(t.root, "mon-mod_1", "Autre", "", "", "").IsOk());
	CHECK(!studio::CreateStarterPlugin(t.root, "Core", "Autre", "", "", "").IsOk());

	// Les fichiers JSON se relisent et le plugin est découvert avec ses fichiers.
	for (const char *rel : {"plugin.json", "config.json", "textures/assets.json", "blocks/starter_block.json", "recipes/starter.json"})
		CHECK(dataio::LoadJsonFile((dir / rel).string()).IsOk());
	voxel::PluginManager plugins;
	CHECK_EQ(plugins.Discover(t.root, {}), size_t{1});
	CHECK(plugins.Find("mon-mod_1")->state == voxel::PluginState::MissingDependency); // il lui faut « vanilla »
	fs::create_directories(t.root / "vanilla");
	std::ofstream(t.root / "vanilla" / "plugin.json") << R"({"id": "vanilla", "kind": "library"})";
	CHECK_EQ(plugins.Discover(t.root, {}), size_t{2});
	const voxel::PluginInfo *info = plugins.Find("mon-mod_1");
	REQUIRE(info != nullptr);
	CHECK(info->enabled);
	CHECK_EQ(info->name, std::string("plugin.mon-mod_1.name")); // le JSON ne contient que des clés
	CHECK_EQ(info->author, std::string("Moi"));
	CHECK_EQ(info->version, std::string("1.2.3"));
	CHECK_EQ(info->sources.size(), size_t{1});

	// Le bloc, sa texture procédurale et sa recette sont exploitables par le moteur.
	voxel::BlockRegistry blocks;
	CHECK_EQ(plugins.LoadContent(blocks), size_t{1});
	const voxel::BlockId block = blocks.Find("mon-mod_1:starter_block");
	REQUIRE(block != voxel::kAir);
	CHECK_EQ(blocks.Get(block).displayName, std::string("block.mon-mod_1.starter_block.name"));
	CHECK_EQ(blocks.Get(block).soundGroup, std::string("vanilla:stone"));
	const auto texture = plugins.ResolveTexture("mon-mod_1:starter_block");
	REQUIRE(texture.has_value());
	CHECK(texture->procedural);

	// Le code de départ déclare son point d'entrée, et sa fiche nomme la cible de cpp-maker.
	const auto read = [](const fs::path &p) {
		std::ifstream in(p, std::ios::binary);
		return std::string(std::istreambuf_iterator<char>(in), {});
	};
	const std::string source = read(dir / "src" / "main.cpp");
	CHECK(source.contains("VOXELIA_PLUGIN(Init)"));
	CHECK(source.contains("\"hello_mon_mod_1\""));
	CHECK(source.find("studio.starter.") == std::string::npos); // aucun texte sans traduction
	CHECK(read(dir / "plugin.toml").contains("name = \"mon-mod_1\""));
}

TEST(Studio_StarterPluginLoadsWithCore) {
	TempPlugins t;
	const fs::path repoPlugins = fs::path(__FILE__).parent_path().parent_path() / "plugins";
	fs::create_directory_symlink(repoPlugins / "vanilla", t.root / "vanilla");
	REQUIRE(studio::CreateStarterPlugin(t.root, "starter_test", "Starter", "Plugin de test", "Test", "0.1.0").IsOk());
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
	// Pentes : une vraie boîte triangulaire, l'arête haute enlevée du côté bas.
	for (const auto &[id, cut, height] : {std::tuple{CollisionTemplate::SlopePosZ, "up north", 1.f}, {CollisionTemplate::SlopeNegZ, "up south", 1.f}, {CollisionTemplate::SlopePosX, "up west", 1.f},
										  {CollisionTemplate::SlopeNegX, "up east", 1.f}, {CollisionTemplate::SlopeHalf, "up north", 0.5f}, {CollisionTemplate::SlopeQuarter, "up north", 0.25f}}) {
		const auto slope = MakeCollisionTemplate(id, model);
		REQUIRE(slope.size() == 1u);
		CHECK_EQ(voxel::CutName(slope[0].cuts[0]), std::string(cut));
		CHECK(NearF(slope[0].size.y, height));
		CHECK(NearF(CutAngle(slope[0], slope[0].cuts[0]), std::atan(height) * math::RAD2DEG));
	}
	const auto corner = MakeCollisionTemplate(CollisionTemplate::SlopeCorner, model);
	REQUIRE(corner.size() == 1u);
	CHECK(corner[0].cuts[1] != voxel::BoxCut{});
	// Miroir : la pente se retourne avec sa boîte.
	voxel::BoxCuts cuts = corner[0].cuts;
	MirrorCuts(cuts, 2);
	CHECK_EQ(voxel::CutName(cuts[0]), std::string("up south"));
	CHECK_EQ(voxel::CutName(cuts[1]), std::string("up west"));
	// Chaque choix du menu porte un nom lisible par le jeu.
	for (const voxel::BoxCut &c : CutChoices().subspan(1))
		CHECK(voxel::CutFromName(voxel::CutName(c)) == std::optional(c));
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

TEST(Studio_StarterPluginKinds) {
	TempPlugins t;
	for (const voxel::PluginKindName &k : voxel::kPluginKinds) {
		const std::string id = std::format("essai_{}", k.name);
		const auto made = studio::CreateStarterPlugin(t.root, id, "Essai", "", "", "", k.name);
		REQUIRE(made.IsOk());
		CHECK_EQ(fs::exists(made.Value() / "blocks"), !k.serverOnly); // les joueurs ne verraient pas ses blocs
		CHECK(fs::exists(made.Value() / "src" / "main.cpp"));
	}
	fs::create_directories(t.root / "vanilla");
	std::ofstream(t.root / "vanilla" / "plugin.json") << R"({"id": "vanilla", "kind": "library"})";
	voxel::PluginManager plugins;
	CHECK_EQ(plugins.Discover(t.root, Content::Selection({}, "essai_game")), size_t{7});
	const auto active = [&](std::string_view id) { return plugins.Find(id)->enabled; };
	CHECK(active("vanilla"));
	CHECK(active("essai_normal"));
	CHECK(active("essai_game"));
	CHECK(!active("essai_library")); // rien ne la demande
	CHECK(!active("essai_server"));
	CHECK(!active("essai_server_game"));
	CHECK(Content::CheckPlugins(plugins.Plugins()).empty());
	(void)plugins.Discover(t.root, Content::Selection({}, "essai_server_game", true));
	CHECK(active("essai_server"));
	CHECK(active("essai_server_game"));
	CHECK(!active("essai_game")); // un seul jeu, serveur compris
}

TEST(Content_OptionalDependencyRecipes) {
	TempPlugins t;
	const auto write = [&](const std::string &file, std::string_view text) {
		fs::create_directories((t.root / file).parent_path());
		std::ofstream(t.root / file) << text;
	};
	write("vanilla/plugin.json", R"({"id": "vanilla", "kind": "library"})");
	write("vanilla/blocks/stone.json", R"([{"id": "stone"}])");
	write("extra/plugin.json", R"({"id": "extra", "dependencies": ["vanilla"]})");
	write("extra/blocks/gem.json", R"([{"id": "gem"}])");
	write("main/plugin.json", R"({"id": "main", "dependencies": ["vanilla"], "optionalDependencies": ["extra"]})");
	write("main/recipes/a.json", R"([{"type": "recipe", "id": "main:a", "result": "vanilla:stone", "ingredients": ["extra:gem"]},
		{"type": "recipe", "id": "main:b", "result": "vanilla:stone", "ingredients": ["vanilla:stone"]}])");
	jobs::ThreadPool pool(2);
	Content content;
	REQUIRE(content.Load(t.root, {}, pool));
	CHECK_EQ(content.recipes.size(), size_t{2});
	REQUIRE(content.Load(t.root, Content::Selection({"extra"}), pool));
	CHECK(content.plugins.Find("main")->enabled);
	CHECK_EQ(content.recipes.size(), size_t{1}); // la recette qui emploie « extra » attend ce plugin
	for (const std::string &problem : content.Check())
		CHECK(problem.find("extra:gem") == std::string::npos);
}

TEST(Content_ImpossibleDependencies) {
	TempPlugins t;
	const auto plugin = [&](const std::string &id, const std::string &rest) {
		fs::create_directories(t.root / id);
		std::ofstream(t.root / id / "plugin.json") << "{\"id\": \"" << id << "\", " << rest << "}";
	};
	plugin("game_a", R"("kind": "game", "dependencies": ["game_b"])");
	plugin("game_b", R"("kind": "game")");
	plugin("client", R"("dependencies": ["guard"])");
	plugin("guard", R"("kind": "server")");
	plugin("lost", R"("dependencies": ["nowhere"])");
	voxel::PluginManager plugins;
	(void)plugins.Discover(t.root, Content::Selection());
	std::string all;
	const auto problems = Content::CheckPlugins(plugins.Plugins());
	for (const Content::PluginProblem &p : problems)
		all += p.plugin + "=" + p.message + "\n";
	CHECK_EQ(problems.size(), size_t{3});
	CHECK(all.find("plugin.problem.two_games") != std::string::npos);
	CHECK(all.find("plugin.problem.needs_server") != std::string::npos);
	CHECK(all.find("dependency_missing") != std::string::npos);
}

// ── Traductions ─────────────────────────────────────────────────────────────

TEST(Studio_TranslationsGatherSaveAndAddLanguages) {
	TempPlugins t;
	fs::create_directories(t.root / "i18n");
	fs::create_directories(t.root / "src");
	std::ofstream(t.root / "i18n" / "fr.json") << R"({"locale": "fr", "language": "Français", "strings": {"plugin.p.msg.a": "Bonjour {}", "plugin.p.n.other": "{} blocs"}})";
	std::ofstream(t.root / "src" / "main.cpp") << R"(Say(i18n::Msg("plugin.p.msg.a", x)); Say(i18n::Msg("plugin.p.msg.b")); TrN("plugin.p.n", 3); Foo("plugin.p.no"); Tr("plugin.p.prefix.");)";
	const auto code = studio::CodeTextKeys(t.root / "src");
	CHECK((code == std::set<std::string>{"plugin.p.msg.a", "plugin.p.msg.b", "plugin.p.n"}));

	// Une langue nouvelle : un fichier vide par dossier, jamais écrasé ; un code n'est pas un chemin.
	const std::vector<fs::path> folders{t.root / "i18n", t.root / "autre" / "i18n"};
	for (const size_t expected : {size_t{2}, size_t{0}}) {
		const auto created = studio::CreateLanguage("eo", "", folders);
		REQUIRE(created.IsOk());
		CHECK_EQ(created.Value(), expected);
	}
	CHECK(!studio::CreateLanguage("../eo", "", folders).IsOk());

	const std::vector<i18n::LanguageInfo> languages = i18n::DiscoverLanguages(t.root / "i18n");
	REQUIRE(languages.size() == 2);
	CHECK_EQ(languages[1].name, std::string("Esperanto"));
	studio::TranslationStore store;
	CHECK(store.Open(t.root / "i18n", languages, {{"block.p.stone.name", "Pierre"}}, code).empty());
	// Catalogue, définition et code réunis ; « plugin.p.n » existe par sa forme « other ».
	CHECK((store.Keys() == std::set<std::string, std::less<>>{"block.p.stone.name", "plugin.p.msg.a", "plugin.p.msg.b", "plugin.p.n.other"}));
	CHECK_EQ(store.Missing("fr"), size_t{2});
	CHECK_EQ(store.Missing("eo"), size_t{4});
	CHECK_EQ(store.Reference("block.p.stone.name", "fr"), std::string_view("Pierre"));
	CHECK_EQ(store.NextMissing("fr", "block.p.stone.name"), std::string("plugin.p.msg.b"));
	CHECK_EQ(store.NextMissing("fr", "plugin.p.msg.b"), std::string("block.p.stone.name"));

	store.Set("plugin.p.msg.a", "eo", "Saluton");
	CHECK(store.WrongFields("plugin.p.msg.a", "eo", "fr"));
	store.Set("plugin.p.msg.a", "eo", "Saluton {}");
	CHECK(!store.WrongFields("plugin.p.msg.a", "eo", "fr"));
	store.Set("plugin.p.msg.b", "eo", "x");
	store.Set("plugin.p.msg.b", "eo", ""); // vide : jamais écrit
	CHECK(store.Dirty());
	CHECK(store.Save().empty());
	CHECK(!store.Dirty());
	i18n::Translator saved;
	REQUIRE(saved.LoadFile(t.root / "i18n" / "eo.json").IsOk());
	CHECK_EQ(saved.Size(), size_t{1});
	CHECK_EQ(saved.Tr("plugin.p.msg.a"), std::string_view("Saluton {}"));
	CHECK_EQ(saved.Language(), std::string("Esperanto"));
}
