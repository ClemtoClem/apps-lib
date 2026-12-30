// Mise en page et interactions, mesurées pour de vrai : renderer logiciel sur une surface
// en mémoire (aucune fenêtre), polices du dépôt (tests lancés depuis la racine), évènements
// souris injectés dans la file SDL. Couvre les tailles intrinsèques des conteneurs, le
// positionnement absolu, le rétrécissement flex, l'orientation des séparateurs, les
// sélecteurs de couleur et de date, et le menu contextuel de l'interface retenue.
#include <cpp-maker/test.hpp>

#include <array>
#include <format>
#include <optional>

#include <sdl3/render/canvas.hpp>
#include <sdl3/core/events_manager.hpp>
#include <sdl3/render/render.hpp>
#include <sdl3/core/sdl_context.hpp>
#include <ui/builder.hpp>
#include <ui/dock.hpp>
#include <ui/i18n.hpp>
#include <ui/layout.hpp>
#include <ui/node_graph.hpp>
#include <ui/plot_view.hpp>
#include <ui/retained.hpp>
#include <sdl3/core/misc.hpp>
#include <ui/ui.hpp>

#include "ui_fixture.hpp"

using uitest::Fixture;
using uitest::Key;
using uitest::KeyDown;
using uitest::KeyUp;
using uitest::kH;
using uitest::kW;
using uitest::Mouse;
using uitest::Type;

namespace {

/// Une image de l'interface immédiate : `draw` dessine dans la colonne `area`.
template <typename Fn> void ImmediateFrame(Fixture &f, ui::Context &u, const sdl3::FRect &area, Fn &&draw) {
	f.canvas.Begin();
	u.Begin(0.016f);
	u.BeginColumn(area);
	draw();
	u.EndColumn();
	u.End();
	f.canvas.End();
}

bool Near(float a, float b, float tolerance = 1.f) { return a > b - tolerance && a < b + tolerance; }

} // namespace

TEST(Layout_NestedContainersHaveIntrinsicHeight) {
	Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	ui::Ui ui(f.canvas, f.events);
	f.Present(ui, ui::Column().Gap(10.f).Children({
					  ui::Row().Id("first").Gap(8.f).Children({ui::Text("Volume"), ui::Button("OK")}),
					  ui::Row().Id("second").Padding(6.f).Children({ui::Text("Deuxième rangée")}),
					  ui::Slider(0.f, 1.f).Id("slider"),
				  }));
	const sdl3::FRect first = ui.Find("first").Bounds(), second = ui.Find("second").Bounds(), slider = ui.Find("slider").Bounds();
	// Une rangée mesure son plus grand enfant (ici une ligne de texte, sans feuille de
	// style) au lieu de 0 ; plus de chevauchement.
	CHECK(Near(first.h, f.canvas.LineHeight(14.f)));
	CHECK(Near(second.y, first.Bottom() + 10.f));
	CHECK(second.h > f.canvas.LineHeight(14.f) + 11.f); // texte + padding 6 × 2
	CHECK(Near(slider.y, second.Bottom() + 10.f));
	CHECK(Near(slider.h, 24.f)); // hauteur par défaut d'un curseur
}

// Marges des enfants flex : elles s'ajoutent autour de la boîte (retranchées une seule fois),
// le contenu garde sa taille, et l'enfant suivant commence après la marge.
TEST(Layout_FlexChildMarginsSeparateWithoutShrinking) {
	Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	ui::Ui ui(f.canvas, f.events);
	const float line = f.canvas.LineHeight(14.f);
	f.Present(ui, ui::Box().Children({
					  ui::Column().Id("card").Position(ui::Position::Absolute).Anchor(ui::Anchor::Center).Width(300.f).Padding(10.f).Gap(4.f).Children({
						  ui::Text("Titre").Id("a"),
						  // marges : gauche, haut, droite, bas
						  ui::Text("Sous-titre").Id("b").Margin(math::Sides{0.f, 6.f, 0.f, 12.f}),
						  ui::Text("Suite").Id("c"),
						  ui::Row().Id("row").Children({
							  ui::Button("Un").Id("one").Margin(5.f),
							  ui::Button("Deux").Id("two"),
						  }),
					  }),
				  }));
	const sdl3::FRect a = ui.Find("a").Bounds(), b = ui.Find("b").Bounds(), c = ui.Find("c").Bounds();
	CHECK(Near(b.h, line)); // jamais écrasé par sa marge
	CHECK(Near(b.y, a.Bottom() + 4.f + 6.f)); // écart + marge haute
	CHECK(Near(c.y, b.Bottom() + 12.f + 4.f)); // marge basse + écart
	CHECK(Near(c.h, line));
	// La carte (taille du contenu) contient tout, sans rétrécissement.
	const sdl3::FRect card = ui.Find("card").Bounds(), row = ui.Find("row").Bounds();
	CHECK(row.Bottom() <= card.Bottom() - 10.f + 1.f);
	// En ligne : la marge écarte aussi le voisin et ne réduit pas le bouton.
	const sdl3::FRect one = ui.Find("one").Bounds(), two = ui.Find("two").Bounds();
	CHECK(Near(one.x, row.x + 5.f));
	CHECK(Near(two.x, one.Right() + 5.f));
	CHECK(Near(one.y, row.y + 5.f));
	CHECK(one.w >= f.canvas.MeasureText("Un", 14.f));
}

// Curseur : la course du bouton est rentrée de son rayon, il reste entier aux extrémités ;
// la conversion souris → valeur suit la même course.
TEST(Layout_SliderThumbStaysInside) {
	const ui::SliderTrack t = ui::MakeSliderTrack({100.f, 50.f, 200.f, 20.f}, 10.f);
	CHECK(Near(t.Position(0.f) - t.radius, 100.f)); // bouton entier à 0 %
	CHECK(Near(t.Position(1.f) + t.radius, 300.f)); // et à 100 %
	CHECK(Near(t.Fraction(100.f), 0.f));			   // clic sur le bord : minimum
	CHECK(Near(t.Fraction(110.f), 0.f));
	CHECK(Near(t.Fraction(290.f), 1.f));
	CHECK(Near(t.Fraction(t.Position(0.37f)), 0.37f, 1e-4f));
	// Zone plus étroite que le bouton : rayon borné, course non nulle.
	const ui::SliderTrack tiny = ui::MakeSliderTrack({0.f, 0.f, 8.f, 20.f}, 10.f);
	CHECK(tiny.radius <= 4.f && tiny.width > 0.f);
}

TEST(Layout_AbsoluteAnchorAndOffsets) {
	Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	ui::Ui ui(f.canvas, f.events);
	f.Present(ui, ui::Box().Children({
					  ui::Column().Id("card").Position(ui::Position::Absolute).Anchor(ui::Anchor::Center).Width(300.f).Height(200.f),
					  ui::Box().Id("corner").Position(ui::Position::Absolute).Right(10.f).Bottom(20.f).Width(50.f).Height(40.f),
					  ui::Box().Id("offset").Position(ui::Position::Absolute).Left(30.f).Top(15.f).Width(10.f).Height(10.f),
					  ui::Box().Id("stretch").Position(ui::Position::Absolute).Left(100.f).Right(100.f).Top(0.f).Height(5.f),
					  ui::Text("Dans le flux").Id("flow"),
				  }));
	const sdl3::FRect card = ui.Find("card").Bounds();
	CHECK(Near(card.x, (kW - 300.f) / 2.f) && Near(card.y, (kH - 200.f) / 2.f));
	CHECK(Near(card.w, 300.f) && Near(card.h, 200.f));
	const sdl3::FRect corner = ui.Find("corner").Bounds();
	CHECK(Near(corner.Right(), kW - 10.f) && Near(corner.Bottom(), kH - 20.f));
	const sdl3::FRect offset = ui.Find("offset").Bounds();
	CHECK(Near(offset.x, 30.f) && Near(offset.y, 15.f));
	CHECK(Near(ui.Find("stretch").Bounds().w, kW - 200.f)); // étiré entre left et right
	// Les enfants positionnés ne prennent pas de place dans le flux.
	CHECK(Near(ui.Find("flow").Bounds().y, 0.f));
}

TEST(Layout_FlexShrinkKeepsLabels) {
	Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	ui::Ui ui(f.canvas, f.events);
	f.Present(ui, ui::Column().Children({
					  ui::Row().Id("row").Width(260.f).Gap(6.f).Children({
						  ui::Button("Premier bouton").Id("a").Padding(20.f),
						  ui::Button("Deuxième").Id("b").Padding(20.f),
						  ui::Button("Trois").Id("c").Padding(20.f),
					  }),
				  }));
	const sdl3::FRect row = ui.Find("row").Bounds();
	const sdl3::FRect a = ui.Find("a").Bounds(), c = ui.Find("c").Bounds();
	// Le contenu (≈ 350 px) dépasse 260 px : les boutons rétrécissent pour tenir…
	CHECK(c.Right() <= row.Right() + 1.f);
	// … sans jamais couper leur libellé.
	CHECK(a.w >= f.canvas.MeasureText("Premier bouton", 14.f));
	CHECK(c.w >= f.canvas.MeasureText("Trois", 14.f));
}

// Répartition : l'écart demandé est un minimum, l'espace libre s'y ajoute.
TEST(Layout_JustifyKeepsTheGap) {
	Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	ui::Ui ui(f.canvas, f.events);
	const auto pair = [](const char *left, const char *right) {
		return ui::Row().Gap(18.f).Justify(ui::Justify::SpaceBetween).Children({ui::Text("Blocs").Id(left), ui::Text("0/60").Id(right)});
	};
	f.Present(ui, ui::Box().Children({
					  ui::Column().Position(ui::Position::Absolute).Left(0.f).Top(0.f).Child(pair("a", "b")), // au plus juste
					  ui::Box().Position(ui::Position::Absolute).Left(0.f).Top(100.f).Width(400.f).Child(pair("c", "d").Width(400.f)),
				  }));
	CHECK(Near(ui.Find("b").Bounds().x, ui.Find("a").Bounds().Right() + 18.f));
	CHECK(Near(ui.Find("d").Bounds().Right(), 400.f)); // le dernier touche le bord
}

TEST(Layout_SeparatorOrientation) {
	Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	ui::Ui ui(f.canvas, f.events);
	f.Present(ui, ui::Column().Width(400.f).Children({
					  ui::Separator().Id("h"),
					  ui::Row().Height(40.f).Children({ui::Text("A"), ui::Separator().Vertical().Id("v"), ui::Text("B")}),
				  }));
	const sdl3::FRect h = ui.Find("h").Bounds(), v = ui.Find("v").Bounds();
	CHECK(Near(h.w, 400.f) && Near(h.h, 12.f)); // filet horizontal sur toute la largeur
	CHECK(Near(v.w, 12.f) && Near(v.h, 40.f));	// filet vertical sur toute la hauteur
}

TEST(Pickers_ColorPickerDrag) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Context u(f.canvas, f.events);
	sdl3::Color color = sdl3::Rgba(200, 40, 40);
	const sdl3::FRect area{0, 0, 400, 196}; // carré 170 × 170, barre de teinte en x 180..196, barre alpha en y 180..196
	bool changed = false;
	const auto frame = [&] { ImmediateFrame(f, u, area, [&] { changed = u.ColorPicker("couleur", color, 196.f); }); };
	// Coin haut droit du carré : saturation et valeur maximales, teinte rouge conservée.
	Mouse(f, 169.f, 0.f, SDL_BUTTON_LEFT, true);
	frame();
	CHECK(changed);
	CHECK(color.r == 255 && color.g < 8 && color.b < 8);
	Mouse(f, 169.f, 0.f, SDL_BUTTON_LEFT, false);
	frame();
	// Milieu de la barre de teinte : cyan.
	Mouse(f, 188.f, 85.f, SDL_BUTTON_LEFT, true);
	frame();
	CHECK(color.r < 8 && color.g > 247 && color.b > 247);
	Mouse(f, 188.f, 85.f, SDL_BUTTON_LEFT, false);
	frame();
	// Noir (valeur nulle), puis retour au coin : la teinte cyan a été mémorisée.
	Mouse(f, 0.f, 169.f, SDL_BUTTON_LEFT, true);
	frame();
	CHECK(color.r < 3 && color.g < 3 && color.b < 3); // dernier pixel du carré : valeur ≈ 0,006
	Mouse(f, 0.f, 169.f, SDL_BUTTON_LEFT, false);
	frame();
	Mouse(f, 169.f, 0.f, SDL_BUTTON_LEFT, true);
	frame();
	CHECK(color.r < 8 && color.g > 247 && color.b > 247);
	CHECK_EQ(color.a, 255);
	Mouse(f, 169.f, 0.f, SDL_BUTTON_LEFT, false);
	frame();
	// Barre de transparence : tout à gauche → alpha ≈ 0.
	Mouse(f, 0.f, 188.f, SDL_BUTTON_LEFT, true);
	frame();
	CHECK(color.a < 8);
	Mouse(f, 0.f, 188.f, SDL_BUTTON_LEFT, false);
	frame();
	// Milieu de la barre alpha : transparence partielle.
	Mouse(f, 200.f, 188.f, SDL_BUTTON_LEFT, true);
	frame();
	CHECK(color.a > 100 && color.a < 155);
	Mouse(f, 200.f, 188.f, SDL_BUTTON_LEFT, false);
	frame();
}

TEST(Pickers_DatePickerNavigationAndClick) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Context u(f.canvas, f.events);
	ui::Date date{2026, 8, 20};
	bool changed = false;
	const sdl3::FRect area{0, 0, 280, 400}; // cases de 40 px ; semaines à partir de y = 64, pas de 34
	const auto frame = [&] { ImmediateFrame(f, u, area, [&] { changed = u.DatePicker("agenda", date); }); };
	const auto click = [&](float x, float y) {
		Mouse(f, x, y, SDL_BUTTON_LEFT, true);
		frame();
		Mouse(f, x, y, SDL_BUTTON_LEFT, false);
		frame();
	};
	frame();
	// Août 2026 commence un samedi : le lundi 10 est la 1re case de la 3e semaine.
	click(20.f, 146.f);
	CHECK(changed);
	CHECK(date == (ui::Date{2026, 8, 10}));
	// Mois suivant (septembre, commence un mardi) : le 1er est la 2e case de la 1re semaine.
	click(265.f, 15.f);
	CHECK(date == (ui::Date{2026, 8, 10})); // naviguer ne change pas la date choisie
	click(60.f, 78.f);
	CHECK(date == (ui::Date{2026, 9, 1}));
}

TEST(Retained_ContextMenu) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	int refreshed = 0, about = 0;
	ui::MenuItem refresh{"Actualiser", "F5", false, false, false, "", [&] { ++refreshed; }};
	ui::MenuItem info{"À propos", "", false, false, false, "", [&] { ++about; }};
	f.Present(ui, ui::Column().Children({
					  ui::Box().Id("desktop").Height(300.f).ContextMenu({refresh, info}).Children({ui::Text("bureau").Id("label")}),
				  }));
	// Clic droit sur un descendant : le menu de l'ancêtre s'ouvre au point du clic.
	Mouse(f, 120.f, 5.f, SDL_BUTTON_RIGHT, true);
	f.canvas.Begin();
	ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
	f.canvas.End();
	REQUIRE(ui.Find("desktop")->openMenu == 0);
	CHECK(Near(ui.Find("desktop")->menuX, 120.f) && Near(ui.Find("desktop")->menuY, 5.f));
	Mouse(f, 120.f, 5.f, SDL_BUTTON_RIGHT, false);
	// Deuxième entrée (26 px par entrée) : « À propos ».
	Mouse(f, 140.f, 5.f + 26.f + 13.f, SDL_BUTTON_LEFT, true);
	f.canvas.Begin();
	ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
	f.canvas.End();
	CHECK_EQ(about, 1);
	CHECK_EQ(refreshed, 0);
	CHECK_EQ(ui.Find("desktop")->openMenu, -1); // refermé après le choix
}

TEST(I18n_TranslatorLoadJson) {
	ui::Translator tr;
	const uint64_t v0 = tr.Version();
	auto loaded = tr.LoadJson(R"({"locale": "en", "language": "English", "strings": {"ok": "Confirm", "tabs.0": "Controls", "n": 3}})");
	REQUIRE(loaded.IsOk());
	CHECK_EQ(loaded.Value(), 2u); // les valeurs non textuelles sont ignorées
	CHECK_EQ(tr.Locale(), std::string("en"));
	CHECK_EQ(tr.Language(), std::string("English"));
	CHECK(tr.Version() > v0);
	CHECK_EQ(tr.Tr("ok"), std::string_view("Confirm"));
	CHECK_EQ(tr.Tr("absent"), std::string_view("absent")); // repli sur la clé
	CHECK(tr.Find("absent") == nullptr);
	// Objet racine sans « strings » : toutes ses chaînes sont des traductions.
	REQUIRE(tr.LoadJson(R"({"ok": "Valider"})").IsOk());
	CHECK_EQ(tr.Tr("ok"), std::string_view("Valider"));
	CHECK(tr.Locale().empty());
	// Erreurs : la table reste intacte.
	CHECK(tr.LoadJson("[1, 2]").IsError());
	CHECK(tr.LoadJson("{ pas du json").IsError());
	CHECK(tr.LoadFile("assets/absent.json").IsError());
	CHECK_EQ(tr.Tr("ok"), std::string_view("Valider"));
}

