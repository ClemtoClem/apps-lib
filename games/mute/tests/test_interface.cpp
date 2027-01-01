// Écrans et HUD de MUTE, montés sur un renderer logiciel avec un état rempli à la main.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <functional>
#include <string>

#include <i18n/i18n.hpp>

#include "../../../libs/graphics/ui/tests/ui_fixture.hpp"
#include "mute/app/hud.hpp"
#include "mute/app/screens.hpp"
#include "mute/app/style.hpp"
#include "support.hpp"

using namespace mute;
using namespace mute::test;

namespace {

/// État vraisemblable, un peu chargé : noms longs, partie en ligne à six, messages.
Shell Filled(Page page) {
	Shell s;
	s.page = page;
	s.mode = GameMode::Host;
	s.mission.map = MapId::WaterWorks;
	s.mission.seed = 48213;
	s.SetPlan(MakeLevel(s.mission.map, s.mission.seed));
	s.members = {{1, "Unite-07", true, true, true}, {2, "Un pseudo vraiment très long", false, true, false}, {3, "Trois", false, false, false}};
	s.chat = {"Trois : Je prends le sous-sol, faites moins de bruit que la dernière fois.", "Unite-07 : Reçu"};
	s.address = "192.168.100.200:48700";
	s.maxPlayers = 6;
	s.microphones = {"Micro USB d'un modèle au nom interminable, entrée 2"};
	s.micOpen = true;
	s.micDb = -32.f;
	s.missionState.quota = 12500;
	s.missionState.evacuation = 0.4f;
	s.result.quota = 12500;
	s.result.collected = 9870;
	s.result.elapsedSeconds = 1043.f;
	s.serverRunning = true;
	s.serverPlayers = 3;
	s.self = 1;
	return s;
}

/// Un lieu dont le nom de la clé s'affiche, ou un texte plus large que sa boîte.
int Faults(uitest::Fixture &f, const ui::Node &node, const sdl3::FRect &view, bool scrolled, const std::string &where) {
	if (!node.IsVisible())
		return 0;
	int faults = 0;
	const auto complain = [&](const char *what) {
		std::printf("  %s : %s « %s »\n", where.c_str(), what, node.text.c_str());
		++faults;
	};
	if (node.text.starts_with("mute.") || (node.tooltip && node.tooltip->text.starts_with("mute.")))
		complain("clé non traduite");
	if (node.type == ui::wt::text && !node.text.empty() && !node.wordWrap && !node.ellipsis) {
		const auto font = node.computed.fontFamily == ui::FontFamily::Mono ? sdl3::CanvasFont::Mono : sdl3::CanvasFont::Regular;
		if (f.canvas.MeasureText(node.text, node.computed.fontSize, font) > node.content.w + 1.5f)
			complain("texte coupé");
		if (!scrolled && (node.bounds.x < -0.5f || node.bounds.Right() > view.w + 0.5f || node.bounds.y < -0.5f || node.bounds.Bottom() > view.h + 0.5f))
			complain("hors de l'écran");
	}
	scrolled = scrolled || node.type == ui::wt::scroll;
	for (const ui::NodePtr &child : node.children)
		faults += Faults(f, *child, view, scrolled, where);
	return faults;
}

constexpr int kModeViews = 6;
/// Écran des modes : un mode intégré, un brouillon, un mode du joueur, celui d'un hôte, une question.
void ShowModes(Shell &s, int view) {
	s.modesFrom = Page::Lobby;
	(void)s.modes.library.Put(-1, {"Une difficulté au nom très long", {}});
	(void)s.modes.library.Put(-1, {"Court", RulesOf(Difficulty::Hard)});
	s.modes.Show(view == 0 ? int(Difficulty::Hard) : kPresets);
	s.modes.tab = view == 3 ? 1 : 0;
	s.modes.subject = view == 1 ? 0 : 6;
	if (view == 1)
		s.modes.Duplicate("Une difficulté au nom très long");
	if (view == 2)
		s.modes.draft.rules[Rule::Hearing] = 0.f;
	if (view >= 4)
		s.asking = Command{view == 4 ? Command::Kind::Back : Command::Kind::DeleteMode, 0, {}};
}

const char *PageLabel(Page page) {
	static constexpr const char *kNames[] = {"démarrage", "accueil", "connexion", "salon", "serveur", "réglages", "crédits", "trajet", "jeu", "pause", "bilan", "modes"};
	return kNames[size_t(page)];
}

} // namespace

