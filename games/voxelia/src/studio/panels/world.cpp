// Voxelia Studio — partie en direct : vue 3D et pinceau de blocs, entités, propriétés, mécanismes, performances.
#include <algorithm>
#include <cmath>

#include <core/log.hpp>
#include <ui/i18n.hpp>

#include "voxelia/editor/world_editor.hpp"
#include "voxelia/studio/panels.hpp"
#include "voxelia/studio/parameters.hpp"
#include "voxelia/studio/workbench.hpp"
#include "voxelia/ui/style.hpp"

namespace voxelia::studio {

namespace {

using Rect = sdl3::FRect;
using Gizmo = ui::Viewport3D::Gizmo;

/// Repères de la mécanique : lumières (cubes de leur couleur), câbles et poulies, ancres des joints.
void MechanismBoxes(Game &g, std::vector<voxel::BoxInstance> &out) {
	ecs::World &w = g.Ecs();
	const auto byte = [](float v) { return uint8_t(std::clamp(v, 0.f, 1.f) * 255.f); };
	w.MakeQuery<const voxel::LightEmitter, const voxel::Transform>().Each([&](const voxel::LightEmitter &l, const voxel::Transform &t) {
		out.push_back({t.position + voxel::RotateYaw(l.offset, t.yaw), {0.08f, 0.08f, 0.08f}, byte(l.color.x), byte(l.color.y), byte(l.color.z), 255});
	});
	w.MakeQuery<const voxel::Joints, const voxel::Transform>().Each([&](const voxel::Joints &joints, const voxel::Transform &ta) {
		for (const voxel::Joint &j : joints.list) {
			const ecs::Entity b = voxel::FindByUid(w, j.target);
			const auto *tb = b ? w.Get<voxel::Transform>(b) : nullptr;
			if (j.type != voxel::JointType::Pulley || !tb) {
				out.push_back({ta.position + voxel::RotateYaw(j.anchor, ta.yaw), {0.06f, 0.06f, 0.06f}, 255, 200, 80, 255});
				continue;
			}
			// Poulie au-dessus du plus haut, deux câbles verticaux.
			const float top = std::max(ta.position.y, tb->position.y) + 3.f;
			const math::FVector3 pa{ta.position.x, top, ta.position.z}, pb{tb->position.x, top, tb->position.z};
			out.push_back({(pa + pb) * 0.5f, {std::fabs(pa.x - pb.x) * 0.5f + 0.3f, 0.25f, std::fabs(pa.z - pb.z) * 0.5f + 0.3f}, 120, 120, 130, 255});
			for (const math::FVector3 &q : {ta.position, tb->position}) {
				const float h = (top - q.y) * 0.5f;
				out.push_back({{q.x, q.y + h, q.z}, {0.03f, std::max(0.01f, h), 0.03f}, 40, 40, 44, 255});
			}
		}
	});
}

// ── Vue 3D ──

class ViewportPanel final : public FormPanel {
public:
	explicit ViewportPanel(Workbench &b) : FormPanel(b, {"viewport", "studio.panel.viewport", MI::VIEW_IN_AR, true}) {}

	void Present(const Rect &area, float dt) override {
		m_dt = dt;
		FormPanel::Present(area, dt);
	}
	void GameReleased() override {
		m_undo.clear();
		m_redo.clear();
		m_known = nullptr;
		bench.selected = bench.follow = {};
		bench.viewport.ClearSelection();
	}
	// L'historique est celui du pinceau.
	bool HasDocument() const override { return bench.brush.on && bench.Playing(); }
	bool CanUndo() const override { return HasDocument() && !m_undo.empty(); }
	bool CanRedo() const override { return HasDocument() && !m_redo.empty(); }
	void Undo() override { Replay(m_undo, m_redo, "studio.edit.undone"); }
	void Redo() override { Replay(m_redo, m_undo, "studio.edit.redone"); }
	void Save() override {
		if (Game *g = bench.Playing(); g && !g->Remote()) { // un client n'écrit pas le monde du serveur
			g->Save();
			bench.SetStatus(i18n::Msg("studio.status.world_saved"));
		}
	}

protected:
	void Describe(ui::Form &f) override {
		Game *g = bench.Playing();
		if (!g || !bench.app.renderer) {
			f.Empty(Ico(MI::VIEW_IN_AR), ui::Tr("studio.right.no_world"), ui::Tr("studio.right.no_world.text"));
			return;
		}
		if (m_known != g) { // autre monde : on suit son joueur
			m_known = g;
			bench.follow = g->Player();
			bench.selected = {};
			bench.viewport.ClearSelection();
		}
		Tools(f, *g);
		if (bench.brush.on)
			BrushTools(f, *g);
		f.Canvas("view", 0, [this](ui::Context &u) {
			if (Game *game = bench.Playing())
				DrawWorld(u, u.Remaining(), *game);
		});
	}

private:
	struct Change {
		math::IVec3 at;
		voxel::BlockId before;
	};

