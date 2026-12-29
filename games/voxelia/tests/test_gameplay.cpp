// Confort du joueur : prélever un bloc (clic du milieu), jeter (Q), trier le sac.
#include <cpp-maker/test.hpp>

#include <array>
#include <chrono>
#include <filesystem>
#include <format>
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

struct TestWorld {
	fs::path dir = fs::temp_directory_path() / std::format("voxelia-gameplay-{}", ::getpid());
	jobs::ThreadPool pool{4};
	Content content;
	Settings settings;
	PluginSettingsStore pluginSettings;
	sdl3::Canvas canvas;
	sdl3::EventsManager events;
	ui::Context ui{canvas, events};
	std::unique_ptr<Game> game;

	explicit TestWorld(int mode = 1) {
		fs::remove_all(dir);
		fs::create_directories(dir);
		if (!content.Load(fs::path(__FILE__).parent_path().parent_path() / "plugins", {}, pool))
			return;
		settings.viewDistance = 2;
		settings.verticalDistance = 1;
		settings.entityRenderRadius = 1;
		game = std::make_unique<Game>(content, settings, pluginSettings, pool, nullptr, ui);
		WorldSettings w;
		w.seed = 42;
		w.gameMode = mode;
		w.creatures = false;
		w.trees = false;
		w.dayCycle = false;
		w.generator = int(voxel::GeneratorType::Flat);
		GameOptions o;
		o.plugins = false; // inventaire et monde déterministes
		o.persistent = false;
		if (!game->Open(dir, w, o))
			game.reset();
	}
	~TestWorld() {
		game.reset();
		fs::remove_all(dir);
	}
	void Pump(int frames = 120, float dt = 0.016f) {
		for (int i = 0; i < frames && game; ++i) {
			game->Update({}, dt);
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
	}
	void WaitLoaded(int x, int y, int z, int frames = 400) {
		for (int i = 0; i < frames && game && !game->World().IsLoaded(x, y, z); ++i) {
			game->Update({}, 0.016f);
			std::this_thread::sleep_for(std::chrono::milliseconds(3));
		}
	}
};

std::array<ItemStack, 41> Snapshot(Game &game) { return game.InventorySnapshot(); }
} // namespace

TEST(Gameplay_PickBlockMiddleClick) {
	TestWorld t(1); // créatif
	REQUIRE(t.game != nullptr);
	Game &g = *t.game;
	const float ground = float(g.World().Terrain().SurfaceHeight(0, 0));
	g.Teleport({0.5f, ground + 2.5f, 0.5f});
	g.SetFlying(true);
	g.SetLook(0.f, 0.f);
	t.WaitLoaded(0, int(ground) + 2, -2);
	t.Pump(2);
	const math::FVector3 eye = g.PlayerEye();
	const int by = int(std::floor(eye.y));
	const voxel::BlockId diamond = g.GetContent().blocks.Find("vanilla:diamond_block");
	REQUIRE(diamond != voxel::kAir);
	t.WaitLoaded(0, by, -2);
	REQUIRE(g.World().SetBlock(0, by, -2, diamond));
	// En créatif : le bloc visé remplace la case active de la barre d'outils.
	PlayerInput in;
	in.pickBlock = true;
	g.Update(in, 0.016f);
	CHECK_EQ(g.Held(true).id, ItemId(diamond));
	CHECK_EQ(g.Held(true).count, 1);

	// En survie : barre d'abord, puis échange avec le sac.
	g.SetPlayerMode(0);
	g.SetFlying(true);
	const voxel::BlockId stone = g.GetContent().blocks.Find("vanilla:stone");
	REQUIRE(stone != voxel::kAir);
	std::array<ItemStack, 41> stacks{};
	stacks[0] = {ItemId(stone), 12};
	stacks[4] = {ItemId(diamond), 3};
	g.SetInventory(std::span<const ItemStack>(stacks.data(), stacks.size()));
	g.SetHotbar(0);
	in = PlayerInput{};
	in.pickBlock = true;
	g.Update(in, 0.016f);
	CHECK_EQ(g.Hotbar(), 4); // trouvé dans la barre d'outils
	CHECK_EQ(g.Held(true).id, ItemId(diamond));

	// Retiré de la barre, mais présent dans le sac : échange avec la case active.
	stacks[4] = {};
	stacks[20] = {ItemId(diamond), 7};
	stacks[1] = {ItemId(stone), 9};
	g.SetInventory(std::span<const ItemStack>(stacks.data(), stacks.size()));
	g.SetHotbar(1);
	g.Update(PlayerInput{}, 0.016f);
	// Le joueur regarde toujours le bloc : un nouveau clic du milieu l'échange depuis le sac.
	in = PlayerInput{};
	in.pickBlock = true;
	g.Update(in, 0.016f);
	CHECK_EQ(g.Held(true).id, ItemId(diamond));
	CHECK_EQ(g.Held(true).count, 7);
	const auto after = Snapshot(g);
	CHECK_EQ(after[20].id, ItemId(stone)); // l'ancienne case active a pris la place au sac
}

