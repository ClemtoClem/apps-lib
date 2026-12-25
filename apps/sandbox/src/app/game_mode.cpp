// Mode Jeu du sandbox : visite à la première personne (démarrage, commandes, affichage tête
// haute) et onglet « Jeu » du plateau (comportement des groupes, réglages de la visite).
#include <algorithm>
#include <array>
#include <cmath>
#include <format>

#include <script/script.hpp>
#include <stdlib/stdlib.hpp>

#include "sandbox/app/sandbox_app.hpp"

namespace sandbox {

namespace {

sdl3::Color ToGfx(const modeling::Color &c) {
	return sdl3::Rgba(uint8_t(std::clamp(c.r, 0.f, 1.f) * 255.f), uint8_t(std::clamp(c.g, 0.f, 1.f) * 255.f), uint8_t(std::clamp(c.b, 0.f, 1.f) * 255.f));
}

modeling::Color ToModel(sdl3::Color c) { return {float(c.r) / 255.f, float(c.g) / 255.f, float(c.b) / 255.f, 1.f}; }

/// Exemples de scripts proposés dans l'onglet Jeu.
struct Snippet {
	std::string_view name, code;
};
// Exemples insérables : une classe complète par comportement (à placer dans un script vide).
constexpr std::array<Snippet, 7> kSnippets = {{
	{"Tourner sur place", "class Toupie extends Behaviour {\n\tfn OnUpdate(dt) { this.rotate(45 * dt) }\n}\n"},
	{"Porte (E pour ouvrir)",
	 "# Quart de tour autour de l'origine du groupe (la charnière).\nclass Porte extends Behaviour, AudioSource {\n\tlet ouverte = false\n\tlet angle = 0\n"
	 "\tfn OnUse() {\n\t\tthis.ouverte = not this.ouverte\n\t\tthis.play()\n\t}\n"
	 "\tfn OnUpdate(dt) {\n\t\tlet cible = 0\n\t\tif (this.ouverte) { cible = 90 }\n\t\tlet pas = math.min(math.max(cible - this.angle, -120 * dt), 120 * dt)\n"
	 "\t\tthis.angle += pas\n\t\tthis.turn(pas)\n\t}\n}\n"},
	{"Flotter", "class Flotteur extends Behaviour {\n\tlet t = 0\n\tfn OnUpdate(dt) {\n\t\tthis.t += dt\n\t\tthis.move(0, math.cos(this.t * 2) * dt * 0.4, 0)\n\t}\n}\n"},
	{"Interrupteur (E)", "class Lampe extends Behaviour, Light3D {\n\tlet allumee = true\n\tfn OnUse() {\n\t\tthis.allumee = not this.allumee\n\t\tthis.light(this.allumee)\n\t}\n}\n"},
	{"Objet à pousser (E)", "class Caisse extends Behaviour, PhysicsBody {\n\tfn OnUse() { this.push(0, 4, 0) }\n}\n"},
	{"Message au contact", "class Accueil extends Behaviour {\n\tfn OnTouch(qui) {\n\t\tif (qui == \"joueur\") { game.say(\"Bienvenue !\") }\n\t}\n}\n"},
	{"Script de scène", "class MaScene extends Scene {\n\tfn OnStart() { this.say(\"C'est parti !\") }\n\tfn OnUpdate(dt) {}\n\tfn OnTrigger(zone, objet, evenement) { this.say(objet .. \" → \" .. evenement) }\n}\n"},
}};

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
	// Point de départ : une scène nommée « Départ… », sinon la caméra de l'éditeur.
	sdl3::Camera3D cam = m_editor.camera.Camera();
	math::FVector3 eye = cam.position, target = cam.target;
	for (const SceneView &v : m_editor.Doc().Views())
		if (std::string_view(v.name).starts_with("Départ")) {
			eye = v.eye;
			target = v.target;
			break;
		}
	m_editor.CloseAllGroups();
	m_gameErrors = 0;
	game::GameMessage start;
	start.text = "── Visite lancée ──";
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
				m.text = "Interface : " + error;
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
		const std::string label = std::format("E ou clic : utiliser « {} »", m_game->NameOf(aimed));
		const float w = c.MeasureText(label, 13.f) + 20.f;
		const sdl3::FRect pill{cx - w * 0.5f, cy + 22.f, w, 24.f};
		c.FillRoundRect(pill, 12.f, sdl3::Rgba(20, 22, 30, 190));
		c.TextCentered(pill, label, sdl3::Rgba(240, 242, 248), 13.f);
	}
	// Aide et état.
	const std::string help = "ZQSD / flèches : marcher · Maj : courir · Espace : sauter · E / clic : utiliser · Échap : retour à l'édition";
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
		const std::string text = c.Ellipsize(it->text, view.w * 0.6f, 14.f);
		const float w = c.MeasureText(text, 14.f) + 20.f;
		y -= 30.f;
		c.FillRoundRect({view.x + 12.f, y, w, 26.f}, 6.f, sdl3::Rgba(20, 22, 30, uint8_t(alpha * 0.85f)));
		c.Text(view.x + 22.f, y + 5.f, text, it->error ? sdl3::WithAlpha(th.danger, alpha) : sdl3::Rgba(240, 242, 248, alpha), 14.f);
	}
	const std::string stats = std::format("{:.0f} i/s · {} triangles de collision · {}", Fps(), m_game->Physics().TriangleCount(),
										  m_sound.IsOpen() ? "son actif" : "muet");
	c.Text(view.Right() - c.MeasureText(stats, 11.f) - 12.f, view.Bottom() - 20.f, stats, sdl3::Rgba(240, 242, 248, 170), 11.f);
	c.PopClip();
}

