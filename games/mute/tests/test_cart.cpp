// Charges : chariot et sa limite, objets portés à plusieurs, robots rapatriés au camion.
#include <cpp-maker/test.hpp>

#include <net/snapshot.hpp>

#include "support.hpp"

using namespace mute;
using namespace mute::test;
using T = SimEvent::Type;

namespace {

constexpr uint16_t kHeavy = 3, kSecondHeavy = 4;

/// Petit niveau avec deux coffres de 70 kg en plus du vase (1) et du cristal (2).
void StartHeavy(MissionSimulation &sim, int players, Rules rules = RulesOf(Difficulty::Standard), GameMode mode = GameMode::Solo) {
	LevelData level = BuiltinFacilityLevel();
	const FVector3 half = ItemDef(ItemKind::Safe).half;
	level.loots.push_back({kHeavy, ItemKind::Safe, {0.f, half.y + 0.012f, -2.4f}, half, 0.f, 1});
	level.loots.push_back({kSecondHeavy, ItemKind::Safe, {-3.6f, half.y + 0.012f, 1.6f}, half, 0.f, 0});
	level.loots[0].center.x = -4.3f; // le vase dans un coin
	level.loots[0].center.z = -3.4f;
	level.props.clear();
	MissionSetup setup;
	setup.difficulty = Difficulty::Custom;
	setup.custom.rules = rules;
	sim.Reset(std::move(level), setup, mode);
	sim.SetDirector(false);
	for (int i = 1; i <= players; ++i)
		(void)sim.AddPlayer(uint16_t(i), "robot-" + std::to_string(i));
	sim.BeginMission();
	Run(sim, 0.6f);
	(void)sim.TakeEvents();
}

/// Appui bref en regardant `at`.
void Tap(MissionSimulation &sim, uint16_t player, const FVector3 &at, uint16_t flag = net::kInputInteract) {
	sim.SetPlayerInput(player, Look(Eye(sim, player), at));
	sim.Step(kSimDt);
	sim.SetPlayerInput(player, Look(Eye(sim, player), at, 0.f, flag));
	Run(sim, 0.1f);
	sim.SetPlayerInput(player, Look(Eye(sim, player), at));
	sim.Step(kSimDt);
}

/// Met le robot à la poignée du chariot, qui avance vers −z.
void Behind(MissionSimulation &sim, uint16_t player, const FVector3 &cart) {
	sim.MoveCart(cart, 0.f);
	sim.Teleport(player, cart + FVector3{0.f, 0.f, 1.2f});
	Run(sim, 0.3f);
}

FVector3 Handle(const MissionSimulation &sim) { return sim.Cart().feet + FVector3{0.f, 0.95f, 0.78f}; }

} // namespace

TEST(Cart, IsPushedLoadedAndUnloadedAtTheTruck) {
	MissionSimulation sim;
	StartHeavy(sim, 1);
	Behind(sim, 1, {1.4f, 0.f, -3.2f});
	ASSERT_TRUE(sim.LoadCart(1));
	ASSERT_TRUE(sim.LoadCart(2));
	CartView cart = sim.Cart();
	CHECK_EQ(cart.count, 2);
	CHECK_NEAR(cart.weight, 5.5f, 0.01f);
	CHECK_EQ(cart.value, 450u + 1200u);
	CHECK_NEAR(cart.limit, 150.f, 0.01f);
	CHECK(!cart.full);
	Tap(sim, 1, Handle(sim));
	ASSERT_TRUE(sim.Player(1)->pushing);
	CHECK(sim.Hud(1).pushing);
	// Demi-tour, passage d'un mètre quatre-vingts, puis la plateforme du camion : le bouton y vide le chariot.
	const auto toward = [&](const FVector3 &goal, float seconds) {
		return Until(sim, seconds, [&] {
			sim.SetPlayerInput(1, Look(Eye(sim, 1), goal, 1.f, net::kInputCrouch)); // en douceur : la charge n'est pas arrimée
			return sim.Player(1)->feet.Distance(goal) < 0.4f;
		});
	};
	CHECK(toward({0.f, 0.f, -1.f}, 9.f));
	CHECK(toward({0.f, 0.f, 2.4f}, 9.f));
	sim.SetPlayerInput(1, Look(Eye(sim, 1), {0.f, 1.f, 6.f}));
	CHECK(Until(sim, 4.f, [&] { return sim.Platform().count == 2; }));
	Run(sim, 1.f);
	CHECK_EQ(sim.Mission().extractedItems, 0u);
	CHECK(sim.StartPlatform(1));
	CHECK(Until(sim, 4.f, [&] { return sim.Mission().extractedItems == 2; }));
	CHECK_EQ(sim.Cart().count, 0);
	CHECK_EQ(sim.Mission().collected, 450u + 1200u); // rien n'a souffert du trajet
	Tap(sim, 1, {0.f, 1.f, 6.f});
	CHECK(!sim.Player(1)->pushing);
}

