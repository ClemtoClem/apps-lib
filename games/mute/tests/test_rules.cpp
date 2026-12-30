// Règles d'une mission, modes de difficulté personnalisés, et calme de la première pièce.
#include <cpp-maker/test.hpp>

#include <filesystem>
#include <fstream>
#include <unistd.h>

#include "mute/app/mode_editor.hpp"
#include "mute/core/modes.hpp"
#include "mute/core/rules.hpp"
#include "support.hpp"

using namespace mute;
using namespace mute::test;

namespace {

/// Fichier de modes effacé en fin de test.
struct Scratch {
	std::filesystem::path folder = std::filesystem::temp_directory_path() / ("mute-modes-" + std::to_string(::getpid()));
	std::filesystem::path file = folder / "modes.json";
	Scratch() { std::filesystem::remove_all(folder); }
	~Scratch() { std::filesystem::remove_all(folder); }
};

CustomMode Odd() {
	CustomMode m{"Été à l'usine", RulesOf(Difficulty::Hard)};
	m.rules[Rule::Hearing] = 0.35f;
	m.rules[Rule::Grace] = 85.f;
	m.rules[Rule::Quota] = 0.57f;
	m.rules.robot[size_t(RobotTrait::Speed)] = 73.f;
	m.rules.monsters[size_t(Species::Shade)][size_t(MonsterTrait::Light)] = 91.f;
	m.rules.Snap();
	return m;
}

} // namespace

TEST(Rules, HarderModesHaveSharperCreatures) {
	for (int d = 1; d < kPresets; ++d) {
		const Rules &easy = RulesOf(Difficulty(d - 1)), &hard = RulesOf(Difficulty(d));
		CHECK(easy.StepDb(false, false) < hard.StepDb(false, false));
		CHECK(easy[Rule::Quiet] > hard[Rule::Quiet]);
		for (size_t s = 0; s < kSpecies; ++s) {
			const SpeciesDefinition a = easy.Tuned(Species(s)), b = hard.Tuned(Species(s));
			CHECK(a.chaseSpeed < b.chaseSpeed);
			CHECK(a.hearingDb > b.hearingDb);
			CHECK(a.alert < b.alert);
			CHECK(a.damage < b.damage);
			CHECK(a.sight <= b.sight);
			CHECK(a.lightRange <= b.lightRange);
		}
	}
	const Rules &r = RulesOf(Difficulty::Standard);
	CHECK_NEAR(r.StepDb(false, false), 44.f, 0.01f);
	CHECK(r.StepDb(true, false) < r.StepDb(false, false) - 10.f);
	CHECK(r.StepDb(false, true) > r.StepDb(false, false) + 8.f);
}

TEST(Rules, RatiosAndChartsReachTheCreatures) {
	Rules r = RulesOf(Difficulty::Hard); // ratios à 100 %
	const SpeciesDefinition own = SpeciesDef(Species::Listener);
	CHECK_NEAR(r.Tuned(Species::Listener).hearingDb, own.hearingDb, 0.01f);
	CHECK_NEAR(r.Tuned(Species::Listener).chaseSpeed, own.chaseSpeed, 0.01f);
	r[Rule::Hearing] = 2.f; // deux fois plus loin : 6 dB
	r[Rule::Speed] = 0.5f;
	const SpeciesDefinition tuned = r.Tuned(Species::Listener);
	CHECK_NEAR(tuned.hearingDb, own.hearingDb - 6.02f, 0.01f);
	CHECK_NEAR(tuned.chargeDb, own.chargeDb - 6.02f, 0.01f);
	CHECK_NEAR(tuned.patrolSpeed, own.patrolSpeed * 0.5f, 0.01f);
	r[Rule::Hearing] = 0.f;
	CHECK(r.Tuned(Species::Listener).hearingDb > 200.f);
	// Un axe du graphique : l'Écouteur se met à voir.
	r.monsters[size_t(Species::Listener)][size_t(MonsterTrait::Motion)] = 80.f;
	CHECK_NEAR(r.Tuned(Species::Listener).sight, 16.f, 0.01f);
	CHECK_NEAR(r.Effective(Species::Listener)[size_t(MonsterTrait::Speed)], ScaleOf(MonsterTrait::Speed).Score(own.chaseSpeed * 0.5f), 0.1f);
}

