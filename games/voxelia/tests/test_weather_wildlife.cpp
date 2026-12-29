// Ciel, météo, cerf, sanglier et chouette de la ménagerie : couches, fonctions météo, commande, modèles.
#include <cpp-maker/test.hpp>

#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <format>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include <unistd.h>

#include <dataio/json.hpp>
#include <jobs/jobs.hpp>
#include <sdl3/sdl3.hpp>
#include <voxel/model.hpp>

#include "voxelia/content/content.hpp"
#include "voxelia/core/settings.hpp"
#include "voxelia/game/game.hpp"

using namespace voxelia;

namespace {
namespace fs = std::filesystem;

fs::path PluginsDir() { return fs::path(__FILE__).parent_path().parent_path() / "plugins"; }

struct WeatherWorld {
	fs::path dir = fs::temp_directory_path() / std::format("voxelia-weather-{}", ::getpid());
	jobs::ThreadPool pool{4};
	Content content;
	Settings settings;
	PluginSettingsStore pluginSettings;
	sdl3::Canvas canvas;
	sdl3::EventsManager events;
	ui::Context ui{canvas, events};
	std::unique_ptr<Game> game;

	explicit WeatherWorld(bool plugins = false) {
		fs::remove_all(dir);
		fs::create_directories(dir);
		if (!content.Load(PluginsDir(), {}, pool))
			return;
		settings.viewDistance = 2;
		settings.verticalDistance = 1;
		settings.entityRenderRadius = 0;
		game = std::make_unique<Game>(content, settings, pluginSettings, pool, nullptr, ui);
		WorldSettings w;
		w.seed = 42;
		w.gameMode = 1;
		w.creatures = false;
		w.trees = false;
		w.dayCycle = false;
		w.generator = int(voxel::GeneratorType::Flat);
		GameOptions o;
		o.plugins = plugins;
		o.persistent = false;
		if (!game->Open(dir, w, o))
			game.reset();
	}
	~WeatherWorld() {
		game.reset();
		fs::remove_all(dir);
	}
};
} // namespace

TEST(Weather_IdsParseAndCommand) {
	CHECK_EQ(std::string(WeatherId(WeatherKind::Clear)), std::string("clear"));
	CHECK_EQ(std::string(WeatherId(WeatherKind::Rain)), std::string("rain"));
	CHECK_EQ(std::string(WeatherId(WeatherKind::Snow)), std::string("snow"));
	CHECK(ParseWeather("pluie") == WeatherKind::Rain);
	CHECK(ParseWeather("neige") == WeatherKind::Snow);
	CHECK(ParseWeather("sunny") == WeatherKind::Clear);
	CHECK(!ParseWeather("grêle").has_value());

	WeatherWorld t;
	REQUIRE(t.game != nullptr);
	Game &g = *t.game;
	CHECK(g.CurrentWeather() == WeatherKind::Clear);
	const uint32_t rev = g.WeatherRevision();
	g.SetWeather(WeatherKind::Rain, 45.f);
	CHECK(g.CurrentWeather() == WeatherKind::Rain);
	CHECK(g.WeatherRevision() > rev);
	// L'intensité s'installe en douceur.
	for (int i = 0; i < 40; ++i)
		g.Update({}, 0.05f);
	CHECK(g.WeatherIntensity() > 0.7f);
	// Commande /weather et son message.
	const std::string out = g.RunCommand(g.Player(), "joueur", Role::Admin, "/weather snow 30");
	CHECK(out.find("snow") != std::string::npos);
	CHECK(g.CurrentWeather() == WeatherKind::Snow);
	g.SetWeather(WeatherKind::Clear, 30.f);
	for (int i = 0; i < 80; ++i)
		g.Update({}, 0.05f);
	CHECK(g.WeatherIntensity() < 0.2f);
}

