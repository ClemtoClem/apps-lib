// Les plugins livrés avec le jeu ne nomment que des choses qui existent (images, objets, sons…).
#include <cstdio>
#include <fstream>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#include <SDL3/SDL.h>

#include <jobs/jobs.hpp>
#include <cpp-maker/test.hpp>

#include "voxelia/audio/audio.hpp"
#include "voxelia/content/content.hpp"

using namespace voxelia;

TEST(Plugins_ShippedContentHasNoError) {
	jobs::ThreadPool pool(4);
	Content content;
	REQUIRE(content.Load(std::filesystem::path(__FILE__).parent_path().parent_path() / "plugins", {}, pool));
	AudioSystem audio;
	audio.IndexSounds(content.plugins);
	const auto problems = content.Check([&](std::string_view id) { return audio.ResolveSound(id).has_value(); });
	for (const std::string &p : problems)
		std::printf("    %s\n", p.c_str());
	CHECK_EQ(problems.size(), size_t{0});
	// Une faute est bien vue : une recette vers un objet qui n'existe pas.
	Recipe wrong;
	wrong.id = "test:wrong";
	wrong.result = "test:nothing";
	content.recipes.push_back(wrong);
	CHECK_EQ(content.Check().size(), size_t{1});
}

// Portes, trappes, volets : le mouvement finit exactement à la place de l'état d'arrivée.
TEST(Plugins_SwingEndsOnTheOtherState) {
	jobs::ThreadPool pool(4);
	Content content;
	REQUIRE(content.Load(std::filesystem::path(__FILE__).parent_path().parent_path() / "plugins", {}, pool));
	size_t checked = 0, wrong = 0;
	for (size_t i = 0; i < content.blocks.Count(); ++i) {
		const voxel::BlockDef &from = content.blocks.Get(voxel::BlockId(i));
		if (from.interact.swing.empty())
			continue;
		const voxel::BlockDef &to = content.blocks.Get(content.blocks.Find(from.interact.toggle));
		++checked;
		if (voxel::SwingGap(from.boxes, from.interact.swing, to.boxes, from.interact.turn) > 1e-3f) {
			++wrong;
			std::printf("    %s\n", from.name.c_str());
		}
	}
	CHECK(checked >= 80);
	// Écriture puis relecture (Studio) : rien ne change.
	const voxel::BlockDef &shutter = content.blocks.Get(content.blocks.Find("vanilla:oak_shutter"));
	const auto again = voxel::ParseSwings(voxel::SwingsToJson(shutter.interact.swing));
	REQUIRE(again.size() == shutter.interact.swing.size());
	for (size_t i = 0; i < again.size(); ++i) {
		CHECK((again[i].pivot - shutter.interact.swing[i].pivot).Length() < 1e-4f);
		CHECK(again[i].axis == shutter.interact.swing[i].axis && again[i].angle == shutter.interact.swing[i].angle);
		CHECK(again[i].box == shutter.interact.swing[i].box);
	}
	CHECK_EQ(wrong, size_t{0});
}

// Une seule musique à la fois : la playlist se tait pendant la musique d'un plugin, puis reprend.
TEST(Audio_PlaylistSilentDuringPluginMusic) {
	SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy"); // sans carte son
	const auto sounds = std::filesystem::path(__FILE__).parent_path().parent_path() / "plugins" / "vanilla" / "sounds";
	AudioSystem audio;
	if (!audio.Init(sounds / "musics", sounds / "UI"))
		return; // aucun pilote audio ici
	audio.PlayGame();
	auto run = [&](float seconds) {
		for (float t = 0.f; t < seconds; t += 0.05f)
			audio.Update(0.05f);
	};
	run(3.f);
	CHECK(audio.PlaylistGain() > 0.99f);
	audio.HoldPlaylist(true);
	run(3.f);
	CHECK_EQ(audio.PlaylistGain(), 0.f);
	const std::string track = audio.CurrentTrack();
	audio.HoldPlaylist(false);
	run(3.f);
	CHECK(audio.PlaylistGain() > 0.99f);
	CHECK_EQ(audio.CurrentTrack(), track); // le même morceau reprend
}