void SandboxApp::SyncBehaviorEdits() {
	// Propriétés 2D en cours d'édition : champs texte et sélecteurs de couleur.
	if (Item2D *it = m_editor.Doc().Overlay().Find(m_item2D)) {
		Item2D next = *it;
		if (m_itemEditFor == it->id) {
			if (m_itemNameEdit != next.name.c_str())
				next.name = String(m_itemNameEdit.c_str());
			if (next.shape == Shape2D::Text && m_itemTextEdit != next.text.c_str())
				next.text = String(m_itemTextEdit.c_str());
			if (next.shape == Shape2D::Image && m_itemImageEdit != next.image.c_str())
				next.image = String(m_itemImageEdit.c_str());
			const auto toModel = [](sdl3::Color c) { return modeling::Color{float(c.r) / 255.f, float(c.g) / 255.f, float(c.b) / 255.f, 1.f}; };
			const modeling::Color fill = toModel(m_itemFillEdit);
			const modeling::Color stroke = toModel(m_itemStrokeEdit);
			if (std::abs(fill.r - next.fill.r) + std::abs(fill.g - next.fill.g) + std::abs(fill.b - next.fill.b) > 1e-3f)
				next.fill = {fill.r, fill.g, fill.b, next.fill.a};
			if (std::abs(stroke.r - next.stroke.r) + std::abs(stroke.g - next.stroke.g) + std::abs(stroke.b - next.stroke.b) > 1e-3f)
				next.stroke = {stroke.r, stroke.g, stroke.b, next.stroke.a};
			if (!(next == *it)) {
				m_editor.Change("Élément 2D", true);
				m_editor.Doc().Overlay().Find(m_item2D)->name = next.name;
				if (Item2D *cur = m_editor.Doc().Overlay().Find(m_item2D))
					*cur = next;
				m_editor.Doc().Touch();
			}
		}
	}
	if (m_editor.SelectedEntities().size() != 1)
		return;
	Entity *e = m_editor.Doc().Find(m_editor.SelectedEntities().front());
	if (!e)
		return;
	const EntityId id = e->id;
	if (m_eventFor == id && m_triggerEdit != e->behavior.triggerEvent.c_str()) {
		m_editor.Change("Comportement", true);
		e->behavior.triggerEvent = String(m_triggerEdit.c_str());
		m_editor.Doc().Touch();
	}
	const auto applyColor = [&](sdl3::Color edited, modeling::Color &target) {
		const modeling::Color next = ToModel(edited);
		if (std::abs(next.r - target.r) + std::abs(next.g - target.g) + std::abs(next.b - target.b) < 1e-3f)
			return;
		m_editor.Change("Comportement", true);
		target = next;
		m_editor.Doc().Touch();
	};
	if (m_lightColorFor == id && e->behavior.light)
		applyColor(m_lightColorEdit, e->behavior.lightColor);
	if (m_particleColorFor == id && e->behavior.particles)
		applyColor(m_particleColorEdit, e->behavior.particleColor);
	// Paramètres texte du script : le champ lié est relu et appliqué au document.
	if (!m_params.empty() && !m_paramsError.empty())
		return;
	const auto params = [&]() -> ScriptParams * {
		if (m_editor.SelectedEntities().size() != 1)
			return &m_editor.Doc().Game().params;
		Entity *t = m_editor.Doc().Find(m_editor.SelectedEntities().front());
		return t ? &t->behavior.params : nullptr;
	}();
	if (!params)
		return;
	ScriptParams *values = params;
	for (const auto &[name, def] : m_params) {
		if (!def.IsString())
			continue;
		const auto buf = m_paramBuffers.find(name);
		if (buf == m_paramBuffers.end())
			continue;
		struct P {
			String name;
			std::variant<double, bool, String> value;
		};
		const auto it = std::ranges::find(*values, String(name), &ScriptParam::name);
		const std::string current = it != values->end() && std::holds_alternative<String>(it->value) ? std::string(std::get<String>(it->value))
																								 : std::string(def.AsString());
		if (buf->second != current) {
			m_editor.Change("Paramètre du script", true);
			if (it != values->end())
				it->value = String(buf->second.c_str());
			else
				values->push_back({String(name.c_str()), String(buf->second.c_str())});
			m_editor.Doc().Touch();
		}
	}
}

