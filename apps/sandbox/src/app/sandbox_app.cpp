#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <format>
#include <iterator>
#include <fstream>
#include <thread>

#include <sdl3/io/dialog.hpp>
#include <sdl3/io/filesystem.hpp>
#include <sdl3/render/svg.hpp>

#include <math/rect.hpp>

#include "sandbox/modeling/io.hpp"
#include "sandbox/render/scene_view.hpp"
#include "ui_kit.hpp"

namespace sandbox {

namespace {

using modeling::ToolKind;

double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

/// Axes du gizmo de déplacement : X rouge, Y bleu (vertical), Z vert.
struct GizmoAxis {
	math::FVector3 dir;
	uint8_t r, g, b;
};
constexpr GizmoAxis kGizmoAxes[3] = {{{1.f, 0.f, 0.f}, 220, 50, 50}, {{0.f, 1.f, 0.f}, 50, 90, 230}, {{0.f, 0.f, 1.f}, 40, 170, 60}};

/// Couleur d'une poignée : celle de son axe, jaune quand elle est sous le pointeur.
sdl3::Color GizmoColor(int axis, bool hovered) {
	const GizmoAxis &a = kGizmoAxes[axis];
	return hovered ? sdl3::Rgba(255, 220, 80) : sdl3::Rgba(a.r, a.g, a.b);
}

} // namespace

// ── Cycle de vie ─────────────────────────────────────────────────────────────

bool SandboxApp::OnInit() {
	if (!Gpu() || !m_viewport.Init(*Gpu()))
		return false;
	m_ui = std::make_unique<ui::Ui>(Canvas(), Events());
	m_ui->SetImmediateContext(&Ui()); // la vue 3D et la Vue 2D sont dessinées en mode immédiat (`ui::Custom`)
	ui::ApplyToolStyle(*m_ui);
	Ui().Style() = m_ui->GetTheme(); // notifications et bulles : même style
	SetNotificationOffset(46.f); // sous la barre de titre, qui porte les boutons de la fenêtre
	LoadWorkspaces(); // avant les commandes, qui en nomment une par espace
	AddCommands();	  // commandes et raccourcis par défaut, avant les réglages persistés
	LoadSettings();
	// Langue : découverte automatique de apps/sandbox/i18n (ou lang), réglage enregistré ou système.
	i18n::SetupOptions setup;
	setup.appName = "sandbox";
	setup.source = "fr";
	setup.fallback = "en";
	setup.preferred = ui::SystemLanguages();
	setup.language = !m_launch.language.empty() ? std::string(m_launch.language) : m_language;
	(void)i18n::Setup(setup);
	PopulateCatalog(); // catalogue des outils et fonctionnalités (Aide → Catalogue)
	SetupRemote();	   // avant l'interface, qui montre son état
	static constexpr std::array<std::string_view, 7> kTabs = {"", "outliner", "materials", "tags", "scenes", "entity", "assets"};
	if (const std::string_view tab = kTabs[size_t(std::clamp(m_launch.tab, 0, int(kTabs.size()) - 1))]; !tab.empty())
		ShowPanel(tab);
	m_display.shadows = m_launch.shadows;
	LoadRecent();
	if (!m_launch.open.empty()) {
		m_launchPending = true; // options de lancement appliquées une fois le document chargé
		Load(m_launch.open);
	} else if (m_launch.sample) {
		m_launchPending = true;
		Load(sdl3::filesystem::LocateResource(kSampleProject).string());
	} else
		m_home = m_launch.home; // comme l'ancienne version : choisir un projet d'abord
	UpdateTitle();
	if (!m_launch.workspace.empty())
		ShowPanel(m_launch.workspace);
	if (m_launch.remote)
		SetRemote(true);
	return true;
}

void SandboxApp::ApplyLanguage(std::string_view code) {
	if (!i18n::LoadLanguage(code, i18n::LanguageDirectory(), "fr"))
		return Say(ui::TrArg("sandbox.language.unavailable", code), Tone::Warning);
	m_language = std::string(code);
	SaveSettings();
	PopulateCatalog(); // l'interface, elle, suit `I18n().Version()`
	m_titleShown.clear();
}

void SandboxApp::OnUpdate(double) {
	// Changement de langue demandé par un menu : hors du rendu de l'arbre qu'il reconstruit.
	if (!m_pendingLanguage.empty())
		ApplyLanguage(std::exchange(m_pendingLanguage, std::string()));
	PollDialogs();
	PollLoad(); // résultat d'une ouverture / création en arrière-plan
	if (m_remoteQuit > 0 && --m_remoteQuit == 0)
		return Leave();
	UpdateTitle();
	// Fichier déposé sur la fenêtre : document ouvert, modèle inséré, le reste attribué.
	if (!m_game && !m_loading)
		for (const std::string &file : Events().DroppedFiles()) {
			const std::string ext = Lower(std::filesystem::path(file).extension().string());
			if (ext == ".project" || ext == ".scene" || ext == ".sandbox" || std::filesystem::is_directory(file))
				OpenPath(file);
			else if (!m_home && (ext == ".object" || ext == ".model" || ext == ".gltf" || ext == ".glb"))
				InsertFile(file);
			else if (!m_home)
				AssignFile(file);
		}
	if (m_showShortcuts && !m_shortcutCapture.empty())
		return HandleShortcutCapture();
	if (Covered()) { // un dialogue est devant : l'éditeur est gelé
		if (Ui().KeycodePressed(SDLK_ESCAPE) && !m_entry.open && !m_palette.IsOpen()) { // ceux-ci s'en chargent
			m_showShortcuts = m_showCatalog = false;
			m_unsaved = nullptr;
		}
		return;
	}
	if (m_home && !m_game)
		return; // accueil : ni raccourcis d'édition ni vue 3D
	if (m_game) {
		for (game::GameMessage &m : m_game->TakeJournal())
			Log(std::move(m));
		HandleGameKeys();
		m_sound.Update();
		if (m_game && m_game->QuitRequested()) // `this.quit()` d'une scène
			StopGame();
		else if (m_game && !m_game->RequestedScene().empty()) { // `this.load(nom)` : autre scène, même état
			const std::string name = m_game->RequestedScene();
			script::Value state = m_game->State();
			StopGame();
			std::optional<std::filesystem::path> file;
			if (m_project)
				for (const String &s : m_project->scenes)
					if (std::filesystem::path(s.c_str()).stem() == name)
						file = m_project->Resolve(s);
			if (!file && !m_path.empty()) // sans index : à côté de la scène courante
				if (const auto near = std::filesystem::path(m_path).parent_path() / (name + ".scene"); std::filesystem::exists(near))
					file = near;
			if (file && LoadScene(file->string())) {
				StartGame();
				if (m_game)
					m_game->SetState(std::move(state));
			} else {
				Say(ui::TrF("sandbox.scene.not.found", name), Tone::Danger, 5.f);
			}
		}
		return;
	}
	HandleKeyboard();
}

void SandboxApp::OnOffscreen() {
	if (!m_game && !m_home) {
		m_editor.Doc().RefreshModifiers(); // résultat des modificateurs dont la base ou les réglages ont changé
		m_viewport.SetMaterialFolder(MaterialFolder(m_path));
		RenderRaster();
		for (const String &w : m_viewport.TakeWarnings()) {
			game::GameMessage m;
			m.text = std::string(w);
			m.error = true;
			Log(std::move(m));
		}
	}
	if (m_view.w < 8.f || (!m_viewShown && !m_game))
		return; // vue masquée par un autre onglet : rien à rendre
	const float scale = Canvas().Scale();
	m_viewport.Render(m_editor, Renderer(), int(m_view.w * scale), int(m_view.h * scale), m_display, m_game.get(), scale);
}

bool SandboxApp::OnCloseRequested() {
	if (m_leaving || !Unsaved()) {
		SaveSettings(); // disposition comprise
		return true;
	}
	StopGame();
	AskUnsaved([this] { Leave(); });
	return false;
}

void SandboxApp::UpdateTitle() {
	// Projet : son nom, puis la scène si elle s'appelle autrement (« donjon · Égouts »).
	const std::string scene = std::filesystem::path(m_path).stem().string();
	std::string name = m_path.empty() ? std::string(ui::Tr("sandbox.untitled")) : scene;
	if (m_project)
		name = scene == std::string_view(m_project->name) || m_path.empty() ? std::string(m_project->name) : std::format("{} · {}", m_project->name.c_str(), scene);
	m_docTitle = name;
	const std::string title = std::format("Sandbox — {}{}", name, m_editor.Modified() ? " *" : "");
	if (title != m_titleShown) {
		m_titleShown = title;
		SetTitle(title);
	}
}

// ── Icônes SVG des outils (SketchUp) et curseur ──────────────────────────────

void SandboxApp::UpdateToolCursor() {
	// Curseurs SketchUp chargés une fois (SVG blanc → noir pour les curseurs).
	if (!m_cursorArrow)
		if (auto img = ui::Image::Load(sdl3::filesystem::LocateResource("assets/icons/cursor_arrow.svg").string()); img.IsOk())
			m_cursorArrow = std::make_shared<ui::Image>(std::move(img.Value()));
	if (!m_cursorPencil)
		if (auto img = ui::Image::Load(sdl3::filesystem::LocateResource("assets/icons/cursor_pencil.svg").string()); img.IsOk())
			m_cursorPencil = std::make_shared<ui::Image>(std::move(img.Value()));
	if (!m_viewportSheet)
		return;
	// Vue 3D active, en édition, sans outil de navigation : crayon pour les outils,
	// flèche pour la sélection ; sinon le curseur système de l'interface.
	const bool overView = m_viewShown && m_view.Contains(Ui().MouseX(), Ui().MouseY());
	const bool viewport = overView && !m_game && !m_home && !Covered();
	if (viewport && m_navTool == Nav::None && m_editor.EffectiveTool() != ToolKind::SELECT) {
		m_viewportSheet->cursorImage = m_cursorPencil;
		m_viewportSheet->cursorHotX = 7;
		m_viewportSheet->cursorHotY = 17;
	} else if (viewport && m_navTool == Nav::None) {
		m_viewportSheet->cursorImage = m_cursorArrow;
		m_viewportSheet->cursorHotX = 4;
		m_viewportSheet->cursorHotY = 3;
	} else {
		m_viewportSheet->cursorImage = nullptr;
	}
}

// ── Vue 3D : souris ──────────────────────────────────────────────────────────

Option<math::FVector2> SandboxApp::Project(const math::FVector3 &world, const sdl3::FRect &view) const {
	const math::FVector4 h = m_editor.camera.Camera().ViewProjection(view.w / std::max(view.h, 1.f)) * math::FVector4(world, 1.f);
	if (h.w <= 1e-6f)
		return NONE;
	return Some(math::FVector2{view.x + (h.x / h.w + 1.f) * 0.5f * view.w, view.y + (1.f - h.y / h.w) * 0.5f * view.h});
}

Pointer SandboxApp::MakePointer(const sdl3::FRect &view) const {
	const ui::Context &u = const_cast<SandboxApp *>(this)->Ui();
	Pointer p;
	p.cursor = {u.MouseX(), u.MouseY()};
	p.ray = m_editor.camera.Camera().ScreenRay((p.cursor.x - view.x) / view.w, (p.cursor.y - view.y) / view.h, view.w / std::max(view.h, 1.f));
	p.project = [this, view](const math::FVector3 &w) { return Project(w, view); };
	p.shift = u.Shift();
	p.ctrl = u.Ctrl();
	return p;
}

void SandboxApp::HandleViewport(const sdl3::FRect &view) {
	ui::Context &u = Ui();
	const float mx = u.MouseX(), my = u.MouseY();
	const bool menuOpen = u.MenuOpen() || m_ui->PopupOpen();
	const bool over = u.MouseOver(view) && !menuOpen;
	const bool middle = u.MouseDown(sdl3::MouseButton::Middle), right = u.MouseDown(sdl3::MouseButton::Right), left = u.MouseDown();
	UpdateGizmo(); // centre et longueur du gizmo de déplacement
	// Navigation : molette (ou outil Orbite) = orbite, Maj ou clic droit = panoramique.
	if (m_nav == Nav::None && over) {
		if (u.MousePressed(sdl3::MouseButton::Middle))
			m_nav = u.Shift() ? Nav::Pan : Nav::Orbit;
		else if (u.MousePressed(sdl3::MouseButton::Right))
			m_nav = Nav::Pan;
		else if (m_navTool != Nav::None && u.MousePressed())
			m_nav = m_navTool;
		m_lastX = mx, m_lastY = my;
	}
	if (m_nav != Nav::None) {
		if (!middle && !right && !left)
			m_nav = Nav::None;
		else {
			if (m_nav == Nav::Orbit)
				m_editor.camera.Orbit(mx - m_lastX, my - m_lastY);
			else
				m_editor.camera.Pan(mx - m_lastX, my - m_lastY, view.h);
			m_lastX = mx, m_lastY = my;
			return;
		}
	}
	// Gizmo de transformation : glissé contraint (se poursuit hors de la vue).
	if (m_gizmoDragging) {
		if (left) {
			const Pointer pointer = MakePointer(view);
			const modeling::ToolKind kind = m_editor.ToolKind();
			if (kind == modeling::ToolKind::MOVE) {
				const math::FVector3 current = modeling::ClosestPointOnLine(m_gizmoCenter, kGizmoAxes[m_gizmoAxis].dir, pointer.ray);
				const math::FVector3 delta = current - m_gizmoGrab;
				if (delta.LengthSq() > 1e-12f) {
					m_editor.MoveSelected(delta);
					m_gizmoGrab = current;
				}
			} else if (kind == modeling::ToolKind::ROTATE) {
				if (const auto hit = modeling::IntersectPlane(pointer.ray, m_gizmoCenter, kGizmoAxes[m_gizmoAxis].dir)) {
					const math::FVector3 current = (*hit - m_gizmoCenter).Normalized();
					const float angle = std::atan2(kGizmoAxes[m_gizmoAxis].dir.Dot(m_gizmoGrabDir.Cross(current)), m_gizmoGrabDir.Dot(current));
					if (std::abs(angle) > 1e-6f) {
						m_editor.RotateSelected(m_gizmoCenter, kGizmoAxes[m_gizmoAxis].dir, angle);
						m_gizmoGrabDir = current;
					}
				}
			} else if (kind == modeling::ToolKind::SCALE) {
				if (m_gizmoAxis == 3) { // uniforme : distance à l'écran
					const auto px = Project(m_gizmoCenter, view);
					const float dx = pointer.cursor.x - px->x, dy = pointer.cursor.y - px->y;
					const float dist = std::sqrt(dx * dx + dy * dy);
					if (m_gizmoGrabDist > 1e-3f && dist > 1e-3f) {
						const float f = dist / m_gizmoGrabDist;
						m_editor.ScaleSelected(m_gizmoCenter, {f, f, f});
						m_gizmoGrabDist = dist;
					}
				} else { // par axe : distance projetée sur l'axe
					const math::FVector3 p = modeling::ClosestPointOnLine(m_gizmoCenter, kGizmoAxes[m_gizmoAxis].dir, pointer.ray);
					const float t = (p - m_gizmoCenter).Dot(kGizmoAxes[m_gizmoAxis].dir);
					if (std::abs(m_gizmoGrabDist) > 1e-3f && std::abs(t) > 1e-3f) {
						math::FVector3 v{1.f, 1.f, 1.f};
						v[m_gizmoAxis] = t / m_gizmoGrabDist;
						m_editor.ScaleSelected(m_gizmoCenter, v);
						m_gizmoGrabDist = t;
					}
				}
			}
			return;
		}
		m_gizmoDragging = false;
		m_gizmoAxis = -1;
		return;
	}
	// Sélection par cadre : mise à jour / fin (le tracé se poursuit hors de la vue).
	if (m_marquee) {
		if (left) {
			m_marqueeCurrent = {mx, my};
			return;
		}
		MarqueeSelect(view);
		m_marquee = false;
		return;
	}
	if (!over)
		return;
	const Pointer pointer = MakePointer(view);
	m_editor.Hover(pointer);
	// Survol du gizmo de transformation (mise en évidence de la poignée).
	m_gizmoAxis = m_gizmoLength > 0.f ? PickGizmo(view, pointer) : -1;
	if (u.WheelY() != 0.f) {
		// Zoom vers le point visé : inférence, sinon le plan horizontal de la cible.
		const modeling::Inference &at = m_editor.Hovered();
		math::FVector3 focus = m_editor.camera.Target();
		if (at.IsValid())
			focus = m_editor.ActiveTransform().TransformPoint(at.point);
		else if (std::abs(pointer.ray.dir.y) > 1e-4f) {
			const float t = (focus.y - pointer.ray.origin.y) / pointer.ray.dir.y;
			if (t > 0.f)
				focus = pointer.ray.At(t);
		}
		m_editor.camera.ZoomAt(u.WheelY(), focus);
	}
	if (m_navTool == Nav::None && u.MousePressed()) {
		if (HandleCornerGizmo(view))
			return; // clic dans le repère d'axes (orientation / projection)
		// Saisir le gizmo de transformation (déplacer / rotation / échelle).
		if (m_gizmoLength > 0.f) {
			if (const int axis = PickGizmo(view, pointer); axis >= 0) {
				m_gizmoAxis = axis;
				m_gizmoDragging = true;
				const modeling::ToolKind kind = m_editor.ToolKind();
				if (kind == modeling::ToolKind::MOVE) {
					m_gizmoGrab = modeling::ClosestPointOnLine(m_gizmoCenter, kGizmoAxes[axis].dir, pointer.ray);
					m_editor.Checkpoint("sandbox.undo.move");
				} else if (kind == modeling::ToolKind::ROTATE) {
					if (const auto hit = modeling::IntersectPlane(pointer.ray, m_gizmoCenter, kGizmoAxes[axis].dir))
						m_gizmoGrabDir = (*hit - m_gizmoCenter).Normalized();
					m_editor.Checkpoint("sandbox.undo.rotate");
				} else if (kind == modeling::ToolKind::SCALE) {
					if (axis == 3) {
						if (const auto px = Project(m_gizmoCenter, view)) {
							const float dx = pointer.cursor.x - px->x, dy = pointer.cursor.y - px->y;
							m_gizmoGrabDist = std::sqrt(dx * dx + dy * dy);
						}
					} else {
						const math::FVector3 p = modeling::ClosestPointOnLine(m_gizmoCenter, kGizmoAxes[axis].dir, pointer.ray);
						m_gizmoGrabDist = std::max(1e-3f, (p - m_gizmoCenter).Dot(kGizmoAxes[axis].dir));
					}
					m_editor.Checkpoint("sandbox.undo.resize");
				}
				return;
			}
		}
		const double now = Now();
		const bool doubleClick = now - m_lastClick < 0.35 && std::abs(mx - m_clickX) + std::abs(my - m_clickY) < 6.f;
		m_lastClick = doubleClick ? -1.0 : now;
		m_clickX = mx, m_clickY = my;
		if (doubleClick && !m_editor.SketchMode() && m_editor.ToolKind() == ToolKind::SELECT && !m_editor.ToolBusy()) {
			// Double-clic : ouvre le groupe visé, ou sort du groupe ouvert si l'on vise dehors.
			if (const EntityId id = m_editor.PickEntity(pointer.ray))
				(void)m_editor.OpenGroup(id);
			else if (m_editor.Context() != kRootId && !m_editor.Hovered().IsValid())
				m_editor.CloseGroup();
			return;
		}
		// Sélection par cadre : outil Sélection sur du vide (à la racine), hors esquisse.
		if (!m_editor.SketchMode() && m_editor.ToolKind() == ToolKind::SELECT && !m_editor.ToolBusy() &&
			m_editor.EmptyAt(pointer.ray)) {
			m_marquee = true;
			m_marqueeStart = m_marqueeCurrent = {mx, my};
			return;
		}
		m_editor.Click(pointer);
	}
}

void SandboxApp::MarqueeSelect(const sdl3::FRect &view) {
	const math::FRect box = math::FRect::FromPoints(m_marqueeStart.x, m_marqueeStart.y, m_marqueeCurrent.x, m_marqueeCurrent.y);
	const bool add = Ui().Shift() || Ui().Ctrl();
	if (!add)
		m_editor.ClearSelection(); // la sélection par cadre remplace la sélection (géométrie comprise)
	if (box.w < 4.f && box.h < 4.f)
		return; // simple clic dans le vide : désélectionne
	for (const Entity &e : m_editor.Doc().Entities()) {
		if (!m_editor.Doc().IsVisible(e))
			continue;
		const math::FAABB wb = m_editor.Doc().WorldBounds(e);
		math::FRect sb;
		bool any = false;
		for (int i = 0; i < 8; ++i) {
			const math::FVector3 corner{(i & 1) ? wb.max.x : wb.min.x, (i & 2) ? wb.max.y : wb.min.y, (i & 4) ? wb.max.z : wb.min.z};
			if (const auto p = Project(corner, view)) {
				if (!any) {
					sb = {p->x, p->y, 0.f, 0.f};
					any = true;
				} else {
					const float x0 = std::min(sb.x, p->x), y0 = std::min(sb.y, p->y);
					const float x1 = std::max(sb.x + sb.w, p->x), y1 = std::max(sb.y + sb.h, p->y);
					sb = {x0, y0, x1 - x0, y1 - y0};
				}
			}
		}
		if (any && box.Intersects(sb))
			m_editor.SelectEntity(e.id, true);
	}
}

// ── Gizmo de déplacement (flèches par axe) ──────────────────────────────────

void SandboxApp::UpdateGizmo() {
	if (m_gizmoDragging)
		return; // le centre reste figé pendant le glissé
	const modeling::ToolKind kind = m_editor.ToolKind();
	const bool transform = kind == modeling::ToolKind::MOVE || kind == modeling::ToolKind::ROTATE || kind == modeling::ToolKind::SCALE;
	if (!transform || m_editor.SelectedEntities().empty()) {
		m_gizmoLength = 0.f;
		m_gizmoAxis = -1;
		return;
	}
	m_gizmoCenter = {};
	int count = 0;
	for (EntityId id : m_editor.SelectedEntities())
		if (const Entity *e = m_editor.Doc().Find(id)) {
			m_gizmoCenter += m_editor.Doc().WorldBounds(*e).Center();
			++count;
		}
	if (count == 0) {
		m_gizmoLength = 0.f;
		return;
	}
	m_gizmoCenter /= float(count);
	// Longueur constante à l'écran (~12 % de la distance à la caméra).
	const math::FVector3 eye = m_editor.camera.Camera().position;
	m_gizmoLength = std::max(0.5f, (eye - m_gizmoCenter).Length() * 0.12f);
}

int SandboxApp::PickGizmoAxis(const sdl3::FRect &view, const Pointer &pointer) const {
	if (m_gizmoLength <= 0.f)
		return -1;
	int best = -1;
	float bestDist = 1e30f;
	for (int i = 0; i < 3; ++i) {
		const math::FVector3 p = modeling::ClosestPointOnLine(m_gizmoCenter, kGizmoAxes[i].dir, pointer.ray);
		const float t = (p - m_gizmoCenter).Dot(kGizmoAxes[i].dir);
		if (t < -0.1f * m_gizmoLength || t > 1.1f * m_gizmoLength)
			continue; // hors de la flèche
		if (const auto px = Project(p, view)) {
			const float dx = px->x - pointer.cursor.x, dy = px->y - pointer.cursor.y;
			const float d = dx * dx + dy * dy;
			if (d < bestDist) {
				bestDist = d;
				best = i;
			}
		}
	}
	return bestDist < 14.f * 14.f ? best : -1; // seuil de 14 px
}

void SandboxApp::DrawMoveGizmo(const sdl3::FRect &view) {
	if (m_gizmoLength <= 0.f)
		return;
	sdl3::Canvas &c = Canvas();
	for (int i = 0; i < 3; ++i) {
		const math::FVector3 tip = m_gizmoCenter + kGizmoAxes[i].dir * m_gizmoLength;
		const auto a = Project(m_gizmoCenter, view), b = Project(tip, view);
		if (!a || !b)
			continue;
		const bool hovered = i == m_gizmoAxis;
		const sdl3::Color col = GizmoColor(i, hovered);
		const float thick = hovered ? 3.5f : 2.5f;
		c.Line(a->x, a->y, b->x, b->y, col, thick);
		// Pointe de flèche (deux traits en « V »).
		const math::FVector2 dir = (math::FVector2{b->x, b->y} - math::FVector2{a->x, a->y}).Normalized();
		const math::FVector2 perp{-dir.y, dir.x};
		const float ah = hovered ? 13.f : 10.f;
		c.Line(b->x, b->y, b->x - dir.x * ah + perp.x * ah * 0.6f, b->y - dir.y * ah + perp.y * ah * 0.6f, col, thick);
		c.Line(b->x, b->y, b->x - dir.x * ah - perp.x * ah * 0.6f, b->y - dir.y * ah - perp.y * ah * 0.6f, col, thick);
	}
}

void SandboxApp::DrawGizmo(const sdl3::FRect &view) {
	const modeling::ToolKind kind = m_editor.ToolKind();
	if (kind == modeling::ToolKind::MOVE)
		DrawMoveGizmo(view);
	else if (kind == modeling::ToolKind::ROTATE)
		DrawRotateGizmo(view);
	else if (kind == modeling::ToolKind::SCALE)
		DrawScaleGizmo(view);
}

int SandboxApp::PickGizmo(const sdl3::FRect &view, const Pointer &pointer) const {
	const modeling::ToolKind kind = m_editor.ToolKind();
	if (kind == modeling::ToolKind::MOVE)
		return PickGizmoAxis(view, pointer);
	if (kind == modeling::ToolKind::ROTATE)
		return PickRotateAxis(view, pointer);
	if (kind == modeling::ToolKind::SCALE)
		return PickScaleGizmo(view, pointer);
	return -1;
}

void SandboxApp::DrawRotateGizmo(const sdl3::FRect &view) {
	if (m_gizmoLength <= 0.f)
		return;
	sdl3::Canvas &c = Canvas();
	static constexpr math::FVector3 kU[3] = {{0.f, 1.f, 0.f}, {1.f, 0.f, 0.f}, {1.f, 0.f, 0.f}};
	static constexpr math::FVector3 kV[3] = {{0.f, 0.f, 1.f}, {0.f, 0.f, 1.f}, {0.f, 1.f, 0.f}};
	for (int i = 0; i < 3; ++i) {
		const bool hovered = i == m_gizmoAxis;
		const sdl3::Color col = GizmoColor(i, hovered);
		std::array<float, 2 * 49> ring{};
		size_t n = 0;
		for (int k = 0; k <= 48; ++k) {
			const float a = float(k) / 48.f * 2.f * math::PI;
			const math::FVector3 p = m_gizmoCenter + (kU[i] * std::cos(a) + kV[i] * std::sin(a)) * m_gizmoLength;
			if (const auto px = Project(p, view)) {
				ring[2 * n] = px->x;
				ring[2 * n + 1] = px->y;
				++n;
			}
		}
		if (n >= 2)
			c.Polyline(ring.data(), n, col, hovered ? 3.f : 2.f);
	}
}

void SandboxApp::DrawScaleGizmo(const sdl3::FRect &view) {
	if (m_gizmoLength <= 0.f)
		return;
	sdl3::Canvas &c = Canvas();
	// Poignées par axe : tige + cube coloré au bout (mise à l'échelle sur cet axe).
	for (int i = 0; i < 3; ++i) {
		const math::FVector3 tip = m_gizmoCenter + kGizmoAxes[i].dir * m_gizmoLength;
		const auto a = Project(m_gizmoCenter, view), b = Project(tip, view);
		if (!a || !b)
			continue;
		const bool hovered = i == m_gizmoAxis;
		const sdl3::Color col = GizmoColor(i, hovered);
		c.Line(a->x, a->y, b->x, b->y, col, 2.f);
		const float half = hovered ? 7.f : 5.f;
		c.FillRect({b->x - half, b->y - half, 2.f * half, 2.f * half}, col);
	}
	// Cube central : mise à l'échelle uniforme.
	const auto px = Project(m_gizmoCenter, view);
	if (!px)
		return;
	const bool hovered = m_gizmoAxis == 3;
	const sdl3::Color col = hovered ? sdl3::Rgba(255, 220, 80) : sdl3::Rgba(60, 200, 220);
	const float half = hovered ? 10.f : 8.f;
	c.FillRect({px->x - half, px->y - half, 2.f * half, 2.f * half}, col);
	c.StrokeRect({px->x - half, px->y - half, 2.f * half, 2.f * half}, sdl3::Rgba(255, 255, 255, 200), 1.5f);
}

int SandboxApp::PickRotateAxis(const sdl3::FRect &view, const Pointer &pointer) const {
	if (m_gizmoLength <= 0.f)
		return -1;
	static constexpr math::FVector3 kU[3] = {{0.f, 1.f, 0.f}, {1.f, 0.f, 0.f}, {1.f, 0.f, 0.f}};
	static constexpr math::FVector3 kV[3] = {{0.f, 0.f, 1.f}, {0.f, 0.f, 1.f}, {0.f, 1.f, 0.f}};
	int best = -1;
	float bestDist = 1e30f;
	for (int i = 0; i < 3; ++i)
		for (int k = 0; k < 48; ++k) {
			const float a = float(k) / 48.f * 2.f * math::PI;
			const math::FVector3 p = m_gizmoCenter + (kU[i] * std::cos(a) + kV[i] * std::sin(a)) * m_gizmoLength;
			if (const auto px = Project(p, view)) {
				const float dx = px->x - pointer.cursor.x, dy = px->y - pointer.cursor.y;
				const float d = dx * dx + dy * dy;
				if (d < bestDist) {
					bestDist = d;
					best = i;
				}
			}
		}
	return bestDist < 14.f * 14.f ? best : -1;
}

int SandboxApp::PickScaleGizmo(const sdl3::FRect &view, const Pointer &pointer) const {
	// Poignées par axe (cubes au bout des axes), puis le cube central (uniforme).
	for (int i = 0; i < 3; ++i) {
		const math::FVector3 tip = m_gizmoCenter + kGizmoAxes[i].dir * m_gizmoLength;
		if (const auto px = Project(tip, view)) {
			const float dx = px->x - pointer.cursor.x, dy = px->y - pointer.cursor.y;
			if (dx * dx + dy * dy < 12.f * 12.f)
				return i;
		}
	}
	if (const auto px = Project(m_gizmoCenter, view)) {
		const float dx = px->x - pointer.cursor.x, dy = px->y - pointer.cursor.y;
		if (dx * dx + dy * dy < 12.f * 12.f)
			return 3;
	}
	return -1;
}

void SandboxApp::DrawViewportOverlay(const sdl3::FRect &view) {
	sdl3::Canvas &c = Canvas();
	const ui::Theme &th = Theme();
	c.PushClip(view);
	// Inférence sous le curseur : pastille colorée et étiquette (« Extrémité », « Sur l'axe rouge »…).
	const modeling::Inference &at = m_editor.Hovered();
	const bool drawing = m_editor.EffectiveTool() != ToolKind::SELECT && m_navTool == Nav::None;
	if (!m_editor.SketchMode() && drawing && at.IsValid() && at.kind != modeling::InferenceKind::GROUND && Ui().MouseOver(view)) {
		if (const auto px = Project(m_editor.ActiveTransform().TransformPoint(at.point), view)) {
			const modeling::Color col = modeling::InferenceColor(at.kind);
			const sdl3::Color color = sdl3::Rgba(uint8_t(col.r * 255.f), uint8_t(col.g * 255.f), uint8_t(col.b * 255.f));
			c.FillCircle(px->x, px->y, 6.f, sdl3::Rgba(255, 255, 255, 230));
			c.FillCircle(px->x, px->y, 4.5f, color);
			const std::string label = Shown(modeling::InferenceLabel(at.kind));
			const float w = c.MeasureText(label, 12.f) + 14.f;
			const sdl3::FRect tag{Ui().MouseX() + 16.f, Ui().MouseY() + 18.f, w, 20.f};
			c.FillRoundRect(tag, 4.f, sdl3::Rgba(255, 255, 238, 240));
			c.StrokeRoundRect(tag, 4.f, sdl3::Rgba(120, 120, 100));
			c.Text(tag.x + 7.f, tag.y + 3.f, label, sdl3::Rgba(30, 30, 30), 12.f);
		}
	}
	// Inférence d'esquisse (origine, extrémité, horizontal/vertical) près du curseur.
	if (m_editor.SketchMode() && m_navTool == Nav::None && Ui().MouseOver(view)) {
		if (const SketchController *sketch = m_editor.ActiveSketchController()) {
			const SketchPreview preview = sketch->Preview();
			if (!preview.inference.IsEmpty()) {
				const std::string inference = Shown(preview.inference);
				const float w = c.MeasureText(inference, 12.f) + 14.f;
				const sdl3::FRect tag{Ui().MouseX() + 16.f, Ui().MouseY() + 18.f, w, 20.f};
				c.FillRoundRect(tag, 4.f, sdl3::Rgba(232, 244, 255, 242));
				c.StrokeRoundRect(tag, 4.f, sdl3::Rgba(60, 110, 180));
				c.Text(tag.x + 7.f, tag.y + 3.f, inference, sdl3::Rgba(20, 40, 70), 12.f);
			}
		}
	}
	// Contexte : groupe ouvert.
	if (m_editor.Context() != kRootId)
		if (const Entity *e = m_editor.Doc().Find(m_editor.Context())) {
			const std::string text = ui::TrF("sandbox.editing.group", e->name.c_str());
			const float w = c.MeasureText(text, 13.f) + 24.f;
			const sdl3::FRect pill{view.x + (view.w - w) * 0.5f, view.y + 10.f, w, 26.f};
			c.FillRoundRect(pill, 13.f, sdl3::Rgba(30, 34, 44, 210));
			c.Text(pill.x + 12.f, pill.y + 5.f, text, sdl3::Rgba(240, 242, 248), 13.f);
		}
	// Sélection par cadre.
	if (m_marquee) {
		const math::FRect box = math::FRect::FromPoints(m_marqueeStart.x, m_marqueeStart.y, m_marqueeCurrent.x, m_marqueeCurrent.y);
		c.FillRect({box.x, box.y, box.w, box.h}, sdl3::Rgba(76, 196, 84, 28));
		c.StrokeRect({box.x, box.y, box.w, box.h}, sdl3::Rgba(76, 196, 84, 210), 1.f);
	}
	DrawGizmo(view); // gizmo de transformation (déplacer / rotation / échelle)
	DrawCornerGizmo(view); // repère d'axes en haut à droite
	(void)th;
	c.PopClip();
}

void SandboxApp::DrawCornerGizmo(const sdl3::FRect &view) {
	sdl3::Canvas &c = Canvas();
	const math::FVector2 center{view.Right() - 46.f, view.y + 46.f};
	constexpr float kRadius = 30.f;
	// Base de la caméra (repère écran) pour projeter les axes du monde.
	const sdl3::Camera3D cam = m_editor.camera.Camera();
	const math::FVector3 forward = (cam.target - cam.position).Normalized();
	const math::FVector3 right = forward.Cross(cam.up).Normalized();
	const math::FVector3 up = right.Cross(forward);
	static constexpr struct {
		math::FVector3 dir;
		sdl3::Color color;
	} kAxes[] = {{{1.f, 0.f, 0.f}, sdl3::Rgba(220, 50, 50)}, {{0.f, 1.f, 0.f}, sdl3::Rgba(50, 90, 230)}, {{0.f, 0.f, 1.f}, sdl3::Rgba(40, 170, 60)}};
	for (const auto &a : kAxes) {
		const float dx = a.dir.Dot(right), dy = a.dir.Dot(up);
		const math::FVector2 tip{center.x + dx * kRadius, center.y - dy * kRadius};
		c.Line(center.x, center.y, tip.x, tip.y, a.color, 2.f);
		c.Line(center.x, center.y, center.x - dx * kRadius, center.y + dy * kRadius, sdl3::WithAlpha(a.color, 110), 2.f);
		c.FillCircle(tip.x, tip.y, 5.f, a.color);
	}
	// Centre : bascule perspective / parallèle.
	c.FillCircle(center.x, center.y, 8.f, sdl3::Rgba(90, 96, 110));
	c.FillCircle(center.x, center.y, 5.f, sdl3::Rgba(235, 238, 245));
}

bool SandboxApp::HandleCornerGizmo(const sdl3::FRect &view) {
	ui::Context &u = Ui();
	const math::FVector2 center{view.Right() - 46.f, view.y + 46.f};
	constexpr float kRadius = 30.f;
	const float dxm = u.MouseX() - center.x, dym = u.MouseY() - center.y;
	if (dxm * dxm + dym * dym > (kRadius + 12.f) * (kRadius + 12.f))
		return false; // hors du gizmo
	if (!u.MousePressed())
		return false;
	const sdl3::Camera3D cam = m_editor.camera.Camera();
	const math::FVector3 forward = (cam.target - cam.position).Normalized();
	const math::FVector3 right = forward.Cross(cam.up).Normalized();
	const math::FVector3 up = right.Cross(forward);
	// Centre : bascule de projection.
	if (dxm * dxm + dym * dym < 12.f * 12.f) {
		m_editor.camera.SetOrthographic(!m_editor.camera.Orthographic());
		return true;
	}
	// Axe le plus proche du clic (six directions), oriente la caméra.
	static constexpr math::FVector3 kDirs[6] = {{1.f, 0.f, 0.f}, {-1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, -1.f, 0.f}, {0.f, 0.f, 1.f}, {0.f, 0.f, -1.f}};
	static constexpr StandardView kViews[6] = {StandardView::Right, StandardView::Left, StandardView::Top, StandardView::Bottom, StandardView::Front, StandardView::Back};
	int best = -1;
	float bestDist = 1e30f;
	for (int i = 0; i < 6; ++i) {
		const float dx = kDirs[i].Dot(right), dy = kDirs[i].Dot(up);
		const float tx = center.x + dx * kRadius, ty = center.y - dy * kRadius;
		const float dist = (u.MouseX() - tx) * (u.MouseX() - tx) + (u.MouseY() - ty) * (u.MouseY() - ty);
		if (dist < bestDist) {
			bestDist = dist;
			best = i;
		}
	}
	if (best >= 0 && bestDist < 15.f * 15.f) {
		SetView(kViews[best]);
		return true;
	}
	return false;
}

void SandboxApp::SetView(StandardView v) { m_editor.camera.SetView(v, m_editor.Doc().Bounds(), m_viewport.Aspect()); }

// ── Fichiers ─────────────────────────────────────────────────────────────────

void SandboxApp::NewDocument() {
	m_home = false;
	StopRender();
	m_editor.Reset(Document{});
	m_path.clear();
	m_project.reset();
	m_editor.camera.SetView(StandardView::Iso, {{-5.f, 0.f, -5.f}, {5.f, 3.f, 5.f}}, m_viewport.Aspect());
}

LoadOutcome SandboxApp::ResolveAndLoad(const std::string &request) {
	namespace fs = std::filesystem;
	LoadOutcome out;
	fs::path path = request;
	std::error_code ec;
	const auto projectIn = [&](const fs::path &folder) -> std::optional<fs::path> {
		for (const auto &entry : fs::directory_iterator(folder, ec))
			if (entry.path().extension() == ".project")
				return entry.path();
		return std::nullopt;
	};
	if (fs::is_directory(path, ec)) { // dossier : son projet, sinon sa première scène
		if (const auto project = projectIn(path))
			path = *project;
		else
			for (const auto &entry : fs::directory_iterator(request, ec))
				if (entry.path().extension() == ".scene" || entry.path().extension() == ".sandbox") {
					path = entry.path();
					break;
				}
	}
	if (path.extension() == ".project") {
		auto project = sandbox::Project::Load(path);
		if (!project) {
			out.error = std::string(project.Error());
			return out;
		}
		const auto scene = project.Value().ActiveScene();
		if (!scene) {
			out.error = "sandbox.project.without.scene";
			return out;
		}
		out.project = std::move(project.Value());
		path = *scene;
	} else { // scène seule : son projet, dans son dossier ou celui au-dessus (scenes/…), s'il la recense.
		for (const fs::path &folder : {path.parent_path(), path.parent_path().parent_path()})
			if (const auto file = folder.empty() ? std::nullopt : projectIn(folder))
				if (auto project = sandbox::Project::Load(*file); project && std::ranges::any_of(project.Value().scenes, [&](const String &s) {
														 return fs::equivalent(project.Value().Resolve(s), path, ec);
													 })) {
					out.project = std::move(project.Value());
					break;
				}
	}
	auto doc = Document::Load(String(path.string()));
	if (!doc) {
		out.error = std::string(doc.Error());
		out.project.reset();
		return out;
	}
	out.doc = std::move(doc.Value());
	out.path = path.string();
	return out;
}

LoadOutcome SandboxApp::CreateProjectOutcome(const std::string &folder, const std::string &name) {
	namespace fs = std::filesystem;
	LoadOutcome out;
	if (name.empty() || name.find_first_of("/\\:") != std::string::npos) {
		out.error = "sandbox.invalid.project.name";
		return out;
	}
	const fs::path root = fs::path(folder) / name;
	std::error_code ec;
	if (fs::exists(root / (name + ".project"), ec))
		return ResolveAndLoad((root / (name + ".project")).string()); // déjà présent : on l'ouvre
	// Scène de départ : un sol, une vue, un script de scène (classe Scene) à compléter.
	Document scene;
	(void)scene.Root().AddRectangle({-5.f, 0.f, -5.f}, {10.f, 0.f, 0.f}, {0.f, 0.f, 10.f});
	scene.Views().push_back({"Départ", {0.f, 1.65f, 6.f}, {0.f, 1.4f, 0.f}, 35.f, false, 10.f});
	scene.Game().scriptFile = "../scripts/main.script";
	scene.Game().script = String("# Script de la scène « " + name + " ».\n\n"
								 "class Main extends Scene {\n"
								 "    export let vitesse = 4.0   # marche du joueur, réglable dans l'inspecteur\n\n"
								 "    fn OnStart() {\n"
								 "        this.set_player_speed(this.vitesse)\n"
								 "        this.say(\"Bienvenue dans " + name + " !\")\n"
								 "    }\n\n"
								 "    fn OnUpdate(dt) {}\n"
								 "}\n");
	const std::string scenePath = (root / "scenes" / "main.scene").string();
	if (auto error = scene.Save(String(scenePath))) {
		out.error = std::string(*error);
		return out;
	}
	sandbox::Project project = sandbox::Project::Create(root / (name + ".project"), String(name));
	project.activeScene = "main";
	project.scenes.push_back("scenes/main.scene");
	project.scripts.push_back({"main", "Script de la scène principale", "scripts/main.script"});
	if (auto error = project.Save()) {
		out.error = std::string(*error);
		return out;
	}
	out.doc = std::move(scene);
	out.path = scenePath;
	out.project = std::move(project);
	return out;
}

void SandboxApp::Load(const std::string &request) {
	if (m_loading.exchange(true))
		return; // un chargement est déjà en cours
	m_loadingLabel = std::string(ui::Tr("sandbox.opening.project"));
	jobs::ThreadPool::Global().Submit([this, request] {
		LoadOutcome outcome = ResolveAndLoad(request);
		std::lock_guard lock(m_loadMutex);
		m_loadResult = std::move(outcome);
		m_loading = false;
	});
}

void SandboxApp::OnShutdown() {
	// La tâche de chargement capture `this` et verrouille m_loadMutex : fermer avant sa fin
	// détruirait le mutex sous elle (std::system_error à la sortie).
	while (m_loading.load())
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	m_service.reset(); // coupe les clients, abandonne les requêtes en cours
	std::lock_guard lock(m_loadMutex);
	m_loadResult.reset();
}

bool SandboxApp::LoadScene(const std::string &path) {
	LoadOutcome outcome = ResolveAndLoad(path);
	if (!outcome.error.empty()) {
		Say(outcome.error, Tone::Danger, 5.f);
		return false;
	}
	ApplyOutcome(std::move(outcome));
	return true;
}

void SandboxApp::ApplyOutcome(LoadOutcome &&outcome) {
	StopRender();
	m_item2D = 0;
	m_items2D.clear();
	m_editor.Reset(std::move(outcome.doc));
	m_path = outcome.path;
	m_project = std::move(outcome.project);
	if (!m_editor.Doc().Views().empty())
		m_editor.camera.Restore(m_editor.Doc().Views().front());
	else
		m_editor.camera.ZoomExtents(m_editor.Doc().Bounds(), m_viewport.Aspect() > 0.f ? m_viewport.Aspect() : 1.6f);
	m_assetsFor = "\x01"; // ressources relistées
	m_home = false;
	AddRecent(m_project ? m_project->File().string() : outcome.path);
	if (std::vector<String> &warnings = m_editor.Doc().LoadWarnings(); !warnings.empty()) { // console + notification
		for (const String &w : warnings) {
			game::GameMessage m;
			m.text = ui::TrF("sandbox.loading.warning", w.c_str());
			m.error = true;
			Log(std::move(m));
		}
		Say(ui::TrF("sandbox.loading.warnings", warnings.size()), Tone::Warning, 5.f);
		warnings.clear();
	}
	Say(ui::TrF("sandbox.opened", std::filesystem::path(outcome.path).filename().string()), Tone::Success);
	if (m_launchPending) {
		m_launchPending = false;
		ApplyLaunchOptions();
	}
}

void SandboxApp::ApplyLaunchOptions() {
	// Groupes à sélectionner / ouvrir (le document vient d'être chargé).
	for (const Entity &e : m_editor.Doc().Entities()) {
		if (e.name == m_launch.selectGroup)
			m_editor.SelectEntity(e.id);
		if (e.name == m_launch.openGroup)
			(void)m_editor.OpenGroup(e.id);
	}
	static constexpr std::pair<std::string_view, StandardView> kViewNames[] = {{"iso", StandardView::Iso},	  {"top", StandardView::Top},
																			   {"front", StandardView::Front}, {"right", StandardView::Right},
																			   {"back", StandardView::Back},	  {"left", StandardView::Left}};
	for (const auto &[name, v] : kViewNames)
		if (m_launch.view == name)
			m_editor.camera.SetView(v, m_editor.Doc().Bounds(), 1.6f);
	if (!m_launch.tool.empty())
		if (auto k = modeling::ToolFromShortcut(m_launch.tool[0]))
			m_editor.SetTool(*k);
	if (!m_launch.import.empty()) {
		const math::FVector3 t = m_editor.camera.Target();
		if (auto r = m_editor.ImportModel(String(m_launch.import), {t.x, 0.f, t.z}); r.IsError())
			Say(r.Error(), Tone::Danger, 5.f);
	}
	if (m_launch.play)
		StartGame();
}

void SandboxApp::PollLoad() {
	std::optional<LoadOutcome> result;
	{
		std::lock_guard lock(m_loadMutex);
		result.swap(m_loadResult);
	}
	if (!result)
		return;
	++m_loadCount;
	m_loadError = result->error;
	if (!result->error.empty()) {
		Say(result->error, Tone::Danger, 5.f);
		return;
	}
	ApplyOutcome(std::move(*result));
}

game::GameSession::ModuleLoader SandboxApp::ModuleLoader() const {
	std::optional<sandbox::Project> project = m_project;
	const std::filesystem::path scene = m_path;
	return [project, scene](std::string_view name) -> Result<std::string, std::string> {
		std::optional<std::filesystem::path> file;
		if (project)
			file = project->ScriptFile(name);
		if (!file && !scene.empty()) // sans projet : à côté de la scène
			if (std::filesystem::path near = scene.parent_path() / "scripts" / (std::string(name) + ".script"); std::filesystem::exists(near))
				file = near;
		if (!file)
			return Err(ui::TrF("sandbox.module.not.found.in.project", name));
		std::ifstream in(*file, std::ios::binary);
		if (!in)
			return Err(ui::TrF("sandbox.cannot.read", file->string()));
		return Ok(std::string(std::istreambuf_iterator<char>(in), {}));
	};
}

std::filesystem::path SandboxApp::ScriptStorageDir() const {
	namespace fs = std::filesystem;
	if (!m_project && m_path.empty())
		return {}; // scène jamais enregistrée : pas de données persistantes
	std::error_code ec;
	const fs::path folder = fs::absolute(m_project ? m_project->Folder() : fs::path(m_path).parent_path(), ec).lexically_normal();
	// Un dossier par projet : son nom, puis une empreinte de son chemin (deux projets homonymes).
	const std::string key = folder.generic_string();
	const fs::path target = fs::path(sdl3::filesystem::AppDataDir("sandbox").c_str()) / "storage" /
							std::format("{}-{:016x}", folder.filename().string(), core::HashBytes(key.data(), key.size()));
	// Ancien emplacement (`data/` dans le projet) : copié une fois, l'original est gardé.
	if (const fs::path legacy = folder / "data"; !fs::exists(target, ec) && fs::is_directory(legacy, ec)) {
		fs::create_directories(target.parent_path(), ec);
		fs::copy(legacy, target, fs::copy_options::recursive, ec);
	}
	return target;
}

sdl3::dialog::Callback SandboxApp::Answer(int kind) {
	return [this, kind](const sdl3::DialogResult &r, int) { // possiblement sur un autre fil
		std::lock_guard lock(m_dialogMutex);
		if (r.Ok())
			m_dialogResult = {kind, std::string(r.First())};
		else if (kind == 1)
			m_dialogResult = {kind, std::string()}; // annulé : ce qui attendait l'enregistrement aussi
	};
}

void SandboxApp::OpenDocument() {
	sdl3::dialog::ShowOpenFile(Answer(0), Window(), {{String(ui::Tr("sandbox.projects.and.scenes")), "project;scene;sandbox"}, {String(ui::Tr("sandbox.all.files")), "*"}}, String(sdl3::filesystem::LocateResource("apps/sandbox/projects").string()));
}

void SandboxApp::OpenPath(const std::string &path) {
	AskUnsaved([this, path] { Load(path); });
}

Option<String> SandboxApp::WriteDocument() {
	if (auto error = m_editor.Doc().Save(String(m_path), SplitOptions()))
		return error;
	if (m_project) { // scène recensée par l'index du projet
		const size_t before = m_project->scenes.size();
		sandbox::Project::AddUnique(m_project->scenes, m_project->Relative(m_path));
		if (m_project->scenes.size() != before)
			(void)m_project->Save();
	}
	m_editor.MarkSaved();
	Say(ui::TrF("sandbox.saved", std::filesystem::path(m_path).filename().string()), Tone::Success);
	return NONE;
}

Option<String> SandboxApp::ExportTo(const std::string &path) {
	Document &doc = m_editor.Doc();
	doc.RefreshModifiers();
	doc.SyncMaterials();
	if (Lower(std::filesystem::path(path).extension().string()) == ".gltf") {
		if (auto error = ExportGltf(doc, path, MaterialFolder(m_path)))
			return error;
	} else { // géométrie libre et groupes visibles réunis dans un seul modèle triangulé
		modeling::Model all = doc.Root();
		for (const Entity &e : doc.Entities())
			if (doc.IsVisible(e))
				(void)all.Append(e.model, e.transform);
		if (auto error = modeling::ExportModel(String(path), all))
			return error;
	}
	Say(ui::TrF("sandbox.exported", std::filesystem::path(path).filename().string()), Tone::Success);
	return NONE;
}

void SandboxApp::SaveDocument(bool saveAs) {
	if (!saveAs && !m_path.empty()) {
		if (auto error = WriteDocument())
			Say(*error, Tone::Danger, 5.f);
		return;
	}
	const std::string name = m_path.empty() ? std::string(sdl3::filesystem::AppDataDir("sandbox").c_str()) + "scene.scene" : m_path;
	sdl3::dialog::ShowSaveFile(Answer(1), Window(), {{String(ui::Tr("sandbox.assets.scenes")), "scene;sandbox"}}, String(name));
}

void SandboxApp::ExportModelDialog() {
	const std::filesystem::path name = m_path.empty() ? std::filesystem::path("model") : std::filesystem::path(m_path).stem();
	sdl3::dialog::ShowSaveFile(Answer(2), Window(), {{"glTF 2.0", "gltf"}, {"Wavefront OBJ", "obj"}, {"STL", "stl"}, {"PLY", "ply"}}, String((std::filesystem::path(sdl3::filesystem::AppDataDir("sandbox").c_str()) / name).string() + ".gltf"));
}

void SandboxApp::PollDialogs() {
	std::optional<std::pair<int, std::string>> result;
	{
		std::lock_guard lock(m_dialogMutex);
		result.swap(m_dialogResult);
	}
	if (!result)
		return;
	auto &[kind, path] = *result;
	const auto then = kind == 1 ? std::exchange(m_afterSave, nullptr) : std::function<void()>{};
	switch (kind) {
	case 0: OpenPath(path); break;
	case 1: {
		if (path.empty())
			break;
		if (!path.ends_with(".scene") && !path.ends_with(".sandbox"))
			path += ".scene";
		const std::string previous = std::exchange(m_path, path);
		if (const auto error = WriteDocument()) {
			m_path = previous;
			Say(*error, Tone::Danger, 5.f);
		} else if (then) {
			then();
		}
		break;
	}
	case 3: m_newFolder = path; break; // dossier d'un nouveau projet (accueil)
	case 4:
		if (std::filesystem::path(path).extension().empty())
			path += ".png";
		if (const auto error = SavePicture(m_picture, path))
			Say(*error, Tone::Danger, 5.f);
		else
			Say(ui::TrF("sandbox.saved", std::filesystem::path(path).filename().string()), Tone::Success);
		break;
	case 5: {
		std::error_code ec;
		const std::filesystem::path near = m_path.empty() ? std::filesystem::path() : std::filesystem::relative(path, std::filesystem::path(m_path).parent_path(), ec);
		EditMaterial("sandbox.image", false, [&](modeling::Material &m) { m.image = String(near.empty() ? path : near.generic_string()); });
		break;
	}
	default:
		if (const auto error = ExportTo(path))
			Say(*error, Tone::Danger, 5.f);
	}
}

} // namespace sandbox
