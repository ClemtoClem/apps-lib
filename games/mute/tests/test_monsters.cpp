// Créatures : ce que chaque espèce perçoit, et comment le cerveau enchaîne ses états.
#include <cpp-maker/test.hpp>

#include "mute/core/ai.hpp"
#include "mute/core/director.hpp"
#include "mute/core/monsters.hpp"
#include "support.hpp"

using namespace mute;
using namespace mute::test;

namespace {

Intent Tick(MonsterBrain &brain, const Senses &in, float seconds) {
	Intent out;
	for (int i = 0; i < std::max(1, int(seconds * 60.f)); ++i) {
		const Intent now = brain.Update(1.f / 60.f, in);
		out.strike |= now.strike;
		out.screamed |= now.screamed;
		out.spotted |= now.spotted;
		out.speed = now.speed;
		out.goal = now.goal;
	}
	return out;
}

/// Créature au nord du passage, robot au sud : la prédateur regarde vers le robot.
struct Duel {
	MissionSimulation sim;
	uint16_t monster = 0;
	explicit Duel(Species species, const FVector3 &at = {0.f, 0.f, -3.2f}, const FVector3 &player = {0.f, 0.f, 3.f}) {
		StartSmall(sim);
		sim.Teleport(1, player);
		monster = sim.SpawnMonster(species, at);
	}
	[[nodiscard]] MonsterView Beast() const { return sim.Monsters().front(); }
	[[nodiscard]] bool Hunts() const {
		const AIState s = Beast().state;
		return s == AIState::Chase || s == AIState::Attack || s == AIState::Scream;
	}
};

} // namespace

TEST(Brain, HeardNoiseIsInvestigatedThenForgotten) {
	MonsterBrain brain(Species::Watcher);
	Senses in;
	in.heard = true;
	in.heardDb = 50.f;
	in.heardAt = {8.f, 0.f, -3.f};
	(void)Tick(brain, in, 0.f);
	CHECK(brain.State() == AIState::Patrol); // un bruit faible, une seule fois : elle dresse l'oreille
	(void)Tick(brain, in, 0.4f);
	CHECK(brain.State() == AIState::Investigate);
	CHECK(brain.Goal() == in.heardAt);
	in.heard = false;
	in.arrived = true;
	(void)Tick(brain, in, 0.1f);
	CHECK(brain.State() == AIState::Search);
	(void)Tick(brain, in, 20.f);
	CHECK(brain.State() == AIState::Patrol);
}

TEST(Brain, SeenPreyIsChasedStruckAndLost) {
	MonsterBrain brain(Species::Watcher);
	Senses in;
	in.seenPlayer = 3;
	in.seenAt = {2.f, 0.f, 0.f};
	in.visibility = 1.f;
	in.targetAlive = true;
	(void)Tick(brain, in, 0.3f);
	CHECK(!brain.Hunting()); // un aperçu ne suffit pas
	const Intent spotted = Tick(brain, in, 1.f);
	CHECK(spotted.spotted);
	CHECK(brain.State() == AIState::Chase);
	CHECK_EQ(brain.Target(), uint16_t(3));
	in.targetDistance = 1.f;
	in.targetAt = in.seenAt;
	CHECK(Tick(brain, in, 1.2f).strike);
	in.seenPlayer = 0;
	in.targetDistance = 1e9f;
	(void)Tick(brain, in, SpeciesDef(Species::Watcher).memory + 1.f);
	CHECK(!brain.Hunting());
}

TEST(Brain, HowlerScreamsBeforeChasingAndNotTwiceInARow) {
	MonsterBrain brain(Species::Howler);
	Senses in;
	in.seenPlayer = 1;
	in.visibility = 2.f;
	in.targetAlive = true;
	const Intent out = Tick(brain, in, 1.f);
	CHECK(out.screamed);
	CHECK(brain.State() == AIState::Scream);
	(void)Tick(brain, in, 3.f);
	CHECK(brain.State() == AIState::Chase);
	brain.Withdraw({5.f, 0.f, 5.f}, 0.5f);
	CHECK(!Tick(brain, in, 3.f).screamed);
	CHECK(brain.Hunting());
}

TEST(Brain, TooManyHuntersKeepOthersAtBay) {
	MonsterBrain brain(Species::Watcher);
	Senses in;
	in.seenPlayer = 1;
	in.visibility = 2.f;
	in.mayChase = false;
	(void)Tick(brain, in, 2.f);
	CHECK(!brain.Hunting());
}

TEST(Species, ListenerIsBlindButComesToNoise) {
	Duel duel(Species::Listener);
	duel.sim.SetPlayerInput(1, Look(Eye(duel.sim, 1), {0.f, 1.6f, -3.f}, 0.f, net::kInputLamp));
	Run(duel.sim, 3.f);
	CHECK(!duel.Hunts()); // ni la vue ni la lampe ne l'intéressent
	duel.sim.EmitNoise(audio::NoiseSourceKind::Impact, {3.f, 0.5f, -2.f}, 70.f, 0.4f);
	CHECK(Until(duel.sim, 1.f, [&] { return duel.Beast().state == AIState::Investigate; }));
}