TEST(Rules, SurviveTheNetwork) {
	for (int d = 0; d < kPresets; ++d) {
		const CustomMode sent{"m", RulesOf(Difficulty(d))};
		const auto back = UnpackMode(PackMode(sent));
		REQUIRE(back.has_value());
		CHECK(*back == sent);
	}
	const CustomMode odd = Odd();
	std::vector<uint8_t> bytes = PackMode(odd);
	CHECK(bytes.size() <= 255); // place réservée dans `net::MissionState`
	CHECK(UnpackMode(bytes) == odd);
	CHECK(!UnpackMode(std::span(bytes).first(20)).has_value());
	std::ranges::fill(bytes, uint8_t(0xff)); // reçu de n'importe qui : borné, jamais refusé en bloc
	bytes.resize(PackMode({{}, odd.rules}).size() + 4);
	const auto wild = UnpackMode(bytes);
	REQUIRE(wild.has_value());
	for (size_t i = 0; i < kRules; ++i)
		CHECK(wild->rules.values[i] <= SpecOf(Rule(i)).high && wild->rules.values[i] >= SpecOf(Rule(i)).low);
	CHECK_NEAR(wild->rules.robot[0], 100.f, 0.01f);
	bytes.resize(400);
	CHECK(!UnpackMode(bytes).has_value());
}

TEST(Modes, AreSavedRenamedAndRemoved) {
	const Scratch scratch;
	ModeLibrary library(scratch.file);
	library.Load(); // aucun fichier : aucune erreur
	CHECK(library.All().empty());
	CHECK_EQ(library.Put(-1, Odd()), 0);
	CHECK_EQ(library.Put(-1, Odd()), 1); // nom déjà pris : numéroté
	CHECK_EQ(library.All()[1].name, std::string("Été à l'usine 2"));
	{
		ModeLibrary again(scratch.file);
		again.Load();
		CHECK(again.All() == library.All());
	}
	CustomMode changed = library.All()[0];
	changed.name = "  Doux\n ";
	changed.rules[Rule::Damage] = 0.1f;
	CHECK_EQ(library.Put(0, changed), 0);
	CHECK_EQ(library.All()[0].name, std::string("Doux"));
	CHECK(library.Remove(1));
	CHECK(!library.Remove(1));
	ModeLibrary again(scratch.file);
	again.Load();
	REQUIRE(again.All().size() == 1);
	CHECK_NEAR(again.All()[0].rules[Rule::Damage], 0.1f, 1e-5f);
	CHECK_EQ(CleanModeName(std::string(31, 'a') + "é"), std::string(31, 'a')); // jamais un demi-caractère

	std::ofstream(scratch.file) << R"({"modes": [{"name": "À la main", "rules": {"hearing": 99, "speed": "vite"}}, 3]})";
	again.Load();
	REQUIRE(again.All().size() == 1);
	CHECK_NEAR(again.All()[0].rules[Rule::Hearing], 2.f, 1e-5f);
	CHECK_NEAR(again.All()[0].rules[Rule::Speed], RulesOf(Difficulty::Standard)[Rule::Speed], 1e-5f);
	std::ofstream(scratch.file) << "{ cassé";
	again.Load();
	CHECK(again.All().empty());
}

TEST(Modes, FailedSaveChangesNothing) {
	ModeEditor editor;
	editor.library = ModeLibrary("/proc/mute/modes.json"); // dossier impossible à créer
	editor.Duplicate("Essai");
	CHECK(!editor.Save());
	CHECK(editor.library.All().empty());
	CHECK(editor.Dirty()); // le brouillon n'est pas perdu
}

