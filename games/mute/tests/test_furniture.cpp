// Meubles que l'on déplace, portes condamnées, et cachettes derrière leurs portes.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <cmath>

#include <net/snapshot.hpp>

#include "support.hpp"

using namespace mute;
using namespace mute::test;
using T = SimEvent::Type;

namespace {

constexpr float kSide = 8.f;

LevelBox Block(const FVector3 &min, const FVector3 &max) {
	LevelBox b;
	b.name = "test";
	b.center = (min + max) * 0.5f;
	b.half = (max - min) * 0.5f;
	b.surface = Surface::Concrete;
	b.room = 0;
	return b;
}

PropSpawn Piece(PropKind kind, const FVector3 &at, uint8_t quarter = 0) {
	PropSpawn p;
	p.kind = kind;
	p.position = at;
	p.quarter = quarter;
	p.room = 0;
	return p;
}

/// Salle de 16 m de côté. `split` : un mur en z = 0, percé d'un passage de 1,1 m au centre ;
/// `door` : fermé par une porte qui s'ouvre vers −z ; `detour` : un second passage en x = 6.
LevelData Hall(const std::vector<PropSpawn> &props, bool split = false, bool door = false, bool detour = false) {
	LevelData l;
	Room room;
	room.kind = RoomKind::Storage;
	room.box = {{-kSide, 0.f, -kSide}, {kSide, 3.2f, kSide}};
	room.floor = Surface::Concrete;
	room.steps = FloorKind::Hard;
	room.light = 0.7f;
	l.rooms.push_back(room);
	l.statics.push_back(Block({-kSide, -0.2f, -kSide}, {kSide, 0.f, kSide}));
	for (const float s : {-1.f, 1.f}) {
		l.statics.push_back(Block({s * kSide - 0.1f, 0.f, -kSide}, {s * kSide + 0.1f, 3.2f, kSide}));
		l.statics.push_back(Block({-kSide, 0.f, s * kSide - 0.1f}, {kSide, 3.2f, s * kSide + 0.1f}));
	}
	if (split) {
		l.statics.push_back(Block({-kSide, 0.f, -0.1f}, {-0.3f, 3.2f, 0.1f}));
		l.statics.push_back(Block({0.8f, 0.f, -0.1f}, {detour ? 5.7f : kSide, 3.2f, 0.1f}));
		if (detour)
			l.statics.push_back(Block({6.8f, 0.f, -0.1f}, {kSide, 3.2f, 0.1f}));
		if (door) {
			Door d;
			d.id = 1;
			d.center = {0.25f, 0.f, 0.f};
			d.swing = -1;
			l.statics.push_back(Block({-0.3f, 2.1f, -0.1f}, {0.8f, 3.2f, 0.1f}));
			l.doors.push_back(d);
		}
	}
	l.props = props;
	l.extractionCenter = {-6.f, 0.f, 6.5f};
	l.cartPosition = {-6.f, 0.f, 6.5f};
	l.extractionHalf = {0.6f, 0.5f, 0.6f};
	l.playerSpawns.assign(kMaxSquad, {0.25f, 0.f, 4.f});
	l.enemySpawns.push_back({0.f, 0.f, -6.f});
	IndexProps(l);
	l.nav.Resize(-kSide, -kSide, kSide, kSide, 1);
	for (int z = 0; z < l.nav.Depth(); ++z)
		for (int x = 0; x < l.nav.Width(); ++x)
			l.nav.At({0, x, z})->walkable = true;
	BlockNavigation(l);
	(void)l.nav.KeepReachable(l.playerSpawns.front());
	return l;
}

void Start(MissionSimulation &sim, LevelData level) {
	sim.Reset(std::move(level), {}, GameMode::Solo);
	sim.SetDirector(false);
	(void)sim.AddPlayer(1, "robot");
	sim.BeginMission();
	Run(sim, 0.6f);
	(void)sim.TakeEvents();
}

FVector3 Middle(const MissionSimulation &sim, size_t prop) {
	const PropSpawn &p = sim.Level().props[prop];
	return p.position + FVector3{0.f, std::min(p.Half().y, 0.9f), 0.f};
}

void Tap(MissionSimulation &sim, const FVector3 &at, uint16_t key, uint16_t held = 0, uint16_t id = 1) {
	sim.SetPlayerInput(id, Look(Eye(sim, id), at, 0.f, held));
	Run(sim, 0.1f);
	sim.SetPlayerInput(id, Look(Eye(sim, id), at, 0.f, uint16_t(held | key)));
	Run(sim, 0.1f);
	sim.SetPlayerInput(id, Look(Eye(sim, id), at, 0.f, held));
	Run(sim, 0.1f);
}

/// Se place devant le meuble (côté +z) et le saisit.
bool Take(MissionSimulation &sim, size_t prop, uint16_t held = 0) {
	const PropSpawn &p = sim.Level().props[prop];
	sim.Teleport(1, p.position + FVector3{0.f, 0.02f, p.Half().z + 0.6f});
	Tap(sim, Middle(sim, prop), net::kInputGrab, held);
	return sim.Player(1)->hauling == int(prop);
}

/// Marche droit (`forward` 1 ou −1) en gardant le regard vers `yaw`.
void Walk(MissionSimulation &sim, float yaw, float forward, float seconds, uint16_t held = 0) {
	PlayerSimInput in;
	in.yaw = yaw;
	in.pitch = -0.3f;
	in.moveForward = forward;
	in.flags = held;
	sim.SetPlayerInput(1, in);
	Run(sim, seconds);
	in.moveForward = 0.f;
	sim.SetPlayerInput(1, in);
}

void LetGo(MissionSimulation &sim) {
	const float yaw = sim.Player(1)->yaw;
	PlayerSimInput in;
	in.yaw = yaw;
	in.flags = net::kInputGrab;
	sim.SetPlayerInput(1, in);
	Run(sim, 0.1f);
	in.flags = 0;
	sim.SetPlayerInput(1, in);
	CHECK(Until(sim, 3.f, [&] { return std::ranges::none_of(sim.MovedProps(), &PropView::loose); }));
}

const SimEvent *Find(const std::vector<SimEvent> &events, T type) {
	const auto it = std::ranges::find(events, type, &SimEvent::type);
	return it == events.end() ? nullptr : &*it;
}

/// Distance parcourue en 2 s à reculons, et plus fort bruit du meuble.
std::pair<float, float> Drag(PropKind kind, uint16_t held = 0) {
	MissionSimulation sim;
	Start(sim, Hall({Piece(kind, {0.f, 0.f, -4.f})}));
	CHECK(Take(sim, 0, held));
	(void)sim.TakeEvents();
	const float from = sim.Level().props[0].position.z;
	Walk(sim, 0.f, -1.f, 2.f, held);
	float loudest = 0.f;
	for (const SimEvent &e : sim.TakeEvents())
		if (e.type == T::PropSlide)
			loudest = std::max(loudest, e.intensity);
	return {sim.Level().props[0].position.z - from, loudest};
}

/// Une créature entend du bruit de l'autre côté du mur : le rejoint-elle en `seconds` ?
bool Crosses(MissionSimulation &sim, float seconds, std::vector<SimEvent> &events) {
	(void)sim.SpawnMonster(Species::Listener, {0.25f, 0.f, -5.f});
	bool crossed = false;
	for (float t = 0.f; t < seconds && !crossed; t += 0.25f) {
		sim.EmitNoise(audio::NoiseSourceKind::Impact, {0.25f, 0.5f, 3.f}, 88.f, 0.3f, 1);
		Run(sim, 0.25f);
		for (const SimEvent &e : sim.TakeEvents())
			events.push_back(e);
		crossed = sim.Monsters().front().feet.z > 0.6f;
	}
	return crossed;
}

} // namespace