	void Tools(ui::Form &f, Game &g) {
		const auto toggle = [&](MI icon, std::string_view tip, bool &value) {
			if (f.ToolButton(Ico(icon), ui::Tr(tip), true, value))
				value = !value;
		};
		const bool paused = g.Paused();
		f.BeginBar();
		if (f.ToolButton(Ico(paused ? MI::PLAY_ARROW : MI::PAUSE), ui::Tr(paused ? "studio.viewport.resume" : "studio.viewport.pause"), true, paused))
			g.SetPaused(!paused);
		if (f.ToolButton(Ico(MI::SKIP_NEXT), ui::Tr("studio.viewport.step"), paused))
			g.Step();
		f.Separator();
		const bool move = bench.viewport.GetGizmo() == Gizmo::Translate;
		if (f.ToolButton(Ico(MI::OPEN_WITH), ui::Tr("studio.viewport.gizmo_move"), true, move))
			bench.viewport.SetGizmo(Gizmo::Translate);
		if (f.ToolButton(Ico(MI::ROTATE_RIGHT), ui::Tr("studio.viewport.gizmo_rotate"), true, !move))
			bench.viewport.SetGizmo(Gizmo::Rotate);
		f.Separator();
		const bool hasSelection = bench.selected && g.Ecs().IsAlive(bench.selected), following = bench.follow && g.Ecs().IsAlive(bench.follow);
		if (f.ToolButton(Ico(MI::CENTER_FOCUS_STRONG), ui::Tr("studio.viewport.frame_selection"), hasSelection))
			Frame();
		if (f.ToolButton(Ico(MI::MY_LOCATION), ui::Tr(following ? "studio.viewport.unfollow" : "studio.viewport.follow"), true, following)) {
			bench.follow = following ? ecs::Entity{} : hasSelection ? bench.selected : g.Player();
			if (bench.follow)
				bench.FrameEntity(bench.follow, false);
		}
		f.Separator();
		toggle(MI::CROP_FREE, "studio.viewport.debug.boxes", m_debug.boxes);
		toggle(MI::ARROW_FORWARD, "studio.viewport.debug.velocity", m_debug.velocity);
		toggle(MI::GRID_ON, "studio.viewport.debug.chunks", m_debug.chunks);
		toggle(MI::LIGHTBULB, "studio.viewport.debug.lights", m_debug.lights);
		toggle(MI::BUILD, "studio.viewport.debug.joints", m_debug.joints);
		f.Separator();
		if (f.ToolButton(Ico(MI::BRUSH), ui::Tr(bench.brush.on ? "studio.edit.exit" : "studio.edit.enter"), true, bench.brush.on)) {
			bench.brush.on = !bench.brush.on;
			if (bench.brush.on) { // pas de gizmo d'entité pendant l'édition des blocs
				bench.selected = {};
				bench.viewport.ClearSelection();
			}
		}
		f.Fill();
		std::string state = i18n::Fmt(paused ? "studio.viewport.tick_paused" : "studio.viewport.tick", g.Tick());
		if (following)
			if (const auto *k = g.Ecs().Get<voxel::Kind>(bench.follow))
				state += " · " + i18n::Fmt("studio.viewport.following", k->id);
		f.Label(state, paused ? f.Host().GetTheme().warning : f.Host().GetTheme().textDim, 12);
		f.EndBar();
	}