TEST(Gameplay_DropItemAndSortInventory) {
	TestWorld t(1);
	REQUIRE(t.game != nullptr);
	Game &g = *t.game;
	const float ground = float(g.World().Terrain().SurfaceHeight(0, 0));
	g.Teleport({0.5f, ground + 2.5f, 0.5f});
	g.SetFlying(true);
	t.WaitLoaded(0, int(ground) + 2, 0);
	const voxel::BlockId diamond = g.GetContent().blocks.Find("vanilla:diamond_block");
	const voxel::BlockId stone = g.GetContent().blocks.Find("vanilla:stone");
	REQUIRE(diamond != voxel::kAir && stone != voxel::kAir);
	std::array<ItemStack, 41> stacks{};
	stacks[0] = {ItemId(diamond), 5};
	stacks[9] = {ItemId(stone), 30};
	stacks[10] = {ItemId(diamond), 3};
	stacks[11] = {ItemId(stone), 40};
	g.SetInventory(std::span<const ItemStack>(stacks.data(), stacks.size()));
	g.SetHotbar(0);
	CHECK(g.DropHeld(false)); // Q : un objet
	CHECK_EQ(g.Held(true).count, 4);
	CHECK(g.DropHeld(true)); // Ctrl+Q : toute la pile
	CHECK(g.Held(true).Empty());
	std::vector<ecs::Entity> dropped;
	g.World().QueryEntities(g.PlayerEye(), 6.f, dropped, "voxel:item");
	CHECK(!dropped.empty());
	// Tri du sac : piles regroupées, total conservé.
	g.SortInventory();
	const auto inv = Snapshot(g);
	int stoneTotal = 0, diamondTotal = 0;
	bool seenEmpty = false;
	int stoneStacks = 0;
	for (size_t i = 9; i < 36; ++i) {
		const ItemStack &s = inv[i];
		if (s.Empty()) {
			seenEmpty = true;
			continue;
		}
		CHECK(!seenEmpty); // pas de trou avant la fin
		if (s.id == ItemId(stone)) {
			stoneTotal += s.count;
			++stoneStacks;
			CHECK(s.count <= g.GetContent().MaxStack(s.id));
		} else if (s.id == ItemId(diamond)) {
			diamondTotal += s.count;
		}
	}
	CHECK_EQ(stoneTotal, 70);
	CHECK_EQ(diamondTotal, 3);
	CHECK_EQ(stoneStacks, 2); // 64 + 6
}