TEST(Furniture, EveryListedPieceIsPulledPushedAndStaysWhereItIsLeft) {
	for (const PropKind kind : {PropKind::Barrel, PropKind::Chair, PropKind::OfficeChair, PropKind::DiningTable, PropKind::Debris, PropKind::CardboardBox, PropKind::Crate,
								PropKind::Wardrobe, PropKind::Bookshelf, PropKind::Locker, PropKind::ShopShelf, PropKind::Desk}) {
		MissionSimulation sim;
		Start(sim, Hall({Piece(kind, {0.f, 0.f, -4.f})}));
		CHECK(!sim.PropMoved(0));
		ASSERT_TRUE(Take(sim, 0));
		CHECK(sim.Hud(1).hauling);
		Walk(sim, 0.f, -1.f, 2.5f);
		const float pulled = sim.Level().props[0].position.z;
		CHECK_GT(pulled, -3.3f);
		Walk(sim, 0.f, 1.f, 1.2f);
		CHECK_LT(sim.Level().props[0].position.z, pulled - 0.2f);
		CHECK_NEAR(sim.Level().props[0].position.x, 0.f, 0.25f);
		LetGo(sim);
		CHECK_EQ(sim.Player(1)->hauling, -1);
		CHECK_NEAR(sim.Level().props[0].position.y, 0.f, 0.03f);
		const FVector3 left = sim.Level().props[0].position;
		Run(sim, 1.f);
		CHECK_NEAR(sim.Level().props[0].position.Distance(left), 0.f, 1e-4f);
	}
}