	void BrushTools(ui::Form &f, Game &g) {
		Workbench::Brush &b = bench.brush;
		f.PushId("brush");
		f.BeginBar();
		static constexpr std::pair<MI, std::string_view> kTools[] = {{MI::BRUSH, "studio.edit.tool.place"}, {MI::DELETE, "studio.edit.tool.break"}, {MI::SWAP_HORIZ, "studio.edit.tool.replace"}};
		for (int i = 0; i < 3; ++i)
			if (f.ToolButton(Ico(kTools[i].first), ui::Tr(kTools[i].second), true, b.tool == i))
				b.tool = i;
		f.Separator();
		if (f.ToolButton(Ico(MI::REMOVE), ui::Tr("studio.edit.radius_less"), b.radius > 0))
			--b.radius;
		f.Label(i18n::Fmt("studio.edit.radius", b.radius), sdl3::Color{0, 0, 0, 0}, 12);
		if (f.ToolButton(Ico(MI::ADD), ui::Tr("studio.edit.radius_more"), b.radius < 4))
			++b.radius;
		f.Separator();
		if (f.ToolButton(Ico(MI::COLORIZE), ui::Tr("studio.edit.pick"), true, b.pick))
			b.pick = !b.pick;
		if (f.Button(i18n::Fmt("studio.edit.block", b.name.empty() ? std::string(ui::Tr("studio.edit.no_block")) : b.name) + "##block"))
			bench.showPanel("blocks");
		f.Separator();
		if (f.ToolButton(Ico(MI::UNDO), ui::Tr("studio.edit.undo"), CanUndo()))
			Undo();
		if (f.ToolButton(Ico(MI::REDO), ui::Tr("studio.edit.redo"), CanRedo()))
			Redo();
		if (f.ToolButton(Ico(MI::SAVE), ui::Tr("world.save.world"), !g.Remote()))
			Save();
		f.EndBar();
		f.PopId();
	}

	void Frame() {
		bench.follow = {};
		bench.FrameEntity(bench.selected);
	}

	// ── Pinceau : partie locale en direct, serveur par /setblock ──
	void Put(Game &g, const math::IVec3 &p, voxel::BlockId id) {
		if (g.Remote())
			g.ExecuteConsole(std::format("/setblock {} {} {} {}", p.x, p.y, p.z, id == voxel::kAir ? std::string("air") : bench.app.content.blocks.Get(id).name));
		else
			g.World().SetBlock(p.x, p.y, p.z, id);
	}
	void Replay(std::vector<Change> &from, std::vector<Change> &to, std::string_view message) {
		Game *g = bench.Playing();
		if (!g || from.empty())
			return;
		const Change change = from.back();
		from.pop_back();
		to.push_back({change.at, g->World().GetBlock(change.at.x, change.at.y, change.at.z)});
		Put(*g, change.at, change.before);
		bench.SetStatus(i18n::Msg(message));
	}
	void Paint(Game &g, const Rect &view, float mx, float my, bool left, bool shift) {
		Workbench::Brush &b = bench.brush;
		const auto hit = g.World().Raycast(bench.viewport.Camera().position, bench.viewport.RayDirection(mx, my, view), 320.f);
		if (!hit)
			return;
		if (b.pick || shift) {
			bench.SetBrushBlock(bench.app.content.blocks.Get(hit->id).name);
			return;
		}
		const bool remove = !left || b.tool == 1, replace = b.tool == 2;
		if (!remove && b.block == voxel::kAir) {
			bench.SetStatus(i18n::Msg("studio.edit.choose_block", i18n::Msg("ui.blocks")));
			return;
		}
		const math::IVec3 base = remove || replace ? hit->block : math::IVec3{hit->block.x + hit->normal.x, hit->block.y + hit->normal.y, hit->block.z + hit->normal.z};
		const voxel::BlockId put = remove ? voxel::kAir : b.block;
		size_t count = 0;
		for (int dy = -b.radius; dy <= b.radius; ++dy)
			for (int dz = -b.radius; dz <= b.radius; ++dz)
				for (int dx = -b.radius; dx <= b.radius; ++dx) {
					if (dx * dx + dy * dy + dz * dz > b.radius * b.radius + (b.radius > 0 ? 1 : 0)) // sphère : pas de coins
						continue;
					const math::IVec3 p{base.x + dx, base.y + dy, base.z + dz};
					const voxel::BlockId before = g.World().GetBlock(p.x, p.y, p.z);
					if (before == put)
						continue;
					if (m_undo.size() >= parameters::history::kWorldEdits)
						m_undo.erase(m_undo.begin());
					m_undo.push_back({p, before});
					Put(g, p, put);
					++count;
				}
		m_redo.clear();
		std::string message = remove ? i18n::Msg("studio.edit.broken", count) : replace ? i18n::Msg("studio.edit.replaced", count, b.name) : i18n::Msg("studio.edit.placed", count, b.name);
		core::log::Info("studio : {}", i18n::Localize(message));
		bench.SetStatus(std::move(message));
	}