TEST(Interface, EveryScreenFitsInBothLanguages) {
	uitest::Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	const auto setup = i18n::Setup({.appName = "mute", .source = "fr", .fallback = "en", .language = "fr"});
	REQUIRE(setup.ok);
	ui::Context immediate(f.canvas, f.events);
	for (const char *language : {"fr", "en"}) {
		REQUIRE(i18n::LoadLanguage(language, setup.directory, "fr"));
		for (const sdl3::FRect view : {sdl3::FRect{0, 0, 1280, 720}, sdl3::FRect{0, 0, 960, 600}})
			for (int p = 0; p < int(Page::Count); ++p)
				for (const GameMode mode : {GameMode::Solo, GameMode::Host, GameMode::Client})
					for (int tab = 0; tab < (Page(p) == Page::Settings ? 3 : Page(p) == Page::Modes ? kModeViews : 1); ++tab) {
						Shell s = Filled(Page(p));
						s.mode = mode;
						s.settingsTab = tab;
						if (Page(p) == Page::Modes)
							ShowModes(s, tab);
						else if (tab == 0 && mode != GameMode::Solo)
							s.mission.difficulty = Difficulty::Custom;
						auto made = style::MakeUi(immediate, 0);
						made->Root(BuildScreen(s));
						for (int frame = 0; frame < 2; ++frame) { // textes liés, puis mise en page
							f.canvas.Begin();
							made->Present(0.016f, view);
							f.canvas.End();
						}
						if (Page(p) == Page::Game)
							continue;
						REQUIRE(made->RootNode() != nullptr);
						CHECK_EQ(Faults(f, *made->RootNode(), view, false, std::string(PageLabel(Page(p))) + " " + language + (view.w > 1000 ? " 1280" : " 960")), 0);
					}
	}
}

TEST(Interface, HudDescribesTheMission) {
	uitest::Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	const auto setup = i18n::Setup({.appName = "mute", .source = "fr", .fallback = "en", .language = "fr"});
	REQUIRE(setup.ok);
	MissionSimulation sim;
	sim.Reset(MissionSetup{}, GameMode::Solo);
	sim.AddPlayer(1, "Unite-07");
	sim.BeginMission();
	Run(sim, 0.5f);
	Settings settings;
	Hud hud;
	hud.Reset();
	hud.Update(sim, 1, settings, {}, kSimDt);
	CHECK(hud.State().valid);
	CHECK(hud.Subtitles().empty());

	// Une créature qui marche à droite : un sous-titre et sa direction.
	const PlayerView me = *sim.Player(1);
	SimEvent step;
	step.type = SimEvent::Type::Footstep;
	step.kind = uint8_t(Species::Crawler);
	step.position = me.feet + RightXZ(me.yaw) * 3.f;
	step.intensity = 60.f;
	hud.Hear(step, sim, 1);
	hud.Update(sim, 1, settings, {}, kSimDt);
	REQUIRE(hud.Subtitles().size() == 1);
	CHECK_EQ(hud.Subtitles()[0].text, std::string(i18n::Tr("mute.sub.pace.crawler")));
	CHECK_NEAR(hud.Subtitles()[0].angle, kPi * 0.5f, 0.15f);
	hud.Hear(step, sim, 1); // le même bruit prolonge la ligne, sans la répéter
	CHECK_EQ(hud.Subtitles().size(), size_t(1));

	ui::Context immediate(f.canvas, f.events);
	auto made = style::MakeUi(immediate, 0);
	const sdl3::FRect view{0, 0, 1280, 720};
	made->Root(hud.Build());
	for (int frame = 0; frame < 2; ++frame) {
		f.canvas.Begin();
		made->Present(0.016f, view);
		f.canvas.End();
	}
	CHECK_EQ(Faults(f, *made->RootNode(), view, false, "HUD"), 0);
	CHECK(!made->Find("downed")->IsVisible());
	for (int i = 0; i < 400; ++i) // les lignes s'effacent
		hud.Update(sim, 1, settings, {}, kSimDt);
	CHECK(hud.Subtitles().empty());

	settings.subtitles = false;
	hud.Update(sim, 1, settings, {}, kSimDt);
	hud.Hear(step, sim, 1);
	CHECK(hud.Subtitles().empty());
}

