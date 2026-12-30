/// Bulle de saisie : placement, clavier, validation, clics retenus.
#include <cpp-maker/test.hpp>

#include <string>

#include <ui/entry.hpp>
#include <ui/ui.hpp>

#include "ui_fixture.hpp"

namespace {

/// Fond cliquable, bulle au-dessus quand le modèle est ouvert ; l'arbre suit `version`, comme dans une application.
struct Desk {
	uitest::Fixture f;
	ui::Context immediate;
	std::optional<ui::Ui> ui;
	ui::EntryModel entry;
	int below = 0, accepted = 0;

	Desk() : immediate(f.canvas, f.events) {
		ui.emplace(f.canvas, f.events);
		ui->SetImmediateContext(&immediate);
	}
	void Frame() {
		(void)ui->Rebuild(entry.version + 1, [&] {
			ui::WidgetBuilder stack = ui::Box().Display(ui::Display::Stack).Width(800.f).Height(600.f).Child(ui::Box().Id("desk").Width(800.f).Height(600.f).OnButtonLeft([&] { ++below; }));
			if (entry.open)
				stack.Child(ui::EntryBubble(entry, immediate.Style()));
			return stack;
		});
		f.canvas.Begin();
		ui->Present(0.016f, sdl3::FRect{0, 0, uitest::kW, uitest::kH});
		f.canvas.End();
	}
	void Idle(int frames = 2) {
		for (int i = 0; i < frames; ++i) {
			f.events.Poll();
			Frame();
		}
	}
	void Press(SDL_Keycode key, SDL_Keymod mods = SDL_KMOD_NONE) {
		uitest::Key(f, key, mods);
		Frame();
		uitest::KeyUp(f, SDLK_LCTRL); // plus aucun modificateur
	}
	void Type(const char *text) {
		uitest::Type(f, text);
		Frame();
	}
	void Click(float x, float y) {
		uitest::Motion(f, x, y);
		Frame();
		uitest::Mouse(f, x, y, SDL_BUTTON_LEFT, true);
		Frame();
		uitest::Mouse(f, x, y, SDL_BUTTON_LEFT, false);
		Frame();
		Idle();
	}
	void Open(sdl3::FRect target) {
		const auto digits = [](const std::string &s) { return ui::EntryReading{!s.empty() && s.find_first_not_of("0123456789") == std::string::npos, "note"}; };
		entry.Open("Titre", {{.label = "A", .text = "12", .read = digits}, {.label = "B", .text = "34", .read = digits}}, target, [this] { ++accepted; });
		Idle();
	}
};

} // namespace

TEST(Entry, KeyboardFlow) {
	Desk d;
	if (!d.f.ok)
		SKIP("affichage indisponible");
	d.Idle();
	d.Open({300, 100, 40, 40});
	CHECK(bool(d.ui->Find("entry.bubble")));
	CHECK(d.ui->Typing()); // le premier champ a le clavier, texte sélectionné : la frappe le remplace
	d.Type("7");
	CHECK_EQ(d.entry.fields[0].text, std::string("7"));
	d.Press(SDLK_TAB);
	d.Type("8");
	CHECK_EQ(d.entry.fields[1].text, std::string("8"));
	d.Press(SDLK_TAB); // le cycle reste dans la bulle
	d.Type("x");
	CHECK_EQ(d.entry.fields[0].text, std::string("x"));
	d.Press(SDLK_RETURN); // illisible : rien ne se ferme
	CHECK(d.entry.open);
	CHECK_EQ(d.accepted, 0);
	d.Press(SDLK_A, SDL_KMOD_CTRL);
	d.Type("9");
	d.Press(SDLK_RETURN);
	CHECK(!d.entry.open);
	CHECK_EQ(d.accepted, 1);
	CHECK_EQ(d.entry.fields[0].text, std::string("9"));
	d.Idle();
	CHECK(!bool(d.ui->Find("entry")));
	CHECK(!d.ui->Typing());

	d.Open({300, 100, 40, 40});
	d.Type("5");
	d.Press(SDLK_ESCAPE);
	CHECK(!d.entry.open);
	d.Open({300, 100, 40, 40});
	d.Press(SDLK_RETURN); // rien de changé : rien à appliquer
	CHECK(!d.entry.open);
	CHECK_EQ(d.accepted, 1);
}

TEST(Entry, PlacementAndOutsideClicks) {
	Desk d;
	if (!d.f.ok)
		SKIP("affichage indisponible");
	d.Idle();
	const auto bounds = [&] { return d.ui->Find("entry.bubble").Bounds(); };
	d.Open({300, 100, 40, 40});
	sdl3::FRect b = bounds();
	CHECK(b.y >= 140.f && b.h > 80.f && b.h < 220.f);
	CHECK_NEAR(b.x + b.w * 0.5f, 320.f, 1.f);
	const sdl3::FRect last = d.ui->Find("entry.1").Bounds();
	CHECK(last.Bottom() <= b.Bottom() && last.y > b.y); // le contenu tient dedans
	d.Click(b.x + 4.f, b.y + 4.f); // dans la bulle : elle reste
	CHECK(d.entry.open);
	d.entry.fields[0].text = "55";
	d.Click(20.f, 500.f); // ailleurs : validé, et le fond ne reçoit rien
	CHECK(!d.entry.open);
	CHECK_EQ(d.accepted, 1);
	CHECK_EQ(d.below, 0);
	d.Click(20.f, 500.f);
	CHECK_EQ(d.below, 1);
	d.Open({780, 570, 20, 20}); // coin bas droit : au-dessus, et entière
	b = bounds();
	CHECK(b.Right() <= 800.f && b.Bottom() <= 570.f && b.y >= 0.f);
	d.entry.fields[0].text = "illisible";
	d.Click(20.f, 20.f);
	CHECK(!d.entry.open);
	CHECK_EQ(d.accepted, 1);
}