	/// Vol au clavier (ZQSD / WASD, Q et E : descendre et monter, Maj : rapide).
	void Fly(ui::Context &u) {
		if (u.Ctrl() || !bench.window.HasInputFocus())
			return;
		const auto key = [](SDL_Scancode k) { return float(int(sdl3::keyboard::IsPressed(k))); };
		const voxel::Camera &cam = bench.viewport.Camera();
		math::FVector3 move = cam.Forward() * (key(SDL_SCANCODE_W) - key(SDL_SCANCODE_S)) + math::FVector3{std::cos(cam.yaw), 0, std::sin(cam.yaw)} * (key(SDL_SCANCODE_D) - key(SDL_SCANCODE_A));
		move.y += key(SDL_SCANCODE_E) - key(SDL_SCANCODE_Q);
		if (move.LengthSq() <= 0)
			return;
		const float speed = std::max(4.f, bench.viewport.Distance() * 1.2f) * (u.Shift() ? 3.f : 1.f);
		bench.follow = {};
		bench.viewport.SetTarget(bench.viewport.Target() + move.Normalized() * (speed * m_dt));
	}

	void DrawWorld(ui::Context &u, const Rect &r, Game &g) {
		sdl3::Canvas &c = u.Canvas();
		const ui::Theme &th = u.Style();
		ui::Viewport3D &view = bench.viewport;
		ecs::World &w = g.Ecs();
		if (r.w < 8 || r.h < 8)
			return;
		const bool hasSelection = bench.selected && w.IsAlive(bench.selected);
		if (u.MouseIn(r) && !u.WantsKeyboard()) {
			if (u.KeycodePressed(SDLK_F) && hasSelection)
				Frame();
			if (u.KeycodePressed(SDLK_G))
				view.SetGizmo(view.GetGizmo() == Gizmo::Translate ? Gizmo::Rotate : Gizmo::Translate);
			Fly(u);
		}
		if (bench.follow && w.IsAlive(bench.follow))
			if (const auto *t = w.Get<voxel::Transform>(bench.follow)) {
				const auto *k = w.Get<voxel::Kind>(bench.follow);
				const EntityCamera cam = k ? g.GetContent().EntityCameraOf(k->id) : EntityCamera{};
				view.SetTarget(t->position + cam.offset + math::FVector3{0.f, cam.height * 0.5f, 0.f});
			}
		// Gizmo sur l'entité choisie, sinon sur celle qui est suivie.
		const ecs::Entity held = hasSelection ? bench.selected : bench.follow && w.IsAlive(bench.follow) ? bench.follow : ecs::Entity{};
		std::optional<voxel::BoxInstance> outline;
		if (const auto *t = held ? w.Get<voxel::Transform>(held) : nullptr) {
			if (!view.Dragging()) {
				view.SetSelection(t->position);
				view.SetSelectionYaw(t->yaw);
			}
			if (const auto *b = w.Get<voxel::Body>(held))
				outline = voxel::BoxInstance{t->position, b->halfExtents, 255, 210, 90, 255};
		} else if (view.HasSelection()) {
			view.ClearSelection();
		}
		view.Resize(bench.app.Device(), bench.renderer, int(r.w * c.Scale()), int(r.h * c.Scale()), bench.app.renderer->DepthFormat());
		voxel::SceneParams params;
		params.daylight = 1.f; // vue d'édition : plein jour
		params.minLight = 0.12f;
		g.CollectLights(view.Camera().position, params.lights);
		const voxel::SceneContent content = g.BuildSceneContent(view.Camera().position, params.daylight, params.minLight, true);
		std::vector<voxel::BoxInstance> boxes(g.SceneBoxes().begin(), g.SceneBoxes().end());
		MechanismBoxes(g, boxes);
		view.Render(bench.app.Device(), *bench.app.renderer, params, boxes, outline ? &*outline : nullptr, content);
		c.FillRect(r, style::kBackdrop);
		view.Draw(u, r);
		std::vector<DebugLine> lines;
		CollectDebugLines(g, m_debug, view.Camera().position, bench.selected, lines);
		DrawDebugLines(c, Projector::From(view.Camera(), r), lines);

		if (bench.brush.on)
			BrushInput(u, r, g);
		else if (view.PickRequested()) {
			bench.selected = PickEntity(g, view.RayOrigin(), view.RayDirection(u.MouseX(), u.MouseY(), r));
			view.ClearPickRequest();
			if (!bench.selected)
				view.ClearSelection();
		}
		if (!bench.brush.on && view.Dragging() && held)
			if (auto *t = w.Get<voxel::Transform>(held)) {
				t->position = view.Selection();
				t->yaw = view.SelectionYaw();
			}
		const std::string_view hint = ui::Tr(bench.brush.on ? "studio.edit.hint" : !view.HasSelection() ? "studio.viewport.hint.select" : view.GetGizmo() == Gizmo::Translate ? "studio.viewport.hint.move" : "studio.viewport.hint.rotate");
		const std::string text = c.Ellipsize(hint, r.w - 32, 12);
		const Rect pill{r.x + 8, r.Bottom() - 30, c.MeasureText(text, 12) + 16, 22};
		c.FillRoundRect(pill, 6, sdl3::WithAlpha(style::kBackdrop, 190));
		c.Text(pill.x + 8, pill.y + 4, text, th.textDim, 12);
	}
	/// Un clic pose ou casse ; glisser fait tourner la vue.
	void BrushInput(ui::Context &u, const Rect &r, Game &g) {
		bench.viewport.ClearPickRequest();
		const bool left = u.MousePressed(sdl3::MouseButton::Left), right = u.MousePressed(sdl3::MouseButton::Right);
		if (u.MouseIn(r) && (left || right))
			m_press = Press{u.MouseX(), u.MouseY(), left};
		if (!m_press || u.MouseDown(sdl3::MouseButton::Left) || u.MouseDown(sdl3::MouseButton::Right))
			return;
		if (u.MouseIn(r) && std::max(std::abs(u.MouseX() - m_press->x), std::abs(u.MouseY() - m_press->y)) < 4.f)
			Paint(g, r, u.MouseX(), u.MouseY(), m_press->left, u.Shift());
		m_press.reset();
	}

