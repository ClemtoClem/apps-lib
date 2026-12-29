/**
 * @file ui_fixture.hpp
 * @brief Banc d'essai des tests d'interface : canvas sur un renderer logiciel en mémoire (aucune
 *        fenêtre), polices du dépôt, évènements de souris injectés dans la file SDL.
 */
#pragma once

#include <optional>

#include <sdl3/core/events_manager.hpp>
#include <sdl3/core/sdl_context.hpp>
#include <sdl3/render/canvas.hpp>
#include <sdl3/render/render.hpp>
#include <ui/retained.hpp>

namespace uitest {

inline constexpr float kW = 800.f, kH = 600.f;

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
inline void Mouse(Fixture &f, float x, float y, uint8_t button, bool down) {
	SDL_Event e{};
	e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
	e.button.button = button;
	e.button.down = down;
	e.button.x = x;
	e.button.y = y;
	SDL_PushEvent(&e);
	f.events.Poll();
}

} // namespace uitest