TEST(Cart, RefusesWhatExceedsItsLimit) {
	Rules rules = RulesOf(Difficulty::Standard);
	rules[Rule::CartLoad] = 70.f;
	MissionSimulation sim;
	StartHeavy(sim, 2, rules);
	Behind(sim, 1, {0.f, 0.f, 1.2f});
	ASSERT_TRUE(sim.LoadCart(kHeavy));
	CHECK(sim.Cart().full); // la limite est atteinte : l'écran passe au rouge
	(void)sim.TakeEvents();
	CHECK(!sim.LoadCart(1));
	CHECK_EQ(sim.Cart().count, 1);
	CHECK_EQ(int(sim.Item(1)->state), int(net::kItemWorld));
	CHECK_EQ(Count(sim.TakeEvents(), T::CartFull), 1);
}

TEST(Cart, TakesTheItemInHandAndGivesItBack) {
	MissionSimulation sim;
	StartHeavy(sim, 1);
	Behind(sim, 1, {2.6f, 0.f, -2.2f});
	sim.Teleport(1, {3.f, 0.f, -0.9f});
	sim.MoveCart({1.6f, 0.f, -2.f}, 0.f);
	Run(sim, 0.2f);
	Tap(sim, 1, sim.Item(2)->center);
	ASSERT_EQ(sim.Player(1)->heldItem, uint16_t(2));
	sim.Teleport(1, {1.6f, 0.f, -0.7f});
	sim.SetPlayerInput(1, Look(Eye(sim, 1), sim.Cart().feet + FVector3{0.f, 0.6f, 0.f}));
	Run(sim, 0.5f);
	ASSERT_EQ(sim.Player(1)->heldItem, uint16_t(2));
	CHECK(sim.AimOf(1).kind == Aim::Kind::Cart);
	Tap(sim, 1, sim.Cart().feet + FVector3{0.f, 0.6f, 0.f});
	CHECK_EQ(sim.Player(1)->heldItem, uint16_t(0));
	ASSERT_EQ(sim.Cart().count, 1);
	// Repris par le côté, sans que la poignée ne gêne.
	sim.Teleport(1, {0.5f, 0.f, -2.2f});
	Run(sim, 0.2f);
	Tap(sim, 1, sim.Item(2)->center);
	CHECK_EQ(sim.Player(1)->heldItem, uint16_t(2));
	CHECK_EQ(sim.Cart().count, 0);
}

TEST(Cart, RollsWithoutNoise) {
	const auto loudest = [](bool pushing) {
		MissionSimulation sim;
		StartHeavy(sim, 1);
		sim.MoveCart(pushing ? FVector3{-1.f, 0.f, -1.2f} : FVector3{3.5f, 0.f, 2.f}, -kPi * 0.5f);
		sim.Teleport(1, {-2.2f, 0.f, -1.2f});
		Run(sim, 0.2f);
		if (pushing)
			Tap(sim, 1, sim.Cart().feet + FVector3{-0.78f, 0.95f, 0.f});
		CHECK_EQ(sim.Player(1)->pushing, pushing);
		(void)sim.TakeEvents();
		const float from = sim.Cart().feet.x;
		sim.SetPlayerInput(1, Look(Eye(sim, 1), {4.f, 1.6f, -1.2f}, 0.6f));
		Run(sim, 1.2f);
		if (pushing)
			CHECK_GT(sim.Cart().feet.x, from + 0.8f);
		float db = 0.f;
		for (const SimEvent &e : sim.TakeEvents())
			if (e.type != T::Footstep)
				db = std::max(db, e.intensity);
		return db;
	};
	CHECK_EQ(loudest(true), 0.f); // on n'entend que les pas du robot
}