TEST(Furniture, FixedFurnitureDoesNotMove) {
	for (const PropKind kind : {PropKind::KitchenCounter, PropKind::VendingMachine, PropKind::Turbine, PropKind::Truck}) {
		CHECK(!Movable(kind));
		MissionSimulation sim;
		Start(sim, Hall({Piece(kind, {0.f, 0.f, -4.f})}));
		CHECK(!Take(sim, 0));
		CHECK(!sim.Hud(1).aimMovable);
	}
}

TEST(Furniture, WeightSlowsAndWheelsHush) {
	const auto [chair, chairDb] = Drag(PropKind::Chair);
	const auto [crate, crateDb] = Drag(PropKind::Crate);
	const auto [wardrobe, wardrobeDb] = Drag(PropKind::Wardrobe);
	const auto [wheels, wheelsDb] = Drag(PropKind::OfficeChair);
	CHECK_GT(chair, crate * 1.15f);
	CHECK_GT(crate, wardrobe * 1.15f);
	CHECK_GT(wardrobe, 0.8f); // lent, mais il vient
	CHECK_GT(wardrobeDb, crateDb);
	CHECK_GT(crateDb, wheelsDb + 6.f);
	CHECK_GT(wardrobeDb, kAlarmThresholdDb); // on l'entend de loin
	CHECK_GT(crateDb, chairDb + 4.f);
	CHECK_LT(chairDb, kAlarmThresholdDb);
	CHECK_GT(Drag(PropKind::DiningTable, net::kInputCrouch).first, 0.5f); // accroupi, on saisit aussi une table
	const auto [careful, carefulDb] = Drag(PropKind::Crate, net::kInputCrouch);
	CHECK_LT(carefulDb, crateDb - 5.f);
	CHECK_LT(careful, crate);
}

TEST(Furniture, WallsAndOtherPiecesStopIt) {
	MissionSimulation sim;
	Start(sim, Hall({Piece(PropKind::Crate, {0.f, 0.f, -6.f}), Piece(PropKind::Turbine, {5.f, 0.f, 0.f})}));
	ASSERT_TRUE(Take(sim, 0));
	Walk(sim, 0.f, 1.f, 4.f);
	CHECK_GE(sim.Level().props[0].position.z, -kSide + 0.1f + 0.5f - 0.02f);
	CHECK_GT(sim.Player(1)->feet.z, sim.Level().props[0].position.z + 0.5f); // ni le robot dans la caisse
	Walk(sim, 0.f, -1.f, 1.f);
	CHECK_GT(sim.Level().props[0].position.z, -7.2f); // et il s'en dégage
}