	struct Press {
		float x = 0, y = 0;
		bool left = true;
	};
	float m_dt = 0;
	const Game *m_known = nullptr;
	DebugView m_debug;
	std::vector<Change> m_undo, m_redo;
	std::optional<Press> m_press;
};

// ── Entités vivantes ──

class OutlinerPanel final : public Panel {
public:
	explicit OutlinerPanel(Workbench &b) : Panel(b, {"outliner", "studio.outliner", MI::LIST, true}) {}
	void Present(const Rect &area, float dt) override {
		Game *g = bench.World();
		if (!g)
			return;
		math::FVector3 from{};
		if (bench.viewport.Ready())
			from = bench.viewport.Camera().position;
		else if (const auto *t = g->Ecs().Get<voxel::Transform>(g->Player()))
			from = t->position;
		if (const auto event = PresentOutliner(Host(), area, m_state, *g, bench.selected, from, sdl3::GetTicksMS(), dt)) {
			bench.selected = event->entity;
			if (event->focus) {
				bench.follow = {};
				bench.FrameEntity(event->entity);
				bench.showPanel("viewport");
			}
		}
	}

private:
	OutlinerState m_state;
};

class PropertiesPanel final : public Panel {
public:
	explicit PropertiesPanel(Workbench &b) : Panel(b, {"properties", "studio.properties", MI::TUNE, true}) {}
	void Present(const Rect &area, float dt) override {
		Game *g = bench.World();
		if (!g)
			return;
		const bool following = bench.follow && bench.follow == bench.selected;
		const PropertiesActions act = PresentProperties(Host(), area, m_state, *g, bench.selected, following, bench.app.audio.SoundIds(), dt);
		if (act.toggleFollow)
			bench.follow = following ? ecs::Entity{} : bench.selected;
		if (act.focus) {
			bench.follow = {};
			bench.FrameEntity(bench.selected);
		}
		if (act.despawned) {
			bench.selected = {};
			bench.SetStatus(i18n::Msg("studio.status.entity_removed"));
		}
	}

private:
	PropertiesState m_state;
};

class MechanismsPanel final : public FormPanel {
public:
	explicit MechanismsPanel(Workbench &b) : FormPanel(b, {"nodal", "ui.mechanics", MI::ACCOUNT_TREE, true}) {}
	void GameReleased() override { m_state = {}; }

protected:
	void Describe(ui::Form &f) override {
		Game *g = bench.World();
		if (!g)
			return;
		if (const auto event = Mechanisms(f, m_state, *g, bench.selected)) {
			bench.selected = event->select;
			if (event->focus) {
				bench.follow = event->select;
				bench.FrameEntity(event->select, false);
			}
		}
	}

private:
	MechanismState m_state;
};

class PerformancePanel final : public Panel {
public:
	explicit PerformancePanel(Workbench &b) : Panel(b, {"perf", "ui.performance", MI::SPEED}) {}
	void Present(const Rect &area, float dt) override { PresentPerformance(Host(), area, m_state, bench.app, bench.World(), dt); }

private:
	PerfState m_state;
};

} // namespace

void AddWorldPanels(Workbench &bench, PanelList &out) {
	out.push_back(std::make_unique<ViewportPanel>(bench));
	out.push_back(std::make_unique<OutlinerPanel>(bench));
	out.push_back(std::make_unique<PropertiesPanel>(bench));
	out.push_back(std::make_unique<MechanismsPanel>(bench));
	out.push_back(std::make_unique<PerformancePanel>(bench));
}

} // namespace voxelia::studio
