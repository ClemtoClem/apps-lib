// Voxelia Studio — fenêtre, rendu et cycle de vie ; l'interface est dans shell.cpp et panels/.
#include "voxelia/studio/studio.hpp"

#include <algorithm>
#include <cstdlib>
#include <deque>

#include <core/log.hpp>
#include <diagnostics/trace.hpp>
#include <ui/i18n.hpp>

#include "voxelia/app/app.hpp"
#include "voxelia/studio/model_workshop.hpp"
#include "voxelia/studio/shell.hpp"
#include "voxelia/studio/worldgen_workshop.hpp"
#include "voxelia/ui/style.hpp"

namespace voxelia {

namespace {

/// « fichier:ligne[:colonne] ».
struct FilePlace {
	fs::path file;
	int line = 0, column = 1;
};
FilePlace ParsePlace(const fs::path &request) {
	std::string name = request.string();
	std::vector<int> numbers;
	std::error_code ec;
	while (numbers.size() < 2 && !fs::exists(name, ec)) {
		const size_t colon = name.rfind(':');
		if (colon == std::string::npos || colon + 1 == name.size() || name.find_first_not_of("0123456789", colon + 1) != std::string::npos)
			break;
		numbers.insert(numbers.begin(), std::atoi(name.c_str() + colon + 1));
		name.resize(colon);
	}
	return {name, numbers.empty() ? 0 : numbers[0], numbers.size() < 2 ? 1 : std::max(1, numbers[1])};
}

} // namespace

struct Studio::Impl {
	App &app;
	sdl3::Window window;
	sdl3::Renderer renderer;
	sdl3::Canvas canvas;
	std::unique_ptr<ui::Context> context;
	std::unique_ptr<studio::Workbench> bench; // détruit après la coquille, qui s'en sert
	std::unique_ptr<studio::Shell> shell;

	std::vector<fs::path> pendingFiles;
	std::vector<std::string> pendingTabs;
	std::string pendingModel; // ouvert dès que le catalogue est lu

	struct Drag {
		float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
		int step = 0; // négatif : attente ; 1..14 : en cours
		uint16_t mods = 0;
		std::string typed;
	};
	std::deque<Drag> drags;	   // gestes simulés, joués l'un après l'autre
	std::string simulatedText; // lu par l'évènement après la fin du geste
	std::string screenshot;
	int screenshotDelay = 0;

	explicit Impl(App &a) : app(a) {}

