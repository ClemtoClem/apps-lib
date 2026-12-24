// Tests d'Ambre & Airain : chargeur OBJ/MTL, niveaux, héros, combat, caisses et Colosse.
#include <cpp-maker/test.hpp>

#include <cmath>
#include <filesystem>

#include "ambre/game.hpp"
#include "ambre/level.hpp"
#include "ambre/obj_loader.hpp"

using namespace ambre;

namespace {

constexpr float kDt = 1.f / 60.f;

std::filesystem::path ModelsDirectory() {
	std::filesystem::path dir = std::filesystem::current_path();
	for (int i = 0; i < 8; ++i) {
		const std::filesystem::path candidate = dir / "games" / "ambre-airain" / "assets" / "models";
		if (std::filesystem::exists(candidate / "lio.obj"))
			return candidate;
		if (!dir.has_parent_path())
			break;
		dir = dir.parent_path();
	}
	return {};
}

void Settle(Game &game, int frames = 60) {
	for (int i = 0; i < frames; ++i)
		game.Update(Input{}, kDt);
}

/// Neutralise tous les automates (pour isoler un scénario).
void ClearEnemies(Game &game) {
	for (EnemyState &e : game.m_enemies)
		e.mode = EnemyMode::Dead;
}

EnemyState &PlaceEnemy(Game &game, size_t index, float x, EnemyKind kind = EnemyKind::Soldier) {
	EnemyState &e = game.m_enemies[index];
	e.kind = kind;
	e.mode = EnemyMode::Patrol;
	e.health = e.maxHealth = kind == EnemyKind::Soldier ? 2 : (kind == EnemyKind::Guard ? 4 : 16);
	e.speed = 0.f;
	e.minX = x - 3.f;
	e.maxX = x + 3.f;
	e.position = {x, 0.f, 0.f};
	return e;
}

} // namespace

TEST(Mtl_ParsesAllProperties) {
	const MaterialTable table = ParseMtl("newmtl bronze\nKd 0.7 0.5 0.2\nKs 0.85\nNs 340\nd 0.9\nKe 1 0.5 0\n");
	const auto it = table.find("bronze");
	CHECK(it != table.end());
	CHECK_NEAR(it->second.color.x, 0.7f, 1e-5f);
	CHECK_NEAR(it->second.metallic, 0.85f, 1e-5f);
	CHECK_NEAR(it->second.roughness, 0.34f, 1e-5f);
	CHECK_NEAR(it->second.opacity, 0.9f, 1e-5f);
	CHECK_NEAR(it->second.emissive.y, 0.5f, 1e-5f);
}

TEST(Obj_ParsesQuadsAndMaterials) {
	const MaterialTable materials = ParseMtl("newmtl wood\nKd 0.5 0.3 0.2\n");
	const char *obj = "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nvn 0 0 1\nusemtl wood\nf 1//1 2//1 3//1 4//1\n";
	Model model;
	CHECK(ParseObj(obj, materials, model));
	CHECK_EQ(model.parts.size(), size_t(1));
	CHECK_EQ(model.parts[0].mesh.TriangleCount(), size_t(2));
	CHECK_NEAR(model.bounds.max.y, 1.f, 1e-5f);
}