TEST(I18n_RetainedWidgetsById) {
	Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	ui::Translator en;
	REQUIRE(en.LoadJson(R"({"strings": {
		"ok": "Confirm", "name.placeholder": "Your name", "ok.tooltip": "Save and close",
		"tabs.0": "Controls", "tabs.1": "Data", "choice.1": "Second",
		"menu.0": "File", "menu.0.0": "Open", "menu.0.2": "Quit", "desk.0": "Refresh"}})")
				.IsOk());
	ui::Ui ui(f.canvas, f.events);
	ui.SetTranslator(&en);
	ui::MenuItem open{"Ouvrir", "", false, false, false, "", nullptr}, sep{"", "", true, false, false, "", nullptr},
		quit{"Quitter", "", false, false, false, "", nullptr};
	f.Present(ui, ui::Column().Children({
					  ui::MenuBar().Id("menu").Menus({{"Fichier", {open, sep, quit}}}),
					  ui::Button("Valider").Id("ok").Tooltip("Enregistrer et fermer"),
					  ui::Button("Annuler").Id("cancel"), // aucune traduction : texte des sources
					  ui::LineEdit().Id("name").Placeholder("Votre nom"),
					  ui::TabBar().Id("tabs").Tabs({"Contrôles", "Données"}),
					  ui::ComboBox().Id("choice").Options({"Premier", "Deuxième"}),
					  ui::Box().Id("desk").Height(40.f).ContextMenu({open}),
				  }));
	CHECK_EQ(ui.Find("ok")->text, std::string("Confirm"));
	CHECK_EQ(ui.Find("ok")->tooltip->text, std::string("Save and close"));
	CHECK_EQ(ui.Find("cancel")->text, std::string("Annuler"));
	CHECK_EQ(ui.Find("name")->placeholder, std::string("Your name"));
	CHECK(ui.Find("tabs")->tabs == std::vector<std::string>({"Controls", "Data"}));
	CHECK(ui.Find("choice")->options == std::vector<std::string>({"Premier", "Second"}));
	const ui::Menu &menu = ui.Find("menu")->menus[0];
	CHECK_EQ(menu.title, std::string("File"));
	CHECK_EQ(menu.items[0].label, std::string("Open"));
	CHECK_EQ(menu.items[2].label, std::string("Quit"));
	CHECK_EQ(ui.Find("desk")->menus[0].items[0].label, std::string("Refresh"));

	// Changement de langue : une clé absente rétablit le texte des sources.
	REQUIRE(en.LoadJson(R"({"strings": {"ok": "OK"}})").IsOk());
	f.canvas.Begin();
	ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
	f.canvas.End();
	CHECK_EQ(ui.Find("ok")->text, std::string("OK"));
	CHECK_EQ(ui.Find("name")->placeholder, std::string("Votre nom"));
	CHECK_EQ(ui.Find("tabs")->tabs[0], std::string("Contrôles"));
	CHECK_EQ(ui.Find("menu")->menus[0].title, std::string("Fichier"));
	// Plus de traducteur : tous les textes des sources.
	ui.SetTranslator(nullptr);
	f.canvas.Begin();
	ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
	f.canvas.End();
	CHECK_EQ(ui.Find("ok")->text, std::string("Valider"));
	CHECK_EQ(ui.Find("ok")->tooltip->text, std::string("Enregistrer et fermer"));
}

// Un `Text` enroulé se dessine sur plusieurs lignes, et un enfant à largeur maximale se centre.
TEST(Layout_CenteredParagraphAndMaxWidth) {
	Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	ui::Ui ui(f.canvas, f.events);
	f.Present(ui, ui::Column().Width(400.f).AlignItems(ui::Align::Center).Children({
					  ui::Text("un deux trois").Id("short").WordWrap(),
					  ui::Text("un deux trois quatre cinq six sept huit neuf dix onze douze treize quatorze quinze seize").Id("long").WordWrap(),
					  ui::Box().Id("panel").Width(ui::Length::Pct(100.f)).MaxWidth(200.f).Height(20.f),
				  }));
	const sdl3::FRect brief = ui.Find("short")->bounds, text = ui.Find("long")->bounds, panel = ui.Find("panel")->bounds;
	CHECK_NEAR(brief.x + brief.w * 0.5f, 200.f, 1.f);
	CHECK(brief.w > 40.f && brief.w < 200.f);
	CHECK_NEAR(text.w, 400.f, 1.f);
	CHECK(text.h > brief.h * 1.5f);
	CHECK(ui.Find("long")->textView.lineX.size() >= 2);
	CHECK_NEAR(panel.x, 100.f, 0.5f);
	CHECK_NEAR(panel.w, 200.f, 0.5f);
}

TEST(I18n_RetainedTextsThatAreKeys) {
	Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	ui::Translator en;
	REQUIRE(en.LoadJson(R"({"strings": {"game.title": "Title", "game.tip": "Tip", "game.low": "Low", "by.id": "Identified"}})").IsOk());
	ui::Ui ui(f.canvas, f.events);
	const auto build = [] {
		return ui::Column().Children({
				ui::Column().Id("free").Children({ui::Text("game.title")}),
				ui::Button("game.title").Id("by.id").Tooltip("game.tip"),
				ui::ComboBox().Id("choice").Options({"game.low", "Libre"}),
		});
	};
	ui.SetTranslator(&en, true);
	f.Present(ui, build());
	CHECK_EQ(ui.Find("free")->children[0]->text, std::string("Title"));
	CHECK_EQ(ui.Find("by.id")->text, std::string("Identified")); // l'identifiant l'emporte
	CHECK_EQ(ui.Find("by.id")->tooltip->text, std::string("Tip"));
	CHECK(ui.Find("choice")->options == std::vector<std::string>({"Low", "Libre"}));
	ui.SetTranslator(&en); // par défaut, un texte reste tel quel
	f.Present(ui, build());
	CHECK_EQ(ui.Find("free")->children[0]->text, std::string("game.title"));
}

TEST(Retained_MenuSubMenu) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	bool ran = false;
	ui::MenuItem recent{"Récent", "", false, false, false, "", nullptr};
	recent.children = {
		ui::MenuItem{"Nouveau", "Ctrl+N", false, false, false, "", [&] { ran = true; }},
		ui::MenuItem{"Ouvrir", "", false, false, false, "", nullptr},
	};
	ui::MenuItem quit{"Quitter", "", false, false, false, "", nullptr};
	ui::Ui ui(f.canvas, f.events);
	f.Present(ui, ui::Column().Children({ui::MenuBar().Id("menu").Menus({{"Fichier", {recent, quit}}})}));
	ui::Node *bar = ui.Find("menu").operator->();
	// Le sous-menu est porté par l'item « Récent ».
	REQUIRE(bar->menus[0].items[0].children.size() == 2u);
	CHECK(bar->menus[0].items[0].children[0].label == std::string("Nouveau"));

	const float fs = bar->computed.fontSize;
	const auto frame = [&] {
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
	};
	// Ouvre « Fichier » en cliquant son titre.
	const float titleW = f.canvas.MeasureText("Fichier", fs) + 20.f;
	const float tx = bar->content.x + titleW * 0.5f, ty = bar->content.y + bar->content.h * 0.5f;
	Mouse(f, tx, ty, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, tx, ty, SDL_BUTTON_LEFT, false);
	frame();
	CHECK(bar->openMenu == 0);

	// Clique l'item « Récent » (premier item) : bascule le sous-menu.
	const float px = bar->content.x + 10.f, py = bar->content.Bottom() + 13.f;
	Mouse(f, px, py, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, px, py, SDL_BUTTON_LEFT, false);
	frame();
	CHECK(bar->openSubMenu == 0);

	// Clique « Nouveau » (premier enfant du sous-menu, à droite du menu parent) :
	// l'action se déclenche et le menu se referme.
	const float mw = std::max(120.f, std::max(f.canvas.MeasureText("Récent", fs), f.canvas.MeasureText("Quitter", fs)) + 24.f);
	const float sx = bar->content.x + mw - 4.f + 20.f, sy = bar->content.Bottom() + 13.f;
	Mouse(f, sx, sy, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, sx, sy, SDL_BUTTON_LEFT, false);
	frame();
	CHECK(ran);
	CHECK(bar->openMenu == -1);
	CHECK(bar->openSubMenu == -1);
}

TEST(Retained_SwitchSelectableMenuButton) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	bool sw = false;
	bool selClicked = false, mbClicked = false;
	ui::Ui ui(f.canvas, f.events);
	f.Present(ui, ui::Column().Gap(6.f).Children({
					  ui::Switch("Actif").Bind(sw).Id("sw"),
					  ui::Selectable("Élément").OnClick([&] { selClicked = true; }).Id("sel"),
					  ui::MenuButton("Ouvrir", "Sous-titre").OnClick([&] { mbClicked = true; }).Id("mb"),
				  }));
	const auto frame = [&] {
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
	};
	const auto click = [&](std::string_view id) {
		const sdl3::FRect b = ui.Find(id).Bounds();
		const float cx = b.x + b.w * 0.5f, cy = b.y + b.h * 0.5f;
		Mouse(f, cx, cy, SDL_BUTTON_LEFT, true);
		frame();
		Mouse(f, cx, cy, SDL_BUTTON_LEFT, false);
		frame();
	};

	click("sw");
	CHECK(sw); // l'interrupteur bascule (lié à `sw`)
	click("sw");
	CHECK(!sw);

	click("sel");
	CHECK(selClicked); // la ligne notifie sans basculer elle-même

	click("mb");
	CHECK(mbClicked); // la grande entrée de menu notifie
}

/// Molette simulée (position du pointeur, défilement vertical / horizontal).
void Wheel(Fixture &f, float x, float y, float dx, float dy) {
	SDL_Event e{};
	e.type = SDL_EVENT_MOUSE_WHEEL;
	e.wheel.x = dx;
	e.wheel.y = dy;
	e.wheel.mouse_x = x;
	e.wheel.mouse_y = y;
	SDL_PushEvent(&e);
	SDL_Event m{};
	m.type = SDL_EVENT_MOUSE_MOTION;
	m.motion.x = x;
	m.motion.y = y;
	SDL_PushEvent(&m);
	f.events.Poll();
}

TEST(Retained_TabsScrollWhenTooMany) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	int tab = 0;
	ui::Ui ui(f.canvas, f.events);
	std::vector<std::string> names;
	for (int i = 0; i < 12; ++i)
		names.push_back(std::format("Onglet numéro {}", i));
	std::vector<ui::WidgetBuilder> pages;
	f.Present(ui, ui::Column().Children({ui::TabWidget().Id("tabs").Tabs(names).Bind(tab).Width(300.f).Height(120.f).Children(
					  {ui::Text("a"), ui::Text("b"), ui::Text("c"), ui::Text("d"), ui::Text("e"), ui::Text("f"), ui::Text("g"),
					   ui::Text("h"), ui::Text("i"), ui::Text("j"), ui::Text("k"), ui::Text("l")})}));
	ui::Node *tw = ui.Find("tabs").Get();
	REQUIRE(tw != nullptr);
	const auto frame = [&] {
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
	};
	const float stripY = tw->content.y + (tw->computed.fontSize + 12.f) / 2;
	const auto click = [&](float x) {
		Mouse(f, x, stripY, SDL_BUTTON_LEFT, true);
		frame();
		Mouse(f, x, stripY, SDL_BUTTON_LEFT, false);
		frame();
	};
	// Douze onglets dans 300 px : flèches, défilement ; la flèche droite fait défiler.
	CHECK(tw->scroll.x == 0.f);
	click(tw->content.Right() - 10.f);
	CHECK(tw->scroll.x > 0.f);
	const float afterArrow = tw->scroll.x;
	// La molette sur la barre fait défiler les onglets (et pas la page).
	Wheel(f, tw->content.x + 150.f, stripY, 0.f, -1.f);
	frame();
	f.events.Poll(); // fin de l'évènement de molette (l'application interroge chaque image)
	CHECK(tw->scroll.x > afterArrow);
	// Onglet actif changé par le programme : amené dans la zone visible (dernier, puis premier).
	tab = 11;
	frame();
	frame();
	CHECK(tw->scroll.x > afterArrow);
	tab = 0;
	frame();
	frame();
	CHECK(tw->scroll.x == 0.f);
	// Clic sur un onglet visible : il devient actif.
	click(tw->content.x + 24.f + 20.f);
	CHECK(tab == 0);
	// Peu d'onglets : largeurs égales, aucun défilement.
	int other = 0;
	ui::Ui few(f.canvas, f.events);
	f.Present(few, ui::Column().Children({ui::TabWidget().Id("few").Tabs({"Un", "Deux"}).Bind(other).Width(300.f).Height(80.f).Children(
					   {ui::Text("1"), ui::Text("2")})}));
	ui::Node *fw = few.Find("few").Get();
	REQUIRE(fw != nullptr);
	Mouse(f, fw->content.x + 225.f, fw->content.y + 10.f, SDL_BUTTON_LEFT, true);
	f.canvas.Begin();
	few.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
	f.canvas.End();
	Mouse(f, fw->content.x + 225.f, fw->content.y + 10.f, SDL_BUTTON_LEFT, false);
	f.canvas.Begin();
	few.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
	f.canvas.End();
	CHECK(other == 1);
	CHECK(fw->scroll.x == 0.f);
}

TEST(Retained_HiddenTabsDoNotCapturePointer) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	int tab = 0;
	ui::Ui ui(f.canvas, f.events);
	// Trois onglets, chacun portant un bouton : quand un onglet cesse d'être actif, sa page
	// garde les bornes de son dernier passage, qui chevauchent exactement celles de l'onglet
	// actif (même corps de TabWidget).
	f.Present(ui, ui::TabWidget().Id("tabs").Tabs({"A", "B", "C"}).Bind(tab).Children({
					  ui::Column().Id("page-a").Children({ui::Button("A").Id("btn-a")}),
					  ui::Column().Id("page-b").Children({ui::Button("B").Id("btn-b")}),
					  ui::Column().Id("page-c").Children({ui::Button("C").Id("btn-c")}),
				  }));
	const auto frame = [&] {
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
	};
	// Passe par C puis revient à A : la page C (masquée) garde les bornes de son bouton,
	// au même endroit que celui de la page A (active).
	tab = 2;
	frame();
	frame();
	tab = 0;
	frame();
	frame();
	const ui::Widget active = ui.Find("btn-a"), hidden = ui.Find("btn-c");
	REQUIRE(active && hidden);
	const sdl3::FRect ba = active.Bounds(), bc = hidden.Bounds();
	REQUIRE(ba.w > 0.f && bc.w > 0.f); // les deux ont des bornes (le masqué : périmées)
	CHECK(Near(ba.x, bc.x) && Near(ba.y, bc.y)); // même emplacement
	// Pointeur au centre : seul le bouton de l'onglet actif est survolé, pas celui du masqué.
	const float cx = ba.x + ba.w / 2.f, cy = ba.y + ba.h / 2.f;
	SDL_Event m{};
	m.type = SDL_EVENT_MOUSE_MOTION;
	m.motion.x = cx;
	m.motion.y = cy;
	SDL_PushEvent(&m);
	f.events.Poll();
	frame();
	CHECK(active.Hovered());
	CHECK(!hidden.Hovered());
}

TEST(Retained_ToolGroupsScrollHorizontally) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	int clicks = 0;
	ui::Ui ui(f.canvas, f.events);
	std::vector<ui::WidgetBuilder> tools;
	ui::WidgetBuilder row = ui::Row().Id("row");
	for (int g = 0; g < 8; ++g) {
		ui::WidgetBuilder group = ui::ToolGroup(std::format("Groupe à légende assez longue {}", g)).Id(std::format("g{}", g));
		for (int t = 0; t < 3; ++t)
			group.Child(ui::ToolButton(char32_t(0xE145)).Width(32.f).Height(32.f).Id(std::format("t{}{}", g, t)).OnClick([&] { ++clicks; }).Tooltip("outil"));
		row.Child(std::move(group));
	}
	f.Present(ui, ui::Column().Children({ui::Scroll().Id("ribbon").Width(400.f).Height(90.f).Child(std::move(row)),
										 ui::Custom([](sdl3::Canvas &, const sdl3::FRect &) {}).Id("overlay").PassThrough().Height(1.f)}));
	ui::Node *scroll = ui.Find("ribbon").Get(), *g0 = ui.Find("g0").Get();
	REQUIRE(scroll && g0);
	// Un groupe est au moins aussi large que sa légende ; le ruban, plus large que la zone.
	CHECK(g0->bounds.w >= f.canvas.MeasureText("Groupe à légende assez longue 0", 11.f));
	CHECK(scroll->scroll.contentW > scroll->content.w);
	CHECK(scroll->scroll.contentH <= scroll->content.h + 0.5f);
	// Seulement trop large : la molette verticale fait défiler en largeur.
	const auto frame = [&] {
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
	};
	Wheel(f, scroll->content.x + 50.f, scroll->content.y + 20.f, 0.f, -1.f);
	frame();
	f.events.Poll();
	CHECK(scroll->scroll.x > 0.f);
	CHECK(scroll->scroll.y == 0.f);
	// Bouton d'outil : clic, état actif, barre de couleur, info-bulle remplaçable.
	ui::Widget tool = ui.Find("t00");
	tool.SetChecked(true).SetSwatch(sdl3::Color::RED()).SetTooltip("autre").SetIcon(char32_t(0xE14C));
	REQUIRE(tool.Get()->tooltip != nullptr);
	CHECK(tool.Get()->tooltip->text == "autre");
	CHECK(tool.Get()->icon == char32_t(0xE14C));
	scroll->scroll.x = 0.f;
	frame();
	const sdl3::FRect b = tool.Bounds();
	Mouse(f, b.x + b.w / 2, b.y + b.h / 2, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, b.x + b.w / 2, b.y + b.h / 2, SDL_BUTTON_LEFT, false);
	frame();
	CHECK(clicks == 1);
}