TEST(Furniture, ItTurnsAQuarterWhenThereIsRoom) {
	MissionSimulation sim;
	Start(sim, Hall({Piece(PropKind::Bookshelf, {0.f, 0.f, -4.f})}));
	ASSERT_TRUE(Take(sim, 0));
	const FVector3 before = sim.Level().props[0].Half();
	Tap(sim, Middle(sim, 0), net::kInputDrop);
	CHECK_EQ(int(sim.Level().props[0].quarter), 1);
	CHECK_NEAR(sim.Level().props[0].Half().x, before.z, 1e-4f);
	CHECK_EQ(sim.Player(1)->hauling, 0);
	LetGo(sim);

	// Entre deux murs serrés, il ne tourne pas et le dit.
	MissionSimulation tight;
	LevelData level = Hall({Piece(PropKind::Bookshelf, {0.f, 0.f, -4.f}, 1)});
	level.statics.push_back(Block({-1.f, 0.f, -6.f}, {-0.25f, 3.f, -2.f}));
	level.statics.push_back(Block({0.25f, 0.f, -6.f}, {1.f, 3.f, -2.f}));
	Start(tight, std::move(level));
	ASSERT_TRUE(Take(tight, 0));
	(void)tight.TakeEvents();
	Tap(tight, Middle(tight, 0), net::kInputDrop);
	CHECK_EQ(int(tight.Level().props[0].quarter), 1);
	const auto events = tight.TakeEvents();
	const SimEvent *refused = Find(events, T::PropRefused);
	ASSERT_TRUE(refused != nullptr);
	CHECK_EQ(int(refused->detail), 1);
}

TEST(Furniture, WhatLiesOnATableComesAlong) {
	LevelData level = Hall({Piece(PropKind::DiningTable, {0.f, 0.f, -4.f})});
	LootSpawn loot;
	loot.id = 1;
	loot.kind = ItemKind::Clock;
	loot.half = ItemDef(loot.kind).half;
	loot.center = {0.f, PropDef(PropKind::DiningTable).surface + loot.half.y + 0.01f, -4.f};
	loot.room = 0;
	level.loots.push_back(loot);
	MissionSimulation sim;
	Start(sim, std::move(level));
	ASSERT_TRUE(Take(sim, 0));
	Walk(sim, 0.f, -1.f, 1.5f, net::kInputCrouch);
	LetGo(sim);
	Run(sim, 0.5f);
	const PropSpawn &table = sim.Level().props[0];
	CHECK_GT(table.position.z, -3.7f);
	CHECK_NEAR(sim.Item(1)->center.z, table.position.z, 0.12f);
	CHECK_NEAR(sim.Item(1)->center.y, 0.78f + loot.half.y, 0.05f);
	CHECK_EQ(sim.Item(1)->integrity, 100.f);
	CHECK(sim.Grab(1, 1) || sim.Item(1)->center.Distance(sim.Player(1)->feet) > 1.f);
}

TEST(Furniture, TheHidingPlaceFollowsTheTable) {
	MissionSimulation sim;
	Start(sim, Hall({Piece(PropKind::Desk, {0.f, 0.f, -4.f})}));
	CHECK(sim.Level().Hidden({0.f, 0.f, -4.f}));
	ASSERT_TRUE(sim.PutProp(0, {3.f, 0.f, 3.f}, 1));
	CHECK(!sim.Level().Hidden({0.f, 0.f, -4.f}));
	CHECK(sim.Level().Hidden({3.f, 0.f, 3.f}));
	CHECK(sim.Level().nav.Walkable({0.25f, 0.f, -3.75f}));
}