ui::WidgetBuilder SandboxApp::BuildBehaviorWidget() {
	Editor &ed = m_editor;
	Document &doc = ed.Doc();
	const ui::Theme &th = Theme();
	Entity *e = ed.SelectedEntities().size() == 1 ? doc.Find(ed.SelectedEntities().front()) : nullptr;
	ui::WidgetBuilder col = ui::Column().Gap(6);
	if (!e) {
		// Réglages de la visite (sans groupe sélectionné).
		col.Child(ui::Section(ui::Tr("sandbox.visit"), icon::Play));
		col.Child(ui::Label(ui::Tr("sandbox.visit.help")).WordWrap().Color(th.textDim).FontSize(12.f));
		col.Child(ui::PrimaryButton(ui::Tr("sandbox.play.visit.f5")).Height(32.f).OnClick([this] { StartGame(); }));
		col.Child(ui::Section(ui::Tr("sandbox.settings"), ui::icons::Codepoint(ui::icons::MaterialIcons::TUNE)));
		GameSettings &g = doc.Game();
		const auto bindGame = [&](std::string_view label, ui::WidgetBuilder control) {
			col.Child(ui::PropertyRow(label, std::move(control)));
		};
		bindGame(ui::Tr("sandbox.gravity"), ui::Slider(0.f, 30.f).Bind(g.gravity).ShowValue(2, " m/s²").Width(170.f).OnChange([this](float) { m_editor.Change("Réglages du jeu", true); }));
		bindGame(ui::Tr("sandbox.walk"), ui::Slider(0.5f, 12.f).Bind(g.walkSpeed).ShowValue(1, " m/s").Width(170.f).OnChange([this](float) { m_editor.Change("Réglages du jeu", true); }));
		bindGame(ui::Tr("sandbox.run"), ui::Slider(1.f, 20.f).Bind(g.runSpeed).ShowValue(1, " m/s").Width(170.f).OnChange([this](float) { m_editor.Change("Réglages du jeu", true); }));
		bindGame(ui::Tr("sandbox.jump"), ui::Slider(0.f, 12.f).Bind(g.jumpSpeed).ShowValue(1, " m/s").Width(170.f).OnChange([this](float) { m_editor.Change("Réglages du jeu", true); }));
		bindGame(ui::Tr("sandbox.eyes"), ui::Slider(0.5f, 2.5f).Bind(g.eyeHeight).ShowValue(2, " m").Width(170.f).OnChange([this](float) { m_editor.Change("Réglages du jeu", true); }));
		bindGame(ui::Tr("sandbox.step.height"), ui::Slider(0.f, 0.8f).Bind(g.stepHeight).ShowValue(2, " m").Width(170.f).OnChange([this](float) { m_editor.Change("Réglages du jeu", true); }));
		col.Child(ui::Section(ui::Tr("sandbox.3c.metrics"), ui::icons::Codepoint(ui::icons::MaterialIcons::STRAIGHTEN)));
		if (g.gravity > 0.01f) {
			const float jump = g.jumpSpeed * g.jumpSpeed / (2.f * g.gravity);
			const float air = 2.f * g.jumpSpeed / g.gravity;
			col.Child(ui::Label(ui::TrF("sandbox.3c.jump", jump, air)).FontSize(13.f));
			col.Child(ui::Label(ui::TrF("sandbox.3c.ditch", g.walkSpeed * air, g.runSpeed * air)).FontSize(13.f));
			col.Child(ui::Label(ui::TrF("sandbox.3c.obstacle", g.stepHeight, jump + g.stepHeight)).FontSize(13.f));
		} else {
			col.Child(ui::Label(ui::Tr("sandbox.3c.no.gravity")).Color(th.textDim).FontSize(13.f));
		}
		col.Child(ui::Label(ui::TrF("sandbox.3c.passage", g.eyeHeight + 0.25f)).FontSize(13.f));
		col.Child(ui::Label(ui::Tr("sandbox.3c.help")).WordWrap().Color(th.textDim).FontSize(12.f));
		col.Child(ui::Label(ui::Tr("sandbox.visit.start.help")).WordWrap().Color(th.textDim).FontSize(12.f));
		return col;
	}
	const EntityId id = e->id;
	Behavior &b = e->behavior;
	if (m_eventFor != id) {
		m_eventFor = id;
		m_triggerEdit = b.triggerEvent.c_str();
	}
	if (m_lightColorFor != id) {
		m_lightColorFor = id;
		m_lightColorEdit = ToGfx(b.lightColor);
	}
	if (m_particleColorFor != id) {
		m_particleColorFor = id;
		m_particleColorEdit = ToGfx(b.particleColor);
	}
	const auto touch = [this] { m_editor.Change("Comportement", true); m_editor.Doc().Touch(); };
	col.Child(ui::Section(std::format("« {} » {}", e->name.c_str(), ui::Tr("sandbox.in.game")), icon::Play));
	static constexpr std::array<std::string_view, 3> kBodies = {"Solide (décor)", "Dynamique (physique)", "Fantôme (traversable)"};
	col.Child(ui::PropertyRow(ui::Tr("sandbox.body"), ui::ComboBox().Options({kBodies[0], kBodies[1], kBodies[2]}).SelectedIndex(int(b.body)).Width(180.f)
										 .OnIndexChanged([this, id](int i) {
											 if (Entity *t = m_editor.Doc().Find(id)) {
												 m_editor.Change("Comportement", false);
												 t->behavior.body = BodyKind(std::clamp(i, 0, 2));
												 m_editor.Doc().Touch();
											 }
										 })));
	if (b.body == BodyKind::Dynamic) {
		col.Child(ui::PropertyRow(ui::Tr("sandbox.mass"), ui::Slider(0.1f, 200.f).Bind(b.mass).ShowValue(1, " kg").Width(170.f).OnChange([this](float) { m_editor.Change("Comportement", true); })));
		col.Child(ui::PropertyRow(ui::Tr("sandbox.bounce"), ui::Slider(0.f, 1.f).Bind(b.bounce).ShowValue(2).Width(170.f).OnChange([this](float) { m_editor.Change("Comportement", true); })));
		col.Child(ui::PropertyRow(ui::Tr("sandbox.friction"), ui::Slider(0.f, 1.f).Bind(b.friction).ShowValue(2).Width(170.f).OnChange([this](float) { m_editor.Change("Comportement", true); })));
		col.Child(ui::Checkbox(ui::Tr("sandbox.destructible.breaks.into.debris")).Bind(b.destructible).OnClick([this] { m_editor.Change("Comportement", false); m_editor.Doc().Touch(); }));
		if (b.destructible)
			col.Child(ui::PropertyRow(ui::Tr("sandbox.break.speed"), ui::Slider(2.f, 40.f).Bind(b.breakSpeed).ShowValue(1, " m/s").Width(170.f).OnChange([this](float) { m_editor.Change("Comportement", true); })));
	} else {
		col.Child(ui::Label(ui::Tr(b.body == BodyKind::Solid ? "sandbox.solid.help" : "sandbox.ghost.help")).WordWrap().Color(th.textDim).FontSize(12.f));
		if (b.body == BodyKind::Ghost) {
			col.Child(ui::Label(ui::Tr("sandbox.event")).Color(th.textDim).FontSize(12.f));
			col.Child(ui::LineEdit().Id("trigger.event").Bind(m_triggerEdit).Placeholder(ui::Tr("sandbox.free.event.name")));
			col.Child(ui::Checkbox(ui::Tr("sandbox.once.per.game")).Bind(b.triggerOnce).OnClick([this] { m_editor.Change("Comportement", false); m_editor.Doc().Touch(); }));
		}
	}
	// Son.
	col.Child(ui::Section(ui::Tr("sandbox.sound"), ui::icons::Codepoint(ui::icons::MaterialIcons::VOLUME_UP)));
	if (m_soundFiles.empty())
		m_soundFiles = m_sound.Files();
	std::vector<std::string> files{std::string(ui::Tr("sandbox.none"))};
	int current = 0;
	for (size_t i = 0; i < m_soundFiles.size(); ++i) {
		files.push_back(m_soundFiles[i]);
		if (m_soundFiles[i] == b.sound.c_str())
			current = int(i) + 1;
	}
	col.Child(ui::PropertyRow(ui::Tr("sandbox.sound"), ui::ComboBox().Options(files).SelectedIndex(current).Width(170.f).OnIndexChanged([this, id](int i) {
		if (Entity *t = m_editor.Doc().Find(id)) {
			const std::vector<std::string> list = m_sound.Files();
			m_editor.Change("Comportement", false);
			t->behavior.sound = i <= 0 || size_t(i - 1) >= list.size() ? String() : String(list[size_t(i - 1)]);
			m_editor.Doc().Touch();
		}
	})));
	if (!b.sound.IsEmpty()) {
		static constexpr std::array<std::string_view, 4> kTriggers = {"Au départ", "Au contact", "À l'usage (E)", "Par script"};
		col.Child(ui::PropertyRow(ui::Tr("sandbox.trigger"), ui::ComboBox().Options({kTriggers[0], kTriggers[1], kTriggers[2], kTriggers[3]})
											 .SelectedIndex(int(b.soundTrigger)).Width(170.f).OnIndexChanged([this, id](int i) {
												 if (Entity *t = m_editor.Doc().Find(id)) {
													 m_editor.Change("Comportement", false);
													 t->behavior.soundTrigger = SoundTrigger(std::clamp(i, 0, 3));
													 m_editor.Doc().Touch();
												 }
											 })));
		col.Child(ui::PropertyRow(ui::Tr("sandbox.volume"), ui::Slider(0.f, 2.f).Bind(b.volume).ShowValue(2).Width(170.f).OnChange([this](float) { m_editor.Change("Comportement", true); })));
		col.Child(ui::Row().Gap(8).Children({
			ui::Checkbox(ui::Tr("sandbox.loop")).Bind(b.loop).OnClick([this] { m_editor.Change("Comportement", false); m_editor.Doc().Touch(); }),
			ui::Checkbox(ui::Tr("sandbox.spatial")).Bind(b.spatial).OnClick([this] { m_editor.Change("Comportement", false); m_editor.Doc().Touch(); }),
		}));
	}
	// Lumière.
	col.Child(ui::Section(ui::Tr("sandbox.light"), ui::icons::Codepoint(ui::icons::MaterialIcons::LIGHTBULB)));
	col.Child(ui::Checkbox(ui::Tr("sandbox.lamp.at.center")).Bind(b.light).OnClick([this] { m_editor.Change("Comportement", false); m_editor.Doc().Touch(); }));
	if (b.light) {
		static constexpr std::array<std::string_view, 2> kLights = {"Ponctuelle", "Spot (axe −Y du groupe)"};
		col.Child(ui::PropertyRow(ui::Tr("sandbox.type"), ui::ComboBox().Options({kLights[0], kLights[1]}).SelectedIndex(int(b.lightKind)).Width(170.f)
											 .OnIndexChanged([this, id](int i) {
												 if (Entity *t = m_editor.Doc().Find(id)) {
													 m_editor.Change("Comportement", false);
													 t->behavior.lightKind = LightKind(std::clamp(i, 0, 1));
													 m_editor.Doc().Touch();
												 }
											 })));
		if (b.lightKind == LightKind::Spot) {
			col.Child(ui::PropertyRow(ui::Tr("sandbox.angle"), ui::Slider(5.f, 85.f).Bind(b.spotAngle).ShowValue(0, "°").Width(170.f).OnChange([this](float) { m_editor.Change("Comportement", true); })));
			col.Child(ui::PropertyRow(ui::Tr("sandbox.penumbra"), ui::Slider(0.f, 1.f).Bind(b.penumbra).ShowValue(2).Width(170.f).OnChange([this](float) { m_editor.Change("Comportement", true); })));
		}
		col.Child(ui::PropertyRow(ui::Tr("sandbox.intensity"), ui::Slider(0.f, 60.f).Bind(b.lightIntensity).ShowValue(1).Width(170.f).OnChange([this](float) { m_editor.Change("Comportement", true); })));
		col.Child(ui::PropertyRow(ui::Tr("sandbox.range"), ui::Slider(1.f, 40.f).Bind(b.lightRange).ShowValue(1, " m").Width(170.f).OnChange([this](float) { m_editor.Change("Comportement", true); })));
		static constexpr std::array<std::string_view, 4> kTemps = {"Personnalisée", "Chaud (2700 K)", "Neutre (5000 K)", "Froid (10 000 K)"};
		col.Child(ui::PropertyRow(ui::Tr("sandbox.temperature"), ui::ComboBox().Options({kTemps[0], kTemps[1], kTemps[2], kTemps[3]}).SelectedIndex(0).Width(170.f)
											 .OnIndexChanged([this, id](int i) {
												 if (i <= 0)
													 return;
												 if (Entity *t = m_editor.Doc().Find(id)) {
													 m_editor.Change("Comportement", false);
													 t->behavior.lightColor = modeling::ColorFromTemperature(i == 1 ? 2700.f : i == 2 ? 5000.f : 10000.f);
													 m_lightColorFor = 0;
													 m_editor.Doc().Touch();
												 }
											 })));
		col.Child(ui::ColorPicker("behavior.light.color", m_lightColorEdit, 110.f));
	}
	// Émetteur de particules (VFX).
	col.Child(ui::Section(ui::Tr("sandbox.particles"), ui::icons::Codepoint(ui::icons::MaterialIcons::AUTO_AWESOME)));
	col.Child(ui::Checkbox(ui::Tr("sandbox.particle.emitter")).Bind(b.particles).OnClick([this] { m_editor.Change("Comportement", false); m_editor.Doc().Touch(); }));
	if (b.particles) {
		const auto partSlider = [&](std::string_view label, float &value, float lo, float hi, int dec, std::string_view suffix = {}) {
			return ui::PropertyRow(label, ui::Slider(lo, hi).Bind(value).ShowValue(dec, suffix).Width(170.f).OnChange([this](float) { m_editor.Change("Comportement", true); }));
		};
		col.Child(partSlider(ui::Tr("sandbox.particle.rate"), b.particleRate, 1.f, 120.f, 0, " /s"));
		col.Child(partSlider(ui::Tr("sandbox.particle.speed"), b.particleSpeed, 0.1f, 12.f, 1, " m/s"));
		col.Child(partSlider(ui::Tr("sandbox.particle.spread"), b.particleSpread, 0.f, 3.1f, 2, " rad"));
		col.Child(partSlider(ui::Tr("sandbox.particle.life"), b.particleLife, 0.1f, 8.f, 1, " s"));
		col.Child(partSlider(ui::Tr("sandbox.particle.size"), b.particleSize, 0.01f, 0.8f, 2, " m"));
		col.Child(ui::ColorPicker("behavior.particle.color", m_particleColorEdit, 110.f));
	}
	(void)touch;
	return col;
}