TEST(Weather_ContentLayersAndFeature) {
	jobs::ThreadPool pool(4);
	Content content;
	REQUIRE(content.Load(PluginsDir(), {}, pool));
	CHECK(content.missingTextures == 0);
	CHECK(content.skyCloudLayer != 0xFFFF);
	CHECK(content.weatherRainLayer != 0xFFFF);
	CHECK(content.weatherSnowLayer != 0xFFFF);
	CHECK(content.weatherRainLayer != content.weatherSnowLayer);
	CHECK(content.features.Find("vanilla:weather", "vanilla") != nullptr);
	// Physique de surface dans les blocs livrés.
	const voxel::BlockId ice = content.blocks.Find("vanilla:packed_ice");
	REQUIRE(ice != voxel::kAir);
	CHECK(content.blocks.Get(ice).surfaceSlipperiness > 0.9f);
	const voxel::BlockId blue = content.blocks.Find("vanilla:blue_ice");
	REQUIRE(blue != voxel::kAir);
	CHECK(content.blocks.Get(blue).surfaceSlipperiness > 0.9f);
}

TEST(Seasons_FunctionsAndGroundSnow) {
	CHECK_EQ(std::string(SeasonId(0)), std::string("spring"));
	CHECK_EQ(std::string(SeasonId(1)), std::string("summer"));
	CHECK_EQ(std::string(SeasonId(2)), std::string("autumn"));
	CHECK_EQ(std::string(SeasonId(3)), std::string("winter"));
	CHECK(ParseSeason("printemps") == 0);
	CHECK(ParseSeason("hiver") == 3);
	CHECK(ParseSeason("fall") == 2);
	CHECK(!ParseSeason("mousson").has_value());
	// Froid : hiver au maximum, été au minimum.
	CHECK(SeasonChill(3.5f) > 0.99f);
	CHECK(SeasonChill(1.5f) < -0.99f);
	CHECK(SeasonFoliage(1.5f) > 0.99f);
	CHECK(SeasonFoliage(3.4f) < 0.25f);
	CHECK(SeasonLitter(2.7f) > 0.5f);
	CHECK(SeasonLitter(1.5f) < 0.01f);
	SnowInput cold;
	cold.date = 3.5f;
	cold.pack = 4.f;
	cold.temperature = -0.8f;
	cold.y = 20;
	const int deep = SnowLevel(cold, 42);
	CHECK(deep > 0);
	SnowInput warm = cold;
	warm.temperature = 0.8f;
	CHECK_EQ(SnowLevel(warm, 42), 0);
	SnowInput covered = cold;
	covered.canopy = true;
	CHECK(SnowLevel(covered, 42) <= deep);
	SnowInput high = cold;
	high.y = 220;
	high.date = 0.5f;
	high.pack = 0.f;
	high.temperature = 0.1f;
	CHECK(SnowLevel(high, 42) > 0); // neige des sommets à la belle saison
	high.date = 1.5f;
	CHECK_EQ(SnowLevel(high, 42), 0); // mais pas au cœur de l'été
}

TEST(Seasons_WorldCommandAndCover) {
	WeatherWorld t;
	REQUIRE(t.game != nullptr);
	Game &g = *t.game;
	CHECK(g.SeasonsOn());
	const uint32_t rev = g.WeatherRevision();
	g.SetSeason(3.5f);
	CHECK_EQ(g.Season(), 3);
	CHECK(g.WeatherRevision() > rev);
	CHECK(g.SnowPack() > 3.f);
	CHECK(g.SnowNear({0.f, 64.f, 0.f}) > 0.5f);
	const std::string out = g.RunCommand(g.Player(), "joueur", Role::Admin, "/season summer");
	CHECK(g.Season() == 1);
	CHECK(g.SnowPack() < 0.1f);
	CHECK(out.find("summer") != std::string::npos || out.find("été") != std::string::npos || out.find("Été") != std::string::npos);
	// Un client reçoit la date et le manteau du serveur.
	g.SyncSeason(3.25f, 2.5f);
	CHECK_EQ(g.Season(), 3);
	CHECK(g.SnowPack() > 2.4f && g.SnowPack() < 2.6f);
}