TEST(Retained_PassThroughLayerLetsClicksThrough) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	bool clicked = false;
	ui::Ui ui(f.canvas, f.events);
	// Calque plein écran (position absolue, dessiné par-dessus) transparent au pointeur.
	f.Present(ui, ui::Box().Width(kW).Height(kH).Children({
					  ui::Button("Dessous").Id("below").Width(120.f).Height(30.f).OnClick([&] { clicked = true; }),
					  ui::Custom([](sdl3::Canvas &, const sdl3::FRect &) {}).Id("layer").PassThrough().Position(ui::Position::Absolute)
						  .Left(0.f).Top(0.f).Width(kW).Height(kH),
				  }));
	const sdl3::FRect b = ui.Find("below").Bounds();
	const auto frame = [&] {
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
	};
	Mouse(f, b.x + 10.f, b.y + 10.f, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, b.x + 10.f, b.y + 10.f, SDL_BUTTON_LEFT, false);
	frame();
	CHECK(clicked);
}

TEST(Retained_EllipsisSelectableYields) {
	Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou police indisponible");
	ui::Ui ui(f.canvas, f.events);
	const auto list = [](const char *text) {
		return ui::Scroll().Id("list").Width(200.f).Height(100.f).Child(
			ui::Row().Id("row").Children({ui::Selectable(text).Id("name").Grow().Ellipsis(), ui::ToolButton(char32_t(0xE5CD)).Id("close").Width(22.f).Height(22.f).Shrink(0.f)}));
	};
	f.Present(ui, list("Un nom de banque bien trop long pour cette liste étroite"));
	CHECK(Near(ui.Find("row").Bounds().w, 200.f)); // pas de défilement horizontal
	CHECK(Near(ui.Find("close").Bounds().Right(), 200.f));
	f.Present(ui, list("Court"));
	CHECK(Near(ui.Find("name").Bounds().w, 178.f));
}

TEST(Retained_ScrollbarArrows) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::TableModel model;
	model.rowCount = [] { return size_t(50); };
	model.text = [](size_t, size_t) { return std::string("Ligne"); };
	ui::Ui ui(f.canvas, f.events);
	f.Present(ui, ui::Column().Children({ui::ListView().Id("lv").Model(model).Height(100.f)}));
	ui::Node *lv = ui.Find("lv").Get();
	REQUIRE(lv != nullptr);
	REQUIRE(lv->scroll.contentH > lv->content.h); // barre verticale présente

	// Piste verticale : à droite (épaisseur 12, marges 2), flèches aux extrémités.
	const float trackX = lv->content.Right() - 14.f;
	const float trackY = lv->content.y + 2.f;
	const float trackH = lv->content.h - 4.f;
	const float arrow = std::min(12.f, trackH / 3.f);
	const float cx = trackX + 6.f;

	const auto frame = [&] {
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
	};
	// Flèche bas : un pas (40 px) vers le bas.
	Mouse(f, cx, trackY + trackH - arrow * 0.5f, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, cx, trackY + trackH - arrow * 0.5f, SDL_BUTTON_LEFT, false);
	frame();
	CHECK_NEAR(lv->scroll.y, 40.f, 1.f);
	// Flèche haut : retour au début.
	Mouse(f, cx, trackY + arrow * 0.5f, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, cx, trackY + arrow * 0.5f, SDL_BUTTON_LEFT, false);
	frame();
	CHECK_NEAR(lv->scroll.y, 0.f, 1.f);
}

TEST(Layout_TextClippedToParent) {
	Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	ui::Ui ui(f.canvas, f.events);
	// Texte blanc bien plus large que sa rangée de 60 px, et bouton étroit au libellé long.
	f.Present(ui, ui::Column().Children({
					  ui::Row().Width(60.f).Height(30.f).Children({ui::Text("Un texte beaucoup trop long pour sa boîte").Color(sdl3::Rgba(255, 255, 255))}),
					  ui::Button("Libellé de bouton trop long").Width(50.f).Height(30.f).Color(sdl3::Rgba(255, 255, 255)),
				  }));
	auto pixels = f.renderer->ReadPixels();
	REQUIRE(pixels.IsOk());
	const auto lit = [&](int x0, int x1, int y0, int y1) {
		for (int y = y0; y < y1; ++y)
			for (int x = x0; x < x1; ++x)
				if (const auto p = pixels.Value().ReadPixel(x, y); p.IsSome() && (p.Value().r > 40 || p.Value().g > 40 || p.Value().b > 40))
					return true;
		return false;
	};
	CHECK(lit(0, 60, 0, 30));	  // le début du texte est dessiné…
	CHECK(!lit(62, 400, 0, 30));  // … mais rien au-delà de la rangée
	CHECK(!lit(52, 400, 31, 60)); // ni au-delà du bouton
}

TEST(NodeGraph_EditorDragCreatesAndDetachesLinks) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Context u(f.canvas, f.events);
	ui::NodeGraph graph;
	const uint32_t a = graph.AddNode("v", "A", {20, 20}).id;
	const uint32_t aOut = graph.AddOutput(a, "sortie");
	const uint32_t b = graph.AddNode("v", "B", {300, 20}).id;
	const uint32_t bIn = graph.AddInput(b, "entrée");
	ui::NodeGraphEditor editor;
	const sdl3::FRect area{0, 0, 600, 400};
	int changes = 0;
	editor.callbacks.onChanged = [&] { ++changes; };
	const auto frame = [&] { ImmediateFrame(f, u, area, [&] { editor.Draw(u, area, graph); }); };
	frame();
	const ui::GraphPoint from = editor.PinPosition(graph, *graph.FindPin(aOut));
	const ui::GraphPoint to = editor.PinPosition(graph, *graph.FindPin(bIn));
	// Glisser de la sortie de A à l'entrée de B : un lien.
	Mouse(f, from.x, from.y, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, to.x, to.y, SDL_BUTTON_LEFT, false);
	frame();
	REQUIRE(graph.Links().size() == 1u);
	CHECK_EQ(graph.LinkInto(bIn)->from, aOut);
	CHECK(changes >= 1);
	// Glisser depuis l'entrée reliée vers le vide : le lien est détaché.
	Mouse(f, to.x, to.y, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, 200.f, 300.f, SDL_BUTTON_LEFT, false);
	frame();
	CHECK(graph.Links().empty());
	// Glisser un en-tête déplace le nœud.
	const float x0 = graph.FindNode(b)->pos.x;
	Mouse(f, 310.f, 30.f, SDL_BUTTON_LEFT, true);
	frame();
	SDL_Event motion{};
	motion.type = SDL_EVENT_MOUSE_MOTION;
	motion.motion.x = 360.f;
	motion.motion.y = 30.f;
	SDL_PushEvent(&motion);
	f.events.Poll();
	frame();
	Mouse(f, 360.f, 30.f, SDL_BUTTON_LEFT, false);
	frame();
	CHECK(std::abs(graph.FindNode(b)->pos.x - (x0 + 50.f)) < 1.f);
}

TEST(PlotView_AutoFitAndInteractions) {
	ui::PlotView plot;
	ui::PlotLayer &bars = plot.Series("barres", ui::PlotStyle::Bars);
	bars.y = {2.f, 5.f, 3.f};
	ui::PlotLayer &candles = plot.Series("cours", ui::PlotStyle::Candles);
	candles.x = {0.f, 1.f, 2.f};
	candles.open = {10.f, 11.f, 9.f};
	candles.close = {11.f, 9.f, 12.f};
	candles.high = {12.f, 11.5f, 13.f};
	candles.low = {9.5f, 8.f, 8.5f};
	ui::PlotLayer &temp = plot.Series("température", ui::PlotStyle::Line);
	temp.y = {100.f, 300.f, 200.f};
	temp.secondaryAxis = true;
	plot.AutoFit();
	CHECK(plot.yMin <= 0.f);	 // les barres partent de 0
	CHECK(plot.yMax >= 13.f);	 // haut des chandeliers
	CHECK(plot.xMin <= -0.5f && plot.xMax >= 2.5f); // demi-barre de marge
	CHECK(plot.y2Min <= 100.f && plot.y2Max >= 300.f && plot.y2Min > 0.f); // axe secondaire séparé

	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Context u(f.canvas, f.events);
	const sdl3::FRect area{0, 0, 500, 300};
	const auto frame = [&] { ImmediateFrame(f, u, area, [&] { plot.Draw(u, area); }); };
	frame();
	// Molette au centre du graphique : zoom avant sur les deux axes.
	const float spanX = plot.xMax - plot.xMin, spanY = plot.yMax - plot.yMin;
	SDL_Event motion{};
	motion.type = SDL_EVENT_MOUSE_MOTION;
	motion.motion.x = 250.f;
	motion.motion.y = 150.f;
	SDL_PushEvent(&motion);
	SDL_Event wheel{};
	wheel.type = SDL_EVENT_MOUSE_WHEEL;
	wheel.wheel.y = 2.f;
	SDL_PushEvent(&wheel);
	f.events.Poll();
	frame();
	CHECK(plot.xMax - plot.xMin < spanX * 0.8f);
	CHECK(plot.yMax - plot.yMin < spanY * 0.8f);
	// Double-clic : retour à l'ajustement automatique.
	for (int i = 0; i < 2; ++i) {
		Mouse(f, 250.f, 150.f, SDL_BUTTON_LEFT, true);
		frame();
		Mouse(f, 250.f, 150.f, SDL_BUTTON_LEFT, false);
		frame();
	}
	CHECK(std::abs((plot.xMax - plot.xMin) - spanX) < 0.01f);
	// Clic sur la première entrée de la légende (en haut à gauche du tracé) : série masquée.
	Mouse(f, 70.f, 30.f, SDL_BUTTON_LEFT, true);
	frame();
	CHECK(!plot.Layers()[0].visible);
}

TEST(PlotView_BarsAndAreasArePainted) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Context u(f.canvas, f.events);
	ui::PlotView plot;
	plot.legend = false;
	ui::PlotLayer &bars = plot.Series("barres", ui::PlotStyle::Bars, sdl3::Rgba(255, 0, 0));
	for (int i = 1; i <= 6; ++i)
		bars.x.push_back(float(i)), bars.y.push_back(float(i));
	const sdl3::FRect area{0, 0, 400, 300};
	ImmediateFrame(f, u, area, [&] { plot.Draw(u, area); });
	auto pixels = f.renderer->ReadPixels();
	REQUIRE(pixels.IsOk());
	int red = 0;
	for (int y = 0; y < 300; y += 2)
		for (int x = 0; x < 400; x += 2)
			if (const auto p = pixels.Value().ReadPixel(x, y); p.IsSome() && p.Value().r > 200 && p.Value().g < 60)
				++red;
	CHECK(red > 500); // six barres pleines
}

TEST(Menus_StayOpenUntilChosen) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Context u(f.canvas, f.events);
	// ── Menu contextuel de l'éditeur de nœuds ──
	ui::NodeGraph graph;
	ui::NodeGraphEditor editor;
	int added = 0;
	editor.callbacks.canvasMenu = [&](ui::GraphPoint) {
		return std::vector<ui::GraphMenuItem>{{"Ajouter", [&] { ++added; }, ""}, {"Autre", [] {}, ""}};
	};
	const sdl3::FRect area{0, 0, 600, 400};
	const auto graphFrame = [&] { ImmediateFrame(f, u, area, [&] { editor.Draw(u, area, graph); }); };
	graphFrame();
	Mouse(f, 200.f, 150.f, SDL_BUTTON_RIGHT, true); // ouvre le menu du fond
	graphFrame();
	Mouse(f, 200.f, 150.f, SDL_BUTTON_RIGHT, false);
	for (int i = 0; i < 5; ++i)
		graphFrame(); // le menu reste affiché (aucune action exécutée)
	CHECK_EQ(added, 0);
	Mouse(f, 220.f, 150.f + 4.f + 13.f, SDL_BUTTON_LEFT, true); // première entrée
	graphFrame();
	CHECK_EQ(added, 1);
	Mouse(f, 220.f, 150.f + 4.f + 13.f, SDL_BUTTON_LEFT, false);
	graphFrame();

	// ── Liste déroulante d'un Choice ──
	const std::array<std::string_view, 3> options = {"Hann", "Hamming", "Blackman"};
	int index = 0, clicksBelow = 0;
	const sdl3::FRect choice{20, 20, 200, 30};
	const auto choiceFrame = [&] {
		ImmediateFrame(f, u, {0, 0, 400, 300}, [&] {
			u.Choice(choice, "window", index, options);
			if (u.ButtonAt({20, 60, 200, 30}, "dessous")) // sous la liste : ne doit pas recevoir le clic
				++clicksBelow;
		});
	};
	Mouse(f, 120.f, 35.f, SDL_BUTTON_LEFT, true);
	choiceFrame();
	Mouse(f, 120.f, 35.f, SDL_BUTTON_LEFT, false);
	choiceFrame(); // relâché sur la valeur : la liste s'ouvre
	for (int i = 0; i < 3; ++i)
		choiceFrame();
	// Deuxième ligne de la liste (sous le Choice, lignes de rowHeight − 4 = 26 px).
	const float row = u.Style().rowHeight - 4.f;
	Mouse(f, 120.f, 52.f + row * 1.5f, SDL_BUTTON_LEFT, true);
	choiceFrame();
	Mouse(f, 120.f, 52.f + row * 1.5f, SDL_BUTTON_LEFT, false);
	choiceFrame();
	CHECK_EQ(index, 1); // « Hamming »
	CHECK_EQ(clicksBelow, 0);
}

TEST(MenuBar_OpenSwitchPickAndClose) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Context u(f.canvas, f.events);
	const ui::MenuEntry file[] = {{"Nouveau", "Ctrl+N"}, {""}, {"Quitter", "Ctrl+Q"}};
	const ui::MenuEntry edit[] = {{"Annuler", "Ctrl+Z", false}, {"Tout sélectionner", "Ctrl+A"}};
	const ui::BarMenu menus[] = {{"Fichier", file}, {"Édition", edit}};
	ui::MenuChoice chosen;
	int clicksBelow = 0;
	const auto frame = [&] {
		ImmediateFrame(f, u, {0, 0, 500, 300}, [&] {
			if (const ui::MenuChoice m = u.MenuBar({0, 0, 500, 30}, menus); m.menu >= 0)
				chosen = m;
			if (u.ButtonAt({10, 40, 300, 200}, "dessous")) // sous le menu ouvert : jamais cliqué
				++clicksBelow;
		});
	};
	frame();
	Mouse(f, 20.f, 15.f, SDL_BUTTON_LEFT, true); // ouvre « Fichier »
	frame();
	Mouse(f, 20.f, 15.f, SDL_BUTTON_LEFT, false);
	frame();
	CHECK(u.MenuOpen());
	// Survol de « Édition » : le menu bascule sans clic.
	const float editX = 4.f + f.canvas.MeasureText("Fichier", u.Style().fontSize - 1.f) + 20.f + 2.f + 10.f;
	Mouse(f, editX, 15.f, 0, false);
	frame();
	frame();
	CHECK(u.MenuOpen());
	// Entrée désactivée (« Annuler ») : sans effet ; « Tout sélectionner » : choisie.
	const float rowH = u.Style().rowHeight - 4.f;
	Mouse(f, editX + 20.f, 30.f + 1.f + 4.f + rowH * 0.5f, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, editX + 20.f, 30.f + 1.f + 4.f + rowH * 0.5f, SDL_BUTTON_LEFT, false);
	frame();
	CHECK_EQ(chosen.menu, -1);
	Mouse(f, editX + 20.f, 30.f + 1.f + 4.f + rowH * 1.5f, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, editX + 20.f, 30.f + 1.f + 4.f + rowH * 1.5f, SDL_BUTTON_LEFT, false);
	frame();
	CHECK(chosen.Is(1, 1));
	CHECK(!u.MenuOpen());
	CHECK_EQ(clicksBelow, 0);
	// Réouverture puis clic ailleurs : fermé sans choix.
	chosen = {};
	Mouse(f, 20.f, 15.f, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, 20.f, 15.f, SDL_BUTTON_LEFT, false);
	frame();
	Mouse(f, 450.f, 280.f, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, 450.f, 280.f, SDL_BUTTON_LEFT, false);
	frame();
	CHECK(!u.MenuOpen());
	CHECK_EQ(chosen.menu, -1);
}

TEST(Text_KeypadDigitsWithoutDuplicates) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("évènements SDL indisponibles");
	Key(f, SDLK_KP_7, SDL_KMOD_NUM); // aucun évènement de saisie : le chiffre est ajouté
	CHECK(f.events.TextInput() == "7");
	SDL_Event down{};
	down.type = SDL_EVENT_KEY_DOWN;
	down.key.key = SDLK_KP_3;
	down.key.mod = SDL_KMOD_NUM;
	down.key.down = true;
	SDL_PushEvent(&down);
	SDL_Event text{};
	text.type = SDL_EVENT_TEXT_INPUT;
	text.text.text = "3";
	SDL_PushEvent(&text);
	f.events.Poll();
	CHECK(f.events.TextInput() == "3"); // fourni par SDL : pas de doublon
	Key(f, SDLK_KP_7, SDL_KMOD_NONE);	// sans Verr. num. : touche de déplacement, pas de chiffre
	CHECK(f.events.TextInput().empty());
}

