// Pont script ↔ interface retenue (ui::ScriptUi) : construction, mise à jour,
// callbacks et parité des widgets. Déplacé de graphics.ui avec le module script_ui.
#include <cpp-maker/test.hpp>

#include <optional>

#include <sdl3/render/canvas.hpp>
#include <sdl3/core/events_manager.hpp>
#include <sdl3/render/render.hpp>
#include <sdl3/core/sdl_context.hpp>
#include <ui/script_ui.hpp>
#include <ui/ui.hpp>

namespace {

constexpr float kW = 800.f, kH = 600.f;

/// Canvas sur renderer logiciel ; `ok` faux si SDL ou les polices manquent.
struct Fixture {
	std::optional<sdl3::SdlContext> sdl;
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

} // namespace

TEST(ScriptUi_BuildUpdateAndCallbacks) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	script::Interpreter vm;
	ui::ScriptUi bridge(vm, ui);
	auto r = vm.Run(R"(
		let clics = 0
		let panneau = ui.column({anchor: "top_left", offset: [20, 20], gap: 8, pad: 10, bg: "#202020ff", w: 300})
		let titre = ui.label("Bonjour", {parent: panneau, font_size: 18, bold: true, color: "#ffd060"})
		let bouton = ui.button("Compter", fn(b) { clics += 1  titre.text = "Clics : " .. clics }, {parent: panneau, w: 200})
		let vie = ui.progress(30, 120, {parent: panneau, w: 200})
		let caisse = ui.checkbox("Son", true, fn(w, v) { }, {parent: panneau})
		let jauge = ui.slider(0, 10, 4, fn(w, v) { }, {parent: panneau})
	)");
	REQUIRE(r.IsOk());
	CHECK_EQ(bridge.Count(), 6u);
	const auto frame = [&] {
		bridge.Sync();
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
		bridge.Collect();
	};
	frame();
	frame();
	ui::Node *root = ui.Find("script-ui-root").Get();
	REQUIRE(root != nullptr);
	REQUIRE(root->children.size() == 1u);
	ui::Node &panel = *root->children[0];
	REQUIRE(panel.children.size() == 5u);
	CHECK(panel.children[0]->text == "Bonjour");
	CHECK_NEAR(panel.children[2]->value, 0.25f, 1e-5f); // 30 / 120
	CHECK(panel.children[3]->checked);
	CHECK_NEAR(panel.bounds.x, 20.f, 1.f); // ancre + décalage
	// Clic sur le bouton : rappel du script après l'image, qui met à jour le libellé.
	const sdl3::FRect b = panel.children[1]->bounds;
	Mouse(f, b.x + b.w * 0.5f, b.y + b.h * 0.5f, SDL_BUTTON_LEFT, true);
	frame();
	Mouse(f, b.x + b.w * 0.5f, b.y + b.h * 0.5f, SDL_BUTTON_LEFT, false);
	frame();
	frame(); // le texte modifié par le rappel est posé au Sync suivant
	CHECK_EQ(vm.GetGlobal("clics").AsInt(), 1);
	CHECK(panel.children[0]->text == "Clics : 1");
	// Champs → nœuds : valeur, visibilité ; retrait.
	REQUIRE(vm.Run("vie.value = 60\njauge.visible = false").IsOk());
	frame();
	CHECK_NEAR(panel.children[2]->value, 0.5f, 1e-5f);
	CHECK(panel.children[4]->hidden);
	REQUIRE(vm.Run("ui.remove(vie)").IsOk());
	CHECK_EQ(panel.children.size(), 4u);
	CHECK(vm.Run("vie.set_bg(\"#ffffff\")").IsError()); // widget retiré
	// Ancre en bas à droite : collée au coin, décalage compris.
	REQUIRE(vm.Run("let coin = ui.column({anchor: \"bottom_right\", offset: [-40, -44], pad: 10, w: 200, h: 80})").IsOk());
	frame();
	frame();
	const sdl3::FRect corner = root->children.back()->bounds;
	CHECK_NEAR(corner.Right(), kW - 40.f, 1.5f);
	CHECK_NEAR(corner.Bottom(), kH - 44.f, 1.5f);
	REQUIRE(vm.Run("ui.clear()").IsOk());
	CHECK(root->children.empty());
	CHECK(bridge.Errors().empty());
}

TEST(ScriptUi_CatalogParity) {
	Fixture f;
	if (!f.ok || !f.sdl)
		SKIP("renderer logiciel, polices ou évènements SDL indisponibles");
	ui::Ui ui(f.canvas, f.events);
	script::Interpreter vm;
	ui::ScriptUi bridge(vm, ui);
	REQUIRE(vm.Run(R"(
		let sw = ui.toggle("Son", true, fn(w, v) { }, {})
		let item = ui.selectable("Élément", fn(w) { }, {icon: 0xE1C2})
		let zone = ui.textarea("Notes…", {})
		let titre = ui.heading("Titre", {})
		let pastille = ui.badge("Nouveau", "#ff0000", {})
		let riche = ui.richtext("**gras**", {})
	)").IsOk());
	CHECK_EQ(bridge.Count(), 6u);
	const auto frame = [&] {
		bridge.Sync();
		f.canvas.Begin();
		ui.Present(0.016f, sdl3::FRect{0, 0, kW, kH});
		f.canvas.End();
		bridge.Collect();
	};
	frame();
	frame();
	// Types des nouveaux widgets (enfants de la racine, dans l'ordre de création).
	ui::Node *root = ui.Find("script-ui-root").Get();
	REQUIRE(root != nullptr);
	REQUIRE(root->children.size() == 6u);
	CHECK_EQ(root->children[0]->type, std::string("switchbox"));
	CHECK(root->children[0]->checked);
	CHECK_EQ(root->children[1]->type, std::string("selectable"));
	CHECK(root->children[1]->icon != 0);
	CHECK_EQ(root->children[2]->type, std::string("textarea"));
	CHECK_EQ(root->children[3]->type, std::string("text"));
	CHECK_EQ(root->children[4]->type, std::string("badge"));
	CHECK_EQ(root->children[5]->type, std::string("richtext"));

	// Méthodes de la classe Widget : mise à jour via les champs (Sync) puis relecture.
	REQUIRE(vm.Run("sw.set_checked(false)\nitem.set_text(\"Renommé\")\nzone.set_enabled(false)\ntitre.set_visible(false)").IsOk());
	frame();
	CHECK(!root->children[0]->checked);
	CHECK(root->children[1]->text == "Renommé");
	CHECK(root->children[2]->disabled);
	CHECK(root->children[3]->hidden);
	REQUIRE(vm.Run("let v = item.get_text()\nlet c = sw.get_checked()\nlet vis = zone.get_visible()").IsOk());
	CHECK(vm.GetGlobal("v").AsString() == "Renommé");
	CHECK(!vm.GetGlobal("c").Truthy());
	CHECK(vm.GetGlobal("vis").Truthy()); // une zone désactivée reste visible
	REQUIRE(vm.Run("ui.clear()").IsOk());
	CHECK(bridge.Errors().empty());
}
