/// Curseur de la souris : widget survolé, widget tenu, retour au curseur par défaut, partage entre interfaces.
#include <cpp-maker/test.hpp>

#include <memory>
#include <optional>
#include <string>

#include <ui/cursor.hpp>
#include <ui/dock.hpp>
#include <ui/meters.hpp>
#include <ui/timeline.hpp>
#include <ui/ui.hpp>

#include "ui_fixture.hpp"

using C = sdl3::SystemCursor;

namespace {

struct Pointer {
	uitest::Fixture f;
	ui::Context immediate;
	std::unique_ptr<ui::Ui> ui;

	Pointer() : immediate(f.canvas, f.events), ui(std::make_unique<ui::Ui>(f.canvas, f.events)) { ui->SetImmediateContext(&immediate); }
	[[nodiscard]] bool Ready() const { return f.ok && f.sdl.has_value(); }

	void Show(ui::WidgetBuilder root) {
		uitest::Motion(f, 790.f, 590.f);
		ui->Root(std::move(root));
		Frame();
		Frame();
	}
	void Frame() {
		f.canvas.Begin();
		ui->Begin(0.016f);
		ui->Render();
		ui->End();
		f.canvas.End();
	}
	/// Curseur affiché quand la souris est en (x, y).
	C At(float x, float y) {
		uitest::Motion(f, x, y);
		Frame();
		return ui::ShownCursor().value_or(C::COUNT);
	}
	/// … au centre du widget `id`.
	C Over(std::string_view id) {
		const sdl3::FRect b = ui->Find(id).Bounds();
		return At(b.x + b.w * 0.5f, b.y + b.h * 0.5f);
	}
	void Button(float x, float y, bool down, uint8_t button = SDL_BUTTON_LEFT) {
		uitest::Mouse(f, x, y, button, down);
		Frame();
	}
	void PressOn(std::string_view id) {
		const sdl3::FRect b = ui->Find(id).Bounds();
		(void)Over(id);
		Button(b.x + b.w * 0.5f, b.y + b.h * 0.5f, true);
	}
};

#define READY(p)                                                                          \
	if (!(p).Ready())                                                                     \
	SKIP("renderer logiciel, polices ou évènements SDL indisponibles")

} // namespace

TEST(Cursor, EachWidgetAnnouncesItsGesture) {
	Pointer p;
	READY(p);
	const auto sized = [](ui::WidgetBuilder w, const char *id) { return w.Id(id).Width(200.f).Height(28.f).Shrink(0.f); };
	p.Show(ui::Column().Width(800.f).Height(600.f).Children({
		sized(ui::Button("b"), "button"), sized(ui::Checkbox("c"), "check"), sized(ui::Switch("s"), "switch"), sized(ui::Selectable("l"), "selectable"),
		sized(ui::ComboBox().Options({"a", "b"}), "combo"), sized(ui::LineEdit(), "line"), sized(ui::Label("texte"), "label"), sized(ui::Text("texte"), "text"),
		sized(ui::Slider(0.f, 1.f), "slider"), sized(ui::SpinBox(0.f, 9.f), "spin"), sized(ui::Knob(0.f, 1.f), "knob"), sized(ui::Joystick(), "joystick"),
		sized(ui::Box().OnClick([] {}), "clickable"), sized(ui::Box(), "box"), sized(ui::Box().Draggable("x"), "draggable"),
	}));
	for (const char *id : {"button", "check", "switch", "selectable", "combo", "clickable"})
		CHECK(p.Over(id) == C::POINTER);
	CHECK(p.Over("line") == C::TEXT);
	CHECK(p.Over("label") == C::TEXT); // son texte se sélectionne
	CHECK(p.Over("text") == C::DEFAULT);
	CHECK(p.Over("slider") == C::SIZE_EW);
	CHECK(p.Over("spin") == C::SIZE_EW);
	const sdl3::FRect spin = p.ui->Find("spin").Bounds();
	CHECK(p.At(spin.Right() - 6.f, spin.y + 14.f) == C::POINTER); // bouton +
	CHECK(p.Over("knob") == C::SIZE_NS);
	CHECK(p.Over("joystick") == C::MOVE);
	CHECK(p.Over("draggable") == C::MOVE);
	CHECK(p.Over("box") == C::DEFAULT);
	CHECK(p.Over("button") == C::POINTER);
	CHECK(p.At(700.f, 500.f) == C::DEFAULT); // plus rien sous la souris
	CHECK(p.ui->Cursor() == C::DEFAULT);
}