TEST(Levels_ArePlayable) {
	for (int index = 0; index < kLevelCount; ++index) {
		const Level level = MakeLevel(index);
		CHECK(level.goal.x > level.start.x);
		CHECK(level.goal.x < level.maxX);
		CHECK(!level.checkpoints.empty());
		CHECK(!level.solids.empty());
		CHECK(!level.lanterns.empty());
		for (const EnemySpawn &enemy : level.enemies) {
			CHECK(enemy.minX < enemy.maxX);
			CHECK(enemy.x >= enemy.minX - 0.01f && enemy.x <= enemy.maxX + 0.01f);
		}

		// Assez d'ambre (au sol + dans les caisses) pour rallumer le phare.
		int amber = 0;
		for (const PickupSpawn &p : level.pickups)
			amber += p.type == PickupType::Amber ? 1 : 0;
		for (const CrateSpawn &c : level.crates)
			amber += c.drop == PickupType::Amber ? 1 : 0;
		CHECK(level.required > 0);
		CHECK(amber >= level.required);

		physics::World world;
		const std::vector<math::FVector3> triangles = BuildCollisionTriangles(level);
		world.AddTriangles(triangles, 1);
		physics::RayFilter filter;
		filter.bodies = false;
		// Chaque point de contrôle et le phare reposent sur un sol solide.
		std::vector<float> probes = level.checkpoints;
		probes.push_back(level.goal.x);
		for (const float x : probes) {
			const auto hit = world.Raycast({{x, 6.f, 0.f}, {0.f, -1.f, 0.f}}, 12.f, filter);
			CHECK(hit.has_value());
			if (hit)
				CHECK(hit->point.y > -0.2f && hit->point.y < 1.2f);
		}
		// Chaque caisse est posée sur un support (sol ou plateforme) à sa base.
		for (const CrateSpawn &c : level.crates) {
			const auto hit = world.Raycast({{c.x, c.baseY + 0.3f, 0.f}, {0.f, -1.f, 0.f}}, 2.f, filter);
			CHECK(hit.has_value());
			if (hit)
				CHECK_NEAR(hit->point.y, c.baseY, 0.35f);
		}
	}
	CHECK(MakeLevel(2).boss);
	size_t triangles = 0;
	for (const TerrainLayer &layer : BuildTerrainLayers(MakeLevel(0)))
		triangles += layer.mesh.TriangleCount();
	CHECK(triangles > 100u);
}

TEST(Game_PlayerLandsAndStaysAlive) {
	Game game;
	CHECK(game.Start(0, 0, kMaxHearts));
	Settle(game, 120);
	CHECK_EQ(game.State(), GameState::Playing);
	CHECK_EQ(game.m_player.hearts, kMaxHearts);
	CHECK(game.m_player.grounded);
	CHECK_NEAR(game.m_player.position.y, kPlayerHalfHeight, 0.15f);
	CHECK_EQ(game.m_amber, 0);
}

TEST(Game_LioDoubleJumpsHigherThanBorka) {
	auto apex = [](Hero hero) {
		Game game;
		game.m_player.hero = hero;
		CHECK(game.Start(0, 0, kMaxHearts));
		ClearEnemies(game);
		Settle(game, 40);
		Input jump;
		jump.jumpHeld = true;
		jump.jumpPressed = true;
		game.Update(jump, kDt);
		jump.jumpPressed = false;
		float best = game.m_player.position.y;
		for (int i = 0; i < 90; ++i) {
			// Second appui au sommet du premier saut.
			jump.jumpPressed = i == 22;
			game.Update(jump, kDt);
			best = std::max(best, game.m_player.position.y);
		}
		return best;
	};
	const float lio = apex(Hero::Lio);
	const float borka = apex(Hero::Borka);
	CHECK(lio > borka + 1.f);
	CHECK(borka > kPlayerHalfHeight + 1.f);
}

TEST(Game_WalksAndSwitchesHero) {
	Game game;
	CHECK(game.Start(0, 0, kMaxHearts));
	ClearEnemies(game);
	Settle(game);
	const float startX = game.m_player.position.x;
	Input right;
	right.right = true;
	for (int i = 0; i < 30; ++i)
		game.Update(right, kDt);
	CHECK(game.m_player.position.x > startX + 1.5f);
	CHECK(game.m_player.moving);

	Input swap;
	swap.switchCharacter = true;
	game.Update(swap, kDt);
	CHECK_EQ(game.m_player.hero, Hero::Borka);
	game.Update(swap, kDt);
	CHECK_EQ(game.m_player.hero, Hero::Lio);
}

TEST(Game_ComboFinisherLaunchesSoldier) {
	Game game;
	CHECK(game.Start(0, 0, kMaxHearts));
	ClearEnemies(game);
	Settle(game, 30);
	EnemyState &e = PlaceEnemy(game, 0, game.m_player.position.x + 1.0f);

	Input attack;
	attack.attackPressed = true;
	game.Update(attack, kDt); // coup 1 : Lio inflige 1
	CHECK_EQ(e.health, 1);
	CHECK(e.Alive());
	for (int i = 0; i < 12; ++i)
		game.Update(Input{}, kDt);
	game.Update(attack, kDt); // coup 2 dans la fenêtre de combo
	CHECK(!e.Alive());
	CHECK_EQ(e.mode, EnemyMode::Launched);
	CHECK(e.velocity.x > 5.f);
	CHECK(game.m_score >= 150);
	CHECK(game.m_chain >= 2);
	for (int i = 0; i < 120; ++i)
		game.Update(Input{}, kDt);
	CHECK_EQ(e.mode, EnemyMode::Dead);
}