TEST(Seasons_BlocksLayersAndFeature) {
	jobs::ThreadPool pool(4);
	Content content;
	REQUIRE(content.Load(PluginsDir(), {}, pool));
	CHECK(content.missingTextures == 0);
	CHECK(content.features.Find("vanilla:seasons", "vanilla") != nullptr);
	const voxel::BlockId snow = content.blocks.Find("vanilla:snow_layer_4");
	REQUIRE(snow != voxel::kAir);
	CHECK_EQ(content.blocks.Get(snow).thickness, uint8_t{8});
	CHECK(content.blocks.Get(snow).season == voxel::BlockDef::SeasonLook::Snow);
	CHECK(!content.blocks.Get(snow).IsOpaque());
	const voxel::BlockId leaves = content.blocks.Find("vanilla:fallen_leaves");
	REQUIRE(leaves != voxel::kAir);
	CHECK_EQ(content.blocks.Get(leaves).thickness, uint8_t{1});
	CHECK(content.blocks.Get(leaves).season == voxel::BlockDef::SeasonLook::Fallen);
	const voxel::BlockId ice = content.blocks.Find("vanilla:thin_ice");
	REQUIRE(ice != voxel::kAir);
	CHECK(content.blocks.Get(ice).surfaceSlipperiness > 0.8f);
	CHECK(content.leafLayer != 0xFFFF && content.petalLayer != 0xFFFF && content.leafLayer != content.petalLayer);
}

TEST(Animals_AnimatedRigsUseTheirSkins) {
	jobs::ThreadPool pool(4);
	Content content;
	REQUIRE(content.Load(PluginsDir(), {}, pool));
	CHECK(content.Check().empty());
	const char *kinds[] = {"axolotl", "bear", "rabbit_mob", "cat", "crocodile", "dog", "elephant", "fox", "frog", "mole",
						   "monkey", "mouse", "panda", "parrot", "penguin", "piglet", "turtle", "unicorn"};
	for (const char *name : kinds) {
		const EntityRig *rig = content.FindEntityRig(std::string("vanilla:") + name);
		REQUIRE(rig != nullptr);
		const auto model = content.rigModels.find(rig->model);
		REQUIRE(model != content.rigModels.end());
		CHECK(model->second.format == voxel::ModelFormat::Rig);
		CHECK(model->second.boxUv);
		CHECK(!rig->skin.empty());
		const auto skin = content.EntitySkinImage(*rig);
		REQUIRE(skin.has_value());
		CHECK(skin->GetWidth() > 0 && skin->GetHeight() > 0);
		CHECK_EQ(skin->GetWidth(), model->second.textureWidth);
		CHECK_EQ(skin->GetHeight(), model->second.textureHeight);
	}
}

TEST(Faune_PluginContentLoaded) {
	jobs::ThreadPool pool(4);
	Content content;
	REQUIRE(content.Load(PluginsDir(), {}, pool));
	CHECK(content.Check().empty());
	// Trois espèces, trois rigs et trois skins.
	for (const char *species : {"deer", "boar", "owl"}) {
		const std::string kind = std::string("menagerie:") + species;
		CHECK(content.entityRigs.contains(kind));
		CHECK(content.contentDefs.contains("entity:" + kind));
		const auto &rig = content.entityRigs[kind];
		CHECK(content.rigModels.contains(rig.model));
		CHECK(!rig.skin.empty());
	}
	// Objets, icônes chargées et recettes de cuisson / artisanat.
	for (const char *item : {"venison", "cooked_venison", "boar_meat", "cooked_boar_meat", "deer_pelt", "boar_pelt", "boar_tusk", "owl_feather"}) {
		const ItemId id = content.FindItem(std::string("menagerie:") + item);
		CHECK(id != 0);
		const ItemDef *def = content.Item(id);
		REQUIRE(def != nullptr);
		CHECK(!def->icon.empty());
	}
	bool smelt = false, craftPelt = false, craftArrows = false;
	for (const auto &[input, output] : content.smelting) {
		if (input == "menagerie:venison" && output == "menagerie:cooked_venison")
			smelt = true;
	}
	for (const Recipe &r : content.recipes) {
		if (r.id == "menagerie_leather_from_deer_pelt")
			craftPelt = true;
		if (r.id == "menagerie_arrows_owl_feather")
			craftArrows = true;
	}
	CHECK(smelt);
	CHECK(craftPelt);
	CHECK(craftArrows);
}

