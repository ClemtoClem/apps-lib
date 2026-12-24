// Studio : création d'un mod de départ complet et valide.
#include <cpp-maker/test.hpp>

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
	CHECK_EQ(blocks.Get(block).displayName, std::string("Bloc de départ"));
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
