// Mission : objets fragiles, portes, gravats, extraction, secours, instantanés réseau et robots.
#include <cpp-maker/test.hpp>

#include <net/snapshot.hpp>

#include "mute/core/bot.hpp"
#include "support.hpp"

using namespace mute;
using namespace mute::test;
using T = SimEvent::Type;

namespace {

uint16_t ItemOf(const MissionSimulation &sim, ItemKind kind) {
	for (const ItemView &i : sim.Items())
		if (i.kind == kind)
			return i.id;
	return 0;
}

/// Place le robot face à l'objet, à un mètre au sud, et le prend par la commande d'interaction.
bool PickUp(MissionSimulation &sim, uint16_t player, uint16_t item) {
	const FVector3 at = sim.Item(item)->center;
	sim.Teleport(player, {at.x, 0.f, at.z + 1.1f});
	sim.SetPlayerInput(player, Look(Eye(sim, player), at));
	sim.Step(kSimDt);
	sim.SetPlayerInput(player, Look(Eye(sim, player), at, 0.f, net::kInputInteract));
	Run(sim, 0.1f);
	sim.SetPlayerInput(player, Look(Eye(sim, player), at));
	Run(sim, 0.4f);
	return sim.Player(player)->heldItem == item;
}

void Tap(MissionSimulation &sim, uint16_t player, PlayerSimInput in, uint16_t flag) {
	in.flags = uint16_t(in.flags | flag);
	sim.SetPlayerInput(player, in);
	Run(sim, 0.1f);
	in.flags = uint16_t(in.flags & ~flag);
	sim.SetPlayerInput(player, in);
	sim.Step(kSimDt);
}

} // namespace

TEST(World, CarryPlaceGentlyAndExtract) {
	MissionSimulation sim;
	StartSmall(sim, Difficulty::Standard, 1, 200);
	const uint16_t vase = ItemOf(sim, ItemKind::Vase);
	ASSERT_TRUE(vase != 0);
	ASSERT_TRUE(PickUp(sim, 1, vase));
	// Demi-tour avec l'objet : il suit sans se coincer contre son porteur.
	sim.SetPlayerInput(1, Look(Eye(sim, 1), sim.Level().extractionCenter + FVector3{0.f, 0.9f, 2.f}));
	Run(sim, 1.f);
	CHECK_EQ(sim.Player(1)->heldItem, vase);
	sim.Teleport(1, sim.Level().extractionCenter - FVector3{0.f, 0.f, 0.8f});
	Run(sim, 0.8f);
	ASSERT_EQ(sim.Player(1)->heldItem, vase);
	const float before = sim.Item(vase)->integrity;
	Tap(sim, 1, Look(Eye(sim, 1), sim.Level().extractionCenter), net::kInputInteract);
	CHECK_EQ(sim.Player(1)->heldItem, uint16_t(0));
	// Posé sur la plateforme, il attend qu'on presse le bouton.
	Run(sim, 1.5f);
	CHECK_EQ(sim.Mission().collected, 0u);
	CHECK_EQ(sim.Platform().count, 1);
	ASSERT_TRUE(sim.StartPlatform(1));
	ASSERT_TRUE(Until(sim, 4.f, [&] { return sim.Mission().collected > 0; }));
	CHECK(sim.Item(vase)->state == net::kItemExtracted);
	CHECK(sim.Item(vase)->integrity >= before - 1.f); // posé, pas jeté
	CHECK(sim.Mission().phase == net::kPhaseExtraction);
	// Tout le monde au camion : départ.
	ASSERT_TRUE(Until(sim, 10.f, [&] { return sim.MissionEnded(); }));
	const net::MissionResult r = sim.Result();
	CHECK_EQ(int(r.success), 1);
	CHECK_EQ(r.players.size(), size_t(1));
	CHECK_EQ(r.players[0].items, uint16_t(1));
	const auto events = sim.TakeEvents();
	CHECK_EQ(Count(events, T::Extract), 1);
	CHECK_EQ(Count(events, T::QuotaReached), 1);
	CHECK_EQ(Count(events, T::MissionEnd), 1);
}

TEST(World, ThrownVaseBreaksLoudly) {
	MissionSimulation sim;
	StartSmall(sim);
	const uint16_t vase = ItemOf(sim, ItemKind::Vase);
	ASSERT_TRUE(PickUp(sim, 1, vase));
	bool cracked = false;
	for (int i = 0; i < 6 && sim.Item(vase)->state != net::kItemBroken; ++i) {
		sim.SetPlayerInput(1, Look(Eye(sim, 1), {0.f, 1.4f, -6.f}));
		Run(sim, 0.4f);
		if (sim.Player(1)->heldItem == 0 && !PickUp(sim, 1, vase))
			break;
		Tap(sim, 1, Look(Eye(sim, 1), {sim.Player(1)->feet.x, 1.6f, -8.f}), net::kInputDrop);
		Run(sim, 1.5f);
		cracked = cracked || sim.Item(vase)->integrity < 100.f;
	}
	CHECK(cracked);
	const auto events = sim.TakeEvents();
	CHECK(Count(events, T::Impact) >= 1);
	float loudest = 0.f;
	for (const SimEvent &e : events)
		if (e.type == T::Impact || e.type == T::Break)
			loudest = std::max(loudest, e.intensity);
	CHECK(loudest > kAlarmThresholdDb);
}