TEST(Cursor, HeldWidgetKeepsItsCursor) {
	Pointer p;
	READY(p);
	float value = 0.5f;
	p.Show(ui::Column().Width(800.f).Height(600.f).Children({ui::Slider(0.f, 1.f).Id("slider").Bind(value).Width(200.f).Height(30.f), ui::Button("b").Id("button").Width(200.f).Height(30.f),
															  ui::Fader({.get = [&] { return value; }, .set = [&](float v) { value = v; }}).Id("fader").Width(40.f).Height(200.f)}));
	p.PressOn("slider");
	CHECK(p.Over("button") == C::SIZE_EW);	  // le glissé passe au-dessus d'un bouton
	CHECK(p.At(700.f, 500.f) == C::SIZE_EW); // puis du vide
	p.Button(700.f, 500.f, false);
	CHECK(p.At(700.f, 500.f) == C::DEFAULT);
	p.PressOn("fader"); // vue dessinée qui garde le pointeur
	CHECK(p.Over("button") == C::SIZE_NS);
	const sdl3::FRect b = p.ui->Find("button").Bounds();
	p.Button(b.x + 5.f, b.y + 5.f, false);
	CHECK(p.Over("button") == C::POINTER);
}

TEST(Cursor, DisabledWidgetsSayNo) {
	Pointer p;
	READY(p);
	p.Show(ui::Column().Width(800.f).Height(600.f).Children({ui::Button("b").Id("button").Width(200.f).Height(30.f).Disabled(),
															  ui::Column().Id("form").Width(200.f).Height(80.f).Disabled().Children({ui::Label("nom").Id("label").Height(20.f), ui::LineEdit().Id("line").Height(30.f)})}));
	CHECK(p.Over("button") == C::NOT_ALLOWED);
	CHECK(p.Over("line") == C::NOT_ALLOWED); // formulaire désactivé en bloc
	CHECK(p.Over("label") == C::DEFAULT);	 // un texte n'interdit rien
	p.ui->Find("button").SetEnabled(true);
	CHECK(p.Over("button") == C::POINTER);
}

TEST(Cursor, VanishedWidgetsLeaveTheDefault) {
	Pointer p;
	READY(p);
	bool visible = true;
	p.Show(ui::Column().Width(800.f).Height(600.f).Child(ui::Button("b").Id("button").Width(200.f).Height(30.f).BindVisible(visible)));
	CHECK(p.Over("button") == C::POINTER);
	visible = false;
	p.Frame();
	p.Frame();
	CHECK(ui::ShownCursor() == C::DEFAULT);
	visible = true;
	p.Frame();
	CHECK(p.Over("button") == C::POINTER);
	p.ui->Root(ui::Box().Width(800.f).Height(600.f)); // écran remplacé, souris immobile
	p.Frame();
	CHECK(ui::ShownCursor() == C::DEFAULT);
	p.ui->Root(ui::Button("b").Id("button").Width(200.f).Height(30.f));
	p.Frame();
	CHECK(p.Over("button") == C::POINTER);
	p.ui->SetBlocked(true); // gelée derrière un modal
	p.Frame();
	CHECK(ui::ShownCursor() == C::DEFAULT);
	p.ui->SetBlocked(false);
	p.Frame();
	CHECK(ui::ShownCursor() == C::POINTER);
	p.ui.reset(); // interface détruite
	CHECK(ui::ShownCursor() == C::DEFAULT);
}

TEST(Cursor, StyleAndApplicationWin) {
	Pointer p;
	READY(p);
	bool edge = false;
	p.Show(ui::Column().Width(800.f).Height(600.f).Children({ui::Button("b").Id("arrow").Width(200.f).Height(30.f).Cursor(C::DEFAULT),
															  ui::Box().Id("css").Width(200.f).Height(30.f).Css("#css { cursor: wait; }"),
															  ui::Button("b").Id("at").Width(200.f).Height(30.f).CursorAt([&](sdl3::FPoint) { return edge ? std::optional(C::SIZE_EW) : std::nullopt; })}));
	CHECK(p.Over("arrow") == C::DEFAULT);
	CHECK(p.Over("css") == C::WAIT);
	CHECK(p.Over("at") == C::POINTER); // rien de particulier ici : choix automatique
	edge = true;
	CHECK(p.Over("at") == C::SIZE_EW);
	p.ui->SetCursor(C::PROGRESS); // chargement
	CHECK(p.Over("css") == C::PROGRESS);
	CHECK(p.At(700.f, 500.f) == C::PROGRESS);
	p.ui->ClearCursor();
	CHECK(p.At(700.f, 500.f) == C::DEFAULT);
}