// ── Éditeur de scripts ───────────────────────────────────────────────────────

namespace {

/// Coloration du langage des scripts : mots réservés, fonctions globales et modules du jeu.
const ui::SyntaxRules &ScriptSyntax() {
	static const ui::SyntaxRules rules = [] {
		ui::SyntaxRules r;
		for (const std::string_view k : script::Keywords())
			r.keywords.emplace_back(k);
		const script::Interpreter probe;
		r.builtins = probe.GlobalNames();
		for (const char *module : {"self", "game", "input", "hud", "draw2d", "Behaviour", "PhysicsBody", "Light3D", "AudioSource", "Scene"})
			r.builtins.emplace_back(module);
		for (const std::string_view module : stdlib::SandboxedModules())
			r.builtins.emplace_back(module);
		r.builtins.emplace_back("storage");
		return r;
	}();
	return rules;
}

} // namespace

std::pair<String *, String *> SandboxApp::EditedScript(std::string *label) {
	Document &doc = m_editor.Doc();
	if (!m_inspecting && FileActive()) { // onglet Script : fichier ouvert depuis l'explorateur
		OpenFile &f = m_files[size_t(m_activeFile)];
		if (label)
			*label = std::filesystem::path(f.path).filename().string();
		m_noFile.clear();
		return {&f.text, &m_noFile};
	}
	if (m_editor.SelectedEntities().size() == 1)
		if (Entity *e = doc.Find(m_editor.SelectedEntities().front())) {
			if (label)
				*label = std::string(e->name);
			return {&e->behavior.script, &e->behavior.scriptFile};
		}
	if (label)
		*label = "Scène";
	return {&doc.Game().script, &doc.Game().scriptFile};
}