TEST(World, CrouchingIsQuieterThanRunning) {
	const auto loudest = [](uint16_t flags) {
		MissionSimulation sim;
		StartSmall(sim);
		sim.Teleport(1, {4.f, 0.f, 3.4f});
		PlayerSimInput in = Look({4.f, 0.f, 3.4f}, {-4.f, 0.f, 3.4f}, 1.f, flags);
		sim.SetPlayerInput(1, in);
		Run(sim, 1.2f);
		float db = 0.f;
		for (const SimEvent &e : sim.TakeEvents())
			if (e.type == T::Footstep)
				db = std::max(db, e.intensity);
		return db;
	};
	const float crouched = loudest(net::kInputCrouch), walking = loudest(0), running = loudest(net::kInputSprint);
	CHECK(crouched > 0.f && crouched + 10.f < walking && walking + 8.f < running);
}

TEST(World, DoorsOpenCreakAndMuffleSound) {
	LevelData level = BuiltinFacilityLevel();
	Door door;
	door.id = 1;
	door.width = 2.f;
	door.center = {0.f, 0.f, 0.f};
	door.swing = -1;
	level.doors.push_back(door);
	BlockNavigation(level);
	MissionSimulation sim;
	sim.Reset(std::move(level), {}, GameMode::Solo);
	sim.SetDirector(false);
	(void)sim.AddPlayer(1, "robot");
	sim.BeginMission();
	sim.Teleport(1, {0.f, 0.f, 1.2f});
	Run(sim, 0.6f);
	// Fermée, elle arrête le robot et étouffe un bruit fait derrière.
	sim.SetPlayerInput(1, Look({}, {0.f, 0.f, -1.f}, 1.f));
	Run(sim, 1.f);
	CHECK(sim.Player(1)->feet.z > 0.1f);
	sim.EmitNoise(audio::NoiseSourceKind::Impact, {0.f, 1.f, -2.f}, 80.f, 2.f);
	Run(sim, 0.1f);
	const float muffled = sim.NoiseAt({0.f, 1.5f, 2.f});
	(void)sim.TakeEvents();
	CHECK(sim.AimOf(1).kind == Aim::Kind::Door);
	Tap(sim, 1, Look({}, {0.f, 0.f, -1.f}), net::kInputInteract);
	Run(sim, 1.6f);
	CHECK(sim.Doors()[0].open > 0.95f);
	CHECK(Count(sim.TakeEvents(), T::DoorOpen) == 1);
	sim.EmitNoise(audio::NoiseSourceKind::Impact, {0.f, 1.f, -2.f}, 80.f, 2.f);
	Run(sim, 0.1f);
	CHECK(sim.NoiseAt({0.f, 1.5f, 2.f}) > muffled + 6.f);
	sim.SetPlayerInput(1, Look({}, {0.f, 0.f, -1.f}, 1.f));
	Run(sim, 1.2f);
	CHECK(sim.Player(1)->feet.z < -1.f);
}

TEST(World, RubbleIsDugOutByHand) {
	LevelData level = BuiltinFacilityLevel();
	level.rubble.push_back({1, {0.f, 0.f, 0.f}, 2.f, 2.1f, true});
	BlockNavigation(level);
	CHECK(level.nav.PathLength({0.f, 0.f, 3.f}, {0.f, 0.f, -3.f}) < 0.f);
	MissionSimulation sim;
	sim.Reset(std::move(level), {}, GameMode::Solo);
	sim.SetDirector(false);
	(void)sim.AddPlayer(1, "robot");
	sim.BeginMission();
	sim.Teleport(1, {0.f, 0.f, 1.4f});
	Run(sim, 0.3f);
	CHECK(sim.AimOf(1).kind == Aim::Kind::Rubble);
	sim.SetPlayerInput(1, Look(Eye(sim, 1), {0.f, 1.f, 0.f}, 0.f, net::kInputInteract));
	ASSERT_TRUE(Until(sim, 20.f, [&] { return sim.RubbleHeaps()[0].cleared >= 1.f; }));
	const auto events = sim.TakeEvents();
	CHECK(Count(events, T::RubbleHit) >= 3); // chaque bloc s'entend
	CHECK_EQ(Count(events, T::RubbleCleared), 1);
	CHECK(sim.Level().nav.PathLength({0.f, 0.f, 3.f}, {0.f, 0.f, -3.f}) > 0.f);
}