/// Chaque panneau lié aux charges tient à l'écran, dans les deux langues.
TEST(Interface, HudFitsEveryLoad) {
	uitest::Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	const auto setup = i18n::Setup({.appName = "mute", .source = "fr", .fallback = "en", .language = "fr"});
	REQUIRE(setup.ok);
	ui::Context immediate(f.canvas, f.events);
	for (const char *language : {"fr", "en"}) {
		REQUIRE(i18n::LoadLanguage(language, setup.directory, "fr"));
		for (const char *state : {"handle", "cart", "mate", "carrying", "rescued", "aim", "alone"}) {
			LevelData level = BuiltinFacilityLevel();
			level.props.clear();
			level.loots[0].kind = ItemKind::Safe;
			level.loots[0].half = ItemDef(ItemKind::Safe).half;
			level.loots[0].center.y = level.loots[0].half.y + 0.012f;
			MissionSimulation sim;
			sim.Reset(std::move(level), MissionSetup{}, GameMode::Solo);
			sim.SetDirector(false);
			sim.AddPlayer(1, "Unite-07");
			sim.AddPlayer(2, "Un pseudo vraiment très long");
			sim.BeginMission();
			Run(sim, 0.4f);
			sim.Teleport(1, {0.f, 0.f, -1.2f});
			sim.Teleport(2, {4.f, 0.f, 3.f});
			const std::string what = state;
			FVector3 at = sim.Item(1)->center;
			if (what == "handle" || what == "cart") {
				const float turn = what == "cart" ? kPi * 0.5f : 0.f;
				sim.MoveCart({0.f, 0.f, -2.5f}, turn);
				sim.LoadCart(2);
				at = sim.Cart().feet + FVector3{0.f, what == "cart" ? 0.2f : 0.95f, what == "cart" ? 0.f : 0.78f};
			} else if (what != "alone" && what != "aim") {
				sim.Teleport(2, {0.f, 0.f, -2.4f});
				sim.Strike(2, 500.f);
				at = {0.f, 0.3f, -2.4f};
			} else {
				sim.Teleport(1, {at.x, 0.f, at.z + 1.2f});
			}
			sim.SetPlayerInput(1, Look(Eye(sim, 1), at));
			Run(sim, 0.2f);
			const uint16_t self = what == "rescued" ? 2 : 1;
			Hud hud;
			hud.Reset();
			auto made = style::MakeUi(immediate, 0);
			made->Root(hud.Build());
			for (const bool acted : {false, true}) {
				if (acted && what != "mate" && what != "aim") {
					sim.SetPlayerInput(1, Look(Eye(sim, 1), at, 0.f, net::kInputInteract));
					Run(sim, 0.1f);
					sim.SetPlayerInput(1, Look(Eye(sim, 1), at));
					Run(sim, 0.1f);
					const HudState h = sim.Hud(1);
					CHECK(what == "handle" ? h.pushing : what == "cart" ? h.riding : what == "alone" ? h.heldHands == 1 && h.heldNeeds == 2 : h.carriedMate == 2);
				}
				hud.Update(sim, self, Settings{}, {}, kSimDt);
				for (const sdl3::FRect view : {sdl3::FRect{0, 0, 1280, 720}, sdl3::FRect{0, 0, 960, 600}}) {
					for (int frame = 0; frame < 2; ++frame) {
						f.canvas.Begin();
						made->Present(0.016f, view);
						f.canvas.End();
					}
					CHECK_EQ(Faults(f, *made->RootNode(), view, false, "HUD " + what + " " + language), 0);
				}
			}
		}
	}
}