// Greffon réel : le cerf fuit le joueur debout, le sanglier suit la carotte, « info » compte les animaux.
TEST(Faune_BehaviorsFleeAndFollowFood) {
	WeatherWorld t(true);
	REQUIRE(t.game != nullptr);
	t.content.ApplyLanguage("fr");
	Game &g = *t.game;
	const float ground = float(g.World().Terrain().SurfaceHeight(0, 0)) + 1.f;
	g.Teleport({0.5f, ground, 0.5f});
	const auto run = [&](float seconds) {
		for (float s = 0; s < seconds; s += 1.f / 30.f) {
			g.Update({}, 1.f / 30.f);
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
	};
	const auto distance = [&](ecs::Entity e) {
		const auto a = g.Ecs().Get<voxel::Transform>(e)->position, b = g.Ecs().Get<voxel::Transform>(g.Player())->position;
		return std::hypot(a.x - b.x, a.z - b.z);
	};
	run(2);
	const ecs::Entity deer = g.SpawnCreature("menagerie:deer", {4.5f, ground, 0.5f}, true);
	REQUIRE(deer != ecs::Entity{});
	run(3);
	CHECK(distance(deer) > 6.f);
	std::array<ItemStack, 41> stacks{};
	stacks[0] = {g.GetContent().FindItem("vanilla:carrot"), 1};
	g.SetInventory(std::span<const ItemStack>(stacks.data(), stacks.size()));
	g.SetHotbar(0);
	const ecs::Entity boar = g.SpawnCreature("menagerie:boar", {0.5f, ground, 7.5f}, true);
	REQUIRE(boar != ecs::Entity{});
	run(5);
	CHECK(distance(boar) < 3.f);
	const std::string info = i18n::Localize(g.RunCommand(g.Player(), "joueur", Role::Admin, "/menagerie info"));
	CHECK(info.find("(deer)") != std::string::npos);
	CHECK(info.find("(boar)") != std::string::npos);
	CHECK(info.find("plugin.menagerie") == std::string::npos && info.find("game.weather") == std::string::npos);
}

TEST(Entities_NewFormatFilesTemplatesAndAnimations) {
	jobs::ThreadPool pool(4);
	Content content;
	REQUIRE(content.Load(PluginsDir(), {}, pool));
	CHECK(content.Check().empty());
	// Un fichier par entité, dans entities/ ; les anciens tableaux creatures/ ont disparu.
	const fs::path core = PluginsDir() / "vanilla";
	CHECK(fs::is_directory(core / "entities"));
	CHECK(!fs::exists(core / "creatures"));
	size_t files = 0, entities = 0;
	std::vector<fs::path> paths;
	for (const auto &f : fs::directory_iterator(core / "entities"))
		if (f.path().extension() == ".json") {
			paths.push_back(f.path());
			++files;
		}
	// Les autres animaux de la ménagerie ont un maillage importé, sans modèle JSON commun.
	for (const char *species : {"deer", "boar", "owl", "ranger"})
		paths.push_back(PluginsDir() / "menagerie/entities" / (std::string(species) + ".json"));
	for (const fs::path &path : paths) {
		auto raw = dataio::LoadJsonFile(path.string());
		REQUIRE(raw.IsOk());
		REQUIRE(raw.Value()->IsObject());
		for (const char *key : {"id", "template", "shape", "animations", "assets", "collision", "physics"})
			CHECK(raw.Value()->Get(key) != nullptr);
	}
	for (const auto &[key, _] : content.contentDefs)
		if (key.starts_with("entity:vanilla:"))
			++entities;
	CHECK_EQ(files, entities);
	CHECK(entities >= 68);
	// Templates JSON : entités, squelettes de rigs et jeux d'animations.
	CHECK(content.entityTemplates.contains("vanilla:creature_base"));
	CHECK(content.entityTemplates.contains("vanilla:animal_passive"));
	CHECK(content.entityTemplates.contains("vanilla:npc_trader"));
	CHECK(content.rigTemplates.contains("vanilla:cat"));
	CHECK(content.rigTemplates.contains("menagerie:deer"));
	CHECK(content.animationTemplates.contains("vanilla:quadruped_mob"));
	CHECK(content.animationTemplates.contains("vanilla:biped"));
	// Toutes les entités résolues ont leurs caractéristiques complètes.
	static constexpr const char *kStates[] = {"idle", "walk", "sprint", "jump", "fall", "swim", "sleep", "eat", "fly", "death"};
	for (const auto &[key, def] : content.contentDefs) {
		if (!key.starts_with("entity:") || !def)
			continue;
		if ((*def)["template"]->AsString().empty()) { // maillage de fichier (.b3d, .obj) : ses mouvements sont dans le modèle
			const auto rig = content.FindEntityRig(key.substr(7));
			REQUIRE(rig != nullptr);
			REQUIRE(content.rigModels.contains(rig->model));
			CHECK(content.rigModels.at(rig->model).format != voxel::ModelFormat::Rig);
			CHECK((*(*def)["assets"])["skins"]->Size() > 0);
			continue;
		}
		CHECK((*def)["shape"]->Get("template") != nullptr);
		CHECK((*(*def)["collision"])["size"]->Get("x") != nullptr);
		CHECK((*(*(*def)["collision"])["size"])["x"]->AsFloat() > 0.f);
		CHECK((*(*def)["assets"])["skins"]->IsArray());
		CHECK((*(*def)["assets"])["skins"]->Size() > 0);
		CHECK((*def)["shaders"]->IsObject());
		CHECK((*def)["camera"]->IsObject());
		CHECK((*(*def)["camera"])["distance"]->AsFloat() > 0.f);
		CHECK((*def)["properties"]->IsObject());
		const dataio::NodePtr an = (*def)["animations"];
		CHECK(an && an->IsObject());
		CHECK(content.animationTemplates.contains(std::string((*an)["template"]->AsString())));
		const auto &clips = (*an)["clips"]->AsArray();
		for (const char *state : kStates)
			CHECK(std::ranges::any_of(clips, [&](const dataio::NodePtr &n) { return n->AsString() == state; }));
		const auto rig = content.FindEntityRig(key.substr(7));
		REQUIRE(rig != nullptr);
		CHECK(!rig->model.empty());
		REQUIRE(content.rigModels.contains(rig->model));
	}
	// Tous les rigs ont des animations JSON pour chaque état (aucune animation écrite en C++).
	for (const auto &[key, _] : content.rigTemplates) {
		const auto model = content.rigModels.find(key);
		REQUIRE(model != content.rigModels.end());
		CHECK(!model->second.animations.empty());
		for (const char *state : kStates) {
			const auto &anims = model->second.animations;
			const auto it = std::ranges::find(anims, state, [](const voxel::Animation &a) { return std::string_view(a.name); });
			const bool found = it != anims.end() || key == "vanilla:potion_projectile";
			CHECK(found);
			if (it != anims.end()) {
				CHECK(!it->tracks.empty());
				if (std::string_view(state) == "sleep" || std::string_view(state) == "death")
					CHECK(!it->root.rotation.empty()); // bascule au sol portée par le JSON
			}
		}
	}
}