void SandboxApp::CheckScript() {
	std::string label;
	const auto [source, file] = EditedScript(&label);
	script::Interpreter checker;
	const auto r = checker.Check(*source, file->IsEmpty() ? label : std::string(*file));
	m_scriptCheck = r.IsOk() ? std::string("Script valide") : r.Error().Format();
	m_scriptErrorLine = r.IsOk() ? 0 : r.Error().line;
	m_scriptCheckFor = label;
	game::GameMessage entry;
	entry.text = std::format("Vérifier « {} » : {}", label, m_scriptCheck);
	entry.error = r.IsError();
	entry.source = m_editor.SelectedEntities().size() == 1 ? m_editor.SelectedEntities().front() : 0;
	entry.script = true;
	entry.line = m_scriptErrorLine;
	Log(std::move(entry));
}

void SandboxApp::SyncScriptText() {
	if (!m_ui)
		return;
	std::string label;
	const auto [source, file] = EditedScript(&label);
	if (m_codeIdentity.empty() && m_ui->Find("script.code"))
		m_codeBuffer = source->c_str();
	// CodeEditor retenu : le texte édité est repoussé vers le script du document.
	if (ui::Widget code = m_ui->Find("script.code")) {
		if (code->text != source->c_str()) {
			if (!FileActive())
				m_editor.Change("Script", true);
			*EditedScript().first = String(code->text);
			m_scriptErrorLine = 0;
		}
		if (m_gotoLine > 0) {
			const std::string_view scriptText = code->text;
			size_t at = 0;
			for (int line = 1; line < m_gotoLine && at < scriptText.size(); ++line) {
				const size_t next = scriptText.find('\n', at);
				at = next == std::string_view::npos ? scriptText.size() : next + 1;
			}
			code->textEdit.SetCursor(std::min(at, scriptText.size()), false);
			const float size = m_codeFontSize > 0.f ? m_codeFontSize : Theme().fontSize - 1.f;
			code->textEdit.scrollY = std::max(0.f, float(m_gotoLine - 4) * Canvas().LineHeight(size, sdl3::CanvasFont::Mono));
			(void)m_ui->Focus("script.code");
			m_gotoLine = 0;
		}
	}
	// Fichier du script (champ inspecteur ou onglet Script) : un seul champ modifié à la fois.
	for (const char *fieldId : {"script.file.inspector", "script.file"}) {
		ui::Widget field = m_ui->Find(fieldId);
		if (!field || field->text == file->c_str())
			continue;
		m_editor.Change("Fichier du script", true);
		*EditedScript().second = String(field->text);
		m_scriptFileEdit = field->text;
		m_scriptFileEditInspector = field->text;
		break;
	}
	// Titre de la barre d'outils de l'onglet Script.
	m_scriptTitle = file->IsEmpty() ? label : label + " · " + std::string(*file);
}

void SandboxApp::ApplyToScript(const std::function<bool(ui::TextEdit &, std::string &)> &op) {
	ui::Widget node = m_ui ? m_ui->Find("script.code") : ui::Widget();
	if (!node)
		return;
	std::string text = node->text;
	node->textEdit.multiline = node->textEdit.code = true;
	if (op(node->textEdit, text) && text != node->text) {
		m_editor.Change("Script", false);
		node->text = text;
		m_codeBuffer = text;
		*EditedScript().first = String(std::move(text));
		(void)m_ui->Focus("script.code");
	}
}