TEST(Furniture, AWardrobeKeepsItsContent) {
	LevelData level = Hall({Piece(PropKind::Wardrobe, {0.f, 0.f, -4.f})});
	LootSpawn loot;
	loot.id = 1;
	loot.kind = ItemKind::Vase;
	loot.half = ItemDef(loot.kind).half;
	loot.center = {0.f, 1.f, -4.f};
	loot.room = 0;
	loot.container = 0;
	level.loots.push_back(loot);
	MissionSimulation sim;
	Start(sim, std::move(level));
	const FVector3 before = sim.Item(1)->center;
	CHECK(sim.SetContainerOpen(0, true));
	Run(sim, 0.2f);
	ASSERT_TRUE(Take(sim, 0));
	CHECK(Until(sim, 2.f, [&] { return sim.Container(0)->open <= 0.f; })); // ses portes se referment
	const FVector3 from = sim.Level().props[0].position;
	Walk(sim, 0.f, -1.f, 2.5f);
	LetGo(sim);
	const FVector3 moved = sim.Level().props[0].position - from;
	CHECK_GT(moved.z, 0.8f);
	CHECK_NEAR((sim.Item(1)->center - before).Distance(moved), 0.f, 0.02f);
	CHECK_EQ(int(sim.Item(1)->state), int(net::kItemHidden));
	// Il s'ouvre toujours, là où il est maintenant.
	sim.Teleport(1, sim.Container(0)->center * FVector3{1.f, 0.f, 1.f} + FVector3{0.f, 0.02f, 1.f});
	Tap(sim, sim.Container(0)->center, net::kInputInteract);
	CHECK(Until(sim, 2.5f, [&] { return sim.Container(0)->open >= 1.f; }));
}

TEST(Furniture, APieceKeepsADoorShutUntilItIsMovedAway) {
	MissionSimulation sim;
	Start(sim, Hall({Piece(PropKind::Crate, {4.f, 0.f, -5.f})}, true, true));
	CHECK_EQ(sim.DoorObstacle(0), -1);
	ASSERT_TRUE(sim.PutProp(0, {0.25f, 0.f, -0.68f}, 0));
	CHECK_EQ(sim.DoorObstacle(0), 0);
	const FVector3 handle{0.25f, 1.1f, 0.f};
	sim.Teleport(1, {0.25f, 0.02f, 1.1f});
	Tap(sim, handle, net::kInputInteract);
	Run(sim, 1.f);
	CHECK_EQ(sim.Doors()[0].open, 0.f);
	const auto events = sim.TakeEvents();
	const SimEvent *stuck = Find(events, T::DoorStuck);
	ASSERT_TRUE(stuck != nullptr);
	CHECK_EQ(int(stuck->player), 1);
	CHECK(PropKind(stuck->kind) == PropKind::Crate);
	CHECK_EQ(sim.Hud(1).doorBlocker, int(PropKind::Crate));
	// De l'autre côté, on la tire hors de la course du vantail.
	sim.Teleport(1, {0.25f, 0.02f, -1.8f});
	Tap(sim, Middle(sim, 0), net::kInputGrab);
	ASSERT_EQ(sim.Player(1)->hauling, 0);
	Walk(sim, kPi, -1.f, 3.f);
	LetGo(sim);
	CHECK_EQ(sim.DoorObstacle(0), -1);
	sim.Teleport(1, {0.25f, 0.02f, 1.1f});
	Tap(sim, handle, net::kInputInteract);
	CHECK(Until(sim, 3.f, [&] { return sim.Doors()[0].open >= 0.99f; }));
}

TEST(Furniture, ACreatureCannotOpenABlockedDoor) {
	std::vector<SimEvent> events;
	{
		MissionSimulation sim; // libre, elle passe
		Start(sim, Hall({Piece(PropKind::Crate, {4.f, 0.f, 5.f})}, true, true));
		sim.Teleport(1, {-5.f, 0.02f, 3.f});
		CHECK(Crosses(sim, 14.f, events));
	}
	events.clear();
	MissionSimulation sim; // elle s'ouvre vers −z : la caisse doit être du côté du battant
	Start(sim, Hall({Piece(PropKind::Crate, {5.f, 0.f, -5.f})}, true, true));
	ASSERT_TRUE(sim.PutProp(0, {0.25f, 0.f, -0.68f}, 0));
	sim.Teleport(1, {-5.f, 0.02f, 3.f});
	CHECK_EQ(sim.DoorObstacle(0), 0);
	CHECK(!Crosses(sim, 14.f, events));
	CHECK_EQ(sim.Doors()[0].open, 0.f);
	CHECK(std::ranges::any_of(events, [](const SimEvent &e) { return e.player == 0 && (e.type == T::DoorStuck || e.type == T::PropKnock); })); // elle cogne
	// On dégage la caisse : elle retrouve aussitôt le passage.
	ASSERT_TRUE(sim.PutProp(0, {5.f, 0.f, -5.f}, 0));
	CHECK(Crosses(sim, 14.f, events));
}