TEST(Modes, EditorKeepsDraftsApart) {
	ModeEditor editor;
	MissionSetup mission;
	editor.Open(mission);
	CHECK_EQ(editor.Chosen(), int(Difficulty::Standard));
	CHECK(!editor.Editable());
	editor.Duplicate("Essai");
	CHECK(editor.Editable() && editor.Dirty());
	editor.draft.rules[Rule::Voice] = 0.f;
	CHECK(editor.Save());
	CHECK_EQ(editor.Chosen(), kPresets);
	CHECK(!editor.Dirty());
	editor.Apply(mission);
	CHECK(mission.difficulty == Difficulty::Custom);
	CHECK_NEAR(mission.ActiveRules()[Rule::Voice], 0.f, 1e-6f);
	editor.draft.rules[Rule::Voice] = 1.f;
	CHECK(editor.Dirty());
	editor.Revert();
	CHECK_NEAR(editor.draft.rules[Rule::Voice], 0.f, 1e-6f);
	// Chez un invité, le mode de l'hôte se regarde et se copie.
	mission.custom.name = "Celui de l'hôte";
	editor.Open(mission);
	CHECK_EQ(editor.Chosen(), ModeEditor::kHost);
	CHECK(!editor.Editable());
	editor.Duplicate(editor.draft.name);
	CHECK(editor.Save());
	CHECK_EQ(editor.library.All().size(), size_t(2));
	CHECK(editor.Remove());
	CHECK_EQ(editor.Chosen(), kPresets);
	CHECK(editor.Remove());
	CHECK_EQ(editor.Chosen(), int(Difficulty::Standard));
	CHECK(!editor.Remove()); // un mode intégré ne se supprime pas
}

TEST(Modes, RobotChartChangesTheRobot) {
	const auto walked = [](float speed, float lampRange) {
		MissionSetup setup;
		setup.difficulty = Difficulty::Custom;
		setup.custom.rules.robot[size_t(RobotTrait::Speed)] = speed;
		setup.custom.rules.robot[size_t(RobotTrait::Lamp)] = lampRange;
		MissionSimulation sim;
		sim.Reset(BuiltinFacilityLevel(), setup, GameMode::Solo);
		sim.SetDirector(false);
		(void)sim.AddPlayer(1, "robot");
		sim.BeginMission();
		Run(sim, 0.5f);
		sim.Teleport(1, {0.f, 0.f, 3.f});
		sim.SetPlayerInput(1, Look(Eye(sim, 1), {0.f, 1.6f, -3.f}, 1.f));
		Run(sim, 0.8f);
		return 3.f - sim.Player(1)->feet.z;
	};
	const float slow = walked(0.f, 50.f), fast = walked(100.f, 50.f);
	CHECK(slow > 0.7f && slow < 1.6f);
	CHECK(fast > slow * 2.f);
}

/// Se déplacer dans la première pièce, lampe allumée, ne doit pas ameuter le bâtiment (difficulté normale).
TEST(Rules, FirstRoomIsNotATrap) {
	float busy = 0.f;
	int runs = 0, hunts = 0;
	for (int m = 1; m < int(MapId::Count); ++m, ++runs) {
		MissionSimulation sim;
		MissionSetup setup;
		setup.map = MapId(m);
		setup.seed = 303u;
		sim.Reset(setup, GameMode::Solo);
		(void)sim.AddPlayer(1, "robot");
		sim.BeginMission();
		const math::FAABB box = sim.Level().rooms[size_t(sim.Level().RoomAt(sim.Player(1)->feet))].box;
		const FVector3 c = box.Center();
		for (int i = 0; i < 60 * 60; ++i) {
			const FVector3 feet = sim.Player(1)->feet;
			const float a = float(i) * kSimDt * 0.55f;
			const FVector3 goal{c.x + std::cos(a) * (box.max.x - box.min.x) * 0.32f, 0.f, c.z + std::sin(a) * (box.max.z - box.min.z) * 0.32f};
			PlayerSimInput in;
			in.flags = net::kInputLamp;
			in.moveForward = 1.f;
			in.yaw = std::atan2(-(goal.x - feet.x), -(goal.z - feet.z));
			sim.SetPlayerInput(1, in);
			sim.Step(kSimDt);
			for (const MonsterView &v : sim.Monsters())
				if (v.state != AIState::Patrol && v.state != AIState::Retreat)
					busy += kSimDt / 60.f;
		}
		hunts += Count(sim.TakeEvents(), SimEvent::Type::Alert);
	}
	std::printf("  créatures en alerte %.0f %% du temps, %d poursuites sur %d lieux\n", double(100.f * busy / float(runs)), hunts, runs);
	CHECK(busy / float(runs) < 0.15f); // 95 % avant le réglage
	CHECK(hunts <= 1);
}