ui::WidgetBuilder SandboxApp::BuildScriptToolsRow() {
	using MI = ui::icons::MaterialIcons;
	ui::WidgetBuilder row = ui::Row().Id("tb.script.center").AlignItems(ui::Align::Center).Gap(2.f).BindVisible(m_scriptToolsVisible);
	const auto button = [&](std::string_view id, MI glyph, std::string tooltip, std::function<void()> action) {
		row.Child(ui::ToolButton(ui::icons::Codepoint(glyph)).Id("tb.script." + std::string(id)).Width(34.f).Height(34.f)
					  .Tooltip(ui::Tr(tooltip)).OnClick(std::move(action)));
	};
	(void)button;
	row.Child(ui::ToolButton(ui::icons::Codepoint(MI::CHECK_CIRCLE)).Id("tb.script.check").Width(34.f).Height(34.f).Tooltip(ui::Tr("sandbox.check.script")).OnClick([this] { CheckScript(); }));
	row.Child(ui::ToolButton(ui::icons::Codepoint(MI::COMMENT)).Id("tb.script.comment").Width(34.f).Height(34.f).Tooltip(ui::Tr("sandbox.comment.toggle")).OnClick([this] {
		ApplyToScript([](ui::TextEdit &e, std::string &t) { return e.ToggleComment(t, "#"); });
	}));
	row.Child(ui::ToolButton(ui::icons::Codepoint(MI::FORMAT_INDENT_DECREASE)).Id("tb.script.outdent").Width(34.f).Height(34.f).Tooltip(ui::Tr("sandbox.outdent")).OnClick([this] {
		ApplyToScript([](ui::TextEdit &e, std::string &t) { return e.IndentLines(t, true); });
	}));
	row.Child(ui::ToolButton(ui::icons::Codepoint(MI::FORMAT_INDENT_INCREASE)).Id("tb.script.indent").Width(34.f).Height(34.f).Tooltip(ui::Tr("sandbox.indent")).OnClick([this] {
		ApplyToScript([](ui::TextEdit &e, std::string &t) { return e.IndentLines(t, false); });
	}));
	row.Child(ui::ToolButton(ui::icons::Codepoint(MI::SELECT_ALL)).Id("tb.script.selectall").Width(34.f).Height(34.f).Tooltip(ui::Tr("sandbox.select.all.ctrl.a")).OnClick([this] {
		ApplyToScript([](ui::TextEdit &e, std::string &t) {
			e.SelectAll(t);
			return false;
		});
	}));
	row.Child(ui::Separator().Vertical().Width(6.f).Height(28.f));
	row.Child(ui::ToolButton(ui::icons::Codepoint(MI::TEXT_DECREASE)).Id("tb.script.smaller").Width(34.f).Height(34.f).Tooltip(ui::Tr("sandbox.text.smaller")).OnClick([this] {
		const float base = m_codeFontSize > 0.f ? m_codeFontSize : Theme().fontSize - 1.f;
		if (base > 9.f)
			m_codeFontSize = base - 1.f;
	}));
	row.Child(ui::ToolButton(ui::icons::Codepoint(MI::TEXT_INCREASE)).Id("tb.script.bigger").Width(34.f).Height(34.f).Tooltip(ui::Tr("sandbox.text.bigger")).OnClick([this] {
		const float base = m_codeFontSize > 0.f ? m_codeFontSize : Theme().fontSize - 1.f;
		if (base < 28.f)
			m_codeFontSize = base + 1.f;
	}));
	row.Child(ui::Label("").Bind(m_scriptTitle).Color(Theme().textDim).FontSize(12.5f).Ellipsis().MaxWidth(260.f).Margin(math::Sides{8.f, 0.f, 0.f, 0.f}));
	return row;
}

ui::WidgetBuilder SandboxApp::BuildScriptSectionWidget() {
	const ui::Theme &th = Theme();
	std::string label;
	const auto [source, file] = EditedScript(&label);
	if (m_scriptCheckFor != label) {
		m_scriptCheck.clear();
		m_scriptErrorLine = 0;
		m_scriptCheckFor = label;
	}
	m_scriptFileEditInspector = file->c_str();
	const bool scene = label == "Scène" && m_editor.SelectedEntities().size() != 1;
	ui::WidgetBuilder col = ui::Column().Gap(5);
	col.Child(ui::Section(ui::Tr(scene ? "sandbox.scene.script" : "sandbox.script"), ui::icons::Codepoint(ui::icons::MaterialIcons::CODE)));
	col.Child(ui::Label(ui::Tr(scene ? "sandbox.scene.script.help" : "sandbox.script.help")).WordWrap().Color(th.textDim).FontSize(11.f));
	col.Child(ui::Label(ui::Tr("sandbox.file")).Color(th.textDim).FontSize(12.f));
	col.Child(ui::LineEdit().Id("script.file.inspector").Bind(m_scriptFileEditInspector).Placeholder(ui::Tr("sandbox.embedded.in.document")));
	std::vector<std::string> names{std::string(ui::Tr("sandbox.insert.example"))};
	for (const Snippet &s : kSnippets)
		names.emplace_back(s.name);
	col.Child(ui::Row().Gap(6).AlignItems(ui::Align::Center).Children({
		ui::ComboBox().Id("script.snippet").Options(names).SelectedIndex(0).Grow().OnIndexChanged([this](int i) {
			if (i <= 0 || size_t(i - 1) >= kSnippets.size())
				return;
			m_editor.Change("Script", false);
			String &code = *EditedScript().first;
			if (!code.empty() && code.back() != '\n')
				code += '\n';
			code += kSnippets[size_t(i - 1)].code;
		}),
		ui::Button(ui::Tr("sandbox.check")).Height(28.f).OnClick([this] { CheckScript(); }),
		ui::Button(ui::Tr("sandbox.edit")).Height(28.f).OnClick([this] { ShowPanel("script"); }),
	}));
	if (!m_scriptCheck.empty())
		col.Child(ui::Label(m_scriptCheck).WordWrap().Color(m_scriptCheck == "Script valide" ? th.success : th.danger).FontSize(12.f));
	return col;
}