TEST(Text_ImmediateFieldEditing) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Context u(f.canvas, f.events);
	std::string value = "Bonjour";
	bool submitted = false;
	const sdl3::FRect field{20, 20, 300, 30};
	const auto frame = [&] { ImmediateFrame(f, u, {0, 0, 400, 300}, [&] { u.TextInputAt(field, "champ", value, &submitted); }); };
	frame();
	Mouse(f, 300.f, 35.f, SDL_BUTTON_LEFT, true); // focus, curseur en fin de texte
	frame();
	Mouse(f, 300.f, 35.f, SDL_BUTTON_LEFT, false);
	frame();
	CHECK(u.HasFocus("champ"));
	Type(f, " 12");
	frame();
	Key(f, SDLK_KP_5, SDL_KMOD_NUM); // chiffre du pavé numérique
	frame();
	CHECK(value == "Bonjour 125");
	Key(f, SDLK_LEFT, SDL_KMOD_CTRL); // mot précédent
	frame();
	Key(f, SDLK_END, SDL_KMOD_SHIFT); // sélection jusqu'à la fin
	frame();
	REQUIRE(u.EditState("champ") != nullptr);
	CHECK(u.EditState("champ")->Selected(value) == "125");
	Type(f, "42"); // la frappe remplace la sélection
	frame();
	CHECK(value == "Bonjour 42");
	Key(f, SDLK_HOME);
	frame();
	Key(f, SDLK_DELETE, SDL_KMOD_CTRL); // supprime le mot suivant
	frame();
	CHECK(value == "42");
	Key(f, SDLK_A, SDL_KMOD_CTRL);
	frame();
	CHECK(u.EditState("champ")->Selected(value) == "42");
	Key(f, SDLK_BACKSPACE);
	frame();
	CHECK(value.empty());
	Key(f, SDLK_KP_ENTER);
	frame();
	CHECK(submitted);
}

TEST(Text_KeyRepeatIsPaced) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Context u(f.canvas, f.events);
	std::string value = "abcdefghij";
	const sdl3::FRect field{20, 20, 300, 30};
	const auto frame = [&] { ImmediateFrame(f, u, {0, 0, 400, 300}, [&] { u.TextInputAt(field, "champ", value); }); };
	frame();
	Mouse(f, 300.f, 35.f, SDL_BUTTON_LEFT, true); // focus, curseur en fin de texte
	frame();
	Mouse(f, 300.f, 35.f, SDL_BUTTON_LEFT, false);
	frame();
	REQUIRE(u.HasFocus("champ"));
	REQUIRE(u.EditState("champ") != nullptr);
	u.EditState("champ")->repeatDelay = 0.10f;
	u.EditState("champ")->repeatInterval = 0.05f;

	KeyDown(f, SDLK_BACKSPACE); // premier appui : suppression immédiate
	frame();
	CHECK(value == "abcdefghi");

	// Maintien : 5 évènements de répétition (5 × 0,016 s = 0,08 s < 0,10 s) ne
	// doivent rien supprimer de plus — la cadence de l'application prime sur la
	// répétition (trop rapide) du système.
	for (int i = 0; i < 5; ++i) {
		KeyDown(f, SDLK_BACKSPACE, true);
		frame();
	}
	CHECK(value == "abcdefghi");

	// Après le délai, la répétition reprend, mais à cadence limitée : 30 images
	// (0,48 s) ne suppriment qu'une poignée de caractères, pas un par évènement.
	for (int i = 0; i < 30; ++i) {
		KeyDown(f, SDLK_BACKSPACE, true);
		frame();
	}
	CHECK(value.size() >= 1); // il reste du texte (pas d'effacement en rafale)
	CHECK(value.size() < 9);	 // la répétition a bien repris après le délai

	KeyUp(f, SDLK_BACKSPACE);
	frame();
}

TEST(Text_ImmediateTextAreaAndLabels) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Context u(f.canvas, f.events);
	std::string notes = "a";
	const sdl3::FRect area{20, 60, 300, 120};
	const auto frame = [&] {
		ImmediateFrame(f, u, {0, 0, 400, 300}, [&] {
			u.Label("Libellé sélectionnable");
			u.TextArea(area, "notes", notes);
		});
	};
	frame();
	Mouse(f, 300.f, 170.f, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, 300.f, 170.f, SDL_BUTTON_LEFT, false);
	frame();
	Key(f, SDLK_RETURN); // nouvelle ligne
	frame();
	Type(f, "b");
	frame();
	Key(f, SDLK_PAGEUP); // première ligne, même colonne
	frame();
	Key(f, SDLK_HOME);
	frame();
	Type(f, "0");
	frame();
	CHECK(notes == "0a\nb");
	Key(f, SDLK_ESCAPE);
	frame();
	CHECK(!u.HasFocus("notes"));
	// Libellé : glisser du début du texte jusqu'à sa fin le sélectionne.
	const float lh = f.canvas.LineHeight(u.Style().fontSize);
	const float y = (std::max(lh, u.Style().rowHeight * 0.75f)) * 0.5f;
	Mouse(f, 1.f, y, SDL_BUTTON_LEFT, true);
	frame();
	SDL_Event move{};
	move.type = SDL_EVENT_MOUSE_MOTION;
	move.motion.x = 1.f + f.canvas.MeasureText("Libellé", u.Style().fontSize);
	move.motion.y = y;
	SDL_PushEvent(&move);
	f.events.Poll();
	frame();
	Mouse(f, move.motion.x, y, SDL_BUTTON_LEFT, false);
	frame();
	CHECK(u.HasTextSelection());
	CHECK(u.WantsKeyboard()); // Ctrl+C / Ctrl+A reviennent au texte sélectionné
	Mouse(f, 390.f, 290.f, SDL_BUTTON_LEFT, true); // appui ailleurs : désélection
	frame();
	Mouse(f, 390.f, 290.f, SDL_BUTTON_LEFT, false);
	frame();
	CHECK(!u.HasTextSelection());
}

TEST(Text_RetainedLineEditAndTextArea) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	std::string name = "abc", body = "x";
	int submits = 0;
	// Arbre monté une fois : le focus et le curseur vivent dans ses nœuds.
	ui.Root(ui::Column().Gap(8.f).Children({
		ui::LineEdit().Id("nom").Bind(name).Width(240.f).Height(30.f).OnSubmit([&] { ++submits; }),
		ui::TextArea().Id("corps").Bind(body).Width(240.f).Height(90.f),
		ui::Text("Texte statique").Id("statique"),
	}));
	const auto frame = [&] {
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
	};
	frame();
	frame();
	const sdl3::FRect nameBox = ui.Find("nom").Bounds();
	Mouse(f, nameBox.Right() - 4.f, nameBox.y + nameBox.h * 0.5f, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, nameBox.Right() - 4.f, nameBox.y + nameBox.h * 0.5f, SDL_BUTTON_LEFT, false);
	frame();
	Type(f, "d1");
	frame();
	Key(f, SDLK_KP_2, SDL_KMOD_NUM);
	frame();
	CHECK(name == "abcd12");
	Key(f, SDLK_HOME, SDL_KMOD_SHIFT); // tout jusqu'au début
	frame();
	Key(f, SDLK_RIGHT, SDL_KMOD_SHIFT); // le curseur avance : sélection « bcd12 »
	frame();
	Key(f, SDLK_DELETE);
	frame();
	CHECK(name == "a");
	Key(f, SDLK_RETURN);
	frame();
	CHECK_EQ(submits, 1);
	const sdl3::FRect bodyBox = ui.Find("corps").Bounds();
	Mouse(f, bodyBox.Right() - 4.f, bodyBox.y + 6.f, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, bodyBox.Right() - 4.f, bodyBox.y + 6.f, SDL_BUTTON_LEFT, false);
	frame();
	Key(f, SDLK_RETURN);
	frame();
	Type(f, "y");
	frame();
	Key(f, SDLK_UP);
	frame();
	Key(f, SDLK_HOME);
	frame();
	Type(f, ">");
	frame();
	CHECK(body == ">x\ny");
}

TEST(Text_CodeEditors) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	auto rules = std::make_shared<ui::SyntaxRules>();
	rules->keywords = {"fn"};
	// Interface retenue : fabrique ui::CodeEditor() liée à une chaîne.
	ui::Ui ui(f.canvas, f.events);
	std::string code = "fn f() {";
	ui.Root(ui::Column().Children({ui::CodeEditor().Id("code").Bind(code).Syntax(rules).ErrorLine(1).Width(400.f).Height(200.f)}));
	const auto frame = [&] {
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
	};
	frame();
	frame();
	const sdl3::FRect box = ui.Find("code").Bounds();
	Mouse(f, box.Right() - 4.f, box.y + 8.f, SDL_BUTTON_LEFT, true); // fin de la première ligne
	frame();
	Mouse(f, box.Right() - 4.f, box.y + 8.f, SDL_BUTTON_LEFT, false);
	frame();
	Key(f, SDLK_RETURN); // indentation automatique
	frame();
	Type(f, "x");
	frame();
	Key(f, SDLK_RETURN);
	frame();
	Type(f, "}"); // « } » retire le cran
	frame();
	CHECK(code == "fn f() {\n\tx\n}");
	Key(f, SDLK_A, SDL_KMOD_CTRL);
	frame();
	Key(f, SDLK_TAB); // sélection sur plusieurs lignes : indentées
	frame();
	CHECK(code == "\tfn f() {\n\t\tx\n\t}");
	Key(f, SDLK_TAB, SDL_KMOD_SHIFT);
	frame();
	CHECK(code == "fn f() {\n\tx\n}");
	// Interface immédiate : clic dans la marge des numéros → ligne entière sélectionnée.
	ui::Context u(f.canvas, f.events);
	std::string text = "a\nbb\nc";
	const sdl3::FRect area{20, 20, 300, 150};
	ui::CodeEditorOptions options;
	options.syntax = rules.get();
	const auto immediate = [&] { ImmediateFrame(f, u, {0, 0, 400, 300}, [&] { u.CodeEditor(area, "imm", text, options); }); };
	immediate();
	const float lh = f.canvas.LineHeight(u.Style().fontSize - 1.f, sdl3::CanvasFont::Mono);
	Mouse(f, area.x + 4.f, area.y + 4.f + lh * 1.5f, SDL_BUTTON_LEFT, true);
	immediate();
	Mouse(f, area.x + 4.f, area.y + 4.f + lh * 1.5f, SDL_BUTTON_LEFT, false);
	immediate();
	REQUIRE(u.EditState("imm") != nullptr);
	CHECK(u.EditState("imm")->Selected(text) == "bb\n");
}

// Barres et molette de l'éditeur de code : la vue reste où on l'a mise, et ne suit que le curseur qui bouge.
TEST(Text_CodeEditorScrolls) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	std::string code = "{ \"long\": \"" + std::string(200, 'x') + "\",\n";
	for (int i = 0; i < 60; ++i)
		code += std::format("\"k{}\": {},\n", i, i);
	const std::string original = code;
	ui.Root(ui::Column().Children({ui::CodeEditor().Id("code").Bind(code).Syntax(ui::JsonSyntax()).Width(400.f).Height(200.f)}));
	const auto frame = [&] {
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
	};
	frame();
	frame();
	const auto scroll = [&] { return ui.Find("code").Peek()->scroll; };
	CHECK(scroll().contentH > 200.f && scroll().contentW > 400.f);
	const sdl3::FRect box = ui.Find("code").Bounds();
	const auto click = [&](float x, float y) {
		for (const bool down : {true, false}) {
			Mouse(f, x, y, SDL_BUTTON_LEFT, down);
			frame();
		}
	};
	click(box.x + 80.f, box.y + 30.f); // curseur dans le texte
	const size_t cursor = ui.Find("code").Peek()->textEdit.cursor;
	click(box.Right() - 8.f, box.Bottom() - 40.f); // piste de la barre verticale : une page
	const float down = scroll().y;
	CHECK(down > 50.f);
	frame();
	frame();
	CHECK_EQ(scroll().y, down); // la vue ne revient pas au curseur
	CHECK_EQ(ui.Find("code").Peek()->textEdit.cursor, cursor);
	click(box.Right() - 60.f, box.Bottom() - 8.f); // barre horizontale
	CHECK(scroll().x > 50.f);
	Type(f, "z"); // la frappe ramène au curseur
	frame();
	CHECK(scroll().y < down);
	CHECK(code != original);
	Type(f, "y");
	frame();
	Key(f, SDLK_Z, SDL_KMOD_CTRL); // les deux lettres en une étape
	frame();
	CHECK(code == original);
	Key(f, SDLK_Y, SDL_KMOD_CTRL);
	frame();
	CHECK(code.find("zy") != std::string::npos);
}

TEST(Immediate_WidgetsOverAClickableRow) {
	// Ligne cliquable (Interact) portant un bouton et un champ dessinés par-dessus, comme les
	// boutons Afficher / Verrouiller d'une arborescence ou Renommer d'une carte : le widget du
	// dessus reçoit le clic, la ligne seulement en dehors de lui.
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Context u(f.canvas, f.events);
	const sdl3::FRect row{20, 20, 400, 40}, button{330, 26, 80, 28}, field{120, 26, 180, 28};
	int rowClicks = 0, buttonClicks = 0;
	std::string text = "nom";
	const auto frame = [&] {
		ImmediateFrame(f, u, {0, 0, 500, 300}, [&] {
			rowClicks += u.Interact(u.MakeId("row"), row).leftClicked ? 1 : 0;
			buttonClicks += u.ButtonAt(button, "Bouton") ? 1 : 0;
			u.TextInputAt(field, "champ", text);
		});
	};
	const auto move = [&](float x, float y) {
		SDL_Event e{};
		e.type = SDL_EVENT_MOUSE_MOTION;
		e.motion.x = x;
		e.motion.y = y;
		SDL_PushEvent(&e);
		f.events.Poll();
	};
	const auto click = [&](float x, float y, bool hoverFirst) {
		move(x, y);
		if (hoverFirst)
			frame(); // survol d'abord : le widget du dessus est connu
		Mouse(f, x, y, SDL_BUTTON_LEFT, true);
		frame();
		Mouse(f, x, y, SDL_BUTTON_LEFT, false);
		frame();
	};
	click(370.f, 40.f, true); // survolé puis cliqué
	CHECK_EQ(buttonClicks, 1);
	CHECK_EQ(rowClicks, 0);
	click(30.f, 40.f, true); // hors du bouton : la ligne
	CHECK_EQ(rowClicks, 1);
	click(380.f, 36.f, false); // clic sans image de survol : le bouton reprend l'activation
	CHECK_EQ(buttonClicks, 2);
	CHECK_EQ(rowClicks, 1);
	click(200.f, 40.f, false); // le champ prend le focus, la ligne n'est pas cliquée
	CHECK(u.HasFocus("champ"));
	CHECK_EQ(rowClicks, 1);
}

TEST(Text_ClipboardCopyCutPaste) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	// Pilote vidéo « dummy » : presse-papiers interne de SDL, indépendant du bureau (le
	// gestionnaire de presse-papiers ne peut pas le reprendre, aucun affichage requis).
	SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
	auto video = sdl3::SdlContext::Create(sdl3::initFlags::VIDEO);
	if (video.IsError() || !sdl3::clipboard::SetText("essai") || sdl3::clipboard::GetText() != "essai")
		SKIP("presse-papiers indisponible (pas d'affichage)");
	ui::Context u(f.canvas, f.events);
	std::string value = "copier coller";
	const sdl3::FRect field{20, 20, 300, 30};
	const auto frame = [&] { ImmediateFrame(f, u, {0, 0, 400, 300}, [&] { u.TextInputAt(field, "champ", value); }); };
	frame();
	Mouse(f, 300.f, 35.f, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, 300.f, 35.f, SDL_BUTTON_LEFT, false);
	frame();
	Key(f, SDLK_LEFT, SDL_KMOD_CTRL | SDL_KMOD_SHIFT); // sélection du dernier mot
	frame();
	Key(f, SDLK_C, SDL_KMOD_CTRL);
	frame();
	CHECK(sdl3::clipboard::GetText() == "coller");
	Key(f, SDLK_X, SDL_KMOD_CTRL);
	frame();
	CHECK(value == "copier ");
	CHECK(sdl3::clipboard::GetText() == "coller");
	Key(f, SDLK_HOME);
	frame();
	(void)sdl3::clipboard::SetText("<");
	Key(f, SDLK_V, SDL_KMOD_CTRL);
	frame();
	CHECK(value == "<copier ");
	(void)sdl3::clipboard::SetText("+");
	Key(f, SDLK_INSERT, SDL_KMOD_SHIFT); // Maj+Inser : coller
	frame();
	CHECK(value == "<+copier ");
	// TextEdit directement : copie, coupe et collage.
	ui::TextEdit ed;
	std::string text = "abc";
	ed.SelectAll(text);
	CHECK(ed.Cut(text));
	CHECK(text.empty());
	CHECK(sdl3::clipboard::GetText() == "abc");
	CHECK(ed.Paste(text));
	CHECK(text == "abc");
	ed.secret = true; // mot de passe : jamais copié
	ed.SelectAll(text);
	CHECK(!ed.Copy(text));
	// Libellé sélectionné : Ctrl+A puis Ctrl+C copient son texte.
	ui::Context v(f.canvas, f.events);
	const auto labels = [&] { ImmediateFrame(f, v, {0, 0, 400, 300}, [&] { v.Label("Texte à copier"); }); };
	labels();
	Mouse(f, 2.f, 10.f, SDL_BUTTON_LEFT, true);
	labels();
	Mouse(f, 2.f, 10.f, SDL_BUTTON_LEFT, false);
	labels();
	Key(f, SDLK_A, SDL_KMOD_CTRL);
	labels();
	Key(f, SDLK_C, SDL_KMOD_CTRL);
	labels();
	CHECK(sdl3::clipboard::GetText() == "Texte à copier");
}