TEST(Cursor, SplittersWindowsAndPopups) {
	Pointer p;
	READY(p);
	float ratio = 0.5f;
	p.Show(ui::Splitter().Id("split").Bind(ratio).Width(400.f).Height(200.f).Children({ui::Box().Id("a").Grow(), ui::Box().Id("b").Grow()}));
	const sdl3::FRect a = p.ui->Find("a").Bounds(), b = p.ui->Find("b").Bounds();
	CHECK(p.At((a.Right() + b.x) * 0.5f, 100.f) == C::SIZE_EW);
	CHECK(p.At(50.f, 100.f) == C::DEFAULT);

	p.Show(ui::Box().Width(800.f).Height(600.f).Child(ui::SubWindow("w").Id("win").At(100.f, 100.f).Width(200.f).Height(150.f).Resizable()));
	const sdl3::FRect w = p.ui->Find("win").Bounds();
	const float cx = w.x + w.w * 0.5f, cy = w.y + w.h * 0.5f;
	CHECK(p.At(w.Right() - 1.f, cy) == C::SIZE_EW);
	CHECK(p.At(cx, w.Bottom() - 1.f) == C::SIZE_NS);
	CHECK(p.At(w.Right() - 1.f, w.Bottom() - 1.f) == C::SIZE_NWSE);
	CHECK(p.At(cx, cy) == C::DEFAULT);
	CHECK(p.At(cx, w.y + 8.f) == C::DEFAULT); // barre de titre au repos
	CHECK(p.At(w.Right() - 8.f, w.y + 10.f) == C::POINTER); // croix
	(void)p.At(cx, w.y + 8.f);
	p.Button(cx, w.y + 8.f, true);
	CHECK(p.At(cx + 30.f, w.y + 40.f) == C::MOVE);
	p.Button(cx + 30.f, w.y + 40.f, false);

	std::vector<ui::MenuItem> items(2);
	items[0].label = "un";
	items[1].label = "deux";
	items[1].enabled = false;
	p.Show(ui::Column().Width(800.f).Height(600.f).Children({ui::Button("m").Id("menu").Width(200.f).Height(30.f).DropMenu(items), ui::Button("b").Id("under").Width(200.f).Height(200.f)}));
	CHECK(p.Over("under") == C::POINTER);
	p.PressOn("menu");
	const sdl3::FRect m = p.ui->Find("menu").Bounds();
	p.Button(m.x + m.w * 0.5f, m.y + m.h * 0.5f, false);
	REQUIRE(p.ui->MenuOpen("menu"));
	bool seenItem = false, seenDisabled = false;
	for (float y = m.Bottom() + 4.f; y < m.Bottom() + 60.f; y += 4.f) {
		const C c = p.At(m.x + 20.f, y);
		seenItem |= c == C::POINTER;
		seenDisabled |= c == C::NOT_ALLOWED;
	}
	CHECK(seenItem);
	CHECK(seenDisabled);
	CHECK(p.At(m.x + 195.f, m.Bottom() + 190.f) == C::DEFAULT); // le bouton dessous est inactif tant que le menu est ouvert
}

TEST(Cursor, ListsTablesAndTabs) {
	Pointer p;
	READY(p);
	ui::TableModel model;
	model.rowCount = [] { return size_t(2); };
	model.columnCount = [] { return size_t(2); };
	p.Show(ui::Column().Width(800.f).Height(600.f).Children({ui::TabBar().Id("tabs").Tabs({"un", "deux"}).Width(300.f).Height(30.f), ui::TableView().Id("table").Model(model).Width(300.f).Height(300.f),
															  ui::Scroll().Id("scroll").Width(200.f).Height(60.f).Child(ui::TextArea().Height(400.f).Id("area"))}));
	CHECK(p.Over("tabs") == C::POINTER);
	const sdl3::FRect t = p.ui->Find("table").Bounds();
	bool border = false;
	for (float x = t.x + 100.f; x < t.x + 200.f; x += 3.f)
		border |= p.At(x, t.y + 10.f) == C::SIZE_EW;
	CHECK(border);										   // bord de colonne
	CHECK(p.At(t.x + 40.f, t.y + 10.f) == C::POINTER);	   // tri
	CHECK(p.At(t.x + 40.f, t.Bottom() - 20.f) == C::DEFAULT); // sous la dernière ligne
	const sdl3::FRect s = p.ui->Find("scroll").Bounds();
	CHECK(p.At(s.x + 20.f, s.y + 20.f) == C::TEXT);
	CHECK(p.At(s.Right() - 4.f, s.y + 30.f) == C::DEFAULT); // barre de défilement : la flèche
}