TEST(Game_HeavyCrateNeedsBorka) {
	Game game;
	CHECK(game.Start(0, 0, kMaxHearts));
	ClearEnemies(game);
	Settle(game, 30);
	CHECK(!game.m_crates.empty());
	// Une caisse renforcée juste devant le héros.
	CrateState &crate = game.m_crates[0];
	crate.heavy = true;
	game.Teleport(crate.center.x - 1.4f);
	Settle(game, 20);
	game.m_player.facing = 1.f;

	Input attack;
	attack.attackPressed = true;
	game.Update(attack, kDt);
	CHECK(!crate.broken); // Lio rebondit sur le fer

	for (int i = 0; i < 40; ++i)
		game.Update(Input{}, kDt);
	Input swap;
	swap.switchCharacter = true;
	game.Update(swap, kDt);
	CHECK_EQ(game.m_player.hero, Hero::Borka);
	game.m_player.facing = 1.f;
	const size_t pickups = game.m_pickups.size();
	game.Update(attack, kDt);
	CHECK(crate.broken);
	CHECK_EQ(game.m_pickups.size(), pickups + 1);
}

TEST(Game_SoldierStrikeHurtsAfterWindup) {
	Game game;
	CHECK(game.Start(0, 0, kMaxHearts));
	ClearEnemies(game);
	Settle(game, 30);
	EnemyState &e = PlaceEnemy(game, 0, game.m_player.position.x + 0.9f);
	e.direction = -1.f;
	game.Update(Input{}, kDt);
	CHECK(e.mode == EnemyMode::Chase || e.mode == EnemyMode::Windup);
	// Pendant la préparation, le joueur n'est pas encore touché.
	for (int i = 0; i < 10; ++i)
		game.Update(Input{}, kDt);
	CHECK_EQ(game.m_player.hearts, kMaxHearts);
	for (int i = 0; i < 40; ++i)
		game.Update(Input{}, kDt);
	CHECK_EQ(game.m_player.hearts, kMaxHearts - 1);
	CHECK(game.m_player.invulnerable > 0.f);
}

TEST(Game_GoalNeedsAmberAndBoss) {
	Game game;
	CHECK(game.Start(2, 0, kMaxHearts));
	CHECK(game.BossAlive());
	CHECK(!game.GoalReady());
	game.m_amber = game.m_required;
	CHECK(!game.GoalReady()); // le Colosse garde le phare

	for (EnemyState &e : game.m_enemies)
		if (e.kind == EnemyKind::Colossus)
			e.mode = EnemyMode::Dead;
	CHECK(game.GoalReady());
	ClearEnemies(game);
	game.Teleport(game.GetLevel().goal.x);
	Settle(game, 5);
	CHECK_EQ(game.State(), GameState::LevelComplete);
}

TEST(Assets_LoadGeneratedModels) {
	const std::filesystem::path directory = ModelsDirectory();
	CHECK(!directory.empty());
	if (directory.empty())
		return;
	ModelLibrary library;
	const std::vector<std::string> names = {"lio", "borka", "automate", "gardien", "colosse", "ambre", "phare", "caisse_fer"};
	CHECK(library.Load(directory, names));
	CHECK_EQ(library.Count(), names.size());
	const Model *borka = library.Find("borka");
	const Model *lio = library.Find("lio");
	const Model *colosse = library.Find("colosse");
	CHECK(borka && lio && colosse);
	if (borka && lio && colosse) {
		CHECK(lio->bounds.max.y > 1.4f);
		CHECK(borka->bounds.max.y > lio->bounds.max.y + 0.4f);
		CHECK(colosse->bounds.max.y > 3.4f);
		CHECK(borka->TriangleCount() > 800u);
	}
}