TEST(Canvas_RotationStack) {
	sdl3::Canvas canvas; // transformation pure : pas besoin de renderer
	sdl3::FPoint p = canvas.Transform(30, 40);
	CHECK_NEAR(p.x, 30.f, 1e-5f);
	CHECK_NEAR(p.y, 40.f, 1e-5f);
	// Quart de tour horaire (y vers le bas) autour de (10, 10) : la droite devient le bas.
	canvas.PushRotation(90.f, 10.f, 10.f);
	p = canvas.Transform(20, 10);
	CHECK_NEAR(p.x, 10.f, 1e-4f);
	CHECK_NEAR(p.y, 20.f, 1e-4f);
	p = canvas.Transform(10, 10); // le centre ne bouge pas
	CHECK_NEAR(p.x, 10.f, 1e-4f);
	CHECK_NEAR(p.y, 10.f, 1e-4f);
	// Rotations empilées : deux quarts de tour = demi-tour.
	canvas.PushRotation(90.f, 10.f, 10.f);
	p = canvas.Transform(20, 10);
	CHECK_NEAR(p.x, 0.f, 1e-4f);
	CHECK_NEAR(p.y, 10.f, 1e-4f);
	canvas.PopRotation();
	canvas.PopRotation();
	canvas.PopRotation(); // pile vide : sans effet
	p = canvas.Transform(20, 10);
	CHECK_NEAR(p.x, 20.f, 1e-5f);
	CHECK_NEAR(p.y, 10.f, 1e-5f);
}

TEST(Canvas_TriangulateConcavePolygons) {
	// Aire d'un polygone et somme des aires de ses triangles : égales si la découpe est juste.
	const auto area = [](const std::vector<float> &p) {
		double a = 0;
		const size_t n = p.size() / 2;
		for (size_t i = 0, j = n - 1; i < n; j = i++)
			a += double(p[2 * j]) * double(p[2 * i + 1]) - double(p[2 * i]) * double(p[2 * j + 1]);
		return std::abs(a) / 2;
	};
	const auto trianglesArea = [](const std::vector<float> &p, const std::vector<uint32_t> &t) {
		double a = 0;
		for (size_t i = 0; i + 2 < t.size(); i += 3) {
			const double x0 = p[2 * t[i]], y0 = p[2 * t[i] + 1], x1 = p[2 * t[i + 1]], y1 = p[2 * t[i + 1] + 1], x2 = p[2 * t[i + 2]],
						 y2 = p[2 * t[i + 2] + 1];
			a += std::abs((x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0)) / 2;
		}
		return a;
	};
	std::vector<float> star; // étoile à 5 branches : 10 sommets, concave
	for (int i = 0; i < 10; ++i) {
		const double a = -3.14159265358979 / 2 + i * 3.14159265358979 / 5, r = i % 2 ? 40.0 : 100.0;
		star.push_back(float(100 + r * std::cos(a)));
		star.push_back(float(100 + r * std::sin(a)));
	}
	for (int pass = 0; pass < 2; ++pass) { // sens horaire puis antihoraire
		const std::vector<uint32_t> tris = sdl3::Canvas::TriangulatePolygon(star.data(), star.size() / 2);
		CHECK_EQ(tris.size(), size_t(8 * 3));
		CHECK(std::abs(trianglesArea(star, tris) - area(star)) < 0.5);
		std::vector<float> reversed;
		for (size_t i = star.size() / 2; i-- > 0;) {
			reversed.push_back(star[2 * i]);
			reversed.push_back(star[2 * i + 1]);
		}
		star = reversed;
	}
	const std::vector<float> arrow = {0, 30, 60, 30, 60, 0, 100, 50, 60, 100, 60, 70, 0, 70}; // flèche
	const auto arrowTris = sdl3::Canvas::TriangulatePolygon(arrow.data(), 7);
	CHECK_EQ(arrowTris.size(), size_t(5 * 3));
	CHECK(std::abs(trianglesArea(arrow, arrowTris) - area(arrow)) < 0.5);
	const std::vector<float> line = {0, 0, 10, 0, 20, 0}; // dégénéré : sans blocage
	CHECK(sdl3::Canvas::TriangulatePolygon(line.data(), 3).size() == 3);
	CHECK(sdl3::Canvas::TriangulatePolygon(line.data(), 2).empty());
}

TEST(Canvas_CjkFontFoundOnDemand) {
	Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	sdl3::SetTextLanguage("ja"); // la variante de la langue passe avant l'autre
	const auto rank = [](std::string_view name) {
		const auto &chain = sdl3::FallbackChain();
		return std::ranges::find_if(chain, [&](const sdl3::FallbackFont &font) { return font.path.contains(name); }) - chain.begin();
	};
	CHECK(rank("NotoSansJP") < rank("NotoSansSC"));
	sdl3::SetTextLanguage("zh-CN");
	CHECK(rank("NotoSansSC") < rank("NotoSansJP"));
	const std::string text = "日本語の文書";
	f.canvas.Begin();
	// Idéogrammes : environ un cadratin chacun, dès la première mesure (aucune image en « ? »).
	CHECK_NEAR(f.canvas.MeasureText(text, 20.f), 6 * 20.f, 6.f);
	CHECK(f.canvas.Text(10, 10, text, sdl3::Color{0, 0, 0, 255}, 20.f) > 0.f);
	const float arrow = f.canvas.MeasureText("→", 20.f); // absente de Noto Sans : police à chasse fixe
	CHECK(arrow > 0.f);
	f.canvas.End();
	const std::string latin = "Police de repli";
	const float before = f.canvas.MeasureText(latin, 20.f);
	f.canvas.AddFallbackFont(sdl3::FallbackChain().front().path);
	f.canvas.AddFallbackFont(sdl3::FallbackChain().front().path); // doublon ignoré
	CHECK_EQ(f.canvas.FallbackFonts().size(), size_t(1));
	f.canvas.Begin();
	CHECK_NEAR(f.canvas.MeasureText(latin, 20.f), before, 0.01f);
	f.canvas.End();
}

TEST(Canvas_AtlasGrowsWithManyIdeographs) {
	Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	std::string text;
	for (char32_t cp = 0x4E00; cp < 0x4E00 + 1500; ++cp)
		unicode::AppendUtf8(text, cp);
	for (int frame = 0; frame < 4; ++frame) { // 1500 glyphes de 40 px : au-delà d'un atlas de 1024²
		f.canvas.Begin();
		(void)f.canvas.MeasureText(text, 40.f);
		f.canvas.End();
	}
	CHECK_NEAR(f.canvas.MeasureText(text, 40.f), 1500 * 40.f, 1500.f);
}

TEST(Retained_InertTreeCostsNothing) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	ui.Sheet(ui::StyleSheet::Parse(".on { color: #ff0000; } .big { font-size: 40px; }"));
	bool shown = true;
	float amount = 0.25f;
	f.Present(ui, ui::Column().Width(300.f).Children({
					  ui::Label("Titre").Id("titre"),
					  ui::Label("Suite").Id("suite"),
					  ui::Label("Optionnel").Id("option").BindVisible(shown),
					  ui::Slider(0.f, 1.f).Id("reglage").Bind(amount),
				  }));
	const auto frame = [&] {
		f.canvas.Begin();
		ui.Present(1.f / 60.f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
		return ui.LastRenderStats();
	};
	for (int i = 0; i < 3; ++i)
		(void)frame(); // stabilisation
	ui::Ui::RenderStats stats = frame();
	CHECK_EQ(stats.restyled, size_t(0));
	CHECK(!stats.laidOut);
	CHECK(stats.rendered > 0);
	// Même texte : rien ; texte différent : mise en page, sans recalcul de style.
	ui.Find("titre").SetText("Titre");
	CHECK(!frame().laidOut);
	ui.Find("titre").SetText("Un titre plus long");
	stats = frame();
	CHECK(stats.laidOut);
	CHECK_EQ(stats.restyled, size_t(0));
	(void)frame();
	// Couleur seule : un style, aucune mise en page.
	ui.Find("titre").AddClass("on");
	stats = frame();
	CHECK_EQ(stats.restyled, size_t(1));
	CHECK(!stats.laidOut);
	CHECK(ui.Find("titre").Peek()->computed.color.r == 255);
	// Police plus grande : le voisin descend.
	const float before = ui.Find("suite").Bounds().y;
	ui.Find("titre").AddClass("big");
	CHECK(frame().laidOut);
	CHECK(ui.Find("suite").Bounds().y > before + 10.f);
	(void)frame();
	// Variables liées : une valeur ne déplace rien, une visibilité si.
	amount = 0.75f;
	CHECK(!frame().laidOut);
	CHECK_NEAR(ui.Find("reglage").Peek()->value, 0.75f, 1e-6f);
	const float slider = ui.Find("reglage").Bounds().y;
	shown = false;
	CHECK(frame().laidOut);
	CHECK(ui.Find("reglage").Bounds().y < slider);
	// Accès direct au nœud : recalcul garanti.
	(void)frame();
	(void)frame();
	ui.Find("suite").Get()->style.fontSize = 30.f;
	CHECK(frame().laidOut);
}

TEST(Layout_ParentReservesMinHeightOfChildren) {
	Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	ui::Ui ui(f.canvas, f.events);
	f.Present(ui, ui::Scroll().Width(300.f).Height(300.f).Children({
					  ui::Column().Id("ligne").Children({ui::Row().MinHeight(60.f).Children({ui::Label("a"), ui::Switch()}), ui::Label("note").Id("note")}),
					  ui::Label("suite").Id("suite"),
				  }));
	CHECK(ui.Find("ligne").Bounds().h >= 60.f + f.canvas.LineHeight(14.f) - 1.f);
	CHECK(ui.Find("note").Bounds().Bottom() <= ui.Find("suite").Bounds().y + 0.5f);
}

TEST(Retained_CellGridPaintsVisibleCellsAndRoutesClicks) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	size_t painted = 0, hovered = 9999, clicked = 9999;
	int clicks = 0;
	sdl3::MouseButton button{};
	ui.Root(ui::Scroll().Width(200.f).Height(100.f).Child(ui::CellGrid({.count = 1500,
																		.columns = 4,
																		.cellWidth = 40.f,
																		.cellHeight = 40.f,
																		.gap = 4.f,
																		.paint =
																			[&](sdl3::Canvas &, const sdl3::FRect &, size_t i, bool on) {
																				++painted;
																				hovered = on ? i : hovered;
																			},
																		.onClick =
																			[&](size_t i, const ui::PointerEvent &e) {
																				clicked = i;
																				button = e.button;
																				++clicks;
																			}})
														   .Id("grille")));
	const auto frame = [&] {
		painted = 0;
		hovered = 9999;
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
	};
	frame();
	frame();
	CHECK(painted > 0);
	CHECK(painted <= 4 * 4); // trois rangées visibles, au lieu de 1500 cases
	const sdl3::FRect g = ui.Find("grille").Bounds();
	CHECK_NEAR(g.h, 375 * 44.f - 4.f, 0.5f);
	for (const auto &[dx, dy, b, expected] : {std::tuple{50.f, 50.f, SDL_BUTTON_LEFT, size_t(5)}, {5.f, 5.f, SDL_BUTTON_RIGHT, size_t(0)}}) {
		Mouse(f, g.x + dx, g.y + dy, uint8_t(b), true);
		frame();
		Mouse(f, g.x + dx, g.y + dy, uint8_t(b), false);
		frame();
		CHECK_EQ(clicked, expected);
		CHECK_EQ(hovered, expected);
	}
	CHECK(button == sdl3::MouseButton::Right);
	CHECK_EQ(clicks, 2);
	Mouse(f, g.x + 42.f, g.y + 10.f, SDL_BUTTON_LEFT, true); // dans l'intervalle : aucune case
	frame();
	Mouse(f, g.x + 42.f, g.y + 10.f, SDL_BUTTON_LEFT, false);
	frame();
	CHECK_EQ(clicks, 2);
}

TEST(Context_IconMenuPicksOnlyInItsOwner) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Context u(f.canvas, f.events);
	const ui::MenuEntry items[] = {{"un"}, {"deux"}, {"trois", {}, false}};
	int left = -1, right = -1;
	const auto frame = [&] {
		f.canvas.Begin();
		u.Begin(0.016f);
		for (int side = 0; side < 2; ++side) { // même menu dans deux panneaux
			u.PushId(uint64_t(side));
			if (const int i = u.IconMenu({side ? 300.f : 10.f, 10, 28, 28}, U'+', "ajouter", items); i >= 0)
				(side ? right : left) = i;
			u.PopId();
		}
		u.End();
		f.canvas.End();
	};
	const auto click = [&](float x, float y) {
		Mouse(f, x, y, SDL_BUTTON_LEFT, true);
		frame();
		Mouse(f, x, y, SDL_BUTTON_LEFT, false);
		frame();
		frame();
	};
	const float row = u.Style().rowHeight - 4.f;
	frame();
	click(314, 24);
	CHECK(u.MenuOpen());
	click(320, 39 + 4 + row * 2.5f); // grisée : rien
	CHECK_EQ(right, -1);
	click(320, 39 + 4 + row * 1.5f);
	CHECK_EQ(right, 1);
	CHECK_EQ(left, -1);
	CHECK(!u.MenuOpen());
	click(24, 24);
	click(24, 24); // second clic sur le bouton : referme
	CHECK(!u.MenuOpen());
	CHECK_EQ(left, -1);
}

TEST(Retained_TypingClaimsKeyboardAndCellsHaveTooltips) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Context ctx(f.canvas, f.events);
	ui::Ui ui(f.canvas, f.events);
	ui.SetImmediateContext(&ctx);
	std::string text;
	size_t asked = 9999;
	int calls = 0;
	ui.Root(ui::Column().Width(200.f).Children({ui::LineEdit().Id("champ").Bind(text), ui::Button("ok").Id("bouton"),
												ui::CellGrid({.count = 3, .cellHeight = 20.f, .gap = 0.f, .paint = [](sdl3::Canvas &, const sdl3::FRect &, size_t, bool) {}, .tooltip = [&](size_t i) {
																  asked = i;
																  ++calls;
																  return i == 1 ? std::string("deux") : std::string();
															  }}).Id("grille")}));
	const auto frame = [&] {
		f.canvas.Begin();
		ctx.Begin(0.016f);
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		ctx.End();
		f.canvas.End();
	};
	frame();
	CHECK(ui.Focus("champ"));
	CHECK(ui.Typing());
	frame();
	frame();
	CHECK(!ctx.WantsKeyboard()); // sans `SetClaimsKeyboard`, rien ne change pour l'application
	ui.SetClaimsKeyboard(true);
	frame();
	frame();
	CHECK(ctx.WantsKeyboard());
	CHECK(ui.Focus("bouton"));
	CHECK(!ui.Typing()); // un bouton focalisé laisse passer les raccourcis
	frame();
	frame();
	CHECK(!ctx.WantsKeyboard());
	const sdl3::FRect g = ui.Find("grille").Bounds();
	Mouse(f, g.x + 10.f, g.y + 30.f, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, g.x + 10.f, g.y + 30.f, SDL_BUTTON_LEFT, false);
	frame();
	frame();
	CHECK_EQ(asked, size_t(1));
	CHECK_EQ(calls, 1); // demandée une fois, pas à chaque image
}

TEST(Css_CombinatorsSeparateElements) {
	const auto parts = [](std::string_view css) { return ui::StyleSheet::Parse(css)->Rules().front().selectors.front(); };
	const ui::Selector descendant = parts(".nav .item:hover { color: #fff; }");
	REQUIRE(descendant.parts.size() == 2);
	CHECK_EQ(descendant.parts[0].classes.size(), size_t(1));
	CHECK(descendant.parts[1].states == ui::State::Hover);
	CHECK(descendant.combinators[0] == ui::Combinator::Descendant);
	const ui::Selector child = parts(".nav > selectable.on { color: #fff; }");
	REQUIRE(child.parts.size() == 2);
	CHECK_EQ(child.parts[1].type, std::string("selectable"));
	CHECK(child.combinators[0] == ui::Combinator::Child);
	CHECK_EQ(parts("panel>.a .b { color: #fff; }").parts.size(), size_t(3));
	CHECK_EQ(parts("button.primary { color: #fff; }").parts.size(), size_t(1));
	CHECK_EQ(parts(".a > * { color: #fff; }").parts.size(), size_t(2)); // les enfants, pas .a
}

