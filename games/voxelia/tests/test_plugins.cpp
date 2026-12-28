// Plugins C++ : valeurs échangées, fiche plugin.toml, terminal, chargement des bibliothèques du jeu.
#include <cpp-maker/test.hpp>

#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <thread>

#include <unistd.h>

#include <i18n/i18n.hpp>
#include <jobs/jobs.hpp>
#include <ui/ui.hpp>

#include "voxelia/content/content.hpp"
#include "voxelia/core/settings.hpp"
#include "voxelia/game/game.hpp"
#include "voxelia/plugins/plugin_host.hpp"
#include "voxelia/plugins/plugin_toolchain.hpp"

using namespace voxelia;

namespace {
namespace fs = std::filesystem;
fs::path PluginsDirectory() { return fs::path(__FILE__).parent_path().parent_path() / "plugins"; }
void Write(const fs::path &file, std::string_view text) {
	fs::create_directories(file.parent_path());
	std::ofstream(file) << text;
}
struct TempDirectory {
	fs::path root = fs::temp_directory_path() / std::format("voxelia-plugins-{}", ::getpid());
	TempDirectory() {
		fs::remove_all(root);
		fs::create_directories(root);
	}
	~TempDirectory() { fs::remove_all(root); }
};
} // namespace

TEST(Plugins_ValuesFromJsonAndBack) {
	const auto json = dataio::ParseJson(R"({"id": "vanilla:stone", "count": 3, "on": true, "list": [1, "a", null]})");
	REQUIRE(json.IsOk());
	const Value v = ValueFromJson(json.Value());
	CHECK_EQ(v.Str("id"), std::string("vanilla:stone"));
	CHECK_EQ(v.Num("count"), 3.0);
	CHECK(v["absent"]["encore"].IsNil()); // lire une clé absente ne plante pas
	CHECK_EQ(v["absent"].Num("rayon", 4), 4.0);
	const Value again = ValueFromJson(ValueToJson(v));
	CHECK_EQ(again["list"].Size(), size_t{3});
	CHECK_EQ(again["list"][1].AsString(), std::string("a"));
}

TEST(Plugins_TargetFromManifest) {
	TempDirectory t;
	CHECK(!FindPluginTarget(t.root / "jeu/plugins/a").IsOk()); // pas de fiche
	Write(t.root / "jeu/plugins/a/plugin.toml", "[plugin]\nname = \"a\"\nout = \"jeu/plugins_bin\"\n");
	CHECK(!FindPluginTarget(t.root / "jeu/plugins/a").IsOk()); // pas de projet
	Write(t.root / "project.toml", "[project]\nname = \"test\"\n");
	const auto target = FindPluginTarget(t.root / "jeu/plugins/a");
	REQUIRE(target.IsOk());
	CHECK_EQ(target.Value().name, std::string("a"));
	CHECK_EQ(target.Value().library, fs::weakly_canonical(t.root) / "jeu/plugins_bin/a.so");
	CHECK(PluginToml(t.root / "jeu/plugins/b").contains("out = \"jeu/plugins_bin\"")); // fiche d'un plugin neuf
	// À jour tant qu'aucune source n'est plus récente que la bibliothèque.
	Write(t.root / "jeu/plugins/a/src/main.cpp", "");
	CHECK(!PluginUpToDate(target.Value()));
	Write(target.Value().library, "");
	const auto now = fs::file_time_type::clock::now();
	for (const auto &e : fs::recursive_directory_iterator(t.root / "jeu/plugins"))
		fs::last_write_time(e.path(), now);
	fs::last_write_time(target.Value().library, now + std::chrono::seconds(1));
	CHECK(PluginUpToDate(target.Value()));
	fs::last_write_time(t.root / "jeu/plugins/a/src/main.cpp", now + std::chrono::seconds(2));
	CHECK(!PluginUpToDate(target.Value()));
}

TEST(Plugins_TerminalStopsAtTheFirstFailure) {
	CommandRunner runner;
	const auto shell = [](const char *text) {
		sdl3::ProcessOptions o;
		o.args = {"sh", "-c", text};
		return CommandRunner::Command{std::format("$ {}", text), o};
	};
	const auto wait = [&runner] {
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
		while (!runner.Poll() && std::chrono::steady_clock::now() < deadline)
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
	};
	REQUIRE(runner.Start({shell("echo un"), shell("exit 3"), shell("echo trois")}));
	wait();
	CHECK(!runner.Running() && !runner.Succeeded());
	CHECK(runner.LastOutput().contains("un\n") && !runner.LastOutput().contains("trois"));
	REQUIRE(runner.Start({shell("echo deux")}));
	wait();
	CHECK(runner.Succeeded());
	CHECK(!runner.LastOutput().contains("un\n"));
}

// Les plugins livrés se chargent ensemble, sans erreur, et leurs objets existent.
TEST(Plugins_ShippedLibrariesLoad) {
	jobs::ThreadPool pool{4};
	Content content;
	REQUIRE(content.Load(PluginsDirectory(), {}, pool));
	content.ApplyLanguage("fr");
	for (const char *item : {"edit:tool_wand", "elevators:modern_cabin_kit"}) // objets de deux plugins
		CHECK(content.FindItem(item) != 0);
	Settings settings;
	PluginSettingsStore pluginSettings;
	sdl3::Canvas canvas;
	sdl3::EventsManager events;
	ui::Context ui{canvas, events};
	TempDirectory t;
	Game game(content, settings, pluginSettings, pool, nullptr, ui);
	WorldSettings world;
	REQUIRE(game.Open(t.root / "worlds" / "test", world));
	REQUIRE(game.PluginsHost() != nullptr);
	const PluginHost &host = *game.PluginsHost();
	for (const std::string &e : host.LoadErrors())
		std::printf("  %s\n", i18n::Localize(e).c_str());
	CHECK(host.LoadErrors().empty());
	CHECK_EQ(host.PluginCount(), size_t{12}); // plugins normaux dont les dépendances sont actives
	CHECK(host.HookCount() > 0 && host.CommandCount() > 0 && host.BehaviorCount() > 0);
	CHECK(host.HasGenerator("vanilla:islands"));
}

TEST(Plugins_WorldUsesPluginGenerator) {
	voxel::PluginManager plugins;
	(void)plugins.Discover(fs::path(__FILE__).parent_path().parent_path() / "plugins", {});
	const voxel::PluginGenerator *islands = voxelia::FindPluginGenerator(plugins, "vanilla:islands");
	REQUIRE(islands != nullptr); // déclaré dans plugins/vanilla/plugin.json
	voxelia::WorldSettings w;
	voxelia::UsePluginGenerator(w, *islands);
	CHECK(w.generator == int(voxel::GeneratorType::Empty));
	const voxel::TerrainSettings t = w.Terrain();
	CHECK(t.type == voxel::GeneratorType::Empty);
	CHECK_EQ(t.script, std::string("vanilla:islands"));
	// Enregistré avec le monde, relu à l'ouverture.
	const fs::path dir = fs::temp_directory_path() / std::format("voxelia-world-{}", ::getpid());
	REQUIRE(w.Save(dir));
	auto loaded = voxelia::WorldSettings::Load(dir);
	REQUIRE(loaded.has_value());
	CHECK_EQ(loaded->scriptGenerator, std::string("vanilla:islands"));
	fs::remove_all(dir);
	CHECK(voxelia::FindPluginGenerator(plugins, "vanilla:absent") == nullptr);
}
