// Formulaire retenu, menus déroulants et boutons de fenêtre (souris simulée, renderer logiciel).
#include <cpp-maker/test.hpp>

#include <array>
#include <optional>

#include <sdl3/core/events_manager.hpp>
#include <sdl3/core/sdl_context.hpp>
#include <sdl3/render/canvas.hpp>
#include <sdl3/render/render.hpp>
#include <ui/form.hpp>
#include <ui/window_frame.hpp>

namespace {

constexpr float kW = 800.f, kH = 600.f;

/// Canvas sur renderer logiciel ; `ok` faux si SDL ou les polices manquent.
struct Fixture {
	std::optional<sdl3::SdlContext> sdl; // file d'évènements (souris simulée)
	std::optional<sdl3::Surface> surface;
	std::optional<sdl3::Renderer> renderer;
	sdl3::Canvas canvas;
	sdl3::EventsManager events;
	bool ok = false;

	Fixture() {
		if (auto context = sdl3::SdlContext::Create(sdl3::initFlags::EVENTS); context.IsOk())
			sdl.emplace(std::move(context.Value()));
		auto s = sdl3::Surface::Create(int(kW), int(kH));
		if (s.IsError())
			return;
		surface.emplace(std::move(s.Value()));
		auto r = sdl3::Renderer::CreateSoftware(*surface);
		if (r.IsError())
			return;
		renderer.emplace(std::move(r.Value()));
		ok = canvas.Init(*renderer, sdl3::CanvasFontSet{"assets/fonts/DejaVuSans.ttf", "assets/fonts/DejaVuSans-Bold.ttf",
												 "assets/fonts/DejaVuSansMono.ttf", "assets/fonts/MaterialIcons-Regular.otf"});
	}

	/// Monte `root`, met en page et dessine une image ; rend l'interface pour les requêtes.
	void Present(ui::Ui &ui, ui::WidgetBuilder root) {
		ui.Root(std::move(root));
		canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		canvas.End();
	}
};

/// Injecte un appui (ou un relâchement) de bouton de souris en (x, y), puis lit la file.
void Mouse(Fixture &f, float x, float y, uint8_t button, bool down) {
	SDL_Event e{};
	e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
	e.button.button = button;
	e.button.down = down;
	e.button.x = x;
	e.button.y = y;
	SDL_PushEvent(&e);
	f.events.Poll();
}


bool Near(float a, float b) { return a > b - 1.f && a < b + 1.f; }

/// Clic complet au centre de `r` : `frame` dessine une image.
template <typename Fn> void Click(Fixture &f, const sdl3::FRect &r, Fn &&frame) {
	for (const bool down : {true, false}) {
		Mouse(f, r.x + r.w * 0.5f, r.y + r.h * 0.5f, SDL_BUTTON_LEFT, down);
		frame();
		f.events.Poll();
	}
}

} // namespace

TEST(Form_ReadsChangesAndRebuildsOnlyOnStructure) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	ui::Form form(ui);
	bool on = false, extra = false;
	int saved = 0, changes = 0, picked = -1, builds = 0;
	float size[3] = {1, 2, 3};
	std::string info = "un";
	const auto frame = [&] {
		f.canvas.Begin();
		form.Begin();
		form.BeginScroll("body");
		form.Label(info);
		changes += form.Checkbox("Visible", on);
		form.Row({1, 1});
		saved += form.Button("Enregistrer");
		form.Button("Annuler", false);
		changes += form.DragFloats("Taille", size, 0.1f, 2);
		const ui::Form::MenuEntry entries[] = {{"Cube"}, {"Dossier"}};
		if (const int p = form.Menu(0xE145, "Ajouter", entries); p >= 0)
			picked = p;
		if (extra)
			form.Item("Partie", {.selected = true});
		form.Widget("probe", 1, [&] {
			++builds;
			return ui::Box().Height(4.f);
		});
		form.EndScroll();
		form.End(0.016f, {0, 0, 400, kH});
		f.canvas.End();
	};
	frame();
	frame();
	CHECK_EQ(builds, 1);
	info = "deux"; // un texte et une valeur changés ne reconstruisent rien
	size[1] = 7;
	frame();
	CHECK_EQ(builds, 1);
	CHECK_EQ(changes, 0);
	extra = true;
	frame();
	CHECK_EQ(builds, 2);
}

TEST(Form_ClicksReachTheCaller) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	ui::Form form(ui);
	bool on = false;
	int saved = 0, blocked = 0, changes = 0, picked = -1, swatch = 0;
	ui::Form::ItemEvent item;
	const auto frame = [&] {
		f.canvas.Begin();
		form.Begin();
		form.PushId("test");
		// Hauteurs connues : chaque champ est une bande de la colonne.
		form.Widget("a", 0, [] { return ui::Box().Height(10.f).Shrink(0.f); });
		if (form.Item("Partie", {.action = 0xE145}).clicked)
			item.clicked = true;
		changes += form.Checkbox("Visible", on);
		saved += form.Button("Enregistrer");
		blocked += form.Button("Interdit", false);
		swatch += form.Swatch("rouge", {255, 0, 0, 255}, false);
		const ui::Form::MenuEntry entries[] = {{"Cube"}, {"Dossier"}};
		if (const int p = form.Menu(0xE145, "Ajouter", entries); p >= 0)
			picked = p;
		form.PopId();
		form.End(0.016f, {0, 0, 400, kH});
		f.canvas.End();
	};
	frame();
	frame();
	// Balaie la colonne : chaque widget reçoit un clic dans sa bande.
	const float rowY = 10.f + 13.f;
	Click(f, {60, rowY, 1, 1}, frame);
	frame();
	CHECK(item.clicked);
	Click(f, {8, 36.f + 12.f, 1, 1}, frame);
	frame();
	CHECK(on);
	CHECK_EQ(changes, 1);
	for (float y = 62.f; y < 200.f && picked < 0; y += 6.f) {
		Click(f, {10, y, 1, 1}, frame);
		if (ui.PopupOpen()) { // deuxième entrée du menu : 26 px par ligne
			for (float dy = 6.f; dy < 90.f && picked < 1 && ui.PopupOpen(); dy += 90.f)
				Click(f, {20, y + 50.f, 1, 1}, frame);
		}
		frame();
	}
	CHECK(saved > 0);
	CHECK_EQ(blocked, 0);
	CHECK(swatch > 0);
	CHECK(picked >= 0);
}

TEST(WindowControls_ReportActionsAndDragZones) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	ui::FrameAction last = ui::FrameAction::None;
	ui.Root(ui::Column().Children({ui::Row().Id("bar").Height(40.f).Children({
		ui::Button("Menu").Id("menu"), ui::Spacer(), ui::WindowControls(false, [&](ui::FrameAction a) { last = a; })})}));
	const auto frame = [&] {
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
	};
	frame();
	frame();
	const std::string_view zones[] = {"menu"};
	const ui::FrameLayout l = ui::FrameLayoutOf(ui, {0, 0, kW, kH}, "bar", zones);
	CHECK(Near(l.close.Right(), kW));
	CHECK(Near(l.content.y, 40.f));
	CHECK(ui::HitTestFrame(l, 400, 20, false) == ui::FrameHit::Caption);
	CHECK(ui::HitTestFrame(l, l.close.x + 20, 20, false) == ui::FrameHit::Client);
	CHECK(ui::HitTestFrame(l, l.left[0].x + 10, 20, false) == ui::FrameHit::Client);
	Click(f, l.maximize, frame);
	CHECK(last == ui::FrameAction::ToggleMaximize);
	Click(f, l.close, frame);
	CHECK(last == ui::FrameAction::Close);
}