ui::WidgetBuilder SandboxApp::BuildScriptParamsWidget() {
	Editor &ed = m_editor;
	const ui::Theme &th = Theme();
	std::string label;
	const auto [source, file] = EditedScript(&label);
	const bool scene = ed.SelectedEntities().size() != 1;
	const std::string key = label + "|" + std::to_string(std::hash<std::string_view>{}(std::string_view(*source)));
	if (key != m_paramsKey) {
		m_paramsKey = key;
		auto r = game::ScriptExports(*source, scene, ModuleLoader());
		m_paramsError = r.IsError() ? r.Error() : std::string();
		m_params = r.IsOk() ? std::move(r.Value()) : std::vector<std::pair<std::string, script::Value>>{};
		m_paramComments = game::ExportComments(*source);
		m_paramBuffers.clear();
	}
	ui::WidgetBuilder col = ui::Column().Gap(5);
	if (m_params.empty() && m_paramsError.empty())
		return col;
	col.Child(ui::Section(ui::Tr("sandbox.script.parameters"), ui::icons::Codepoint(ui::icons::MaterialIcons::TUNE)));
	if (!m_paramsError.empty()) {
		col.Child(ui::Label(m_paramsError).WordWrap().Color(th.danger).FontSize(11.f));
		return col;
	}
	const auto resolveParams = [&]() -> ScriptParams * {
		if (scene)
			return &ed.Doc().Game().params;
		Entity *e = ed.SelectedEntities().size() == 1 ? ed.Doc().Find(ed.SelectedEntities().front()) : nullptr;
		return e ? &e->behavior.params : nullptr;
	};
	ScriptParams *values = resolveParams();
	if (!values)
		return col;
	for (const auto &[name, def] : m_params) {
		const auto it = std::ranges::find(*values, String(name), &ScriptParam::name);
		const bool overridden = it != values->end();
		const auto set = [&](std::variant<double, bool, String> v) {
			m_editor.Change("Paramètre du script", false);
			ScriptParams *target = resolveParams();
			if (!target)
				return;
			if (auto at = std::ranges::find(*target, String(name), &ScriptParam::name); at != target->end())
				at->value = std::move(v);
			else
				target->push_back({String(name), std::move(v)});
			m_editor.Doc().Touch();
		};
		ui::WidgetBuilder row = ui::Row().Gap(6).AlignItems(ui::Align::Center);
		if (def.IsNumber()) {
			const float v = float(overridden && std::holds_alternative<double>(it->value) ? std::get<double>(it->value) : def.AsNumber());
			row.Child(ui::Label(name).Grow().Ellipsis().FontSize(12.5f));
			row.Child(ui::SpinBox(-1e6f, 1e6f, 0.05f).Id("param." + name).Value(v).ShowValue(2).Width(130.f)
						  .OnChange([set](float value) { set(double(value)); }));
		} else if (def.Type() == script::ValueType::Bool) {
			const bool v = overridden && std::holds_alternative<bool>(it->value) ? std::get<bool>(it->value) : def.Truthy();
			row.Child(ui::Checkbox(name).Selected(v).OnClick([set, v] { set(!v); }));
		} else if (def.IsString()) {
			const std::string v = overridden && std::holds_alternative<String>(it->value) ? std::string(std::get<String>(it->value)) : std::string(def.AsString());
			auto [buf, inserted] = m_paramBuffers.try_emplace(name, v);
			if (inserted)
				buf->second = v;
			row.Child(ui::Label(name).Width(110.f).Ellipsis().FontSize(12.5f));
			row.Child(ui::LineEdit().Id("param." + name).Bind(buf->second).Grow());
		} else {
			row.Child(ui::Label(std::format("{} = {}", name, def.ToString())).Color(th.textDim).FontSize(12.f));
		}
		if (overridden)
			row.Child(ui::ToolButton(ui::icons::Codepoint(ui::icons::MaterialIcons::UNDO)).Width(26.f).Height(26.f).Tooltip(ui::Tr("sandbox.reset.default")).OnClick([this, name] {
				m_editor.Change("Paramètre du script", false);
				ScriptParams *target = m_editor.SelectedEntities().size() == 1 ? &m_editor.Doc().Find(m_editor.SelectedEntities().front())->behavior.params : &m_editor.Doc().Game().params;
				std::erase_if(*target, [&](const ScriptParam &p) { return p.name == name; });
				m_editor.Doc().Touch();
			}));
		col.Child(std::move(row));
		if (auto comment = m_paramComments.find(name); comment != m_paramComments.end() && !comment->second.empty())
			col.Child(ui::Label(comment->second).WordWrap().Color(th.textDim).FontSize(11.f));
	}
	return col;
}