TEST(Biomes_CoreRulesMatchOriginalWorlds) {
	voxel::PluginManager plugins; // « wilds » ajoute ses propres règles : sans lui
	(void)plugins.Discover(std::filesystem::path(__FILE__).parent_path().parent_path() / "plugins", {.disabled = {"wilds"}});
	BiomeTable table;
	table.Load(plugins);
	using B = voxel::TerrainBiome;
	// Règles d'origine, autrefois dans le moteur, moins les biomes enneigés (la neige suit les saisons).
	auto original = [](B on, float t, float h, int height) -> std::string {
		switch (on) {
		case B::Ocean: return "vanilla:ocean";
		case B::Beach: return "vanilla:beach";
		case B::Snow: return "vanilla:taiga";
		case B::Taiga: return "vanilla:taiga";
		case B::Mountains: return "vanilla:mountains";
		case B::Desert: return t > 0.6f && h < -0.4f ? "vanilla:badlands" : "vanilla:desert";
		case B::Forest:
			if (height <= 4 && h > 0.35f)
				return t > 0.3f ? "vanilla:mangrove_swamp" : "vanilla:swamp";
			return t > 0.35f && h > 0.45f ? "vanilla:jungle" : t < -0.1f ? "vanilla:birch_forest" : h > 0.4f ? "vanilla:dark_forest" : "vanilla:forest";
		default:
			if (height <= 3 && h > 0.25f)
				return "vanilla:swamp";
			return t > 0.35f && h < 0.1f ? "vanilla:savanna" : height > 90 ? "vanilla:meadow" : "vanilla:plains";
		}
	};
	size_t different = 0;
	for (int b = 0; b < int(B::Count); ++b)
		for (int t = -20; t <= 20; ++t)
			for (int h = -20; h <= 20; ++h)
				for (const int height : {-30, 0, 1, 2, 3, 4, 5, 60, 90, 91, 140}) {
					voxel::ColumnSample c;
					c.biome = B(b);
					c.temperature = float(t) * 0.05f + 0.001f;
					c.humidity = float(h) * 0.05f + 0.001f;
					c.height = height;
					different += table.Find(c, 0) == original(c.biome, c.temperature, c.humidity, height) ? 0u : 1u;
				}
	CHECK_EQ(different, size_t{0});
	CHECK_EQ(table.Label("vanilla:swamp"), std::string("biome.vanilla.swamp.name"));
}

// Rugosité, grain et carte de normales arrivent sur la bonne couche ; un rechargement garde les mêmes couches.
TEST(Plugins_BlockSurfacesReachTheirLayers) {
	const std::filesystem::path root = std::filesystem::temp_directory_path() / "voxelia-surfaces";
	std::filesystem::remove_all(root);
	std::filesystem::create_directories(root / "m" / "blocks");
	std::filesystem::create_directories(root / "m" / "textures" / "blocks");
	std::ofstream(root / "m" / "plugin.json") << R"({"id": "m", "name": "M", "version": "1.0.0"})";
	std::ofstream(root / "m" / "blocks" / "b.json") << R"([{"id": "a", "graphics": {"texture": "m:a", "roughness": 0.9, "grain": 0.5}}, {"id": "b", "graphics": {"texture": "m:b"}}])";
	const auto source = std::filesystem::path(__FILE__).parent_path().parent_path() / "plugins" / "vanilla" / "textures" / "blocks" / "stone.png";
	for (const char *name : {"a.png", "b.png", "b_n.png"})
		std::filesystem::copy_file(source, root / "m" / "textures" / "blocks" / name);
	jobs::ThreadPool pool(2);
	Content content;
	REQUIRE(content.Load(root, {}, pool));
	const auto surface = [&](const char *name) { return content.layerSurfaces[content.blocks.Get(content.blocks.Find(name)).layers[0]]; };
	REQUIRE(content.blocks.Find("m:a") != voxel::kAir);
	CHECK(std::fabs(surface("m:a").shininess - 2.f) < 1e-3f);
	CHECK_EQ(surface("m:a").grain, 0.5f);
	CHECK_EQ(surface("m:a").normalLayer, UINT32_MAX);
	CHECK_EQ(surface("m:b").shininess, 48.f); // défaut : rendu inchangé
	const uint32_t normal = surface("m:b").normalLayer;
	CHECK(normal < content.layerCount);
	const uint32_t layers = content.layerCount;
	const std::filesystem::path changed = root / "m" / "textures" / "blocks" / "b_n.png";
	CHECK(content.ReloadTextureFiles(std::span(&changed, 1)) > 0);
	CHECK_EQ(surface("m:b").normalLayer, normal);
	CHECK_EQ(content.layerCount, layers);
	std::filesystem::remove_all(root);
}