TEST(Cart, TwoRobotsRideAndWeigh) {
	MissionSimulation sim;
	StartHeavy(sim, 4);
	sim.MoveCart({-2.4f, 0.f, -1.3f}, -kPi * 0.5f);
	sim.Teleport(1, {-3.6f, 0.f, -1.3f});
	sim.Teleport(2, {-2.4f, 0.f, -2.5f});
	sim.Teleport(3, {3.f, 0.f, -1.f});
	Run(sim, 0.2f);
	const auto bed = [&] { return sim.Cart().feet + FVector3{0.f, 0.45f, 0.f}; };
	Tap(sim, 2, bed());
	ASSERT_EQ(int(sim.Player(2)->seat), 1);
	CHECK(sim.Hud(2).riding);
	CHECK_NEAR(sim.Cart().weight, 40.f, 0.01f);
	// Un robot hors service s'y installe aussi, porté par un autre.
	sim.Strike(3, 500.f);
	Run(sim, 0.2f);
	sim.Teleport(4, sim.Player(3)->feet + FVector3{-1.1f, 0.f, 0.f});
	Run(sim, 0.2f);
	Tap(sim, 4, sim.Player(3)->feet + FVector3{0.f, 0.3f, 0.f});
	ASSERT_EQ(sim.Player(4)->carriedMate, uint16_t(3));
	sim.Teleport(4, {-1.6f, 0.f, -2.5f});
	Run(sim, 0.2f);
	Tap(sim, 4, bed());
	ASSERT_EQ(int(sim.Player(3)->seat), 2);
	CHECK(sim.Player(3)->downed);
	CHECK_EQ(sim.Player(4)->carriedMate, uint16_t(0));
	CHECK_NEAR(sim.Cart().weight, 80.f, 0.01f);
	CHECK_EQ(sim.Cart().riders, 2);
	CHECK_EQ(sim.Cart().count, 0);
	// Plus de place pour un troisième.
	(void)sim.TakeEvents();
	Tap(sim, 4, sim.Cart().feet + FVector3{0.55f, 0.2f, 0.f}); // à l'avant, loin du robot couché
	CHECK_EQ(int(sim.Player(4)->seat), 0);
	CHECK_EQ(Count(sim.TakeEvents(), T::CartFull), 1);
	// Poussé, il les emmène.
	sim.Teleport(4, {3.f, 0.f, 3.f});
	Run(sim, 0.2f);
	Tap(sim, 1, sim.Cart().feet + FVector3{-0.78f, 0.95f, 0.f});
	ASSERT_TRUE(sim.Player(1)->pushing);
	sim.SetPlayerInput(1, Look(Eye(sim, 1), {4.f, 1.6f, -1.3f}, 1.f));
	Run(sim, 2.f);
	CHECK(sim.Player(2)->feet.Distance(sim.Cart().feet) < 0.7f);
	CHECK(sim.Player(3)->feet.Distance(sim.Cart().feet) < 0.7f);
	Tap(sim, 2, {0.f, 1.f, 0.f});
	CHECK_EQ(int(sim.Player(2)->seat), 0);
	CHECK(sim.Player(2)->feet.Distance(sim.Cart().feet) > 0.5f);
	CHECK_NEAR(sim.Cart().weight, 40.f, 0.01f);
	// Au camion, le robot hors service repart sans qu'on le sorte du bac.
	sim.MoveCart(sim.Level().extractionCenter, 0.f);
	CHECK(Until(sim, 6.f, [&] { return !sim.Player(3)->downed; }));
	CHECK_EQ(int(sim.Player(3)->seat), 1);
}