TEST(Gameplay_PlayerStepsUpOneBlockAndJumpsTwo) {
	TestWorld t(1); // créatif
	REQUIRE(t.game != nullptr);
	Game &g = *t.game;
	const float sky = float(g.World().Terrain().SurfaceHeight(0, 0));
	g.Teleport({0.5f, sky + 3.f, 0.5f});
	g.SetLook(0.f, 0.f);
	g.SetFlying(false);
	t.WaitLoaded(2, int(sky) + 3, 0);
	for (int i = 0; i < 90; ++i) {
		g.Update({}, 1.f / 60.f);
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	const auto *tr = g.Ecs().Get<voxel::Transform>(g.Player());
	const auto *bd = g.Ecs().Get<voxel::Body>(g.Player());
	REQUIRE(tr && bd);
	REQUIRE(bd->onGround);
	const float groundCenter = tr->position.y;
	const float feet = groundCenter - bd->halfExtents.y;
	// Un bloc juste devant (+X) : gravi sans sauter.
	const int stepY = int(std::floor(feet + 0.05f));
	const voxel::BlockId stone = g.GetContent().blocks.Find("vanilla:stone");
	REQUIRE(stone != voxel::kAir);
	for (int x = 1; x <= 4; ++x)
		for (int z = -1; z <= 1; ++z)
			REQUIRE(g.World().SetBlock(x, stepY, z, stone));
	PlayerInput in;
	in.moveX = 1.f;
	float peakStep = tr->position.y;
	for (int i = 0; i < 50; ++i) {
		g.Update(in, 1.f / 60.f);
		peakStep = std::max(peakStep, tr->position.y);
	}
	CHECK(peakStep > groundCenter + 0.75f); // monté sur le bloc
	CHECK(tr->position.x > 0.95f);
	// Saut : hauteur maximale > 2 blocs (pour poser les pieds sur une marche de 2).
	g.Teleport({0.5f, sky + 3.f, 0.5f});
	for (int i = 0; i < 50; ++i)
		g.Update({}, 1.f / 60.f);
	const float base = tr->position.y;
	PlayerInput jump;
	jump.jump = true;
	g.Update(jump, 1.f / 60.f);
	float peak = base;
	for (int i = 0; i < 80; ++i) {
		g.Update({}, 1.f / 60.f);
		peak = std::max(peak, tr->position.y);
	}
	CHECK(peak - base > 2.05f);
}

TEST(Gameplay_PlayerClimbsThreeBlocksWithAnimation) {
	TestWorld t(1);
	REQUIRE(t.game != nullptr);
	Game &g = *t.game;
	const float sky = float(g.World().Terrain().SurfaceHeight(0, 0));
	g.Teleport({0.5f, sky + 3.f, 0.5f});
	g.SetLook(0.f, 0.f);
	g.SetFlying(false);
	t.WaitLoaded(2, int(sky) + 4, 0);
	for (int i = 0; i < 90; ++i)
		g.Update({}, 1.f / 60.f);
	const auto *tr = g.Ecs().Get<voxel::Transform>(g.Player());
	const auto *bd = g.Ecs().Get<voxel::Body>(g.Player());
	REQUIRE(tr && bd && bd->onGround);
	const int baseY = int(std::floor(tr->position.y - bd->halfExtents.y + 0.05f));
	const voxel::BlockId stone = g.GetContent().blocks.Find("vanilla:stone");
	REQUIRE(stone != voxel::kAir);
	for (int y = 0; y < 3; ++y)
		for (int z = -1; z <= 1; ++z)
			REQUIRE(g.World().SetBlock(1, baseY + y, z, stone));
	PlayerInput in;
	in.moveX = 1.f;
	in.jump = true;
	bool sawClimb = false;
	float peakClimb = tr->position.y;
	for (int i = 0; i < 120; ++i) {
		g.Update(in, 1.f / 60.f);
		sawClimb |= g.PlayerState() == voxel::AvatarState::Climb;
		peakClimb = std::max(peakClimb, tr->position.y);
	}
	CHECK(sawClimb);
	CHECK(peakClimb > float(baseY) + 3.f + 0.45f); // hissé au sommet des 3 blocs
	CHECK(tr->position.x > 0.9f);
}

TEST(Gameplay_PlayerExitsWaterWithoutJumpingAndBackstroke) {
	TestWorld t(1);
	REQUIRE(t.game != nullptr);
	Game &g = *t.game;
	const float sky = float(g.World().Terrain().SurfaceHeight(0, 0));
	const int baseY = int(std::floor(sky));
	const voxel::BlockId water = g.GetContent().blocks.Find("vanilla:water");
	const voxel::BlockId stone = g.GetContent().blocks.Find("vanilla:stone");
	REQUIRE(water != voxel::kAir && stone != voxel::kAir);
	g.Teleport({0.5f, sky + 4.f, 0.5f});
	t.WaitLoaded(6, baseY + 2, 6);
	g.Teleport({0.5f, sky + 1.f, 0.5f});
	t.WaitLoaded(4, baseY - 1, 4);
	// Bassin d'eau de 4×4 sur deux profondeurs, niveau du sol, bord solide à +X.
	for (int z = 0; z < 4; ++z)
		for (int x = 0; x < 4; ++x) {
			REQUIRE(g.World().SetBlock(x, baseY, z, water));
			REQUIRE(g.World().SetBlock(x, baseY - 1, z, water));
		}
	g.Teleport({0.5f, float(baseY) + 0.65f, 0.5f});
	g.SetLook(0.f, 0.f);
	g.SetFlying(false);
	for (int i = 0; i < 30; ++i)
		g.Update({}, 1.f / 60.f);
	const auto *tr = g.Ecs().Get<voxel::Transform>(g.Player());
	REQUIRE(tr);
	CHECK(g.PlayerState() == voxel::AvatarState::Swim);
	PlayerInput out;
	out.moveX = 1.f; // vers la berge +X, sans sauter
	for (int i = 0; i < 150; ++i)
		g.Update(out, 1.f / 60.f);
	CHECK(tr->position.x > 4.0f); // sorti sur la berge
	CHECK(g.PlayerState() != voxel::AvatarState::Swim);

	// Dos crawlé : caméra vers le ciel, déplacement dans le sens de la tête (yaw).
	g.Teleport({2.5f, float(baseY) + 0.65f, 2.5f});
	g.SetSwimStyle(voxel::SwimStyle::Backstroke);
	g.SetLook(0.f, 0.f); // tête vers −Z
	for (int i = 0; i < 20; ++i)
		g.Update({}, 1.f / 60.f);
	const float startZ = tr->position.z;
	PlayerInput swim;
	swim.moveZ = 1.f;
	for (int i = 0; i < 12; ++i)
		g.Update(swim, 1.f / 60.f);
	CHECK(g.PlayerState() == voxel::AvatarState::Swim);
	CHECK(g.Camera().pitch > 0.7f); // regarde le ciel
	CHECK(tr->position.z < startZ - 0.05f); // avance vers −Z, direction de la tête
	const voxel::AvatarPose &pose = g.PlayerPose();
	const math::FVector3 chest = voxel::AvatarTransform(pose, voxel::AvatarPart::Body, {0.f, 0.3f, -0.125f});
	const math::FVector3 back = voxel::AvatarTransform(pose, voxel::AvatarPart::Body, {0.f, 0.3f, 0.125f});
	CHECK(chest.y > back.y); // nage sur le dos
}

TEST(Gameplay_CreatureJumpsOneBlockAndAnimationStates) {
	TestWorld t(1);
	REQUIRE(t.game != nullptr);
	Game &g = *t.game;
	const float sky = float(g.World().Terrain().SurfaceHeight(0, 0));
	g.Teleport({0.5f, sky + 3.f, 0.5f});
	t.WaitLoaded(4, int(sky) + 3, 4);
	for (int i = 0; i < 60; ++i)
		g.Update({}, 1.f / 60.f);
	const int baseY = int(std::floor(g.World().Terrain().SurfaceHeight(1, 0))) + 1;
	const voxel::BlockId stone = g.GetContent().blocks.Find("vanilla:stone");
	REQUIRE(stone != voxel::kAir);
	for (int z = -1; z <= 1; ++z)
		REQUIRE(g.World().SetBlock(1, baseY, z, stone));
	// Une créature terrestre bloquée par une marche d'un bloc saute et la franchit.
	const ecs::Entity pig = g.SpawnCreature("vanilla:pig", {0.35f, float(baseY), 0.5f}, false);
	auto *pt = g.Ecs().Get<voxel::Transform>(pig);
	auto *pv = g.Ecs().Get<voxel::Velocity>(pig);
	auto *pb = g.Ecs().Get<voxel::Body>(pig);
	REQUIRE(pt && pv && pb);
	bool jumped = false;
	for (int i = 0; i < 90 && pt->position.x < 1.9f; ++i) {
		pv->value.x = 2.2f;
		g.World().SimulateEntities(pt->position, 1.f / 60.f);
		jumped |= !pb->onGround;
	}
	CHECK(jumped);
	CHECK(pt->position.x > 1.2f);
	// États d'animation déduits : marche, sprint, saut, chute, natation, sommeil, vol.
	g.SetTimeOfDay(0.5f);
	g.SpawnCreature("vanilla:cow", {0.5f, float(baseY), 3.5f}, false);
	const ecs::Entity cow = g.SpawnCreature("vanilla:cow", {2.5f, float(baseY), 3.5f}, false);
	auto *cv = g.Ecs().Get<voxel::Velocity>(cow);
	auto *ct = g.Ecs().Get<voxel::Transform>(cow);
	auto *cb = g.Ecs().Get<voxel::Body>(cow);
	REQUIRE(cv && ct && cb);
	cb->onGround = true;
	cv->value = {1.0f, 0.f, 0.f};
	CHECK(g.CreatureMotionState(cow) == voxel::MotionState::Walk);
	cv->value = {4.5f, 0.f, 0.f};
	CHECK(g.CreatureMotionState(cow) == voxel::MotionState::Sprint);
	cv->value = {0.f, 2.f, 0.f};
	ct->position.y += 1.f;
	cb->onGround = false;
	CHECK(g.CreatureMotionState(cow) == voxel::MotionState::Jump);
	cv->value = {0.f, -3.f, 0.f};
	CHECK(g.CreatureMotionState(cow) == voxel::MotionState::Fall);
	// Nage : dans un bloc d'eau.
	const voxel::BlockId water = g.GetContent().blocks.Find("vanilla:water");
	REQUIRE(water != voxel::kAir);
	REQUIRE(g.World().SetBlock(int(std::floor(ct->position.x)), int(std::floor(ct->position.y)), int(std::floor(ct->position.z)), water));
	CHECK(g.CreatureMotionState(cow) == voxel::MotionState::Swim);
	REQUIRE(g.World().SetBlock(int(std::floor(ct->position.x)), int(std::floor(ct->position.y)), int(std::floor(ct->position.z)), voxel::kAir));
	// Vol pour un oiseau.
	const ecs::Entity owl = g.SpawnCreature("menagerie:owl", {3.5f, float(baseY) + 1.f, 3.5f}, false);
	CHECK(owl != ecs::Entity{});
	CHECK(g.CreatureMotionState(owl) == voxel::MotionState::Fly);
	// Sommeil la nuit pour un animal immobile.
	g.SetTimeOfDay(0.02f);
	cb->onGround = true;
	cv->value = {};
	ct->position.y = float(baseY) + 0.9f;
	CHECK(g.CreatureMotionState(cow) == voxel::MotionState::Sleep);
}

TEST(Gameplay_EntityJsonDrivesLightShadersCameraAndProperties) {
	TestWorld t(1);
	REQUIRE(t.game != nullptr);
	Game &g = *t.game;
	const float sky = float(g.World().Terrain().SurfaceHeight(0, 0));
	g.Teleport({0.5f, sky + 3.f, 0.5f});
	t.WaitLoaded(2, int(sky) + 3, 2);
	for (int i = 0; i < 20; ++i)
		g.Update({}, 1.f / 60.f);
	// Source de lumière déclarée dans entities/lumen_moth.json.
	const ecs::Entity moth = g.SpawnCreature("vanilla:lumen_moth", {0.5f, sky + 2.f, 0.5f}, false);
	REQUIRE(moth != ecs::Entity{});
	const auto *light = g.Ecs().Get<voxel::LightEmitter>(moth);
	REQUIRE(light != nullptr);
	CHECK(light->intensity > 1.f);
	CHECK(light->range >= 6.f);
	// Shaders JSON (opacité/émissif) repris dans le rig.
	const EntityRig *ghost = g.GetContent().FindEntityRig("vanilla:ghost");
	REQUIRE(ghost != nullptr);
	CHECK(ghost->opacity < 0.95f);
	CHECK(ghost->emissive > 0.0f);
	const EntityRig *mothRig = g.GetContent().FindEntityRig("vanilla:lumen_moth");
	REQUIRE(mothRig != nullptr);
	CHECK(mothRig->emissive > 0.1f);
	// Caméra déclarée par entité (boss) et propriétés initiales (chat apprivoisable).
	CHECK(g.GetContent().EntityCameraOf("vanilla:zenith_guardian").distance > 6.f);
	CHECK(g.GetContent().EntityCameraOf("vanilla:cat").distance < 3.5f);
	const ecs::Entity cat = g.SpawnCreature("vanilla:cat", {1.5f, sky + 1.f, 1.5f}, false);
	REQUIRE(cat != ecs::Entity{});
	const auto *props = g.Ecs().Get<voxel::Props>(cat);
	REQUIRE(props != nullptr);
	CHECK(props->json.find("tameable") != std::string::npos);
}

TEST(Gameplay_DropFromInventoryRespectsRole) {
	TestWorld t(1);
	REQUIRE(t.game != nullptr);
	Game &g = *t.game;
	const voxel::BlockId stone = g.GetContent().blocks.Find("vanilla:stone");
	REQUIRE(stone != voxel::kAir);
	std::array<ItemStack, 41> stacks{};
	stacks[0] = {ItemId(stone), 8};
	g.SetInventory(std::span<const ItemStack>(stacks.data(), stacks.size()));
	CHECK(g.DropFromInventory(ItemId(stone), 3));
	CHECK_EQ(g.CountOf(ItemId(stone)), 5);
	CHECK(!g.DropFromInventory(ItemId(stone), 0));
	CHECK(g.DropFromInventory(ItemId(stone), 99)); // jette tout le disponible, sans erreur
	CHECK_EQ(g.CountOf(ItemId(stone)), 0);
	CHECK(!g.DropFromInventory(ItemId(stone), 1)); // plus rien à jeter
}