TEST(Species, MothIsDrawnByALampAndShadeFleesIt) {
	Duel moth(Species::Moth, {0.f, 0.f, -3.2f}, {0.f, 0.f, 1.f}); // hors du camion, qui met à l'abri
	Run(moth.sim, 2.f);
	CHECK(moth.Beast().state == AIState::Patrol);
	const PlayerSimInput lit = Look(Eye(moth.sim, 1), {0.f, 1.2f, -3.f}, 0.f, net::kInputLamp);
	moth.sim.SetPlayerInput(1, lit);
	CHECK(Until(moth.sim, 5.f, [&] { return moth.Beast().state != AIState::Patrol; }));

	Duel shade(Species::Shade);
	shade.sim.SetPlayerInput(1, lit);
	CHECK(Until(shade.sim, 2.f, [&] { return shade.Beast().state == AIState::Retreat; }));
}

TEST(Species, WatcherSeesALampFromAfarAndACrouchedRobotLate) {
	const auto spotted = [](uint16_t flags) {
		Duel duel(Species::Watcher, {0.f, 0.f, -3.4f}, {0.f, 0.f, 0.5f});
		// Le robot ne bouge pas ; seule son apparence change.
		duel.sim.SetPlayerInput(1, Look(Eye(duel.sim, 1), {0.f, 1.f, 3.f}, 0.f, flags));
		for (int i = 0; i < 600; ++i) {
			if (duel.Hunts())
				return float(i) / 60.f;
			duel.sim.Step(kSimDt);
		}
		return 10.f;
	};
	CHECK(spotted(net::kInputLamp) <= spotted(net::kInputCrouch));
}

TEST(Species, HidingUnderADeskWorksUntilItSawYouEnter) {
	Duel duel(Species::Watcher, {-3.2f, 0.f, 3.5f}, {-3.2f, 0.f, 1.2f});
	MissionSimulation &sim = duel.sim;
	sim.SetPlayerInput(1, Look(Eye(sim, 1), {0.f, 0.5f, 1.2f}, 0.f, net::kInputCrouch));
	Run(sim, 0.5f);
	REQUIRE(sim.Player(1).has_value());
	CHECK(sim.Player(1)->crouching);
	CHECK(sim.Player(1)->hidden);
	// Une lampe allumée trahit la cachette.
	sim.SetPlayerInput(1, Look(Eye(sim, 1), {0.f, 0.5f, 1.2f}, 0.f, net::kInputCrouch | net::kInputLamp));
	Run(sim, 0.2f);
	CHECK(!sim.Player(1)->hidden);
	// Replié sous le bureau, on ne se relève pas à travers le plateau.
	sim.SetPlayerInput(1, {});
	Run(sim, 0.3f);
	CHECK(sim.Player(1)->crouching);
}

TEST(Species, TruckFloodlightsKeepCreaturesAway) {
	Duel duel(Species::Crawler, {0.f, 0.f, 0.5f}, {0.f, 0.f, 2.8f});
	(void)Until(duel.sim, 6.f, [&] { return duel.sim.Player(1)->health < 100.f; });
	CHECK_NEAR(duel.sim.Player(1)->health, 100.f, 0.01f);
	CHECK(duel.Beast().state == AIState::Retreat || duel.Beast().feet.z < 0.5f);
}

TEST(Director, KeepsPressureWithoutRelentlessHunts) {
	Director director;
	director.Reset(RulesOf(Difficulty::Standard));
	Director::Input in;
	in.players = 2;
	in.monsters = 2;
	int spawns = 0, visits = 0, leaves = 0;
	for (int i = 0; i < 60 * 300; ++i) { // cinq minutes sans rien : on vient voir
		in.elapsed = float(i) / 60.f;
		const Director::Orders o = director.Update(1.f / 60.f, in);
		spawns += o.spawn;
		visits += o.visit;
	}
	CHECK(spawns >= 2);
	CHECK(visits >= 4);
	in.pressure = 1.f; // chasse sans fin : un répit est imposé
	for (int i = 0; i < 60 * 40; ++i)
		leaves += director.Update(1.f / 60.f, in).leave;
	CHECK(leaves >= 1);
	director.Reset(RulesOf(Difficulty::Standard));
	in.pressure = 0.35f; // assise devant une cachette
	leaves = 0;
	for (int i = 0; i < 60 * 60; ++i)
		leaves += director.Update(1.f / 60.f, in).leave;
	CHECK(leaves >= 1);
	for (int d = 1; d < kPresets; ++d) {
		CHECK(QuotaFor(20000, RulesOf(Difficulty(d)), 4) > QuotaFor(20000, RulesOf(Difficulty(d - 1)), 4));
		CHECK(RulesOf(Difficulty(d))[Rule::Minutes] < RulesOf(Difficulty(d - 1))[Rule::Minutes]);
	}
	CHECK(QuotaFor(20000, RulesOf(Difficulty::Hard), 1) < QuotaFor(20000, RulesOf(Difficulty::Hard), 4));
}
