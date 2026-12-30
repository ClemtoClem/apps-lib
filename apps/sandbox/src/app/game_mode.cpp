// Mode Jeu du sandbox : visite à la première personne (démarrage, commandes, affichage tête
// haute).
#include <algorithm>
#include <array>
#include <cmath>
#include <format>

#include "ui_kit.hpp"

namespace sandbox {

namespace {

/// Touches transmises aux scripts (`input.key`) : position physique (ZQSD en AZERTY = WASD).
constexpr std::array<std::pair<SDL_Scancode, std::string_view>, 14> kScriptKeys = {{
	{SDL_SCANCODE_W, "w"}, {SDL_SCANCODE_A, "a"}, {SDL_SCANCODE_S, "s"}, {SDL_SCANCODE_D, "d"}, {SDL_SCANCODE_E, "e"}, {SDL_SCANCODE_F, "f"},
	{SDL_SCANCODE_SPACE, "space"}, {SDL_SCANCODE_LSHIFT, "shift"}, {SDL_SCANCODE_UP, "up"}, {SDL_SCANCODE_DOWN, "down"}, {SDL_SCANCODE_LEFT, "left"},
	{SDL_SCANCODE_RIGHT, "right"}, {SDL_SCANCODE_1, "1"}, {SDL_SCANCODE_2, "2"},
}};

} // namespace

void SandboxApp::StartGame() {
	if (m_game)
		return;
	if (!m_sound.IsOpen())
		(void)m_sound.Open(); // sans sortie audio : visite muette
	// Point de départ : une scène nommée « Départ… » ou « Start… », sinon la caméra de l'éditeur.
	sdl3::Camera3D cam = m_editor.camera.Camera();
	math::FVector3 eye = cam.position, target = cam.target;
	for (const SceneView &v : m_editor.Doc().Views())
		if (std::string_view(v.name).starts_with("Départ") || std::string_view(v.name).starts_with("Start")) {
			eye = v.eye;
			target = v.target;
			break;
		}
	m_editor.CloseAllGroups();
	m_gameErrors = 0;
	game::GameMessage start;
	start.text = std::format("── {} ──", ui::Tr("sandbox.visit.started"));
	Log(std::move(start));
	m_scriptUis.clear();
	m_gameUi = std::make_unique<ui::Ui>(Canvas(), Events());
	m_gameUi->SetTheme(Theme()); // cohérent avec l'interface principale (même accent)
	m_game = std::make_unique<game::GameSession>(m_editor.Doc(), eye, target, &m_sound, ModuleLoader(), [this](script::Interpreter &interp, EntityId) {
		m_scriptUis.push_back(std::make_unique<ui::ScriptUi>(interp, *m_gameUi)); // module `ui` des scripts
	}, ScriptStorageDir());
	m_lookX = m_lookY = 0.f;
	m_useQueued = false;
	m_ignoreLook = 2; // le passage en mode relatif produit un saut de souris
	Ui().ClearFocus();
	Window().SetRelativeMouseMode(true); // la souris tourne la tête
}

void SandboxApp::StopGame() {
	if (!m_game)
		return;
	for (game::GameMessage &m : m_game->TakeJournal())
		Log(std::move(m));
	m_scriptUis.clear(); // avant les interpréteurs qu'elles référencent
	m_gameUi.reset();
	m_game.reset(); // le document n'a pas été touché : retour exact à l'édition
	if (m_gameErrors > 0) // comme Godot : la sortie s'ouvre sur les erreurs de la partie
		ShowPanel("console");
	m_sound.StopAll();
	Window().SetRelativeMouseMode(false);
}

void SandboxApp::HandleGameKeys() {
	if (Ui().KeycodePressed(SDLK_ESCAPE) || Ui().KeycodePressed(SDLK_F5)) {
		StopGame();
		return;
	}
	if (Ui().KeycodePressed(SDLK_F7)) // comme l'ancienne version : libérer / reprendre la souris
		m_game->SetMouseFree(!m_game->MouseFree());
	if (Window().RelativeMouseMode() == m_game->MouseFree()) { // souris libre : menus des scripts cliquables
		Window().SetRelativeMouseMode(!m_game->MouseFree());
		m_ignoreLook = 2;
	}
	if (m_game->MouseFree())
		return; // pas de regard ni d'action à la souris
	if (m_ignoreLook > 0) {
		--m_ignoreLook;
		return;
	}
	// Bornes : un saut isolé (fenêtre reprise, curseur replacé) ne fait pas pivoter la vue.
	m_lookX += std::clamp(Events().MouseRelX(), -400.f, 400.f);
	m_lookY += std::clamp(Events().MouseRelY(), -400.f, 400.f);
	if (Ui().MousePressed())
		m_useQueued = true;
}

void SandboxApp::OnFixedUpdate(double step) {
	if (!m_game)
		return;
	const sdl3::EventsManager &ev = Events();
	const auto down = [&](SDL_Scancode s) { return ev[s].IsDown(); };
	game::GameInput input;
	input.forward = (down(SDL_SCANCODE_W) || down(SDL_SCANCODE_UP) ? 1.f : 0.f) - (down(SDL_SCANCODE_S) || down(SDL_SCANCODE_DOWN) ? 1.f : 0.f);
	input.strafe = (down(SDL_SCANCODE_D) || down(SDL_SCANCODE_RIGHT) ? 1.f : 0.f) - (down(SDL_SCANCODE_A) || down(SDL_SCANCODE_LEFT) ? 1.f : 0.f);
	input.jump = down(SDL_SCANCODE_SPACE);
	input.run = down(SDL_SCANCODE_LSHIFT) || down(SDL_SCANCODE_RSHIFT);
	input.use = down(SDL_SCANCODE_E) || m_useQueued;
	input.lookX = m_lookX;
	input.lookY = m_lookY;
	for (const auto &[scan, name] : kScriptKeys)
		if (down(scan))
			input.keys.insert(std::string(name));
	m_lookX = m_lookY = 0.f; // la souris de l'image n'est appliquée qu'au premier pas
	m_useQueued = false;
	m_game->Update(float(step), input);
}

void SandboxApp::DrawGameHud(const sdl3::FRect &view) {
	sdl3::Canvas &c = Canvas();
	const ui::Theme &th = Theme();
	DrawLayer2D(m_game->Overlay(), m_game->Drawn(), view); // calque 2D du document, puis draw2d.*
	// Interfaces construites par les scripts (module `ui`) : champs → nœuds, dessin, rappels.
	if (m_gameUi) {
		for (auto &s : m_scriptUis)
			s->Sync();
		m_gameUi->Present(0.016f, view);
		for (auto &s : m_scriptUis) {
			s->Collect();
			for (const std::string &error : s->Errors()) {
				game::GameMessage m;
				m.text = ui::TrF("sandbox.script.interface.error", error);
				m.error = true;
				Log(std::move(m));
			}
			s->Errors().clear();
		}
	}
	c.PushClip(view);
	// Débris VFX (groupes destructibles brisés) : points projetés, taille et opacité
	// décroissantes avec l'âge ; invisibles derrière la caméra.
	const auto drawParticles = [&](const game::Particles &particles) {
		if (particles.Alive() == 0)
			return;
		const auto vp = m_game->Camera().ViewProjection(view.w / std::max(view.h, 1.f));
		for (const game::Particle &p : particles.List()) {
			const math::FVector4 h = vp * math::FVector4(p.pos, 1.f);
			if (h.w <= 1e-6f)
				continue;
			const float sx = view.x + (h.x / h.w + 1.f) * 0.5f * view.w;
			const float sy = view.y + (1.f - h.y / h.w) * 0.5f * view.h;
			const float fade = 1.f - p.T();
			const float r = std::max(1.f, p.size * 28.f * fade / std::max(h.w, 0.5f));
			c.FillCircle(sx, sy, r, sdl3::Rgba(p.color.r, p.color.g, p.color.b, uint8_t(220.f * fade)));
		}
	};
	drawParticles(m_game->Debris());
	drawParticles(m_game->Emitted());
	// Viseur.
	const float cx = view.x + view.w * 0.5f, cy = view.y + view.h * 0.5f;
	const sdl3::Color ink = sdl3::Rgba(255, 255, 255, 220), shade = sdl3::Rgba(0, 0, 0, 120);
	for (const auto &[dx, dy] : {std::pair{1.f, 1.f}, std::pair{0.f, 0.f}}) {
		const sdl3::Color col = dx > 0.f ? shade : ink;
		c.FillRect({cx - 9.f + dx, cy - 1.f + dy, 6.f, 2.f}, col);
		c.FillRect({cx + 3.f + dx, cy - 1.f + dy, 6.f, 2.f}, col);
		c.FillRect({cx - 1.f + dx, cy - 9.f + dy, 2.f, 6.f}, col);
		c.FillRect({cx - 1.f + dx, cy + 3.f + dy, 2.f, 6.f}, col);
	}
	// Objet visé.
	if (const EntityId aimed = m_game->Aimed()) {
		const std::string label = ui::TrF("sandbox.hud.use", m_game->NameOf(aimed));
		const float w = c.MeasureText(label, 13.f) + 20.f;
		const sdl3::FRect pill{cx - w * 0.5f, cy + 22.f, w, 24.f};
		c.FillRoundRect(pill, 12.f, sdl3::Rgba(20, 22, 30, 190));
		c.TextCentered(pill, label, sdl3::Rgba(240, 242, 248), 13.f);
	}
	// Aide et état.
	const std::string help(ui::Tr("sandbox.hud.help"));
	const sdl3::FRect top{view.x + 12.f, view.y + 12.f, c.MeasureText(help, 12.f) + 20.f, 24.f};
	c.FillRoundRect(top, 6.f, sdl3::Rgba(20, 22, 30, 170));
	c.Text(top.x + 10.f, top.y + 5.f, help, sdl3::Rgba(230, 232, 240), 12.f);
	// Messages des scripts (s'effacent en 6 s).
	float y = view.Bottom() - 16.f;
	const auto &messages = m_game->Messages();
	for (auto it = messages.rbegin(); it != messages.rend(); ++it) {
		const double age = m_game->Time() - it->time;
		if (age > 6.0)
			continue;
		const uint8_t alpha = uint8_t(std::clamp(1.0 - (age - 4.5) / 1.5, 0.0, 1.0) * 220.0);
		const std::string text = c.Ellipsize(i18n::Localize(it->text), view.w * 0.6f, 14.f);
		const float w = c.MeasureText(text, 14.f) + 20.f;
		y -= 30.f;
		c.FillRoundRect({view.x + 12.f, y, w, 26.f}, 6.f, sdl3::Rgba(20, 22, 30, uint8_t(alpha * 0.85f)));
		c.Text(view.x + 22.f, y + 5.f, text, it->error ? sdl3::WithAlpha(th.danger, alpha) : sdl3::Rgba(240, 242, 248, alpha), 14.f);
	}
	const std::string stats = ui::TrF("sandbox.hud.stats", std::format("{:.0f}", Fps()), m_game->Physics().TriangleCount(),
										  ui::Tr(m_sound.IsOpen() ? "sandbox.hud.sound.on" : "sandbox.hud.sound.off"));
	c.Text(view.Right() - c.MeasureText(stats, 11.f) - 12.f, view.Bottom() - 20.f, stats, sdl3::Rgba(240, 242, 248, 170), 11.f);
	c.PopClip();
}

} // namespace sandbox
