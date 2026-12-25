// Ciel, météo et nouveau mod Faune sauvage : couches, fonctions météo, commande, modèles.
#include <cpp-maker/test.hpp>

#include <chrono>
#include <filesystem>
#include <format>
#include <string>
#include <thread>

#include <unistd.h>

#include <jobs/jobs.hpp>
#include <sdl3/sdl3.hpp>

#include "voxelia/content/content.hpp"
#include "voxelia/core/settings.hpp"
#include "voxelia/game/game.hpp"

using namespace voxelia;

namespace {
namespace fs = std::filesystem;

fs::path ModsDir() { return fs::path(__FILE__).parent_path().parent_path() / "mods"; }

struct WeatherWorld {
	fs::path dir = fs::temp_directory_path() / std::format("voxelia-weather-{}", ::getpid());
	jobs::ThreadPool pool{4};
	Content content;
	Settings settings;
	ModSettingsStore modSettings;
	sdl3::Canvas canvas;
	sdl3::EventsManager events;
	ui::Context ui{canvas, events};
	std::unique_ptr<Game> game;

	WeatherWorld() {
		fs::remove_all(dir);
		fs::create_directories(dir);
		if (!content.Load(ModsDir(), {}, pool))
			return;
		settings.viewDistance = 2;
		settings.verticalDistance = 1;
		settings.entityRenderRadius = 0;
		game = std::make_unique<Game>(content, settings, modSettings, pool, nullptr, ui);
		WorldSettings w;
		w.seed = 42;
		w.gameMode = 1;
		w.creatures = false;
		w.trees = false;
		w.dayCycle = false;
		w.generator = int(voxel::GeneratorType::Flat);
		GameOptions o;
		o.scripts = false;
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
	REQUIRE(content.Load(ModsDir(), {}, pool));
	CHECK(content.missingTextures == 0);
	CHECK(content.skyCloudLayer != 0xFFFF);
	CHECK(content.weatherRainLayer != 0xFFFF);
	CHECK(content.weatherSnowLayer != 0xFFFF);
	CHECK(content.weatherRainLayer != content.weatherSnowLayer);
	CHECK(content.features.Find("core:weather", "core") != nullptr);
	// Physique de surface dans les blocs livrés.
	const voxel::BlockId ice = content.blocks.Find("core:packed_ice");
	REQUIRE(ice != voxel::kAir);
	CHECK(content.blocks.Get(ice).surfaceSlipperiness > 0.9f);
	const voxel::BlockId blue = content.blocks.Find("core:blue_ice");
	REQUIRE(blue != voxel::kAir);
	CHECK(content.blocks.Get(blue).surfaceSlipperiness > 0.9f);
}

TEST(Faune_ModContentLoaded) {
	jobs::ThreadPool pool(4);
	Content content;
	REQUIRE(content.Load(ModsDir(), {}, pool));
	CHECK(content.Check().empty());
	// Trois espèces, trois rigs et trois skins.
	for (const char *species : {"deer", "boar", "owl"}) {
		const std::string kind = std::string("faune:") + species;
		CHECK(content.entityRigs.contains(kind));
		CHECK(content.contentDefs.contains("entity:" + kind));
		const auto &rig = content.entityRigs[kind];
		CHECK(content.rigModels.contains(rig.model));
		CHECK(!rig.skin.empty());
	}
	// Objets, icônes chargées et recettes de cuisson / artisanat.
	for (const char *item : {"venison", "cooked_venison", "boar_meat", "cooked_boar_meat", "deer_pelt", "boar_pelt", "boar_tusk", "owl_feather"}) {
		const ItemId id = content.FindItem(std::string("faune:") + item);
		CHECK(id != 0);
		const ItemDef *def = content.Item(id);
		REQUIRE(def != nullptr);
		CHECK(!def->icon.empty());
	}
	bool smelt = false, craftPelt = false, craftArrows = false;
	for (const auto &[input, output] : content.smelting) {
		if (input == "faune:venison" && output == "faune:cooked_venison")
			smelt = true;
	}
	for (const Recipe &r : content.recipes) {
		if (r.id == "faune_leather_from_deer_pelt")
			craftPelt = true;
		if (r.id == "faune_arrows_owl_feather")
			craftArrows = true;
	}
	CHECK(smelt);
	CHECK(craftPelt);
	CHECK(craftArrows);
}