TEST(Interface, HudFitsFurnitureAndHideouts) {
	uitest::Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	const auto setup = i18n::Setup({.appName = "mute", .source = "fr", .fallback = "en", .language = "fr"});
	REQUIRE(setup.ok);
	ui::Context immediate(f.canvas, f.events);
	for (const char *language : {"fr", "en"}) {
		REQUIRE(i18n::LoadLanguage(language, setup.directory, "fr"));
		for (const char *state : {"door", "movable", "haul", "nook", "inside", "lamp"}) {
			LevelData level = BuiltinFacilityLevel();
			level.props.clear();
			PropSpawn piece;
			piece.kind = PropKind::Wardrobe;
			piece.position = {-3.f, 0.f, 1.2f};
			piece.room = level.RoomAt({-3.f, 0.1f, 1.2f});
			level.props.push_back(piece);
			Door door;
			door.id = 1;
			door.swing = -1;
			level.doors.push_back(door);
			MissionSimulation sim;
			sim.Reset(std::move(level), MissionSetup{}, GameMode::Solo);
			sim.SetDirector(false);
			sim.AddPlayer(1, "Unite-07");
			sim.BeginMission();
			Run(sim, 0.4f);
			const std::string what = state;
			const bool hides = what == "nook" || what == "inside" || what == "lamp";
			CHECK(sim.SetContainerOpen(0, hides));
			FVector3 at{-3.3f, 1.f, 1.2f};
			sim.Teleport(1, {-3.3f, 0.02f, 2.4f});
			if (what == "door") {
				CHECK(sim.PutProp(0, {0.f, 0.f, -0.5f}, 0));
				sim.Teleport(1, {0.f, 0.02f, 1.2f});
				at = {0.f, 1.1f, 0.f};
			}
			const uint16_t key = what == "haul" ? uint16_t(net::kInputGrab) : what == "inside" || what == "lamp" || what == "door" ? uint16_t(net::kInputInteract) : uint16_t(0);
			Hud hud;
			hud.Reset();
			for (const uint16_t flags : {uint16_t(0), key, uint16_t(0)}) {
				sim.SetPlayerInput(1, Look(Eye(sim, 1), at, 0.f, uint16_t(flags | (what == "lamp" ? net::kInputLamp : 0))));
				Run(sim, 0.1f);
				for (const SimEvent &e : sim.TakeEvents())
					hud.Hear(e, sim, 1);
			}
			Run(sim, 1.5f);
			const HudState h = sim.Hud(1);
			CHECK(what == "door" ? h.doorBlocker == int(PropKind::Wardrobe) : what == "haul" ? h.hauling : what == "movable" ? h.aimMovable : what == "nook" ? h.aim.kind == Aim::Kind::Nook : h.inside && h.hidden == (what == "inside"));
			auto made = style::MakeUi(immediate, 0);
			made->Root(hud.Build());
			hud.Update(sim, 1, Settings{}, {}, kSimDt);
			for (const sdl3::FRect view : {sdl3::FRect{0, 0, 1280, 720}, sdl3::FRect{0, 0, 960, 600}}) {
				for (int frame = 0; frame < 2; ++frame) {
					f.canvas.Begin();
					made->Present(0.016f, view);
					f.canvas.End();
				}
				CHECK_EQ(Faults(f, *made->RootNode(), view, false, "HUD " + what + " " + language), 0);
			}
		}
	}
}