ui::WidgetBuilder SandboxApp::BuildScriptWorkspacePanel() {
	Editor &ed = m_editor;
	const ui::Theme &th = Theme();
	std::string label;
	const auto [source, file] = EditedScript(&label);
	if (m_scriptCheckFor != label) {
		m_scriptCheck.clear();
		m_scriptErrorLine = 0;
		m_scriptCheckFor = label;
	}
	const std::string identity = label + "|" + (FileActive() ? m_files[size_t(m_activeFile)].path : std::string(file->c_str())) + "|" + std::to_string(m_activeFile);
	if (identity != m_codeIdentity) {
		m_codeIdentity = identity;
		m_codeBuffer = source->c_str();
		m_scriptFileEdit = file->c_str();
	}
	ui::WidgetBuilder root = ui::Row().Gap(8.f).Padding(6.f).Height(ui::Length::Pct(100.f));
	// ── Colonne gauche : scripts + structure du script ──
	ui::WidgetBuilder left = ui::Column().Width(230.f).Gap(3.f);
	left.Child(ui::Label(ui::Tr("sandbox.project.scripts")).Color(th.textDim).FontSize(11.f).Bold());
	std::vector<const Entity *> scripted;
	const EntityId selected = ed.SelectedEntities().size() == 1 ? ed.SelectedEntities().front() : 0;
	for (const Entity &e : ed.Doc().Entities())
		if (!e.behavior.script.IsEmpty() || !e.behavior.scriptFile.IsEmpty() || e.id == selected)
			scripted.push_back(&e);
	ui::WidgetBuilder listCol = ui::Column().Gap(2.f);
	for (size_t i = 0; i < m_files.size(); ++i) {
		const std::string name = (m_files[i].Dirty() ? "● " : "") + std::filesystem::path(m_files[i].path).filename().string();
		listCol.Child(ui::Selectable(name).Selected(int(i) == m_activeFile).Tooltip(m_files[i].path).FontSize(12.f).OnClick([this, i] {
			m_activeFile = int(i);
			m_codeIdentity.clear();
		}));
	}
	listCol.Child(ui::Selectable(std::string(ui::Tr("sandbox.scene"))).Selected(selected == 0 && !FileActive())
					  .Tooltip(ed.Doc().Game().scriptFile.IsEmpty() ? ui::Tr("sandbox.embedded.in.document") : std::string_view(ed.Doc().Game().scriptFile))
					  .OnClick([this] {
						  m_activeFile = -1;
						  m_editor.CloseAllGroups();
						  m_editor.ClearSelection();
						  m_codeIdentity.clear();
					  }));
	for (const Entity *e : scripted) {
		const EntityId id = e->id;
		listCol.Child(ui::Selectable(std::string(e->name)).Selected(e->id == selected && !FileActive())
						  .Tooltip(!e->behavior.scriptFile.IsEmpty() ? std::string_view(e->behavior.scriptFile) : ui::Tr("sandbox.embedded.in.document"))
						  .OnClick([this, id] {
							  m_activeFile = -1;
							  m_editor.CloseAllGroups();
							  m_editor.ClearSelection();
							  m_editor.SelectEntity(id);
							  m_codeIdentity.clear();
						  }));
	}
	left.Child(ui::Scroll().Grow().Child(std::move(listCol)));
	left.Child(ui::Separator());
	left.Child(ui::Label(ui::Tr("sandbox.structure.lower")).Color(th.textDim).FontSize(11.f).Bold());
	ui::WidgetBuilder structure = ui::Column().Gap(1.f);
	const std::string_view listing = *source;
	int lineNo = 0;
	size_t fnIndex = 0;
	for (size_t at = 0; at <= listing.size();) {
		const size_t end = std::min(listing.find('\n', at), listing.size());
		std::string_view line = listing.substr(at, end - at);
		++lineNo;
		at = end + 1;
		bool indented = false;
		while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) {
			line.remove_prefix(1);
			indented = true;
		}
		const bool isClass = line.starts_with("class ");
		if (!line.starts_with("fn ") && !isClass)
			continue;
		const size_t skip = isClass ? 6 : 3, brace = line.find('{');
		const std::string_view signature = line.substr(skip, brace == std::string_view::npos ? std::string_view::npos : brace - skip);
		const bool hook = signature.starts_with("on_");
		const std::string text = (isClass ? "class " : (indented ? "  " : "  ")) + std::string(signature) + "   " + std::to_string(lineNo);
		const int targetLine = lineNo;
		structure.Child(ui::Selectable(text).FontSize(isClass ? 12.f : 11.5f).Color(isClass ? th.text : hook ? th.accent : th.textDim)
							.OnClick([this, targetLine] { m_gotoLine = targetLine; }));
		++fnIndex;
	}
	left.Child(ui::Scroll().Width(230.f).Height(160.f).Child(std::move(structure)));
	root.Child(std::move(left));
	// ── Colonne droite : en-tête + éditeur de code ──
	ui::WidgetBuilder right = ui::Column().Grow().Gap(4.f);
	ui::WidgetBuilder head = ui::Row().Gap(6.f).AlignItems(ui::Align::Center).Height(34.f);
	head.Child(ui::Label(label).Bold().FontSize(14.f).Width(140.f).Ellipsis());
	if (FileActive()) {
		const OpenFile &f = m_files[size_t(m_activeFile)];
		head.Child(ui::Label(f.path).Color(th.textDim).FontSize(12.f).Grow().Ellipsis());
		head.Child(ui::Button(ui::Tr("sandbox.save")).Height(28.f).Disabled(!f.Dirty()).OnClick([this] { (void)SaveOpenFile(); }));
		head.Child(ui::Button(ui::Tr("sandbox.close")).Height(28.f).OnClick([this] {
			if (m_activeFile >= 0 && size_t(m_activeFile) < m_files.size()) {
				m_files.erase(m_files.begin() + m_activeFile);
				m_activeFile = m_files.empty() ? -1 : std::min(m_activeFile, int(m_files.size()) - 1);
			}
		}));
	} else {
		head.Child(ui::LineEdit().Id("script.file").Bind(m_scriptFileEdit).Placeholder(ui::Tr("sandbox.file.empty.embedded")).Grow().Height(28.f));
		std::vector<std::string> names{std::string(ui::Tr("sandbox.insert.example"))};
		for (const Snippet &s : kSnippets)
			names.emplace_back(s.name);
		head.Child(ui::ComboBox().Id("script.snippet.ws").Options(names).SelectedIndex(0).Width(190.f).Height(28.f).OnIndexChanged([this](int i) {
			if (i <= 0 || size_t(i - 1) >= kSnippets.size())
				return;
			m_editor.Change("Script", false);
			String &code = *EditedScript().first;
			if (!code.empty() && code.back() != '\n')
				code += '\n';
			code += kSnippets[size_t(i - 1)].code;
			m_codeIdentity.clear();
		}));
	}
	head.Child(ui::Button(ui::Tr("sandbox.check")).Height(28.f).Disabled(FileActive() && !std::string_view(label).ends_with(".script")).OnClick([this] { CheckScript(); }));
	right.Child(std::move(head));
	static const std::shared_ptr<const ui::SyntaxRules> kScriptRules = std::make_shared<ui::SyntaxRules>(ScriptSyntax());
	static const std::shared_ptr<const ui::SyntaxRules> kJsonRules = [] {
		auto rules = std::make_shared<ui::SyntaxRules>();
		rules->keywords = {"true", "false", "null"};
		rules->lineComments.clear();
		rules->blockOpen.clear();
		return std::static_pointer_cast<const ui::SyntaxRules>(rules);
	}();
	const std::string ext = FileActive() ? std::filesystem::path(m_files[size_t(m_activeFile)].path).extension().string() : std::string(".script");
	const float fontSize = m_codeFontSize > 0.f ? m_codeFontSize : Theme().fontSize - 1.f;
	right.Child(ui::CodeEditor().Id("script.code").Grow().Bind(m_codeBuffer).Syntax(ext == ".script" ? kScriptRules : kJsonRules)
					.ErrorLine(m_scriptCheckFor == label ? m_scriptErrorLine : 0).Placeholder(ui::Tr("sandbox.script.placeholder")).FontSize(fontSize));
	if (!m_scriptCheck.empty())
		right.Child(ui::Label(m_scriptCheck).Color(m_scriptCheck == "Script valide" ? th.success : th.danger).FontSize(12.f).Ellipsis());
	root.Child(std::move(right));
	return root;
}

} // namespace sandbox