TEST(Furniture, ABarricadeStopsACreatureAndADetourDoesNot) {
	std::vector<SimEvent> events;
	MissionSimulation shut;
	Start(shut, Hall({Piece(PropKind::Wardrobe, {5.f, 0.f, 5.f})}, true));
	ASSERT_TRUE(shut.PutProp(0, {0.25f, 0.f, 0.5f}, 0));
	shut.Teleport(1, {-5.f, 0.02f, 3.f});
	CHECK(!Crosses(shut, 14.f, events));
	CHECK(std::ranges::any_of(events, [](const SimEvent &e) { return e.type == T::PropKnock && e.player == 0; }));
	events.clear();
	MissionSimulation around;
	Start(around, Hall({Piece(PropKind::Wardrobe, {0.25f, 0.f, 0.5f})}, true, false, true));
	around.Teleport(1, {-5.f, 0.02f, 3.f});
	CHECK(Crosses(around, 20.f, events));
}

TEST(Furniture, NobodyIsCrushedUnderATable) {
	MissionSimulation sim;
	Start(sim, Hall({Piece(PropKind::DiningTable, {0.f, 0.f, -4.f})}));
	(void)sim.AddPlayer(2, "dessous");
	PlayerSimInput low;
	low.flags = net::kInputCrouch;
	sim.SetPlayerInput(2, low);
	Run(sim, 0.2f);
	sim.Teleport(2, {0.f, 0.02f, -4.f});
	Run(sim, 0.2f);
	(void)sim.TakeEvents();
	CHECK(!Take(sim, 0));
	const auto events = sim.TakeEvents();
	CHECK(Find(events, T::PropRefused) != nullptr);
}

TEST(Hideouts, ARobotHidesInsideAndComesOut) {
	for (const PropKind kind : {PropKind::Wardrobe, PropKind::Locker, PropKind::KitchenCounter, PropKind::Fridge}) {
		MissionSimulation sim;
		Start(sim, Hall({Piece(kind, {0.f, 0.f, -4.f})}));
		ASSERT_TRUE(Hideable(CompartmentsOf(kind)[0]));
		const FVector3 door = sim.Container(0)->center;
		sim.Teleport(1, {door.x, 0.02f, door.z + 1.f});
		Tap(sim, door, net::kInputInteract);
		ASSERT_TRUE(Until(sim, 2.5f, [&] { return sim.Container(0)->open >= 1.f; }));
		Run(sim, 0.05f);
		CHECK_EQ(int(sim.AimOf(1).kind), int(Aim::Kind::Nook));
		Tap(sim, door, net::kInputInteract);
		ASSERT_EQ(sim.Player(1)->nook, 0);
		CHECK(Until(sim, 2.5f, [&] { return sim.Container(0)->open <= 0.f; }));
		CHECK(sim.Player(1)->hidden);
		CHECK(sim.Hud(1).inside);
		CHECK_NEAR(sim.Player(1)->lookout.x, door.x, 0.05f);
		CHECK_GT(sim.Player(1)->lookout.z, -4.f);
		Walk(sim, kPi, 1.f, 0.5f); // il ne traverse pas la porte
		CHECK_EQ(sim.Player(1)->nook, 0);
		Tap(sim, door + FVector3{0.f, 0.f, 2.f}, net::kInputInteract);
		CHECK_EQ(sim.Player(1)->nook, -1);
		CHECK_GT(sim.Player(1)->feet.z, -4.f + PropDef(kind).size.z * 0.5f + 0.2f);
		CHECK_NEAR(sim.Player(1)->feet.y, 0.f, 0.05f);
		Walk(sim, kPi, 1.f, 1.f);
		CHECK_GT(sim.Player(1)->feet.z, -2.5f); // libre de ses mouvements
	}
}

