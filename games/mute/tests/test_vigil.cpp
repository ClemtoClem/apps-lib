// Une créature ne monte pas la garde devant un robot qui ne donne plus signe de vie.
#include <cpp-maker/test.hpp>

#include <set>

#include "support.hpp"

using namespace mute;
using namespace mute::test;

namespace {

/// Robot replié dans une cachette, lampe éteinte ; une créature attirée à quelques mètres de lui.
struct Vigil {
	MissionSimulation sim;
	FVector3 spot{};
	bool ready = false;

	Vigil(MapId map, uint32_t seed, Species species, bool directed = false) {
		MissionSetup setup;
		setup.map = map;
		setup.seed = seed;
		sim.Reset(setup, GameMode::Solo);
		sim.SetDirector(directed);
		(void)sim.AddPlayer(1, "robot");
		sim.BeginMission();
		const LevelData &level = sim.Level();
		PlayerSimInput still;
		still.flags = net::kInputCrouch;
		sim.SetPlayerInput(1, still);
		Run(sim, 0.3f);
		float best = 0.f;
		for (const math::FAABB &b : level.hideSpots) { // la cachette la plus éloignée du camion
			const FVector3 at{(b.min.x + b.max.x) * 0.5f, b.min.y, (b.min.z + b.max.z) * 0.5f};
			if (const float d = at.Distance(level.extractionCenter); d > best && level.Hidden(at)) {
				best = d;
				spot = at;
			}
		}
		sim.Teleport(1, spot);
		Run(sim, 0.3f);
		for (int i = 0; i < 16 && !ready; ++i) {
			const float a = float(i) * kPi / 8.f;
			const FVector3 at = level.nav.Nearest(spot + FVector3{std::cos(a) * 5.f, 0.f, std::sin(a) * 5.f}, 1.f);
			if (const float path = level.nav.PathLength(at, level.nav.Nearest(spot, 2.f)); path > 3.f && path < 9.f) {
				(void)sim.SpawnMonster(species, at);
				ready = true;
			}
		}
		sim.EmitNoise(audio::NoiseSourceKind::Impact, spot + FVector3{0.f, 0.3f, 0.f}, 74.f, 0.4f);
	}
	[[nodiscard]] float Distance() const {
		float best = 1e9f;
		for (const MonsterView &m : sim.Monsters())
			if (std::abs(m.feet.y - spot.y) < 2.f)
				best = std::min(best, std::hypot(m.feet.x - spot.x, m.feet.z - spot.z));
		return best;
	}
};

} // namespace

TEST(Vigil, ACreatureLeavesARobotThatGivesNoSign) {
	for (const auto &[map, species] : {std::pair{MapId::Offices, Species::Listener}, std::pair{MapId::Museum, Species::Watcher}, std::pair{MapId::WaterWorks, Species::Howler}}) {
		Vigil v(map, 1, species);
		ASSERT_TRUE(v.ready);
		float stay = 0.f, longest = 0.f, farthest = 0.f;
		for (int i = 0; i < 90 * 10; ++i) {
			Run(v.sim, 0.1f);
			const float d = v.Distance();
			stay = d < 12.f ? stay + 0.1f : 0.f;
			longest = std::max(longest, stay);
			farthest = std::max(farthest, d);
		}
		CHECK_LT(longest, 45.f);
		CHECK_GT(farthest, 18.f);
		CHECK(v.sim.Player(1)->health > 0.f);
	}
}

TEST(Vigil, RoundsCoverTheBuilding) {
	for (const MapId map : {MapId::Offices, MapId::Museum}) {
		MissionSetup setup;
		setup.map = map;
		setup.seed = 3;
		MissionSimulation sim;
		sim.Reset(setup, GameMode::Solo);
		sim.SetDirector(false);
		(void)sim.AddPlayer(1, "robot"); // il reste au camion
		sim.BeginMission();
		(void)sim.SpawnMonster(Species::Listener, sim.Level().enemySpawns.front());
		std::set<int> seen;
		float still = 0.f, longest = 0.f;
		FVector3 before = sim.Monsters().front().feet;
		for (int i = 0; i < 360 * 5; ++i) {
			Run(sim, 0.2f);
			const FVector3 at = sim.Monsters().front().feet;
			still = at.Distance(before) < 0.05f ? still + 0.2f : 0.f;
			before = at;
			longest = std::max(longest, still);
			if (const int room = sim.Level().RoomAt(at + FVector3{0.f, 0.1f, 0.f}); room >= 0)
				seen.insert(room);
		}
		CHECK_GT(seen.size() * 5, sim.Level().rooms.size() * 2); // seule, en six minutes
		CHECK_LT(longest, 8.f);
	}
}

TEST(Vigil, TheTruckIsASafeZone) {
	MissionSimulation sim;
	StartSmall(sim, Difficulty::Nightmare);
	const LevelData &level = sim.Level();
	sim.Teleport(1, level.extractionCenter);
	(void)sim.SpawnMonster(Species::Watcher, {0.f, 0.f, 0.6f});
	for (int i = 0; i < 40 * 10; ++i) {
		// Il s'agite, lampe allumée : elle le voit, elle ne peut rien.
		sim.SetPlayerInput(1, Look(Eye(sim, 1), {0.f, 1.2f, -2.f}, 0.f, net::kInputLamp));
		sim.EmitNoise(audio::NoiseSourceKind::Impact, level.extractionCenter, 70.f, 0.1f);
		Run(sim, 0.1f);
		CHECK(!level.InExtraction(sim.Monsters().front().feet));
	}
	CHECK_EQ(sim.Player(1)->health, 100.f);
}

TEST(Vigil, TheNoiseOfARobotOutOfServiceStartsNoHunt) {
	const auto alerts = [](bool downed) {
		MissionSimulation sim;
		StartSmall(sim, Difficulty::Standard, 2); // la mission continue sans le premier
		sim.Teleport(2, sim.Level().extractionCenter);
		sim.Teleport(1, {3.f, 0.f, -3.f});
		if (downed)
			sim.Strike(1, 1000.f);
		(void)sim.SpawnMonster(Species::Listener, {-3.f, 0.f, -3.f});
		Run(sim, 0.2f);
		(void)sim.TakeEvents();
		int count = 0;
		for (int i = 0; i < 40; ++i) {
			sim.EmitNoise(audio::NoiseSourceKind::Impact, {3.f, 0.3f, -3.f}, 100.f, 0.1f, 1); // un objet qui lui appartenait
			Run(sim, 0.1f);
			count += Count(sim.TakeEvents(), SimEvent::Type::Alert);
		}
		return count;
	};
	CHECK_GT(alerts(false), 0);
	CHECK_EQ(alerts(true), 0); // elle vient voir, sans relancer sans cesse une chasse perdue d'avance
}