TEST(Retained_RebuildKeepsStyleAndLayoutOfSameStructure) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	ui.Sheet(ui::StyleSheet::Parse(".carte { padding: 8px; } .carte .val { color: #00ff00; }"));
	uint64_t key = 0;
	const auto frame = [&](float value, int rows, const char *cls = "carte") {
		ui.Rebuild(++key, [&] {
			ui::WidgetBuilder col = ui::Column().Class(cls).Width(300.f);
			for (int i = 0; i < rows; ++i)
				col.Child(ui::Row().Children({ui::Label("Vitesse").Grow(), ui::SpinBox(0.f, 100.f, 1.f).Class("val").Id(std::format("v{}", i)).Value(value)}));
			return col;
		});
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
		return ui.LastRenderStats();
	};
	for (int i = 0; i < 3; ++i)
		(void)frame(1.f, 4);
	ui::Ui::RenderStats stats = frame(42.f, 4); // valeur vivante, même structure
	CHECK_EQ(stats.restyled, size_t(0));
	CHECK(!stats.laidOut);
	CHECK_NEAR(ui.Find("v2").Peek()->value, 42.f, 1e-6f);
	CHECK(ui.Find("v2").Peek()->computed.color.g == 255);
	stats = frame(42.f, 5); // une ligne de plus
	CHECK(stats.laidOut);
	CHECK(ui.Find("v4").Bounds().y > ui.Find("v3").Bounds().y);
	(void)frame(42.f, 5);
	(void)frame(42.f, 5);
	stats = frame(42.f, 5, "autre"); // classe d'un ancêtre : descendance recalculée
	CHECK(stats.laidOut);
	CHECK(ui.Find("v2").Peek()->computed.color.g != 255);
}

TEST(Retained_ClippedWidgetReceivesNoPointer) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	int clicks = 0;
	const auto tree = [&] {
		return ui::Column().Width(200.f).Children({
			ui::Scroll().Height(60.f).Id("zone").Children({
				ui::Box().Height(50.f),
				ui::Button("caché").Height(60.f).Id("cache").OnClick([&] { ++clicks; }),
			}),
			ui::Box().Height(80.f).Id("dessous"),
		});
	};
	f.Present(ui, tree());
	f.Present(ui, tree());
	const sdl3::FRect hidden = ui.Find("cache").Bounds(), zone = ui.Find("zone").Bounds();
	REQUIRE(hidden.Bottom() > zone.Bottom() + 5.f); // le bouton dépasse, rogné, de la zone de défilement
	const auto click = [&](float x, float y) {
		for (const bool down : {true, false}) {
			Mouse(f, x, y, SDL_BUTTON_LEFT, down);
			f.canvas.Begin();
			ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
			f.canvas.End();
		}
	};
	click(hidden.x + 10.f, zone.Bottom() + 5.f);
	CHECK_EQ(clicks, 0);
	click(hidden.x + 10.f, zone.Bottom() - 4.f);
	CHECK_EQ(clicks, 1);
}

TEST(Retained_WrapsCjkParagraph) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	const std::string text = "世界の設定を変更できます。難易度と時間は後で変更できます。";
	f.Present(ui, ui::Column().Width(160.f).Child(ui::Label(text).Id("p").FontSize(16.f).WordWrap()));
	const ui::Node *p = ui.Find("p").Get();
	REQUIRE(p != nullptr);
	CHECK(p->bounds.w <= 160.5f);
	CHECK(p->bounds.h >= 3.f * f.canvas.LineHeight(16.f)); // 29 caractères de 16 px dans 160 px
}

TEST(Retained_SettingRowReservesHeaderAndControl) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	bool on = false;
	const auto rows = [&](float width) {
		return ui::Column().Gap(2).Width(width).Children({
			ui::SettingRow("Ombres", "").Id("a").Child(ui::Switch().Bind(on).Id("sw")),
			ui::SettingRow("Heure", "Position du soleil dans le ciel, de l'aube au crépuscule, appliquée à toute la scène.").Id("b").Child(
				ui::Slider(0.f, 1.f).Id("sl").Width(160.f)),
		});
	};
	// Large : contrôle à droite, centré verticalement sur la ligne ; description enroulée à gauche.
	f.Present(ui, rows(560.f));
	ui::Node *a = ui.Find("a").Get(), *sw = ui.Find("sw").Get(), *b = ui.Find("b").Get(), *sl = ui.Find("sl").Get();
	REQUIRE(a && sw && b && sl);
	CHECK(sw->bounds.h >= 16.f);
	CHECK(sw->bounds.Right() <= a->bounds.Right() + 0.5f);
	CHECK(sw->bounds.x > a->bounds.x + 200.f);
	CHECK(sl->bounds.x > b->bounds.x + 200.f);
	CHECK(sl->bounds.y >= b->bounds.y - 0.5f && sl->bounds.Bottom() <= b->bounds.Bottom() + 0.5f);
	CHECK(b->bounds.h >= 3.f * 11.f); // titre + description sur plusieurs lignes
	CHECK(b->bounds.y >= a->bounds.Bottom() - 0.5f);
	// Étroit : contrôle sous l'en-tête.
	f.Present(ui, rows(240.f));
	a = ui.Find("a").Get(), sw = ui.Find("sw").Get(), b = ui.Find("b").Get(), sl = ui.Find("sl").Get();
	CHECK(sl->bounds.y >= b->bounds.y + 2.f * 11.f);
	CHECK(sl->bounds.h >= 16.f);
	CHECK(b->bounds.Bottom() >= sl->bounds.Bottom() - 0.5f);
}

TEST(Retained_SliderShowValueKeepsTrackConsistent) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	float plain = 0.f, shown = 0.f;
	f.Present(ui, ui::Column().Children({
					  ui::Slider(0.f, 10.f).Id("plain").Bind(plain).Width(200.f),
					  ui::Slider(0.f, 10.f).Id("shown").Bind(shown).ShowValue(1, " m").Width(200.f),
				  }));
	ui::Node *a = ui.Find("plain").Get(), *b = ui.Find("shown").Get();
	REQUIRE(a && b);
	CHECK_EQ(b->valueDecimals, 1);
	CHECK_EQ(b->placeholder, std::string(" m"));
	CHECK(a->valueDecimals < 0);
	// La valeur se loge dans la largeur posée : le widget ne s'élargit pas.
	CHECK_NEAR(a->content.w, b->content.w, 0.5f);
}

TEST(Retained_RootRebuildKeepsInteractionState) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	const auto tree = [](int rows, bool expanderOpen) {
		ui::WidgetBuilder list = ui::Column().Gap(2);
		for (int i = 0; i < rows; ++i)
			list.Child(ui::Button(std::format("ligne {}", i)).Height(30.f));
		return ui::Column().Children({
			ui::Scroll().Id("list").Height(120.f).Child(std::move(list)),
			ui::Expander("Détails").Open(expanderOpen).Children({ui::Text("corps")}),
		});
	};
	f.Present(ui, tree(30, false));
	ui::Node *scroll = ui.Find("list").Get();
	REQUIRE(scroll);
	Wheel(f, scroll->content.x + 20.f, scroll->content.y + 20.f, 0.f, -3.f);
	f.canvas.Begin();
	ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
	f.canvas.End();
	const float offset = ui.Find("list").Get()->scroll.y;
	REQUIRE(offset > 0.f);
	ui.Find("list").Get()->parent->children[1]->open = true; // section dépliée par l'utilisateur
	f.events.Poll(); // image suivante : la molette de l'image précédente ne se rejoue pas
	// Données changées : arbre reconstruit (une ligne de plus) — défilement et section conservés.
	f.Present(ui, tree(31, false));
	CHECK_NEAR(ui.Find("list").Get()->scroll.y, offset, 0.5f);
	CHECK(ui.Find("list").Get()->parent->children[1]->open);
	// Structure différente (type changé) : pas de report.
	f.Present(ui, ui::Column().Children({ui::Text("autre").Id("list")}));
	CHECK_EQ(ui.Find("list").Get()->scroll.y, 0.f);
}

TEST(Retained_SpinBoxDragsTypesAndFormats) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	float value = 1.f;
	int changes = 0;
	f.Present(ui, ui::Column().Children({
					  ui::SpinBox(-10.f, 10.f, 0.1f).Id("n").Bind(value).ShowValue(2, " m").Swatch(sdl3::Rgba(226, 72, 72)).Width(160.f).OnChange(
						  [&](float) { ++changes; }),
					  ui::Button("ailleurs").Id("other").Width(160.f),
				  }));
	const auto frame = [&] {
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
	};
	const auto move = [&](float x, float y) {
		SDL_Event m{};
		m.type = SDL_EVENT_MOUSE_MOTION;
		m.motion.x = x;
		m.motion.y = y;
		SDL_PushEvent(&m);
		f.events.Poll();
	};
	ui::Node *n = ui.Find("n").Get();
	REQUIRE(n);
	const float cx = n->content.x + n->content.w * 0.5f, cy = n->content.y + n->content.h * 0.5f;
	// Glisser de 20 px vers la droite : +20 pas (0,1) → 3,0.
	Mouse(f, cx, cy, SDL_BUTTON_LEFT, true);
	frame();
	move(cx + 20.f, cy);
	frame();
	Mouse(f, cx + 20.f, cy, SDL_BUTTON_LEFT, false);
	frame();
	CHECK_NEAR(value, 3.f, 0.05f);
	CHECK(changes > 0);
	// Clic simple au centre : saisie (valeur formatée sélectionnée), validée en cliquant ailleurs.
	Mouse(f, cx, cy, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, cx, cy, SDL_BUTTON_LEFT, false);
	frame();
	CHECK_EQ(n->text, std::string("3.00"));
	n->text = "-4,5"; // virgule acceptée
	ui::Node *other = ui.Find("other").Get();
	Mouse(f, other->content.x + 10.f, other->content.y + 5.f, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, other->content.x + 10.f, other->content.y + 5.f, SDL_BUTTON_LEFT, false);
	frame();
	CHECK_NEAR(value, -4.5f, 1e-4f);
	// Flèche droite : un pas ; valeur bornée au maximum.
	n->value = value = 9.95f;
	Mouse(f, n->content.Right() - 4.f, cy, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, n->content.Right() - 4.f, cy, SDL_BUTTON_LEFT, false);
	frame();
	CHECK_NEAR(value, 10.f, 1e-4f);
}

TEST(Retained_RebuildOnlyWhenKeyChanges) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	int builds = 0;
	const auto build = [&] {
		++builds;
		return ui::Column().Gap(4).Children({ui::Text("a").Height(20.f), ui::Text("b").Height(20.f)});
	};
	CHECK(ui.Rebuild(1, build));
	CHECK(!ui.Rebuild(1, build));
	CHECK(ui.Rebuild(2, build));
	ui.Invalidate();
	CHECK(ui.Rebuild(2, build));
	CHECK_EQ(builds, 3);
	f.canvas.Begin();
	ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
	f.canvas.End();
	CHECK_NEAR(ui.ContentHeight(), 44.f, 0.5f); // 2 × 20 + écart 4
}

TEST(Retained_ColumnStretchNeverExceedsContainer) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	const std::string words = "Un texte d'aide assez long pour dépasser largement la largeur du panneau, qui doit revenir à la ligne.";
	ui.Root(ui::Column().Id("col").Width(240.f).Children({
		ui::Label(words).Id("help").WordWrap(),
		ui::PropertyRow("Ombres", ui::Switch().Id("sw")).Id("row"),
	}));
	f.canvas.Begin();
	ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
	f.canvas.End();
	ui::Node *col = ui.Find("col").Get(), *help = ui.Find("help").Get(), *row = ui.Find("row").Get(), *sw = ui.Find("sw").Get();
	REQUIRE(col && help && row && sw);
	// Le contrôle reste dans la colonne malgré le texte plus large ; le texte s'enroule sur plusieurs lignes.
	CHECK(row->bounds.Right() <= col->bounds.Right() + 0.5f);
	CHECK(sw->bounds.Right() <= col->bounds.Right() + 0.5f);
	CHECK(help->bounds.h > 2.f * f.canvas.LineHeight(help->computed.fontSize) - 0.5f);
	CHECK(row->bounds.y >= help->bounds.Bottom() - 0.5f);
}

TEST(Retained_SmallLabelKeepsItsLineHeight) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	f.Present(ui, ui::Column().Gap(6).Children({ui::Label("grand").Id("big"), ui::Label("memory, Footprint").Id("small").FontSize(12.f),
												 ui::Label("suite").Id("next")}));
	ui::Node *small = ui.Find("small").Get();
	REQUIRE(small);
	CHECK(small->content.h >= f.canvas.LineHeight(12.f) - 0.5f);
}

TEST(Retained_ModalBodyFillsWithGrowChild) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	ui::WidgetBuilder list = ui::Column().Gap(4);
	for (int i = 0; i < 30; ++i)
		list.Child(ui::Button(std::format("élément {}", i)).Height(30.f));
	f.Present(ui, ui::Modal().Title("Liste").Width(400.f).Height(400.f).Child(ui::Column().Gap(8).Children({
					  ui::Text("sous-titre"),
					  ui::Scroll().Id("list").Grow().Child(std::move(list)),
					  ui::Row().Children({ui::Spacer(), ui::Button("Fermer").Id("close")}),
				  })));
	ui::Node *scroll = ui.Find("list").Get(), *close = ui.Find("close").Get();
	REQUIRE(scroll && close);
	// Le corps remplit le panneau : la liste prend la hauteur restante, le pied est en bas.
	CHECK(scroll->bounds.h > 200.f);
	CHECK(close->bounds.Bottom() > scroll->bounds.Bottom());
	CHECK(close->bounds.Bottom() > kH * 0.5f + 150.f);
}

TEST(Retained_DashboardCompositions) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	const float position[3] = {1.f, 2.f, 3.f};
	int changedAxis = -1;
	float changedValue = 0.f;
	const std::vector<std::string> chips = {"Transform", "Body", "Health", "Velocity", "Kind", "Joints", "LightEmitter", "SoundEmitter"};
	f.Present(ui, ui::Column().Width(260.f).Gap(8).Children({
					  ui::VectorField("Position", position, 0.1f, 2, [&](int axis, float v) { changedAxis = axis, changedValue = v; }).Id("vec"),
					  ui::ChipList(chips, sdl3::Rgba(86, 156, 255)).Id("chips"),
					  ui::StatTile("Entités", "1 024").Id("tile"),
					  ui::EmptyState(0xE88E, "Aucune sélection", "Cliquez une entité.").Id("empty"),
				  }));
	ui::Node *vec = ui.Find("vec").Get(), *chipsNode = ui.Find("chips").Get(), *tile = ui.Find("tile").Get();
	REQUIRE(vec && chipsNode && tile);
	// Trois champs côte à côte, contenus dans la colonne.
	ui::Node *fields = vec->children[1].get();
	REQUIRE(fields->children.size() == 3u);
	CHECK(fields->children[2]->bounds.Right() <= vec->bounds.Right() + 0.5f);
	CHECK(fields->children[0]->bounds.y == fields->children[2]->bounds.y);
	CHECK_NEAR(fields->children[1]->value, 2.f, 1e-5f);
	// Pastilles : retour à la ligne dans 260 px.
	CHECK(chipsNode->bounds.h > 30.f);
	CHECK(chipsNode->children.back()->bounds.Right() <= chipsNode->bounds.Right() + 0.5f);
	// Modification d'un champ : axe et valeur transmis.
	fields->children[1]->onChanged(5.f);
	CHECK_EQ(changedAxis, 1);
	CHECK_NEAR(changedValue, 5.f, 1e-5f);
}

TEST(Retained_TableViewSortsRowsAndMapsClicks) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	const std::vector<std::string> names = {"mouton", "renard", "chameau"};
	const std::vector<std::string> dist = {"10.0 m", "2.5 m", "100.0 m"};
	ui::TableModel model;
	model.rowCount = [&] { return names.size(); };
	model.columnCount = [] { return size_t(2); };
	model.text = [&](size_t r, size_t c) { return c == 0 ? names[r] : dist[r]; };
	int selected = -1;
	f.Present(ui, ui::Column().Children({ui::TableView().Id("t").Model(model).Headers({"Entité", "Distance"}).Height(200.f).OnSelect([&](int i) { selected = i; })}));
	ui::Node *t = ui.Find("t").Get();
	REQUIRE(t);
	const auto frame = [&] {
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
	};
	// Tri numérique sur la distance : 2.5 < 10 < 100 ; la première ligne affichée est « renard ».
	t->modelView.sortColumn = 1;
	frame();
	REQUIRE(t->modelView.order.size() == 3u);
	CHECK_EQ(t->modelView.order[0], size_t(1));
	CHECK_EQ(t->modelView.order[2], size_t(2));
	// Le tri survit à une reconstruction (données rafraîchies).
	ui.Root(ui::Column().Children({ui::TableView().Id("t").Model(model).Headers({"Entité", "Distance"}).Height(200.f).OnSelect([&](int i) { selected = i; })}));
	frame();
	t = ui.Find("t").Get();
	CHECK_EQ(t->modelView.sortColumn, 1);
	// Clic sur la première ligne affichée : l'index transmis est celui du modèle (renard = 1).
	const float firstRowY = t->content.y + 28.f + 6.f; // sous l'en-tête
	Mouse(f, t->content.x + 20.f, firstRowY, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, t->content.x + 20.f, firstRowY, SDL_BUTTON_LEFT, false);
	frame();
	CHECK_EQ(selected, 1);
}