TEST(Hideouts, DrawersGlassAndOccupiedCompartmentsAreNoHideout) {
	CHECK(!Hideable(CompartmentsOf(PropKind::FilingCabinet)[0]));
	CHECK(!Hideable(CompartmentsOf(PropKind::Dresser)[0]));
	CHECK(!Hideable(CompartmentsOf(PropKind::Showcase)[0]));
	CHECK(!Hideable(CompartmentsOf(PropKind::ElectricCabinet)[0]));
	CHECK_GT(PropDef(PropKind::ShopShelf).underside, 0.6f); // sous une étagère, comme sous une table
}

TEST(Hideouts, ACreatureLosesARobotItDidNotSeeEnter) {
	const auto noticed = [](bool inside) {
		MissionSimulation sim;
		Start(sim, Hall({Piece(PropKind::Wardrobe, {0.f, 0.f, -6.f})}));
		CHECK(sim.SetContainerOpen(0, true));
		const FVector3 door = sim.Container(0)->center;
		sim.Teleport(1, {door.x, 0.02f, door.z + 0.9f});
		if (inside) {
			Tap(sim, FVector3{door.x, 1.f, -6.f}, net::kInputInteract, net::kInputCrouch);
			CHECK_EQ(sim.Player(1)->nook, 0);
		}
		Run(sim, 1.5f);
		(void)sim.SpawnMonster(Species::Watcher, {0.f, 0.f, -1.5f});
		sim.EmitNoise(audio::NoiseSourceKind::Impact, {door.x, 0.5f, -3.5f}, 80.f, 0.3f, 1); // elle vient voir
		float most = 0.f;
		for (int i = 0; i < 24; ++i) {
			Run(sim, 0.25f);
			most = std::max(most, sim.Monsters().front().awareness);
		}
		return std::pair{most, sim.Player(1)->health};
	};
	const auto [seen, hurt] = noticed(false);
	const auto [hidden, safe] = noticed(true);
	CHECK_GT(seen, 0.9f);
	CHECK_LT(hurt, 100.f);
	CHECK_LT(hidden, seen);
	CHECK_EQ(safe, 100.f);
}

TEST(Hideouts, BeingStruckOrDownedEndsTheHiding) {
	MissionSimulation sim;
	Start(sim, Hall({Piece(PropKind::Locker, {0.f, 0.f, -4.f})}));
	CHECK(sim.SetContainerOpen(0, true));
	const FVector3 door = sim.Container(0)->center;
	sim.Teleport(1, {door.x, 0.02f, door.z + 0.9f});
	Tap(sim, FVector3{door.x, 1.f, -4.f}, net::kInputInteract);
	ASSERT_EQ(sim.Player(1)->nook, 0);
	sim.Strike(1, 500.f);
	Run(sim, 0.5f);
	CHECK(sim.Player(1)->downed);
	CHECK_EQ(sim.Player(1)->nook, -1);
	CHECK_GT(sim.Player(1)->feet.z, -3.8f); // il tombe devant, à portée d'un équipier
}

TEST(Furniture, ClientsSeeWhatWasMovedAndWhoHides) {
	MissionSetup setup;
	setup.map = MapId::Apartments;
	setup.seed = 4;
	MissionSimulation host, client;
	host.Reset(setup, GameMode::Host);
	client.Reset(setup, GameMode::Client);
	host.SetDirector(false);
	(void)host.AddPlayer(1, "host");
	(void)host.AddPlayer(2, "client");
	host.BeginMission();
	const auto &props = host.Level().props;
	const auto chair = std::ranges::find(props, PropKind::Chair, &PropSpawn::kind);
	ASSERT_TRUE(chair != props.end());
	const size_t index = size_t(chair - props.begin());
	uint32_t sequence = 0;
	const auto sync = [&] {
		for (int i = 0; i < 12; ++i) {
			++sequence;
			std::vector<uint8_t> bytes;
			client.ApplySnapshot(host.MakeSnapshot(sequence, sequence * 50), 2);
			Run(host, 0.05f);
			Run(client, 0.05f);
		}
	};
	const FVector3 to = host.Level().playerSpawns[0] + FVector3{-1.f, 0.f, 0.f};
	ASSERT_TRUE(host.PutProp(index, to, 3));
	sync();
	ASSERT_TRUE(client.PropMoved(index));
	CHECK_NEAR(client.Level().props[index].position.Distance(to), 0.f, 0.02f);
	CHECK_EQ(int(client.Level().props[index].quarter), 3);
	CHECK_EQ(client.MovedProps().size(), size_t(1));

	uint16_t locker = 0xffff;
	for (const ContainerView &c : host.Containers())
		if (c.item == 0 && c.kind == PropKind::Wardrobe && locker == 0xffff)
			locker = c.index;
	ASSERT_TRUE(locker != 0xffff);
	CHECK(host.SetContainerOpen(locker, true));
	const ContainerView c = *host.Container(locker);
	host.Teleport(1, FVector3{c.center.x, props[c.prop].position.y + 0.02f, c.center.z} + c.front * 0.9f);
	Tap(host, c.center - c.front * 0.3f, net::kInputInteract);
	ASSERT_EQ(host.Player(1)->nook, int(locker));
	sync();
	CHECK_EQ(client.Player(1)->nook, int(locker));
	CHECK(client.Player(1)->hidden);
}