TEST(World, SquadMatesReviveAndSoloRebootsOnce) {
	MissionSimulation sim;
	StartSmall(sim, Difficulty::Hard, 2);
	sim.Teleport(1, {-3.f, 0.f, -3.4f});
	sim.Teleport(2, {-1.8f, 0.f, -3.4f});
	(void)sim.SpawnMonster(Species::Watcher, {-4.2f, 0.f, -3.4f});
	ASSERT_TRUE(Until(sim, 30.f, [&] { return sim.Player(1)->downed || sim.Player(2)->downed; }));
	const uint16_t down = sim.Player(1)->downed ? 1 : 2, up = uint16_t(3 - down);
	sim.Teleport(up, sim.Player(down)->feet + FVector3{0.f, 0.f, 1.2f});
	const bool revived = Until(sim, 6.f, [&] {
		sim.SetPlayerInput(up, Look(Eye(sim, up), sim.Player(down)->feet + FVector3{0.f, 0.3f, 0.f}, 0.f, net::kInputInteract));
		return !sim.Player(down)->downed;
	});
	CHECK(revived);

	MissionSimulation solo;
	StartSmall(solo, Difficulty::Hard);
	CHECK_EQ(solo.Hud(1).spares, 1);
	solo.Teleport(1, {-3.f, 0.f, -3.4f});
	(void)solo.SpawnMonster(Species::Watcher, {-4.2f, 0.f, -3.4f});
	ASSERT_TRUE(Until(solo, 30.f, [&] { return solo.Player(1)->downed; }));
	CHECK(!solo.MissionEnded());
	CHECK(solo.Hud(1).reboot > 0.f);
	ASSERT_TRUE(Until(solo, 9.f, [&] { return !solo.Player(1)->downed; }));
	CHECK_EQ(solo.Hud(1).spares, 0);
	(void)solo.SpawnMonster(Species::Watcher, {-4.2f, 0.f, -3.4f});
	ASSERT_TRUE(Until(solo, 30.f, [&] { return solo.MissionEnded(); })); // la seconde chute est la bonne
	CHECK_EQ(int(solo.Result().success), 0);
}

TEST(World, SnapshotRebuildsTheSameWorldOnAClient) {
	MissionSetup setup;
	setup.map = MapId::Museum;
	setup.seed = 12;
	MissionSimulation host;
	host.Reset(setup, GameMode::Host);
	host.SetDirector(false);
	(void)host.AddPlayer(1, "hote");
	(void)host.AddPlayer(2, "client");
	host.BeginMission();
	(void)host.SpawnMonster(Species::Howler, host.Level().enemySpawns[0]);
	Run(host, 1.f);
	PlayerSimInput lamp;
	lamp.flags = net::kInputLamp;
	host.SetPlayerInput(1, lamp);
	Run(host, 0.1f);

	const auto bytes = net::EncodeSnapshot(host.MakeSnapshot(1, 1000));
	const auto snapshot = net::DecodeSnapshot(bytes);
	ASSERT_TRUE(bool(snapshot));
	MissionSimulation client;
	client.Reset(MissionSetup{}, GameMode::Client);
	client.ApplySnapshot(snapshot.Value(), 2);
	CHECK(client.Setup().map == MapId::Museum);
	CHECK_EQ(client.Level().statics.size(), host.Level().statics.size());
	CHECK_EQ(client.Players().size(), size_t(2));
	CHECK_EQ(client.Items().size(), host.Items().size());
	ASSERT_EQ(client.Monsters().size(), size_t(1));
	CHECK(client.Monsters()[0].species == Species::Howler);
	CHECK(client.Monsters()[0].feet.Distance(host.Monsters()[0].feet) < 0.05f);
	CHECK_EQ(client.Mission().quota, host.Mission().quota);
	// Un évènement répété par plusieurs instantanés ne se joue qu'une fois.
	const size_t once = client.TakeEvents().size();
	CHECK(once > 0);
	client.ApplySnapshot(snapshot.Value(), 2);
	CHECK(client.TakeEvents().empty());
	CHECK(client.Hud(2).valid);
}

TEST(Bots, PlayWholeMissionsAndDifficultyMatters) {
	int calm = 0, nightmare = 0, runs = 0;
	for (const MapId map : {MapId::PowerPlant, MapId::WaterWorks})
		for (uint32_t seed = 1; seed <= 2; ++seed, ++runs) {
			MissionSetup setup;
			setup.map = map;
			setup.seed = seed;
			setup.difficulty = Difficulty::Calm;
			const SimulationReport easy = SimulateMission(setup, 1);
			calm += easy.success;
			CHECK(easy.collected > 0);
			CHECK(easy.seconds > 30.f);
			setup.difficulty = Difficulty::Nightmare;
			nightmare += SimulateMission(setup, 1).success;
		}
	CHECK(calm >= runs - 1);
	CHECK(nightmare <= calm);
}
