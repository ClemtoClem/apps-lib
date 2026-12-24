// Tests du remake Astérix & Obélix XXL : chargeur OBJ/MTL, niveaux, physique du joueur.
#include <cpp-maker/test.hpp>

#include <cmath>
#include <filesystem>

#include "asterix/game.hpp"
#include "asterix/level.hpp"
#include "asterix/obj_loader.hpp"
#include "asterix/story_data.hpp"

using namespace asterix;

namespace {

std::filesystem::path ModelsDirectory() {
	std::filesystem::path dir = std::filesystem::current_path();
	for (int i = 0; i < 8; ++i) {
		const std::filesystem::path candidate = dir / "games" / "asterix-xxl" / "assets" / "models";
		if (std::filesystem::exists(candidate / "asterix.obj"))
			return candidate;
		if (!dir.has_parent_path())
			break;
		dir = dir.parent_path();
	}
	return {};
}

} // namespace

TEST(Mtl_ParsesAllProperties) {
	const MaterialTable table = ParseMtl("newmtl red\nKd 1 0 0\nKs 0.8\nNs 250\nd 0.5\nKe 2 1 0\n");
	const auto it = table.find("red");
	CHECK(it != table.end());
	CHECK_NEAR(it->second.color.x, 1.f, 1e-5f);
	CHECK_NEAR(it->second.metallic, 0.8f, 1e-5f);
	CHECK_NEAR(it->second.roughness, 0.25f, 1e-5f);
	CHECK_NEAR(it->second.opacity, 0.5f, 1e-5f);
	CHECK_NEAR(it->second.emissive.x, 2.f, 1e-5f);
}

TEST(Obj_ParsesQuadsAndMaterials) {
	const MaterialTable materials = ParseMtl("newmtl skin\nKd 0.9 0.7 0.5\n");
	const char *obj = "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\n"
					  "vn 0 0 1\nusemtl skin\nf 1//1 2//1 3//1 4//1\n";
	Model model;
	CHECK(ParseObj(obj, materials, model));
	CHECK_EQ(model.parts.size(), size_t(1));
	CHECK_EQ(model.parts[0].mesh.TriangleCount(), size_t(2));
	CHECK_EQ(model.parts[0].mesh.vertices.size(), size_t(6));
	CHECK_NEAR(model.bounds.min.x, 0.f, 1e-5f);
	CHECK_NEAR(model.bounds.max.y, 1.f, 1e-5f);
}


TEST(Story_DataIsComplete) {
	CHECK_EQ(story::kSceneCount, size_t(8));
	i18n::SetupOptions options;
	options.appName = "asterix-xxl";
	options.source = "fr";
	options.fallback = "en";
	options.language = "fr";
	const auto setup = i18n::Setup(options);
	REQUIRE(setup.ok);
	REQUIRE(setup.languages.size() >= 6u);
	for (const char *code : {"fr", "en", "de", "es", "it", "nl"}) {
		REQUIRE(i18n::LoadLanguage(code, setup.directory, "fr"));
		if (std::string_view(code) == "fr") {
			CHECK_EQ(std::string_view(LevelName(0)), "GAULE 1");
			CHECK_EQ(std::string_view(LevelName(11)), "ROME 2");
		}
		if (std::string_view(code) == "en")
			CHECK_EQ(std::string_view(LevelName(3)), "NORMANDY 2");
		for (int level = 0; level < 12; ++level)
			CHECK(LevelName(level).size() > 2);
		for (size_t i = 0; i < story::kSceneCount; ++i) {
			const story::Scene &scene = story::kScenes[i];
			CHECK(scene.count > 0);
			CHECK(std::string_view(scene.id).size() > 3);
			for (size_t line = 0; line < scene.count; ++line)
				CHECK(i18n::Tr(story::LineKey(scene.id, line)).size() > 5);
		}
	}
	REQUIRE(i18n::LoadLanguage("fr", setup.directory, "fr"));
}

TEST(Levels_ArePlayable) {
	for (int index = 0; index < kLevelCount; ++index) {
		const Level level = MakeLevel(index);
		CHECK_EQ(level.index, index);
		CHECK(LevelName(index).size() > 2);
		CHECK_NEAR(level.start.y, 0.f, 0.01f);
		CHECK(level.goal.x > level.start.x);
		CHECK(level.goal.x < level.maxX);
		CHECK(int(level.pickups.size()) >= 8);
		CHECK(!level.checkpoints.empty());
		for (const EnemySpawn &enemy : level.enemies)
			CHECK(enemy.minX < enemy.maxX);
		CHECK(!level.solids.empty());

		// Chaque point de contrôle repose sur un sol solide.
		physics::World world;
		const std::vector<math::FVector3> triangles = BuildCollisionTriangles(level);
		world.AddTriangles(triangles, 1);
		physics::RayFilter filter;
		filter.bodies = false;
		for (const float checkpoint : level.checkpoints) {
			const auto hit = world.Raycast({{checkpoint, 6.f, 0.f}, {0.f, -1.f, 0.f}}, 12.f, filter);
			CHECK(hit.has_value());
			if (hit) {
				CHECK(hit->point.y > -0.2f);
				CHECK(hit->point.y < 1.2f);
			}
		}
	}

	const std::vector<TerrainLayer> layers = BuildTerrainLayers(MakeLevel(0));
	CHECK(!layers.empty());
	size_t triangles = 0;
	for (const TerrainLayer &layer : layers)
		triangles += layer.mesh.TriangleCount();
	CHECK(triangles > 100u);
}

