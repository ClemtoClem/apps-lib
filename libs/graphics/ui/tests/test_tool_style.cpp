// Style d'atelier : cartes, choix segmentés, palette de commandes.
#include <cpp-maker/test.hpp>

#include <ui/command_palette.hpp>
#include <ui/tool_style.hpp>

#include "ui_fixture.hpp"

using namespace uitest;

TEST(ToolStyle_CssHasNoUnresolvedVariable) {
	const std::string css = ui::ToolCss(ui::ToolTheme());
	CHECK(css.find('@') == std::string::npos);
	CHECK(css.find(".dock-tab.selected") != std::string::npos);
}

TEST(ToolStyle_CardFoldsAndSegmentsChoose) {
	Fixture f;
	if (!f.ok)
		SKIP("SDL ou polices indisponibles");
	ui::Ui view(f.canvas, f.events);
	ui::ApplyToolStyle(view);
	int toggles = 0, chosen = -1;
	const auto tree = [&](bool open) {
		ui::CardOptions card{.id = "card", .title = "Matière", .open = open, .onToggle = [&] { ++toggles; }};
		return ui::Column().Width(300.f).Children({
			ui::Card(std::move(card), ui::Label("contenu").Id("body")),
			ui::Segments("mode", {{"A"}, {"B"}, {"C"}}, 0, [&](int i) { chosen = i; }),
		});
	};
	f.Present(view, tree(true));
	CHECK(bool(view.Find("body")));
	const auto click = [&](std::string_view id) {
		const sdl3::FRect r = view.Find(id).Bounds();
		for (const bool down : {true, false}) {
			Mouse(f, r.x + r.w * 0.5f, r.y + r.h * 0.5f, SDL_BUTTON_LEFT, down);
			f.canvas.Begin();
			view.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
			f.canvas.End();
		}
	};
	click("card.head");
	CHECK_EQ(toggles, 1);
	click("mode.2");
	CHECK_EQ(chosen, 2);
	f.Present(view, tree(false));
	CHECK(!view.Find("body"));
}

TEST(CommandPalette_FindsAndRuns) {
	CHECK(ui::FuzzyScore("Ouvrir un projet", "ouvrir") > ui::FuzzyScore("Rouvrir", "ouvrir") - 1000);
	CHECK(ui::FuzzyScore("Grouper", "gpr") > 0);
	CHECK(ui::FuzzyScore("Grouper", "xyz") < 0);
	ui::CommandPalette palette;
	int ran = 0;
	palette.Open({{.title = "Grouper", .run = [&] { ran = 1; }}, {.title = "Dégrouper", .run = [&] { ran = 2; }}, {.title = "Annuler", .enabled = false, .run = [&] { ran = 3; }}});
	CHECK_EQ(palette.MatchCount(), size_t(3));
	const uint64_t version = palette.Version();
	palette.SetQuery("group");
	CHECK(palette.Version() != version);
	REQUIRE(palette.MatchCount() == 2);
	CHECK_EQ(palette.Match(0).title, std::string("Grouper")); // une suite plus tôt dans le texte passe devant
	palette.SetQuery("annul");
	CHECK(!palette.Choose(0)); // désactivée
	CHECK(palette.IsOpen());
	palette.SetQuery("degr");
	CHECK_EQ(palette.MatchCount(), size_t(0)); // l'accent compte
	palette.SetQuery("dégr");
	REQUIRE(palette.Choose(0));
	CHECK(!palette.IsOpen());
	if (const auto run = palette.TakeChosen())
		run();
	CHECK_EQ(ran, 2);
	CHECK(!palette.TakeChosen());
}

TEST(CommandPalette_FiltersWhatIsTyped) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui view(f.canvas, f.events);
	ui::CommandPalette palette;
	palette.Open({{.title = "Annuler"}, {.title = "Congé"}, {.title = "Chanfrein"}});
	const auto present = [&] { f.Present(view, palette.Build(view.GetTheme(), 800.f, 600.f, "", "")); };
	present();
	CHECK(view.HasFocus("palette.query"));
	Type(f, "cong");
	present();
	REQUIRE(palette.MatchCount() == 1);
	CHECK_EQ(palette.Match(0).title, std::string("Congé"));
}