TEST(Cursor, DragAndDropTellsWhereItCanLand) {
	Pointer p;
	READY(p);
	p.Show(ui::Column().Width(800.f).Height(600.f).Children({ui::Button("src").Id("src").Width(100.f).Height(60.f).Draggable("x"),
															  ui::Box().Id("dst").Width(100.f).Height(60.f).DropTarget([](const std::string &) {}), ui::Box().Id("no").Width(100.f).Height(60.f)}));
	p.PressOn("src");
	CHECK(ui::ShownCursor() == C::POINTER); // appui sans bouger : un clic
	CHECK(p.Over("dst") == C::MOVE);
	CHECK(p.Over("no") == C::NOT_ALLOWED);
	const sdl3::FRect no = p.ui->Find("no").Bounds();
	p.Button(no.x + 5.f, no.y + 5.f, false);
	CHECK(p.Over("no") == C::DEFAULT);
}

TEST(Cursor, TimelineEditors) {
	Pointer p;
	READY(p);
	ui::TimeAxis axis;
	axis.scale = 1.0;
	axis.snap = 1;
	ui::ClipLanesModel lanes;
	lanes.axis = &axis;
	lanes.lanes = 2;
	lanes.laneHeight = 50.f;
	lanes.clips = {{.id = 1, .lane = 0, .start = 100, .length = 200, .label = "a"}};
	p.Show(ui::ClipLanes(lanes).Width(700.f));
	const sdl3::FRect a = lanes.area;
	CHECK(p.At(a.x + 200.f, a.y + 25.f) == C::MOVE);
	CHECK(p.At(a.x + 298.f, a.y + 25.f) == C::SIZE_EW);
	CHECK(p.At(a.x + 102.f, a.y + 25.f) == C::SIZE_EW);
	CHECK(p.At(a.x + 400.f, a.y + 25.f) == C::DEFAULT);
	(void)p.At(a.x + 298.f, a.y + 25.f);
	p.Button(a.x + 298.f, a.y + 25.f, true);
	CHECK(p.At(a.x + 420.f, a.y + 75.f) == C::SIZE_EW); // rognage en cours
	p.Button(a.x + 420.f, a.y + 75.f, false);
	CHECK(p.At(a.x + 600.f, a.y + 75.f) == C::DEFAULT);
	lanes.tool = ui::ClipLanesModel::Tool::Split;
	CHECK(p.At(a.x + 200.f, a.y + 25.f) == C::CROSSHAIR);
}

TEST(Cursor, ImmediateWidgets) {
	Pointer p;
	READY(p);
	ui::Context u(p.f.canvas, p.f.events);
	float value = 0.5f;
	std::string text;
	bool shown = true;
	std::optional<C> wanted;
	const auto frame = [&] {
		p.f.canvas.Begin();
		u.Begin(0.016f);
		u.BeginColumn({0, 0, 800, 600});
		if (shown)
			(void)u.ButtonAt({10, 10, 100, 30}, "bouton");
		(void)u.ButtonAt({10, 50, 100, 30}, "gris", false);
		(void)u.SliderAt({10, 90, 200, 30}, "slider", value, 0.f, 1.f);
		(void)u.TextInputAt({10, 130, 200, 30}, "champ", text);
		if (wanted)
			u.SetCursor(*wanted);
		u.EndColumn();
		u.End();
		p.f.canvas.End();
		return ui::ShownCursor().value_or(C::COUNT);
	};
	const auto at = [&](float x, float y) {
		uitest::Motion(p.f, x, y);
		return frame();
	};
	CHECK(at(50, 25) == C::POINTER);
	shown = false;
	CHECK(at(50, 25) == C::DEFAULT); // le bouton a disparu sous la souris
	CHECK(at(50, 65) == C::NOT_ALLOWED);
	CHECK(at(50, 145) == C::TEXT);
	CHECK(at(500, 500) == C::DEFAULT);
	wanted = C::CROSSHAIR; // demande de l'application, à renouveler à chaque image
	CHECK(at(500, 500) == C::CROSSHAIR);
	CHECK(at(50, 145) == C::CROSSHAIR);
	CHECK(at(100, 105) == C::CROSSHAIR);
	uitest::Mouse(p.f, 100, 105, SDL_BUTTON_LEFT, true);
	CHECK(frame() == C::SIZE_EW); // curseur tenu : l'application ne le lui prend pas
	CHECK(at(500, 500) == C::SIZE_EW);
	uitest::Mouse(p.f, 500, 500, SDL_BUTTON_LEFT, false);
	wanted.reset();
	(void)frame();
	CHECK(at(500, 500) == C::DEFAULT);
}