/// Outils, installations, monte-charge, plateforme : chaque panneau tient à l'écran et dit ce qui manque.
TEST(Interface, HudFitsToolsAndMachines) {
	uitest::Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	const auto setup = i18n::Setup({.appName = "mute", .source = "fr", .fallback = "en", .language = "fr"});
	REQUIRE(setup.ok);
	ui::Context immediate(f.canvas, f.events);
	// Un bâtiment qui a tout : monte-charge, sous-sol noyé, porte de sécurité.
	uint64_t seed = 1;
	const auto complete = [](const LevelData &l) { return l.elevator && l.flood && std::ranges::any_of(l.doors, [](const Door &d) { return d.lock != 0; }); };
	while (seed < 200 && !complete(MakeLevel(MapId::Research, seed)))
		++seed;
	const LevelData level = MakeLevel(MapId::Research, seed);
	REQUIRE(complete(level));
	for (const char *language : {"fr", "en"}) {
		REQUIRE(i18n::LoadLanguage(language, setup.directory, "fr"));
		for (const char *state : {"bare", "ready", "unpowered", "lift", "moving", "door", "button", "box", "packed", "tool", "partner"}) {
			const std::string what = state;
			MissionSimulation sim;
			sim.Reset(level, MissionSetup{}, GameMode::Solo);
			sim.SetDirector(false);
			sim.AddPlayer(1, "Unite-07");
			sim.AddPlayer(2, "Un pseudo vraiment très long");
			sim.BeginMission();
			Run(sim, 0.4f);
			sim.Teleport(2, level.nav.Nearest(level.extractionCenter + FVector3{0.f, 0.f, 1.5f}));
			const auto stand = [&](const FVector3 &at, const FVector3 &from) {
				sim.Teleport(1, from);
				Run(sim, 0.2f);
				sim.SetPlayerInput(1, Look(Eye(sim, 1), at));
				Run(sim, 0.2f);
			};
			const auto atSystem = [&](size_t i) {
				const PropSpawn &p = level.props[size_t(level.systems[i].prop)];
				stand(p.position + FVector3{0.f, std::min(1.f, PropDef(p.kind).size.y * 0.6f), 0.f}, p.Point({0.f, 0.f, PropDef(p.kind).size.z * 0.5f + 0.55f}));
			};
			const auto system = [&](SystemEffect effect) { return size_t(std::ranges::find(level.systems, effect, &RepairSystem::effect) - level.systems.begin()); };
			const FVector3 open = level.nav.Nearest(level.extractionCenter);
			if (what == "bare") {
				atSystem(system(SystemEffect::UnlockDoor));
			} else if (what == "ready") {
				const size_t i = system(SystemEffect::OpenElevator);
				for (const ItemKind kind : level.systems[i].tools)
					CHECK(sim.GiveTool(1, kind) != 0);
				atSystem(i);
				PlayerSimInput work = Look(Eye(sim, 1), level.props[size_t(level.systems[i].prop)].position + FVector3{0.f, 1.f, 0.f}, 0.f, net::kInputInteract | net::kInputSlotSelect);
				sim.SetPlayerInput(1, work);
				Run(sim, 1.f);
			} else if (what == "unpowered") {
				atSystem(system(SystemEffect::DrainWater));
			} else if (what == "lift" || what == "moving") {
				if (what == "moving") {
					CHECK(sim.FinishRepair(size_t(level.elevator->system)));
					Run(sim, 0.2f);
				}
				const FVector3 panel = level.elevator->Panel(1, 0.f);
				stand(panel, {panel.x, 0.02f, panel.z - 0.9f});
			} else if (what == "door") {
				const auto d = std::ranges::find_if(level.doors, [](const Door &o) { return o.lock != 0; });
				const float side = -float(d->swing);
				stand(d->center + FVector3{0.f, 1.1f, 0.f}, d->center + (d->alongX ? FVector3{0.f, 0.02f, side} : FVector3{side, 0.02f, 0.f}));
			} else if (what == "button") {
				const FVector3 in = level.extractionCenter - level.console;
				stand(level.console + FVector3{0.f, 0.95f, 0.f}, level.console + FVector3{in.x, 0.f, in.z}.Normalized() * 0.9f);
			} else if (what == "box" || what == "packed") {
				const std::vector<ItemView> items = sim.Items();
				const auto box = std::ranges::find(items, ItemKind::Toolbox, &ItemView::kind);
				if (box == items.end())
					continue;
				CHECK(sim.PackTool(box->id, ItemKind::Wrench));
				if (what == "packed")
					CHECK(sim.GiveTool(1, ItemKind::Multimeter) != 0);
				sim.MoveItem(box->id, open + FVector3{0.f, 0.3f, -0.9f});
				Run(sim, 0.4f);
				stand(sim.Item(box->id)->center, open);
			} else if (what == "tool") {
				const uint16_t id = sim.GiveTool(1, ItemKind::Screwdriver, 40.f);
				SelectSlot(sim, 1, 0);
				stand(open, open + FVector3{0.f, 0.f, 1.f});
				PlayerSimInput drop = Look(Eye(sim, 1), open, 0.f, net::kInputLetGo);
				sim.SetPlayerInput(1, drop);
				Run(sim, 1.f);
				stand(sim.Item(id)->center, open + FVector3{0.f, 0.f, 1.f});
			} else {
				CHECK(sim.GiveTool(1, ItemKind::ValveKey) != 0);
				SelectSlot(sim, 1, 0);
				sim.Teleport(2, open + FVector3{0.f, 0.f, -1.1f});
				stand(open + FVector3{0.f, 1.2f, -1.1f}, open);
			}
			const HudState h = sim.Hud(1);
			const bool there = what == "bare" || what == "ready" || what == "unpowered" ? h.aim.kind == Aim::Kind::System && h.aimPowered == (what != "unpowered") && (h.action > 0.f) == (what == "ready")
							   : what == "lift" || what == "moving" ? h.aim.kind == Aim::Kind::Lift && h.aimLocked == (what == "lift")
							   : what == "door" ? h.aim.kind == Aim::Kind::Door && h.aimLocked
							   : what == "button" ? h.aim.kind == Aim::Kind::Button
							   : what == "partner" ? h.aim.kind == Aim::Kind::Partner
							   : h.aim.kind == Aim::Kind::Item && (what == "tool" || h.boxTools == 1);
			CHECK(there);
			if (!there)
				std::printf("  « %s » vise %d\n", state, int(h.aim.kind));
			Hud hud;
			hud.Reset();
			for (const SimEvent &e : sim.TakeEvents())
				hud.Hear(e, sim, 1);
			auto made = style::MakeUi(immediate, 0);
			made->Root(hud.Build());
			hud.Update(sim, 1, Settings{}, {}, kSimDt);
			for (const sdl3::FRect view : {sdl3::FRect{0, 0, 1280, 720}, sdl3::FRect{0, 0, 960, 600}}) {
				for (int frame = 0; frame < 2; ++frame) {
					f.canvas.Begin();
					made->Present(0.016f, view);
					f.canvas.End();
				}
				CHECK_EQ(Faults(f, *made->RootNode(), view, false, "HUD " + what + " " + language), 0);
			}
		}
	}
}