TEST(Cart, ARobotTooManyExceedsTheLimit) {
	Rules rules = RulesOf(Difficulty::Standard);
	rules[Rule::CartLoad] = 100.f;
	MissionSimulation sim;
	StartHeavy(sim, 2, rules);
	Behind(sim, 1, {2.4f, 0.f, -2.f});
	ASSERT_TRUE(sim.LoadCart(kHeavy));
	sim.Teleport(2, {1.2f, 0.f, -2.f});
	Run(sim, 0.2f);
	(void)sim.TakeEvents();
	const FVector3 cart = sim.Cart().feet;
	Tap(sim, 2, cart + FVector3{0.f, 0.2f, -0.5f});
	CHECK_EQ(int(sim.Player(2)->seat), 0);
	const auto events = sim.TakeEvents();
	const auto full = std::find_if(events.begin(), events.end(), [](const SimEvent &e) { return e.type == T::CartFull; });
	ASSERT_TRUE(full != events.end());
	CHECK_EQ(int(full->detail), 1); // 70 + 40 > 100
	CHECK(sim.Cart().full);
}

TEST(Loads, AHeavyItemTakesTwoRobots) {
	MissionSimulation sim;
	StartHeavy(sim, 2);
	const FVector3 at = sim.Item(kHeavy)->center;
	sim.Teleport(1, at + FVector3{-1.1f, -at.y, 0.f});
	sim.Teleport(2, at + FVector3{1.1f, -at.y, 0.f});
	Run(sim, 0.2f);
	Tap(sim, 1, at);
	CHECK(sim.Item(kHeavy)->state == net::kItemWorld); // seul, il ne le soulève pas
	const HudState alone = sim.Hud(1);
	CHECK_EQ(alone.heldNeeds, 2);
	CHECK_EQ(alone.heldHands, 1);
	Tap(sim, 2, at);
	CHECK(sim.Item(kHeavy)->state == net::kItemHeld);
	CHECK_EQ(sim.Hud(1).heldHands, 2);
	sim.SetPlayerInput(1, Look(Eye(sim, 1), Eye(sim, 2)));
	sim.SetPlayerInput(2, Look(Eye(sim, 2), Eye(sim, 1)));
	Run(sim, 0.8f);
	CHECK(sim.Item(kHeavy)->center.y > at.y + 0.15f);
	// Ensemble vers le sud, chacun de son côté.
	for (int i = 0; i < 60; ++i) {
		for (const uint16_t id : {uint16_t(1), uint16_t(2)}) {
			PlayerSimInput in = Look(Eye(sim, id), Eye(sim, uint16_t(3 - id)));
			in.moveRight = id == 1 ? 0.5f : -0.5f;
			sim.SetPlayerInput(id, in);
		}
		sim.Step(kSimDt);
	}
	CHECK(sim.Item(kHeavy)->state == net::kItemHeld);
	CHECK(sim.Item(kHeavy)->center.z > at.z + 0.3f);
	Tap(sim, 2, sim.Item(kHeavy)->center); // l'un lâche : l'autre ne suffit plus
	CHECK(sim.Item(kHeavy)->state == net::kItemWorld);
}

TEST(Loads, ASoloRobotFindsNothingTooHeavy) {
	MissionSimulation sim;
	StartHeavy(sim, 1);
	for (const ItemView &i : sim.Items())
		CHECK(ItemDef(i.kind).massKg <= 40.f);
	bool heavy = false;
	for (const MapId map : {MapId::Offices, MapId::Museum, MapId::Research, MapId::WaterWorks})
		for (uint32_t seed = 1; seed <= 4; ++seed)
			for (const int players : {1, 2}) {
				MissionSetup setup;
				setup.map = map;
				setup.seed = seed;
				MissionSimulation place;
				place.Reset(setup, GameMode::Solo);
				for (int p = 1; p <= players; ++p)
					(void)place.AddPlayer(uint16_t(p), "robot");
				place.BeginMission();
				for (const ItemView &i : place.Items()) {
					CHECK(ItemDef(i.kind).massKg <= 40.f * float(players));
					heavy = heavy || ItemDef(i.kind).massKg > 40.f;
				}
			}
	CHECK(heavy); // en escouade, il en reste
}

