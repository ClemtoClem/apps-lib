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
	ModSettingsStore modSettings;
	sdl3::Canvas canvas;
	sdl3::EventsManager events;
	ui::Context ui{canvas, events};
	std::unique_ptr<Game> game;

	explicit TestWorld(int mode = 1) {
		fs::remove_all(dir);
		fs::create_directories(dir);
		if (!content.Load(fs::path(__FILE__).parent_path().parent_path() / "mods", {}, pool))
			return;
		settings.viewDistance = 2;
		settings.verticalDistance = 1;
		settings.entityRenderRadius = 1;
		game = std::make_unique<Game>(content, settings, modSettings, pool, nullptr, ui);
		WorldSettings w;
		w.seed = 42;
		w.gameMode = mode;
		w.creatures = false;
		w.trees = false;
		w.dayCycle = false;
		w.generator = int(voxel::GeneratorType::Flat);
		GameOptions o;
		o.scripts = false; // inventaire et monde déterministes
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
	const voxel::BlockId diamond = g.GetContent().blocks.Find("core:diamond_block");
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
	const voxel::BlockId stone = g.GetContent().blocks.Find("core:stone");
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
	const voxel::BlockId diamond = g.GetContent().blocks.Find("core:diamond_block");
	const voxel::BlockId stone = g.GetContent().blocks.Find("core:stone");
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

TEST(Gameplay_DropFromInventoryRespectsRole) {
	TestWorld t(1);
	REQUIRE(t.game != nullptr);
	Game &g = *t.game;
	const voxel::BlockId stone = g.GetContent().blocks.Find("core:stone");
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