TEST(Retained_RebuildEveryFrameKeepsOpenComboBox) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	int frameNo = 0;
	const auto tree = [&] {
		return ui::Column().Children({ui::Label(std::format("image {}", frameNo)), ui::ComboBox().Id("c").Options({"a", "b", "c"}).Width(160.f)});
	};
	const auto frame = [&] {
		++frameNo;
		ui.Rebuild(uint64_t(frameNo), tree); // panneau reconstruit à chaque image (valeurs vivantes)
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
	};
	frame();
	REQUIRE(ui.Find("c"));
	const sdl3::FRect combo = ui.Find("c").Peek()->content; // copie : le nœud est remplacé à chaque image
	Mouse(f, combo.x + 20.f, combo.y + 5.f, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, combo.x + 20.f, combo.y + 5.f, SDL_BUTTON_LEFT, false);
	frame();
	CHECK(ui.Find("c").Get()->open);
	frame();
	frame();
	CHECK(ui.Find("c").Get()->open); // toujours ouverte malgré les reconstructions
}

TEST(Retained_ScrollbarsReserveSpaceAndRespondToMouse) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	int clicks = 0;
	ui::WidgetBuilder list = ui::Column().Gap(0);
	for (int i = 0; i < 40; ++i)
		list.Child(ui::Button(std::format("ligne {}", i)).Id(std::format("b{}", i)).Height(30.f).OnClick([&] { ++clicks; }));
	f.Present(ui, ui::Column().Children({ui::Scroll().Id("s").Width(300.f).Height(200.f).Child(std::move(list))}));
	const auto frame = [&] {
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
	};
	frame(); // contenu mesuré : la barre verticale apparaît et réserve sa place
	ui::Node *s = ui.Find("s").Get(), *b0 = ui.Find("b0").Get();
	REQUIRE(s && b0);
	// 1. Le contenu ne passe pas sous la barre.
	CHECK(b0->bounds.Right() <= s->content.Right() - 12.f);
	const float trackX = s->content.Right() - 8.f; // milieu de la piste verticale
	const auto click = [&](float x, float y) {
		Mouse(f, x, y, SDL_BUTTON_LEFT, true);
		frame();
		Mouse(f, x, y, SDL_BUTTON_LEFT, false);
		frame();
	};
	// 2. Clic sur la piste sous le curseur : une page plus bas ; le bouton dessous n'est pas cliqué.
	click(trackX, s->content.y + 150.f);
	CHECK(s->scroll.y > 100.f);
	CHECK_EQ(clicks, 0);
	const float afterPage = s->scroll.y;
	// 3. Flèche « haut » : un pas vers le haut.
	click(trackX, s->content.y + 6.f);
	CHECK(s->scroll.y < afterPage);
	CHECK(s->scroll.y > afterPage - 60.f);
	// 4. Glissé du curseur jusqu'en bas : défilement maximal.
	s->scroll.y = 0.f;
	frame();
	const float thumbY = s->content.y + 20.f; // curseur en haut de la piste (sous la flèche)
	Mouse(f, trackX, thumbY, SDL_BUTTON_LEFT, true);
	frame();
	SDL_Event m{};
	m.type = SDL_EVENT_MOUSE_MOTION;
	m.motion.x = trackX;
	m.motion.y = s->content.y + 400.f;
	SDL_PushEvent(&m);
	f.events.Poll();
	frame();
	Mouse(f, trackX, s->content.y + 400.f, SDL_BUTTON_LEFT, false);
	frame();
	CHECK_NEAR(s->scroll.y, s->scroll.contentH - s->content.h, 1.f);
	CHECK_EQ(clicks, 0);
}

TEST(Retained_RowGivesWrappedChildItsHeight) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	const std::string text = "Un conseil assez long pour occuper plusieurs lignes dans une carte étroite de deux cents pixels.";
	f.Present(ui, ui::Column().Width(500.f).Children({
					  ui::Row().Id("row").Children({ui::Spacer(), ui::Column().Id("card").Width(200.f).Children({ui::Label(text).Id("tip").WordWrap()})}),
					  ui::Label("après").Id("after"),
				  }));
	ui::Node *row = ui.Find("row").Get(), *card = ui.Find("card").Get(), *tip = ui.Find("tip").Get(), *after = ui.Find("after").Get();
	REQUIRE(row && card && tip && after);
	const float line = f.canvas.LineHeight(tip->computed.fontSize);
	CHECK(tip->bounds.h >= 3.f * line - 0.5f);					 // enroulé sur 200 px : au moins trois lignes
	CHECK(card->bounds.Bottom() >= tip->bounds.Bottom() - 0.5f); // la carte contient tout le texte
	CHECK(after->bounds.y >= row->bounds.Bottom() - 0.5f);		 // et la suite vient dessous
}

TEST(Dock_TabsOverflowGetScrollbarBelowNotUnderCollapse) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Context u(f.canvas, f.events);
	ui::DockLayout dock;
	using Side = ui::DockLayout::Side;
	std::vector<ui::DockTab> many;
	for (int i = 0; i < 6; ++i)
		many.push_back({std::format("t{}", i), std::format("Onglet numéro {}", i), 0, false, false});
	dock.SetTabs(Side::Left, many);
	dock.SetTabs(Side::Right, {{"a", "A", 0, false, false}});
	dock.SetTabs(Side::Center, {{"c", "Centre", 0, false, false}});
	dock.SetTabs(Side::Bottom, {{"b", "Bas", 0, false, false}});
	dock.SetSize(Side::Left, 220.f);
	dock.SetSize(Side::Right, 220.f);
	const sdl3::FRect area{0, 0, kW, kH};
	sdl3::FRect left{}, right{};
	const auto frame = [&] {
		ImmediateFrame(f, u, area, [&] {
			dock.Draw(u, area, [&](Side side, const sdl3::FRect &body, std::string_view) {
				if (side == Side::Left)
					left = body;
				if (side == Side::Right)
					right = body;
			});
		});
	};
	frame();
	// Onglets trop larges à gauche : barre de défilement sous eux, le contenu commence plus bas ;
	// à droite (un onglet), pas de barre.
	CHECK(left.y > right.y + 4.f);
	CHECK_NEAR(right.y, area.y + 31.f, 0.5f);
	// L'onglet actif choisi par l'application est ramené dans la zone visible (sans erreur).
	dock.Activate(Side::Left, "t5");
	frame();
	CHECK(dock.Active(Side::Left) == "t5");
}

TEST(Retained_ToggleButtonDrawsIconLikeButton) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	f.Present(ui, ui::Row().AlignItems(ui::Align::Center).Children({
					  ui::ToggleButton("Modélisation").Id("t").Icon(0xE145).Height(26.f),
					  ui::Button("Modélisation").Id("b").Icon(0xE145).Height(26.f),
				  }));
	ui::Node *t = ui.Find("t").Get(), *b = ui.Find("b").Get();
	REQUIRE(t && b);
	// Même largeur que le bouton équivalent : icône + texte.
	CHECK_NEAR(t->bounds.w, b->bounds.w, 0.5f);
	CHECK(t->content.h >= 18.f);
	CHECK(t->bounds.w >= f.canvas.MeasureText("Modélisation", 14.f) + 28.f);
}

TEST(Retained_FitWidthSizesToLongestContent) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	const std::string longest = "Un libellé beaucoup plus long";
	f.Present(ui, ui::Column().Width(600.f).Children({
					  ui::ComboBox().Id("fit").Options(std::vector<std::string>{"Court", longest}).FitWidth().MinWidth(100.f).MaxWidth(400.f),
					  ui::ComboBox().Id("clamped").Options(std::vector<std::string>{"Court", longest}).FitWidth().MaxWidth(150.f),
					  ui::ComboBox().Id("auto").Options(std::vector<std::string>{"Court", longest}),
				  }));
	ui::Node *fit = ui.Find("fit").Get(), *clamped = ui.Find("clamped").Get(), *automatic = ui.Find("auto").Get();
	REQUIRE(fit && clamped && automatic);
	const float textW = f.canvas.MeasureText(longest, fit->computed.fontSize);
	// La largeur suit la plus longue option (+ flèche et padding), bornée par Min/Max.
	CHECK(fit->bounds.w >= textW);
	CHECK(fit->bounds.w <= 400.f + 0.5f);
	CHECK(fit->bounds.w >= 100.f - 0.5f);
	CHECK(clamped->bounds.w <= 150.f + 0.5f); // MaxWidth l'emporte sur le contenu
	// Sans FitWidth, la largeur reste celle donnée par le parent (ici la colonne).
	CHECK(automatic->bounds.w > clamped->bounds.w);
}

TEST(Retained_ModalCloseButtonIsRealWidgetWithTooltip) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	bool closed = false;
	f.Present(ui, ui::Modal().Title("Test").Width(400.f).Height(300.f)
					  .CloseTooltip("Fermer la fenêtre de test")
					  .OnClose([&] { closed = true; })
					  .Child(ui::Text("contenu")));
	ui::Node *x = ui.Find("##modal-close").Get();
	REQUIRE(x);
	CHECK(x->type == ui::wt::toolbutton);  // la croix est un vrai bouton widget
	CHECK(x->modalCloseButton);
	REQUIRE(x->tooltip.get() != nullptr);  // info-bulle configurable
	CHECK(x->tooltip->text == "Fermer la fenêtre de test");
	const auto frame = [&] {
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
	};
	const float cx = x->bounds.x + x->bounds.w * 0.5f, cy = x->bounds.y + x->bounds.h * 0.5f;
	Mouse(f, cx, cy, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, cx, cy, SDL_BUTTON_LEFT, false);
	frame();
	CHECK(closed);
}

TEST(Choice_EditableValueTypedOrPicked) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Context u(f.canvas, f.events);
	const std::vector<std::string_view> sizes{"8", "10", "11", "12", "14"};
	std::string value = "11";
	bool changed = false;
	const sdl3::FRect box{20, 20, 200, 30};
	const auto frame = [&] {
		ImmediateFrame(f, u, {0, 0, 400, 500}, [&] { changed = u.Choice(box, "taille", value, sizes) || changed; });
	};
	const auto click = [&](float x, float y) {
		Mouse(f, x, y, SDL_BUTTON_LEFT, true);
		frame();
		Mouse(f, x, y, SDL_BUTTON_LEFT, false);
		frame();
	};
	frame();
	// Valeur libre saisie au clavier (hors de la liste), validée par Entrée.
	const auto clear = [&] { // fin du champ puis effacement (sans raccourci Ctrl : le modificateur simulé resterait actif)
		Key(f, SDLK_END);
		frame();
		for (int i = 0; i < 6; ++i) {
			Key(f, SDLK_BACKSPACE);
			frame();
		}
	};
	click(box.x + box.w / 2 - 10, box.y + 15);
	clear();
	Type(f, "10.5");
	frame();
	CHECK(!changed); // pas encore validée
	Key(f, SDLK_RETURN);
	frame();
	CHECK(changed);
	CHECK(value == "10.5");
	// Flèche suivante : valeur hors liste → première suggestion.
	changed = false;
	click(box.x + box.w - 15, box.y + 15);
	CHECK(changed);
	CHECK(value == "8");
	// Frappe « 1 » : liste filtrée (10, 11, 12, 14), choix de la troisième entrée.
	changed = false;
	click(box.x + box.w / 2 - 10, box.y + 15);
	clear();
	Type(f, "1");
	frame();
	frame();
	const float itemH = u.Style().rowHeight - 4.f;
	click(box.x + 30, box.y + box.h + 2 + itemH * 2.5f);
	frame();
	CHECK(changed);
	CHECK(value == "12");
}

TEST(Canvas_AddFontFiles) {
	Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	const std::string ubuntu = "assets/fonts/Ubuntu/Ubuntu-Regular.ttf", bold = "assets/fonts/Ubuntu/Ubuntu-Bold.ttf";
	if (!std::filesystem::exists(ubuntu))
		SKIP("polices Ubuntu du dépôt absentes");
	const sdl3::CanvasFont a = f.canvas.AddFont(ubuntu);
	const sdl3::CanvasFont b = f.canvas.AddFont(bold);
	CHECK(int(a) >= 4); // après les familles prédéfinies
	CHECK(int(b) == int(a) + 1);
	CHECK(f.canvas.AddFont(ubuntu) == a); // même fichier, même identifiant
	CHECK(f.canvas.AddFont("absent.ttf") == sdl3::CanvasFont::Regular);
	const float wa = f.canvas.MeasureText("Bonjour le monde", 20.f, a), wb = f.canvas.MeasureText("Bonjour le monde", 20.f, b);
	CHECK(wa > 50.f);
	CHECK(wb > wa); // le gras est plus large
	f.canvas.Begin();
	CHECK(f.canvas.Text(10, 10, "Texte", sdl3::Color{0, 0, 0, 255}, 18.f, b) > 0.f);
	f.canvas.End();
}

// Joystick : géométrie partagée dessin/saisie, axe normalisé, zone morte ré-étalée, projection 3D.
TEST(Layout_JoystickGeometryAndAxis) {
	const ui::JoystickValue center = ui::JoystickAxis(0.f, 0.f, 50.f, 0.2f);
	CHECK(!center.active && center.x == 0.f && center.y == 0.f);
	CHECK(!ui::JoystickAxis(9.f, 0.f, 50.f, 0.2f).active); // dans la zone morte (0.18 < 0.2)
	const ui::JoystickValue right = ui::JoystickAxis(50.f, 0.f, 50.f, 0.2f);
	CHECK(right.active && Near(right.x, 1.f, 1e-4f) && Near(right.y, 0.f, 1e-4f));
	const ui::JoystickValue up = ui::JoystickAxis(0.f, -50.f, 50.f, 0.2f); // écran y vers le bas → axe vers le haut
	CHECK(up.active && Near(up.y, 1.f, 1e-4f));
	const ui::JoystickValue diag = ui::JoystickAxis(100.f, 100.f, 50.f, 0.f); // hors course : borné au cercle
	CHECK(diag.active && Near(diag.x, 0.70710678f, 1e-3f) && Near(diag.y, -0.70710678f, 1e-3f));
	const ui::JoystickValue scaled = ui::JoystickAxis(30.f, 0.f, 50.f, 0.2f); // (0.6 − 0.2) / 0.8 = 0.5
	CHECK(scaled.active && Near(scaled.x, 0.5f, 1e-4f));
	const ui::JoystickValue invalid = ui::JoystickAxis(1.f, 1.f, 0.f, 0.2f);
	CHECK(!invalid.active && invalid.x == 0.f);
	const ui::JoyVec3 v3 = ui::JoystickTo3D({0.5f, 0.75f, true}, 2.f);
	CHECK(Near(v3.x, 0.5f) && Near(v3.y, 2.f) && Near(v3.z, 0.75f));

	const sdl3::FRect area{100.f, 100.f, 200.f, 200.f};
	const ui::JoystickGeometry g = ui::MakeJoystickGeometry(area, 1.f, 0.f);
	CHECK(Near(g.base.x, 200.f) && Near(g.base.y, 200.f));
	CHECK(Near(g.radius, 92.f) && Near(g.travel, g.radius - g.knobRadius));
	CHECK(Near(g.knob.x, g.base.x + g.travel) && Near(g.knob.y, g.base.y));
	const ui::JoystickGeometry upG = ui::MakeJoystickGeometry(area, 0.f, 1.f);
	CHECK(Near(upG.knob.x, g.base.x) && Near(upG.knob.y, g.base.y - g.travel));
	// Base flottante : bornée à l'intérieur de la zone.
	const ui::JoystickGeometry floatG = ui::MakeJoystickGeometryAt(area, {0.f, 0.f}, 0.f, 0.f);
	CHECK(floatG.base.x >= area.x && floatG.base.y >= area.y);
	CHECK(floatG.base.x <= area.Right() && floatG.base.y <= area.Bottom());
}

TEST(Retained_JoystickDragResetsAndMaps3D) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	float bx = 0.f, by = 0.f;
	ui::JoystickValue last{};
	ui::JoyVec3 last3{};
	int moves = 0;
	const auto build = [&] {
		return ui::Box().Child(ui::Joystick().Id("stick").Width(200.f).Height(200.f).Position(ui::Position::Absolute)
								   .Left(100.f).Top(100.f).Deadzone(0.2f).JoystickVertical(1.5f)
								   .BindJoystick(bx, by)
								   .OnMove([&](const ui::JoystickValue &v) { last = v; ++moves; })
								   .OnMove3D([&](const ui::JoyVec3 &v) { last3 = v; }));
	};
	const auto frame = [&] { f.Present(ui, build()); };
	frame();
	ui::Node *stick = ui.Find("stick").Get();
	REQUIRE(stick != nullptr);
	CHECK(Near(stick->bounds.w, 200.f) && Near(stick->bounds.h, 200.f));
	const ui::JoystickGeometry g = ui::MakeJoystickGeometry(stick->content, 0.f, 0.f);
	const float travel = g.travel;
	// Appui à droite du centre : axe positif, valeur ré-étalée par la zone morte.
	Mouse(f, g.base.x + 40.f, g.base.y, SDL_BUTTON_LEFT, true);
	frame();
	CHECK(ui.Find("stick")->joystick.active);
	CHECK(bx > 0.5f && bx < 0.7f);
	CHECK(Near(by, 0.f, 1e-3f));
	CHECK(Near(bx, *ui.Find("stick").operator->()->joyXRef, 1e-5f));
	CHECK(last.active);
	CHECK(Near(last3.x, bx, 1e-4f) && Near(last3.y, 1.5f) && Near(last3.z, by, 1e-4f));
	CHECK(moves >= 1);
	// Glissé pendant l'appui : la direction suit le pointeur (haut + droite).
	SDL_Event motion{};
	motion.type = SDL_EVENT_MOUSE_MOTION;
	motion.motion.x = g.base.x + 30.f;
	motion.motion.y = g.base.y - 20.f;
	SDL_PushEvent(&motion);
	f.events.Poll();
	frame();
	CHECK(bx > 0.f && by > 0.f);
	CHECK_NEAR(std::hypot(bx, by), (std::hypot(30.f / travel, 20.f / travel) - 0.2f) / 0.8f, 0.02f);
	CHECK(Near(by / bx, 20.f / 30.f, 0.02f)); // même pente que le glissé écran (y inversé)
	// Relâchement : retour au centre, callback reçoit l'état neutre.
	Mouse(f, g.base.x + 30.f, g.base.y - 20.f, SDL_BUTTON_LEFT, false);
	frame();
	CHECK(!ui.Find("stick")->joystick.active);
	CHECK(bx == 0.f && by == 0.f);
	CHECK(!last.active && last.x == 0.f && last.y == 0.f);
	CHECK(Near(ui.Find("stick")->joystick.displayX, 0.f) && Near(ui.Find("stick")->joystick.displayY, 0.f));
}