TEST(Game_PlayerLandsAndStaysAlive) {
	Game game;
	CHECK(game.Start(0, 0, kMaxHearts));
	CHECK_EQ(game.State(), GameState::Playing);
	for (int i = 0; i < 120; ++i)
		game.Update(Input{}, 1.f / 60.f);
	CHECK_EQ(game.State(), GameState::Playing);
	CHECK_EQ(game.m_player.hearts, kMaxHearts);
	CHECK(game.m_player.grounded);
	CHECK_NEAR(game.m_player.position.y, kPlayerHalfHeight, 0.15f);
	CHECK(game.m_helmets == 0);

}

TEST(Game_WalksAndJumps) {
	Game game;
	CHECK(game.Start(0, 0, kMaxHearts));
	for (int i = 0; i < 60; ++i)
		game.Update(Input{}, 1.f / 60.f);
	const float startX = game.m_player.position.x;
	Input right;
	right.right = true;
	for (int i = 0; i < 30; ++i)
		game.Update(right, 1.f / 60.f);
	CHECK(game.m_player.position.x > startX + 1.5f);
	CHECK(game.m_player.moving);

	Input jump;
	jump.jumpHeld = true;
	jump.jumpPressed = true;
	game.Update(jump, 1.f / 60.f);
	for (int i = 0; i < 8; ++i)
		game.Update(jump, 1.f / 60.f);
	CHECK(game.m_player.position.y > kPlayerHalfHeight + 0.6f);
	for (int i = 0; i < 90; ++i)
		game.Update(Input{}, 1.f / 60.f);
	CHECK(game.m_player.grounded);
}

TEST(Game_CollectsHelmetAndAttacks) {
	Game game;
	CHECK(game.Start(0, 0, kMaxHearts));
	for (int i = 0; i < 30; ++i)
		game.Update(Input{}, 1.f / 60.f);
	CHECK(!game.m_pickups.empty());
	game.m_pickups[0].position = {game.m_player.position.x, 0.05f, 0.f};
	game.Update(Input{}, 1.f / 60.f);
	CHECK_EQ(game.m_helmets, 1);
	CHECK(game.m_score >= 100);

	CHECK(!game.m_enemies.empty());
	game.m_enemies[0].alive = true;
	game.m_enemies[0].speed = 0.f;
	game.m_enemies[0].position = {game.m_player.position.x + 0.7f, 0.f, 0.f};
	Input attack;
	attack.attackPressed = true;
	game.Update(attack, 1.f / 60.f);
	CHECK(!game.m_enemies[0].alive);
	CHECK(game.m_score >= 250);
}

TEST(Game_EnemyHurtsPlayer) {
	Game game;
	CHECK(game.Start(0, 0, kMaxHearts));
	for (int i = 0; i < 30; ++i)
		game.Update(Input{}, 1.f / 60.f);
	game.m_enemies[0].alive = true;
	game.m_enemies[0].speed = 0.f;
	game.m_enemies[0].minX = -5.f;
	game.m_enemies[0].maxX = 5.f;
	game.m_enemies[0].position = {game.m_player.position.x, 0.f, 0.f};
	game.Update(Input{}, 1.f / 60.f);
	CHECK_EQ(game.m_player.hearts, kMaxHearts - 1);
	CHECK(game.m_player.invulnerable > 0.f);
}

TEST(Assets_LoadGeneratedModels) {
	const std::filesystem::path directory = ModelsDirectory();
	CHECK(!directory.empty());
	if (directory.empty())
		return;
	ModelLibrary library;
	const std::vector<std::string> names = {"asterix", "obelix", "idefix", "romain", "centurion", "menhir", "etendard",
											"casque", "colonne", "obelisque", "pyramide", "statue", "cesar", "palmier", "temple"};
	CHECK(library.Load(directory, names));
	CHECK_EQ(library.Count(), names.size());
	const Model *asterix = library.Find("asterix");
	CHECK(asterix != nullptr);
	if (asterix) {
		CHECK(asterix->TriangleCount() > 500u);
		CHECK(asterix->bounds.max.y > 1.5f);
		CHECK(!asterix->parts.empty());
	}
	CHECK(library.TriangleCount() > 5000u);
}