TEST(Cursor, InterfacesShareOneCursor) {
	CHECK(ui::ShownCursor() == C::DEFAULT);
	ui::CursorClaim title, screen;
	const auto frame = [&](C a, C b, ui::CursorPriority pa = ui::CursorPriority::Hover) {
		title.Request(a, pa);
		screen.Request(b);
		return ui::ShownCursor().value_or(C::COUNT);
	};
	CHECK(frame(C::DEFAULT, C::TEXT) == C::TEXT);
	CHECK(frame(C::DEFAULT, C::TEXT) == C::TEXT); // l'autre interface, sans demande, ne l'efface pas
	CHECK(frame(C::POINTER, C::DEFAULT) == C::POINTER);
	CHECK(frame(C::SIZE_EW, C::POINTER, ui::CursorPriority::Held) == C::SIZE_EW); // geste en cours
	CHECK(frame(C::DEFAULT, C::DEFAULT) == C::DEFAULT);
	{
		ui::CursorClaim modal;
		modal.Request(C::WAIT, ui::CursorPriority::Forced);
		CHECK(frame(C::POINTER, C::DEFAULT) == C::WAIT);
	}
	CHECK(ui::ShownCursor() == C::POINTER); // le modal détruit rend la main
	ui::CursorClaim closed;
	closed.Request(C::CROSSHAIR);
	CHECK(ui::ShownCursor() == C::CROSSHAIR);
	(void)frame(C::DEFAULT, C::DEFAULT); // `closed` n'est plus présentée…
	CHECK(frame(C::DEFAULT, C::DEFAULT) == C::DEFAULT); // …son curseur est oublié
}

TEST(Cursor, DockSplittersAndTabs) {
	Pointer p;
	READY(p);
	ui::Context u(p.f.canvas, p.f.events);
	ui::DockLayout dock;
	dock.SetTabs(ui::DockLayout::Side::Left, {{"a", "A"}});
	dock.SetTabs(ui::DockLayout::Side::Center, {{"b", "B"}});
	const auto frame = [&] {
		p.f.canvas.Begin();
		u.Begin(0.016f);
		dock.Draw(u, {0, 0, 800, 600}, {});
		u.End();
		p.f.canvas.End();
		return ui::ShownCursor().value_or(C::COUNT);
	};
	const auto at = [&](float x, float y) {
		uitest::Motion(p.f, x, y);
		return frame();
	};
	bool splitter = false;
	const float edge = dock.Size(ui::DockLayout::Side::Left);
	for (float x = edge - 8.f; x < edge + 8.f; x += 1.f)
		splitter |= at(x, 200.f) == C::SIZE_EW;
	CHECK(splitter);
	CHECK(at(12.f, 12.f) == C::POINTER); // onglet
	CHECK(at(100.f, 200.f) == C::DEFAULT);
	uitest::Mouse(p.f, 12.f, 12.f, SDL_BUTTON_LEFT, true);
	(void)frame();
	CHECK(at(100.f, 200.f) == C::NOT_ALLOWED);	// pas de barre d'onglets ici
	CHECK(at(edge + 60.f, 12.f) == C::MOVE);
	uitest::Mouse(p.f, 100.f, 200.f, SDL_BUTTON_LEFT, false);
	CHECK(at(100.f, 200.f) == C::DEFAULT);
}

TEST(Cursor, ImmediateTabButtons) {
	Pointer p;
	READY(p);
	ui::Context u(p.f.canvas, p.f.events);
	ui::TabItem tab;
	tab.id = "a";
	tab.label = "Onglet";
	tab.buttons = {{ui::icons::Codepoint(ui::icons::MaterialIcons::CLOSE), "Fermer"}};
	int closed = 0, activated = 0;
	const auto frame = [&] {
		p.f.canvas.Begin();
		u.Begin(0.016f);
		const ui::TabBarResult r = u.TabBar("tabs", {0, 0, 600, 32}, std::span(&tab, 1), 0);
		closed += r.button == 0 ? 1 : 0;
		activated += r.activated >= 0 ? 1 : 0;
		u.End();
		p.f.canvas.End();
	};
	// Le bouton est quelque part à droite dans l'onglet : on clique tous les 8 pixels.
	for (float x = 4.f; x < 240.f; x += 8.f) {
		uitest::Motion(p.f, x, 16.f);
		frame();
		frame();
		uitest::Mouse(p.f, x, 16.f, SDL_BUTTON_LEFT, true);
		frame();
		uitest::Mouse(p.f, x, 16.f, SDL_BUTTON_LEFT, false);
		frame();
	}
	CHECK(closed > 0);
	CHECK(activated > 0);
}