TEST(Furniture, BuildingsOfferCartonsAndOnlyChosenBlockedDoors) {
	int blocked = 0, cartons = 0;
	for (int m = 1; m < int(MapId::Count); ++m)
		for (uint64_t seed = 1; seed <= 4; ++seed) {
			MissionSimulation sim;
			MissionSetup setup;
			setup.map = MapId(m);
			setup.seed = uint32_t(seed * 53);
			sim.Reset(setup, GameMode::Solo);
			const LevelData &level = sim.Level();
			cartons += int(std::ranges::count(level.props, PropKind::CardboardBox, &PropSpawn::kind));
			int here = 0;
			for (size_t d = 0; d < level.doors.size(); ++d) {
				const int prop = sim.DoorObstacle(d);
				if (prop < 0)
					continue;
				++here;
				CHECK(level.nav.Barred(level.doors[d].id));
				// On rejoint l'autre côté par ailleurs, pour venir dégager le meuble.
				const PropSpawn &p = level.props[size_t(prop)];
				CHECK(level.nav.PathLength(level.extractionCenter, level.nav.Nearest(p.position, 2.f)) >= 0.f);
			}
			CHECK(here <= 2);
			blocked += here;
		}
	CHECK_GT(blocked, 6);
	CHECK_GT(cartons, 28 * 3);
}

TEST(Hideouts, ACreatureThatSawYouEnterOpensTheDoor) {
	MissionSimulation sim;
	Start(sim, Hall({Piece(PropKind::Wardrobe, {0.f, 0.f, -6.f})}));
	CHECK(sim.SetContainerOpen(0, true));
	Run(sim, 5.f); // le vacarme du camion qui arrive retombe
	const FVector3 door = sim.Container(0)->center;
	sim.Teleport(1, {door.x, 0.02f, door.z + 0.9f});
	sim.SetPlayerInput(1, Look(Eye(sim, 1), {door.x, 1.f, -6.f}, 0.f, net::kInputLamp));
	(void)sim.SpawnMonster(Species::Watcher, {door.x, 0.f, 1.5f});
	sim.EmitNoise(audio::NoiseSourceKind::Impact, {door.x, 0.5f, -4.5f}, 80.f, 0.3f, 1);
	ASSERT_TRUE(Until(sim, 8.f, [&] { return sim.Monsters().front().state == AIState::Chase; }));
	CHECK_GT(sim.Monsters().front().feet.z, door.z + 2.f); // encore loin
	Tap(sim, FVector3{door.x, 1.f, -6.f}, net::kInputInteract);
	ASSERT_EQ(sim.Player(1)->nook, 0);
	(void)sim.TakeEvents();
	CHECK(Until(sim, 12.f, [&] { return sim.Player(1)->health < 100.f; }));
	const auto events = sim.TakeEvents();
	CHECK(std::ranges::any_of(events, [](const SimEvent &e) { return e.type == T::ContainerOpen && e.player == 0; })); // elle a arraché la porte
}