TEST(Retained_JoystickFloatingBase) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	float bx = 0.f, by = 0.f;
	const auto build = [&] {
		return ui::Box().Child(ui::Joystick().Id("float").Width(220.f).Height(220.f).Position(ui::Position::Absolute)
								   .Left(50.f).Top(50.f).FloatingBase().Deadzone(0.1f).BindJoystick(bx, by));
	};
	const auto frame = [&] { f.Present(ui, build()); };
	frame();
	// Appui décentré : la base flottante s'installe sous le doigt, l'axe part de zéro.
	Mouse(f, 130.f, 130.f, SDL_BUTTON_LEFT, true);
	frame();
	ui::Node *joystickNode = ui.Find("float").Get();
	REQUIRE(joystickNode != nullptr);
	CHECK(joystickNode->joystick.active && joystickNode->joystick.hasBase);
	CHECK(Near(joystickNode->joystick.base.x, 130.f, 15.f) && Near(joystickNode->joystick.base.y, 130.f, 15.f));
	CHECK(Near(bx, 0.f, 1e-3f) && Near(by, 0.f, 1e-3f));
	const float baseX = joystickNode->joystick.base.x;
	// Glissé de 25 px vers le bas : axe y négatif (vers le bas de l'écran).
	SDL_Event motion{};
	motion.type = SDL_EVENT_MOUSE_MOTION;
	motion.motion.x = baseX;
	motion.motion.y = 155.f;
	SDL_PushEvent(&motion);
	f.events.Poll();
	frame();
	CHECK(by < -0.1f && Near(bx, 0.f, 1e-3f));
	Mouse(f, baseX, 155.f, SDL_BUTTON_LEFT, false);
	frame();
	CHECK(bx == 0.f && by == 0.f && !ui.Find("float")->joystick.active);
}


TEST(Retained_BindVisibleEnabledAndTooltip) {
	Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	ui::Ui ui(f.canvas, f.events);
	bool visible = true, enabled = true;
	std::string tip = "Premier";
	f.Present(ui, ui::Column().Children({
					  ui::Box().Id("a").BindVisible(visible).Height(20.f),
					  ui::Button("Action").Id("b").BindEnabled(enabled),
					  ui::Box().Id("c").BindTooltip(tip).Height(20.f),
				  }));
	ui::Widget a = ui.Find("a"), b = ui.Find("b"), c = ui.Find("c");
	REQUIRE(a && b && c);
	CHECK(!a->hidden && !b->disabled);
	REQUIRE(c->tooltip != nullptr);
	CHECK_EQ(c->tooltip->text, std::string("Premier"));
	// Changement des variables liées : appliqué à l'image suivante sans reconstruire l'arbre.
	visible = false;
	enabled = false;
	tip = "Second";
	f.canvas.Begin();
	ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
	f.canvas.End();
	CHECK(ui.Find("a")->hidden);
	CHECK(ui.Find("b")->disabled);
	CHECK_EQ(ui.Find("c")->tooltip->text, std::string("Second"));
	// Réaffichage / réactivation.
	visible = true;
	enabled = true;
	f.canvas.Begin();
	ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
	f.canvas.End();
	CHECK(!ui.Find("a")->hidden && !ui.Find("b")->disabled);
}

TEST(Retained_PatchTargetedUpdate) {
	Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	ui::Ui ui(f.canvas, f.events);
	const auto rows = [](int count, int offset) {
		ui::WidgetBuilder col = ui::Column().Gap(2);
		for (int i = 0; i < count; ++i)
			col.Child(ui::Button(std::format("ligne {} · {}", offset + i, i)).Id(std::format("row{}", i)).Height(28.f));
		return col;
	};
	f.Present(ui, ui::Column().Children({
					  ui::Scroll().Id("list").Height(100.f).Child(rows(30, 0)),
					  ui::Expander("Détails").Id("exp").Children({ui::Text("corps").Id("body")}),
				  }));
	ui::Node *scroll = ui.Find("list").Get();
	REQUIRE(scroll);
	scroll->scroll.y = 60.f;
	ui.Find("exp").Get()->open = true;
	// Remplacement ciblé : seule la liste est reconstruite, son défilement et la section voisine sont conservés.
	CHECK(ui.Patch("list", ui::Scroll().Id("list").Height(100.f).Child(rows(20, 100))));
	REQUIRE(ui.Find("list"));
	CHECK_NEAR(ui.Find("list")->scroll.y, 60.f, 0.5f);
	CHECK(ui.Find("exp")->open);
	CHECK(ui.Find("row0"));
	CHECK_EQ(ui.Find("row0")->text, std::string("ligne 100 · 0"));
	CHECK(!ui.Find("row29")); // identifiant de l'ancien sous-arbre retiré de l'index
	CHECK(!ui.Patch("absent", ui::Text("x")));
}

TEST(Retained_RenderCullsOffscreenWidgets) {
	Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	ui::Ui ui(f.canvas, f.events);
	int painted = 0;
	ui::WidgetBuilder col = ui::Column().Gap(0);
	for (int i = 0; i < 40; ++i)
		col.Child(ui::Custom([&painted](sdl3::Canvas &c, const sdl3::FRect &r) {
			++painted;
			c.FillRect(r, sdl3::Rgba(30, 40, 50));
		}).Id(std::format("row{}", i)).Height(24.f));
	f.Present(ui, ui::Column().Children({ui::Scroll().Id("list").Width(300.f).Height(100.f).Child(std::move(col))}));
	painted = 0;
	f.canvas.Begin();
	ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
	f.canvas.End();
	ui::Ui::RenderStats stats = ui.LastRenderStats();
	CHECK(painted > 0);
	CHECK(painted <= 6); // 100 px de haut / 24 px par ligne : seules les lignes visibles sont dessinées
	CHECK(stats.culled > 25);
	CHECK(stats.rendered < stats.visited);
	// Après défilement, les nouvelles lignes visibles sont rendues (et les anciennes écartées).
	ui.Find("list").Get()->scroll.y = 600.f;
	painted = 0;
	f.canvas.Begin();
	ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
	f.canvas.End();
	CHECK(painted > 0 && painted <= 6);
}


TEST(Retained_FocusByWidgetId) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	std::string first = "a", second = "";
	f.Present(ui, ui::Column().Children({
					  ui::LineEdit().Id("first").Bind(first),
					  ui::LineEdit().Id("second").Bind(second),
				  }));
	CHECK(ui.Focus("second"));
	CHECK(!ui.Focus("absent"));
	f.canvas.Begin();
	ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
	f.canvas.End();
	Type(f, "xyz");
	f.canvas.Begin();
	ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
	f.canvas.End();
	CHECK_EQ(second, std::string("xyz"));
	CHECK_EQ(first, std::string("a"));
}


TEST(Retained_TabKeyDeliveredToFocusedListener) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	SDL_Keycode got = 0;
	f.Present(ui, ui::Column().Children({
					  ui::LineEdit().Id("field").OnKeyEvent([&](const ui::KeyEvent &ev) {
						  if (ev.kind == ui::KeyEvent::Kind::Down)
							  got = ev.keycode;
					  }),
					  ui::Button("Autre").Id("other"),
				  }));
	REQUIRE(ui.Focus("field"));
	Key(f, SDLK_TAB);
	f.canvas.Begin();
	ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
	f.canvas.End();
	CHECK_EQ(got, SDLK_TAB); // Tab est livré au widget qui écoute les touches (pas de changement de focus)
	Type(f, "x");
	f.canvas.Begin();
	ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
	f.canvas.End();
	CHECK_EQ(ui.Find("field")->text, std::string("x"));
}

TEST(Retained_CallbackWriteSurvivesBoundWidgets) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	float size = 1.68f;
	bool on = true;
	int choice = 2;
	std::string name = "Kuro";
	f.Present(ui, ui::Column().Width(300.f).Gap(6.f).Children({
					  ui::Slider(0.f, 2.f).Id("size").Bind(size),
					  ui::Slider(0.f, 2.f).Id("twin").Bind(size),
					  ui::Checkbox("C").Id("on").Bind(on),
					  ui::ComboBox().Options({"a", "b", "c"}).Id("choice").Bind(choice),
					  ui::LineEdit().Id("name").Bind(name),
					  ui::Button("R").Id("reset").OnClick([&] { size = 1.f, on = false, choice = 0, name.clear(); }),
				  }));
	const auto frame = [&] {
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
	};
	const auto click = [&](std::string_view id) {
		const sdl3::FRect b = ui.Find(id).Bounds();
		const float cx = b.x + b.w * 0.5f, cy = b.y + b.h * 0.5f;
		Mouse(f, cx, cy, SDL_BUTTON_LEFT, true);
		frame();
		Mouse(f, cx, cy, SDL_BUTTON_LEFT, false);
		frame();
		frame();
	};
	// Le rappel d'un bouton écrit dans les variables liées : les widgets suivent, sans rien écraser.
	click("reset");
	CHECK_NEAR(size, 1.f, 1e-4f);
	CHECK(!on);
	CHECK_EQ(choice, 0);
	CHECK(name.empty());
	CHECK_NEAR(ui.Find("size")->value, 1.f, 1e-4f);
	CHECK(ui.Find("name")->text.empty());
	// Un geste sur le widget écrit toujours dans la variable, même partagée par deux widgets.
	size = 0.2f;
	frame();
	click("size");
	CHECK_NEAR(size, 1.f, 0.05f);
	CHECK_NEAR(ui.Find("twin")->value, size, 1e-4f);
	click("on");
	CHECK(on);
}

TEST(Retained_ParameterSliderFollowsItsStep) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	static constexpr math::F32Parameter kSize{1.f, 0.3f, 2.f, 0.25f, 2, " m"};
	ui::Ui ui(f.canvas, f.events);
	float size = kSize.value, smooth = 0.f;
	f.Present(ui, ui::Column().Width(300.f).Gap(6.f).Children({
					  ui::Slider(kSize).Id("size").Bind(size),
					  ui::Slider(0.f, 1.f).Id("smooth").Bind(smooth),
				  }));
	const auto frame = [&] {
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
	};
	const auto press = [&](std::string_view id, float part) {
		const sdl3::FRect b = ui.Find(id).Bounds();
		Mouse(f, b.x + b.w * part, b.y + b.h * 0.5f, SDL_BUTTON_LEFT, true);
		frame();
		Mouse(f, b.x + b.w * part, b.y + b.h * 0.5f, SDL_BUTTON_LEFT, false);
		frame();
	};
	CHECK_EQ(ui.Find("size")->valueDecimals, 2);
	CHECK_EQ(ui.Find("size")->placeholder, std::string(" m"));
	for (const float part : {0.2f, 0.33f, 0.41f, 0.6f}) { // valeurs proposées : le défaut ± un nombre entier de pas
		press("size", part);
		const float steps = (size - kSize.value) / kSize.step;
		CHECK_NEAR(steps, std::round(steps), 1e-3f);
	}
	press("size", 0.002f); // tout à gauche : le minimum, même hors du pas
	CHECK_NEAR(size, kSize.min, 1e-4f);
	press("smooth", 0.337f); // sans pas : continu
	CHECK(std::fabs(smooth * 20.f - std::round(smooth * 20.f)) > 1e-3f);
}

TEST(Retained_ToggleCheckboxCallbacksAndFocusHelpers) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	int toggles = 0, checks = 0;
	bool bound = false;
	f.Present(ui, ui::Column().Gap(6.f).Children({
					  ui::ToggleButton("T").Id("toggle").OnClick([&] { ++toggles; }),
					  ui::Checkbox("C").Id("check").Bind(bound).OnClick([&] { ++checks; }),
					  ui::Spinner().Id("spin"),
					  ui::LineEdit().Id("field"),
				  }));
	const auto frame = [&] {
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
	};
	const auto click = [&](std::string_view id) {
		const sdl3::FRect b = ui.Find(id).Bounds();
		const float cx = b.x + b.w * 0.5f, cy = b.y + b.h * 0.5f;
		Mouse(f, cx, cy, SDL_BUTTON_LEFT, true);
		frame();
		Mouse(f, cx, cy, SDL_BUTTON_LEFT, false);
		frame();
	};
	click("toggle");
	CHECK_EQ(toggles, 1);
	click("check");
	CHECK_EQ(checks, 1);
	CHECK(bound); // la case liée est basculée avant le rappel
	CHECK(ui.LastRenderStats().rendered > 0);
	// Focus clavier retenu : exposé, testable et effaçable.
	CHECK(!ui.HasKeyboardFocus());
	CHECK(ui.Focus("field"));
	CHECK(ui.HasKeyboardFocus());
	CHECK(ui.HasFocus("field"));
	ui.ClearFocus();
	CHECK(!ui.HasKeyboardFocus());
	CHECK(!ui.HasFocus("field"));
}

TEST(Scroll_HiddenOverflowFitsTheContentToTheWidth) {
	Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	ui::Ui ui(f.canvas, f.events);
	const auto wide = [](std::string id) { return ui::Row().Id(std::move(id)).Children({ui::Button("Un premier libellé long").Grow(), ui::Button("Un second libellé long").Grow()}); };
	f.Present(ui, ui::Column().Children({
					  ui::Scroll().Id("free").Width(120.f).Height(100.f).Child(wide("free.row")),
					  ui::Scroll().Id("fit").Width(120.f).Height(100.f).OverflowX(ui::Overflow::Hidden).Child(wide("fit.row")),
				  }));
	CHECK(ui.Find("free.row").Bounds().w > 130.f); // plus large que la zone : barre horizontale
	CHECK_NEAR(ui.Find("fit.row").Bounds().w, 120.f, 0.5f);
}

TEST(Icons_TexturesFollowTheirImage) {
	Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	// Les images d'un arbre remplacé sont libérées et leurs adresses resservent, souvent dans un autre
	// ordre : chaque bouton doit quand même montrer la sienne.
	std::vector<std::string> icons = {"select", "eraser", "paint", "line", "rectangle", "circle", "polygon"};
	const auto draw = [&](ui::Ui &ui) {
		ui::WidgetBuilder row = ui::Row().Height(40.f).Background(sdl3::Rgba(20, 20, 20)); // l'image précédente reste dessous
		for (const std::string &icon : icons)
			row.Child(ui::ToolButton("assets/icons/" + icon + ".svg", true).Width(32.f).Height(32.f));
		f.Present(ui, std::move(row));
		std::vector<uint32_t> out;
		if (auto pixels = f.renderer->ReadPixels(); pixels.IsOk())
			for (int y = 0; y < 32; ++y)
				for (int x = 0; x < 32 * int(icons.size()); ++x)
					if (const auto p = pixels.Value().ReadPixel(x, y); p.IsSome())
						out.push_back(uint32_t(p.Value().r) << 16 | uint32_t(p.Value().g) << 8 | p.Value().b);
		return out;
	};
	ui::Ui kept(f.canvas, f.events);
	for (int round = 0; round < 6; ++round) {
		f.Present(kept, ui::Row()); // l'arbre vide libère les images précédentes
		const std::vector<uint32_t> shown = draw(kept);
		ui::Ui fresh(f.canvas, f.events);
		REQUIRE(!shown.empty());
		CHECK(shown == draw(fresh));
		std::ranges::reverse(icons);
		std::ranges::rotate(icons, icons.begin() + 2);
	}
}

TEST(AutoFocus_TakesTheKeyboardWhenItAppears) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	std::string query;
	const auto tree = [&](bool palette) {
		ui::WidgetBuilder root = ui::Column().Children({ui::LineEdit().Id("other"), ui::Button("Ouvrir").Id("open")});
		if (palette)
			root.Child(ui::LineEdit().Id("query").Bind(query).AutoFocus());
		return root;
	};
	f.Present(ui, tree(false));
	CHECK(ui.Focus("other"));
	f.Present(ui, tree(true)); // apparu : il prend le clavier à l'autre champ
	CHECK(ui.HasFocus("query"));
	CHECK(ui.Focus("other"));
	f.Present(ui, tree(true)); // déjà là : l'utilisateur est parti ailleurs, rien ne lui est repris
	CHECK(ui.HasFocus("other"));
	ui.ClearFocus();
	f.Present(ui, tree(true));
	CHECK(ui.HasFocus("query"));
	f.Present(ui, tree(false));
	CHECK(!ui.HasKeyboardFocus());
}