TEST(Loads, ADeadRobotIsCarriedToTheTruckAndRepaired) {
	MissionSimulation sim;
	StartHeavy(sim, 2);
	sim.Teleport(1, {-2.f, 0.f, -1.2f});
	sim.Teleport(2, {-3.2f, 0.f, -1.2f});
	Run(sim, 0.2f);
	sim.Strike(2, 500.f);
	ASSERT_TRUE(sim.Player(2)->downed);
	Run(sim, 0.3f);
	Tap(sim, 1, sim.Player(2)->feet + FVector3{0.f, 0.3f, 0.f});
	ASSERT_EQ(sim.Player(1)->carriedMate, uint16_t(2));
	CHECK_EQ(sim.Player(2)->carriedBy, uint16_t(1));
	CHECK(sim.Hud(2).carried);
	CHECK(sim.Player(2)->downed);
	const auto walk = [&](const FVector3 &goal) {
		return Until(sim, 8.f, [&] {
			sim.SetPlayerInput(1, Look(Eye(sim, 1), goal, 1.f));
			return sim.Player(1)->feet.Distance(goal) < 0.3f;
		});
	};
	CHECK(walk({0.f, 0.f, -1.f}));
	CHECK(walk({0.f, 0.f, 2.2f}));
	sim.SetPlayerInput(1, Look(Eye(sim, 1), {0.f, 1.f, 6.f}));
	Run(sim, 1.f);
	CHECK(sim.Hud(1).repair > 0.f);
	ASSERT_TRUE(Until(sim, 6.f, [&] { return !sim.Player(2)->downed; }));
	CHECK_EQ(sim.Player(2)->health, 100.f);
	CHECK_EQ(sim.Player(1)->carriedMate, uint16_t(0));
}

TEST(Loads, ClientsSeeTheSameLoads) {
	MissionSimulation host, client;
	StartHeavy(host, 3, RulesOf(Difficulty::Standard), GameMode::Host);
	StartHeavy(client, 3, RulesOf(Difficulty::Standard), GameMode::Client);
	Behind(host, 1, {0.f, 0.f, -2.f});
	ASSERT_TRUE(host.LoadCart(1));
	Tap(host, 1, Handle(host));
	ASSERT_TRUE(host.Player(1)->pushing);
	host.Teleport(3, {3.f, 0.f, 2.f});
	host.Teleport(2, {4.f, 0.f, 2.f});
	Run(host, 0.2f);
	host.Strike(3, 500.f);
	Run(host, 0.2f);
	Tap(host, 2, host.Player(3)->feet + FVector3{0.f, 0.3f, 0.f});
	ASSERT_EQ(host.Player(2)->carriedMate, uint16_t(3));
	for (uint32_t i = 1; i <= 10; ++i) {
		client.ApplySnapshot(host.MakeSnapshot(i, i * 50), 2);
		client.ApplyMission(host.Mission());
		Run(client, 0.05f);
	}
	const CartView a = host.Cart(), b = client.Cart();
	CHECK_EQ(b.count, 1);
	CHECK_EQ(b.value, a.value);
	CHECK_NEAR(b.weight, a.weight, 0.01f);
	CHECK(b.feet.Distance(a.feet) < 0.1f);
	CHECK_NEAR(b.yaw, a.yaw, 0.05f);
	CHECK_EQ(b.pusher, uint16_t(1));
	CHECK(client.Player(1)->pushing);
	CHECK_EQ(client.Player(2)->carriedMate, uint16_t(3));
	CHECK_EQ(client.Player(3)->carriedBy, uint16_t(2));
	CHECK_EQ(int(client.Item(1)->state), int(net::kItemStored));
}
