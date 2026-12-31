// Bâtiments : reproductibilité, accessibilité, cachettes, et dépôt dessiné dans Sandbox.
#include <cpp-maker/test.hpp>

#include <filesystem>

#include "mute/core/items.hpp"
#include "mute/core/level.hpp"

using namespace mute;

TEST(Items, CatalogDamageAndValue) {
	const ItemDefinition &vase = ItemDef(ItemKind::Vase);
	CHECK_EQ(vase.baseValue, uint32_t(450));
	CHECK(ItemKindFromName("Loot_ServerDrive") == ItemKind::ServerDrive);
	CHECK(ItemKindFromName("Loot_SmallSafe") == ItemKind::SmallSafe);
	CHECK(ItemKindFromName("Loot_Safe_Dial") == ItemKind::Safe);
	CHECK(ItemKindFromName("Loot_Vase_A") == ItemKind::Vase);
	CHECK_NEAR(ImpactDamage(1.0f, 1.0f, SurfaceMaterial::Glass), 0.f, 1e-5f);
	const float slow = ImpactDamage(2.2f, 1.0f, SurfaceMaterial::Glass), hard = ImpactDamage(4.0f, 1.0f, SurfaceMaterial::Glass);
	CHECK(slow > 0.f && hard > slow * 3.f);
	CHECK(ImpactDamage(3.0f, 0.2f, SurfaceMaterial::Glass) < ImpactDamage(3.0f, 1.0f, SurfaceMaterial::Glass));
	CHECK_EQ(CurrentValue(vase, 0.f), uint32_t(0));
	CHECK_EQ(CurrentValue(vase, 100.f), vase.baseValue);
	CHECK(CurrentValue(vase, 50.f) < vase.baseValue && CurrentValue(vase, 50.f) > 0);
	CHECK(ImpactNoiseDb(5.f, 10.f, SurfaceMaterial::Metal) > ImpactNoiseDb(1.f, 1.f, SurfaceMaterial::Wood));
}

TEST(Level, SameSeedBuildsTheSameBuilding) {
	for (int m = 1; m < int(MapId::Count); ++m) {
		const LevelData a = MakeLevel(MapId(m), 91), b = MakeLevel(MapId(m), 91), c = MakeLevel(MapId(m), 92);
		ASSERT_EQ(a.statics.size(), b.statics.size());
		ASSERT_EQ(a.props.size(), b.props.size());
		ASSERT_EQ(a.loots.size(), b.loots.size());
		for (size_t i = 0; i < a.loots.size(); ++i)
			CHECK(a.loots[i].kind == b.loots[i].kind && a.loots[i].center == b.loots[i].center);
		bool same = a.loots.size() == c.loots.size() && a.props.size() == c.props.size();
		for (size_t i = 0; same && i < a.loots.size(); ++i)
			same = a.loots[i].center == c.loots[i].center;
		CHECK(!same);
	}
}

TEST(Level, EveryBuildingCanBePlayed) {
	for (int m = 0; m < int(MapId::Count); ++m)
		for (uint64_t seed = 1; seed <= 8; ++seed) {
			const LevelData level = MakeLevel(MapId(m), seed * 37);
			CHECK_EQ(level.playerSpawns.size(), size_t(kMaxSquad));
			CHECK(level.enemySpawns.size() >= 4);
			CHECK(level.loots.size() >= 12 && level.loots.size() < 256);
			CHECK(level.doors.size() + level.rubble.size() < 256);
			CHECK(!level.hideSpots.empty());
			CHECK(level.InExtraction(level.extractionCenter));
			for (const FVector3 &spawn : level.playerSpawns)
				CHECK(level.nav.Walkable(spawn));
			// Une fois les gravats dégagés et les pannes réparées, chaque objet se rejoint depuis le camion,
			// ou depuis le bas du monte-charge.
			NavGrid nav = level.nav;
			for (const Rubble &r : level.rubble)
				nav.ClearRubble(r.id);
			for (const RepairSystem &s : level.systems)
				if (s.effect != SystemEffect::OpenElevator)
					nav.ClearRubble(s.id);
			for (const LootSpawn &loot : level.loots) {
				const float floor = loot.room >= 0 ? level.rooms[size_t(loot.room)].box.min.y : 0.f;
				const bool below = level.elevator && loot.room >= 0 && level.rooms[size_t(loot.room)].annex == level.elevator->id;
				const FVector3 from = below ? level.elevator->gate - FVector3{0.f, level.elevator->drop, 0.8f} : level.extractionCenter;
				CHECK(nav.PathLength(from, nav.Nearest({loot.center.x, floor, loot.center.z}, 2.f)) >= 0.f);
			}
			for (const FVector3 &spawn : level.enemySpawns)
				CHECK(nav.PathLength(spawn, level.extractionCenter) >= 0.f);
			for (const Room &room : level.rooms) {
				bool any = false;
				for (float x = room.box.min.x + 0.25f; x < room.box.max.x; x += 0.5f)
					for (float z = room.box.min.z + 0.25f; z < room.box.max.z; z += 0.5f)
						any = any || nav.Walkable({x, room.box.min.y, z});
				CHECK(any || room.kind == RoomKind::Stairs || room.kind == RoomKind::Lift);
			}
		}
}

TEST(Level, BuildingsHaveStoreysDecayAndLockedTreasure) {
	int wear = 0, treasure = 0;
	for (int m = 1; m < int(MapId::Count); ++m) {
		const LevelData level = MakeLevel(MapId(m), 7);
		int top = 0;
		for (const Room &r : level.rooms) {
			top = std::max(top, int(r.storey));
			wear += r.wear != Wear::None;
			treasure += r.treasure;
		}
		CHECK(top >= 1);
		CHECK(level.LootValue() > 12000);
	}
	CHECK(wear > 10);
	CHECK(treasure > 5);
}

TEST(Level, SandboxDepotLoadsAndBuiltinStandsIn) {
	const LevelData small = BuiltinFacilityLevel();
	const auto path = small.nav.FindPath({-3.f, 0.f, 3.f}, {-3.f, 0.f, -3.4f});
	ASSERT_TRUE(!path.empty());
	for (const FVector3 &p : path)
		CHECK(small.nav.Walkable(p));
	CHECK(small.nav.PathLength({-3.f, 0.f, 3.f}, {-3.f, 0.f, -3.4f}) > 7.f); // par le passage central

	std::string error;
	(void)LoadFacilityLevel("absent.json", &error);
	CHECK(!error.empty());
	const std::filesystem::path file = ResolveAsset("world/facility.json");
	std::error_code ec;
	if (!std::filesystem::exists(file, ec))
		SKIP("dépôt Sandbox absent");
	error.clear();
	const LevelData depot = LoadFacilityLevel(file.string(), &error);
	CHECK(error.empty());
	CHECK(depot.statics.size() + depot.props.size() > 100);
	CHECK(std::ranges::count(depot.props, PropKind::Crate, &PropSpawn::kind) >= 4); // ses caisses se déplacent
	CHECK(depot.lights.size() >= 8);
}