	void Simulate();
	void OpenPending();
	void Capture();
};

void Studio::Impl::Simulate() {
	if (!drags.empty() && (drags.front().step = drags.front().step == -1 ? 1 : drags.front().step + 1) > 0) { // gestes simulés (tests)
		const auto d = drags.front();
		const float k = std::clamp(float(d.step - 3) / 8.f, 0.f, 1.f);
		const float x = d.x0 + (d.x1 - d.x0) * k, y = d.y0 + (d.y1 - d.y0) * k;
		SDL_Event e{};
		e.type = SDL_EVENT_MOUSE_MOTION;
		e.motion.windowID = window.GetId();
		e.motion.which = kSimulatedMouse;
		e.motion.x = x;
		e.motion.y = y;
		SDL_PushEvent(&e);
		if (d.step == 2 || d.step == 13) {
			SDL_Event b{};
			b.type = d.step == 2 ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
			b.button.windowID = window.GetId();
			b.button.which = kSimulatedMouse;
			b.button.button = SDL_BUTTON_LEFT;
			b.button.down = d.step == 2;
			b.button.clicks = 1;
			b.button.x = x;
			b.button.y = y;
			SDL_PushEvent(&b);
		}
		if (d.mods && (d.step == 1 || d.step == 14)) {
			SDL_Event ev{};
			ev.type = d.step == 1 ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
			ev.key.windowID = window.GetId();
			ev.key.which = kSimulatedMouse;
			ev.key.key = d.mods & SDL_KMOD_ALT ? SDLK_LALT : d.mods & SDL_KMOD_SHIFT ? SDLK_LSHIFT : SDLK_LCTRL;
			ev.key.mod = d.step == 1 ? SDL_Keymod(d.mods) : SDL_KMOD_NONE;
			ev.key.down = d.step == 1;
			SDL_PushEvent(&ev);
		}
		if (d.step == 15 && d.typed.starts_with("key:")) { // « key:ctrl+r »
			SDL_Event press{};
			press.key.windowID = window.GetId();
			press.key.which = kSimulatedMouse;
			for (const String &part : String(d.typed.substr(4)).Split('+')) {
				const std::string name(part);
				if (name == "ctrl")
					press.key.mod = SDL_Keymod(press.key.mod | SDL_KMOD_LCTRL);
				else if (name == "shift")
					press.key.mod = SDL_Keymod(press.key.mod | SDL_KMOD_LSHIFT);
				else
					press.key.key = SDL_GetKeyFromName(name.c_str());
			}
			for (const bool down : {true, false}) {
				press.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
				press.key.down = down;
				SDL_PushEvent(&press);
			}
		}
		if (d.step >= 16) {
			if (!d.typed.empty() && !d.typed.starts_with("key:")) {
				simulatedText = d.typed;
				SDL_Event t{};
				t.type = SDL_EVENT_TEXT_INPUT;
				t.text.windowID = window.GetId();
				t.text.reserved = kSimulatedMouse;
				t.text.text = simulatedText.c_str();
				SDL_PushEvent(&t);
			}
			drags.pop_front();
		}
	}
}

void Studio::Impl::OpenPending() {
	for (const fs::path &request : std::exchange(pendingFiles, {})) {
		const FilePlace place = ParsePlace(request);
		std::error_code ec;
		if (fs::exists(place.file, ec))
			shell->OpenFile(place.file, place.line, place.column);
		else
			core::log::Warn("studio : fichier introuvable : {}", place.file.string());
	}
	for (const std::string &id : std::exchange(pendingTabs, {}))
		if (id == "3d") // vue du monde, seule
			shell->Maximize("viewport");
		else if (id.starts_with("run:")) // commande de la palette : « run:view.palette »
			shell->Run(id.substr(4));
		else if (id.contains(' ')) // définition : « block vanilla:stone »
			bench->openDefinition(id, {});
		else if (!shell->ShowWorkspace(id))
			shell->ShowPanel(id);
	if (!pendingModel.empty() && bench->models->Open(pendingModel)) {
		pendingModel.clear();
		(void)shell->ShowWorkspace("modeling");
	}
}

void Studio::Impl::Capture() {
	if (screenshot.empty() || --screenshotDelay > 0)
		return;
	if (auto pixels = renderer.ReadPixels())
		if (!sdl3::ImgSavePng(pixels.Value(), String(screenshot)))
			core::log::Warn("studio : capture impossible : {}", screenshot);
	screenshot.clear();
}

Studio::Studio(App &app) : m_app(app) {}
Studio::~Studio() { Close(); }

sdl3::WindowID Studio::WindowId() const noexcept { return m_window ? m_window->GetId() : 0; }

void Studio::QueueOpen(fs::path path) {
	if (m_impl)
		m_impl->pendingFiles.push_back(std::move(path));
}

void Studio::SimulateDrag(float x0, float y0, float x1, float y1, int delayFrames, uint16_t mods, std::string typed) {
	if (m_impl)
		m_impl->drags.push_back({x0, y0, x1, y1, -delayFrames, mods, std::move(typed)});
}

void Studio::RequestScreenshot(std::string path, int delayFrames) {
	if (m_impl) {
		m_impl->screenshot = std::move(path);
		m_impl->screenshotDelay = delayFrames;
	}
}

void Studio::Raise() {
	if (m_window)
		m_window->Raise();
}

bool Studio::Open() {
	if (m_impl) {
		Raise();
		return true;
	}
	auto impl = std::make_unique<Impl>(m_app);
	auto window = sdl3::Window::Create(String("Voxelia Studio"), 1480, 900, sdl3::windowFlags::RESIZABLE | sdl3::windowFlags::HIGH_PIXEL_DENSITY | sdl3::windowFlags::BORDERLESS);
	if (!window) {
		core::log::Error("studio : {}", window.Error());
		return false;
	}
	impl->window = std::move(window.Value());
	(void)SDL_SetWindowMinimumSize(impl->window.Get(), 960, 600);
	// Même device GPU que la fenêtre principale : la texture 3D de la vue du monde s'affiche ici.
	auto renderer = sdl3::Renderer::CreateOnGpuDevice(m_app.Device().Get(), impl->window);
	if (!renderer) {
		core::log::Error("studio : {}", renderer.Error());
		return false;
	}
	impl->renderer = std::move(renderer.Value());
	impl->renderer.SetVSync(sdl3::Renderer::VSync(1));
	const float scale = impl->window.DisplayScale();
	if (!impl->canvas.Init(impl->renderer, sdl3::DefaultFontSet(), (scale > 0 ? scale : 1.f) * m_app.settings.uiScale))
		return false;
	impl->context = std::make_unique<ui::Context>(impl->canvas, m_app.Events());
	impl->context->Style() = style::Theme();
	impl->context->Style().rowHeight = 28;
	impl->context->SetWindow(impl->window.GetId()); // entrées de cette fenêtre seulement
	impl->bench = std::make_unique<studio::Workbench>(m_app, impl->window, impl->renderer, *impl->context);
	impl->shell = std::make_unique<studio::Shell>(*impl->bench, m_app.opt.data / "studio_layout.json");
	m_impl = std::move(impl);
	m_window = &m_impl->window;
	m_window->StartTextInput();
	// Alt+F4, croix du système : seule cette fenêtre est concernée, la partie continue.
	m_closeBindingId = m_app.Events().Bind(sdl3::EventType::WINDOW_CLOSE_REQUESTED, [this](const sdl3::Event &ev) {
		if (m_window && ev.Window().windowID == m_window->GetId())
			m_closeRequested = true;
	});
	return true;
}

void Studio::Close() {
	if (!m_impl)
		return;
	if (m_closeBindingId) {
		m_app.Events().Unbind(m_closeBindingId);
		m_closeBindingId = 0;
	}
	m_closeRequested = false;
	if (m_window)
		m_window->StopTextInput();
	m_window = nullptr;
	m_impl.reset();
}

void Studio::ActivateTab(std::string_view id) {
	if (!m_impl)
		return;
	if (id.starts_with("model:"))
		m_impl->pendingModel = std::string(id.substr(6));
	else if (int category = 0, tab = 0; std::sscanf(std::string(id).c_str(), "avatar:%d:%d", &category, &tab) == 2) { // menu du personnage
		m_impl->pendingTabs.emplace_back("avatar");
		m_impl->bench->app.avatarStudio->Select(avatar::StudioCategory(std::clamp(category, 0, int(avatar::StudioCategory::Count) - 1)), std::max(tab, 0));
	} else
		m_impl->pendingTabs.emplace_back(id); // après l'ouverture des fichiers, qui montre l'éditeur
}

void Studio::SetWorldEdit(bool on) {
	if (!m_impl)
		return;
	studio::Workbench &bench = *m_impl->bench;
	bench.brush.on = on;
	if (on && bench.brush.block == voxel::kAir)
		bench.SetBrushBlock("vanilla:stone");
}

void Studio::FilesChanged(const FileChanges &changes) {
	if (m_impl)
		m_impl->shell->FilesChanged(changes);
}
void Studio::BuildFinished() {
	if (m_impl)
		m_impl->shell->BuildFinished();
}
void Studio::ReleaseGame() {
	if (m_impl)
		m_impl->shell->ReleaseGame();
}

void Studio::Frame(float dt) {
	if (!m_impl)
		return;
	DIAG_ZONE("Studio::Frame");
	Impl &s = *m_impl;
	if (std::exchange(m_closeRequested, false))
		s.shell->RequestClose();
	s.Simulate();
	s.OpenPending();
	s.renderer.SetDrawColor(style::kBackdrop);
	s.renderer.Clear();
	s.canvas.Begin();
	s.context->Begin(dt);
	s.shell->Frame(dt);
	s.context->DrawNotifications(dt, 54);
	s.context->End();
	s.canvas.End();
	s.Capture();
	s.renderer.Present();
	if (s.shell->Closed())
		Close();
}

} // namespace voxelia
