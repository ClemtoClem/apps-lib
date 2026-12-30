// Voxelia Studio — coquille : fenêtre, menus, espaces de travail, dock, palette, dialogues (shell.hpp).
#include "voxelia/studio/parameters.hpp"
#include "voxelia/studio/shell.hpp"

#include <algorithm>
#include <cmath>
#include <ranges>

#include <core/log.hpp>
#include <core/string.hpp>
#include <ui/i18n.hpp>

#include "voxelia/studio/avatar_workshop.hpp"
#include "voxelia/studio/model_workshop.hpp"
#include "voxelia/studio/script_panel.hpp"
#include "voxelia/studio/worldgen_workshop.hpp"
#include "voxelia/ui/style.hpp"

namespace voxelia::studio {

namespace {

using Rect = sdl3::FRect;
using parameters::layout::kTitleHeight, parameters::layout::kToolbarHeight, parameters::layout::kStatusHeight, parameters::layout::kActivityWidth, parameters::layout::kTabsHeight, parameters::layout::kMinRegion;
constexpr std::string_view kRegions[] = {"region.left", "region.center", "region.right", "region.bottom"};

std::string Lower(std::string_view text) { return std::string(String(std::string(text)).ToLower()); }

/// Note d'un texte pour une recherche approchée (lettres dans l'ordre) ; négative : ne convient pas.
int Score(std::string_view text, std::string_view query) {
	if (query.empty())
		return 0;
	if (const size_t at = text.find(query); at != std::string_view::npos)
		return 1000 - int(std::min<size_t>(at, 400)) - int(std::min<size_t>(text.size(), 200));
	size_t found = 0;
	int gaps = 0;
	for (size_t i = 0, last = 0; i < text.size() && found < query.size(); ++i)
		if (text[i] == query[found]) {
			gaps += found ? int(i - last - 1) : 0;
			last = i;
			++found;
		}
	return found == query.size() ? std::max(1, 300 - gaps * 4) : -1;
}

} // namespace

Shell::Shell(Workbench &b, fs::path layoutFile)
	: m_bench(b), m_layoutFile(std::move(layoutFile)), m_ui(style::MakeToolUi(b.context, b.window.GetId())), m_overlay(style::MakeToolUi(b.context, b.window.GetId())), m_chrome(b.window.Get()) {
	m_overlay->SetClaimsKeyboard(true);
	b.showPanel = [this](std::string_view id) { ShowPanel(id); };
	b.revealPanel = [this](std::string_view id) {
		if (const Side side = m_dock.Find(id); side != Side::Count && m_dock.Active(side) != id)
			m_later.push_back([this, side, name = std::string(id)] { m_dock.Activate(side, name), ++m_revision; });
	};
	b.showWorkspace = [this](std::string_view id) { (void)ShowWorkspace(id); };
	b.panelVisible = [this](std::string_view id) {
		const Side side = m_dock.Find(id);
		return side != Side::Count && m_dock.Visible(side) && m_dock.Active(side) == id && (!m_maximized || *m_maximized == side);
	};
	b.openFile = [this](const fs::path &file, int line, int column) { OpenFile(file, line, column); };
	b.newPlugin = [this] {
		m_plugin.id = std::string(ui::Tr("studio.newmod.default_id"));
		m_plugin.name = std::string(ui::Tr("studio.newmod.default_name"));
		m_plugin.error.clear();
		Open(Dialog::NewPlugin);
	};
	b.build = [this](bool test) { Build(test); };
	b.confirm = [this](std::string title, std::string text, std::string action, std::function<void()> run) {
		m_confirm = {std::move(title), std::move(text), std::move(action), std::move(run)};
		Open(Dialog::Confirm);
	};
	m_panels = CreatePanels(b);
	for (const auto &panel : m_panels) {
		m_catalog.push_back({.id = panel->About().id, .title = panel->About().title, .icon = Ico(panel->About().icon)});
		if (auto *script = dynamic_cast<ScriptPanel *>(panel.get()))
			m_script = script;
	}
	m_workspaces = DefaultWorkspaces();
	std::string active = "world";
	(void)LoadWorkspaces(m_layoutFile, m_workspaces, active);
	for (size_t i = 0; i < m_workspaces.size(); ++i)
		if (m_workspaces[i].id == active)
			m_workspace = i;
	m_dock.Apply(m_workspaces[m_workspace].layout, m_catalog);
	AddCommands();
	b.SetStatus(i18n::Msg("studio.status.ready"));
}

Shell::~Shell() {
	SaveLayout();
	ReleaseGame(); // plus aucune lecture en arrière-plan
}

Panel *Shell::Find(std::string_view id) const {
	const auto it = std::ranges::find_if(m_panels, [&](const auto &p) { return p->About().id == id; });
	return it == m_panels.end() ? nullptr : it->get();
}

/// Le dernier panneau de travail touché, s'il a un document.
Panel *Shell::Document() const {
	Panel *panel = Find(m_document);
	return panel && panel->HasDocument() ? panel : nullptr;
}

// ── Commandes ──

void Shell::Add(std::string id, std::string title, MI icon, std::string shortcut, std::function<void()> run, std::function<bool()> enabled, std::function<bool()> checked) {
	Action a;
	a.id = std::move(id);
	a.title = std::move(title);
	a.icon = Ico(icon);
	a.shortcut = std::move(shortcut);
	a.run = std::move(run);
	a.enabled = std::move(enabled);
	a.checked = std::move(checked);
	for (size_t p = 0; p < a.shortcut.size();) { // « Ctrl+Shift+P »
		const size_t e = std::min(a.shortcut.find('+', p), a.shortcut.size());
		const std::string part = a.shortcut.substr(p, e - p);
		if (part == "Ctrl")
			a.ctrl = true;
		else if (part == "Shift")
			a.shift = true;
		else
			a.key = SDL_GetKeyFromName(part.c_str());
		p = e + 1;
	}
	m_actions.push_back(std::move(a));
}

void Shell::AddCommands() {
	const auto document = [this] { return Document(); };
	const auto playing = [this] { return m_bench.Playing() != nullptr; };
	Add("file.save", "ui.action.save", MI::SAVE, "Ctrl+S", [document] { if (Panel *p = document()) p->Save(); }, [document] { return document() && document()->Dirty(); });
	Add("file.save_all", "studio.command.save_all", MI::SAVE_AS, "Ctrl+Shift+S", [this] {
		for (const auto &panel : m_panels)
			panel->SaveAll();
	});
	Add("file.open", "studio.command.quick_open", MI::SEARCH, "Ctrl+P", [this] { Open(Dialog::Files); });
	Add("file.new_plugin", "studio.newmod.title", MI::EXTENSION, "", [this] { m_bench.newPlugin(); });
	Add("file.close", "studio.command.close", MI::CLOSE, "", [this] { RequestClose(); });
	Add("edit.undo", "studio.edit.undo", MI::UNDO, "Ctrl+Z", [document] { if (Panel *p = document()) p->Undo(); }, [document] { return document() && document()->CanUndo(); });
	Add("edit.redo", "studio.edit.redo", MI::REDO, "Ctrl+Y", [document] { if (Panel *p = document()) p->Redo(); }, [document] { return document() && document()->CanRedo(); });
	Add("view.palette", "studio.command.palette", MI::TERMINAL, "Ctrl+Shift+P", [this] { Open(Dialog::Commands); });
	const auto region = [this](std::string id, std::string title, MI icon, std::string shortcut, Side side) {
		Add(std::move(id), std::move(title), icon, std::move(shortcut), [this, side] {
			m_maximized.reset();
			m_dock.Show(side, !m_dock.Visible(side));
		}, {}, [this, side] { return m_dock.Visible(side); });
	};
	region("view.left", "studio.command.region_left", MI::VERTICAL_SPLIT, "Ctrl+B", Side::Left);
	region("view.bottom", "studio.command.region_bottom", MI::HORIZONTAL_SPLIT, "Ctrl+J", Side::Bottom);
	region("view.right", "studio.command.region_right", MI::VIEW_SIDEBAR, "Ctrl+Shift+B", Side::Right);
	Add("view.maximize", "studio.command.maximize", MI::FULLSCREEN, "F11", [this] {
		m_maximized = m_maximized ? std::nullopt : std::optional(m_dock.Find(m_document) == Side::Count ? Side::Center : m_dock.Find(m_document));
	}, {}, [this] { return m_maximized.has_value(); });
	Add("view.reset", "studio.command.reset_layout", MI::RESTART_ALT, "", [this] {
		m_maximized.reset();
		m_workspaces[m_workspace].layout = m_workspaces[m_workspace].defaults;
		m_dock.Apply(m_workspaces[m_workspace].layout, m_catalog);
	});
	const auto idle = [this] { return !m_bench.app.builder.Running(); };
	Add("run.build", "studio.command.build", MI::BUILD, "F5", [this] { Build(false); }, idle);
	Add("run.test", "studio.command.test", MI::SCIENCE, "Shift+F5", [this] { Build(true); }, idle);
	Add("run.check", "studio.command.check", MI::FACT_CHECK, "F7", [this] { m_script->Check(); }, [this] { return m_script->HasDocument(); });
	Add("run.reload", "studio.toolbar.reload_plugins", MI::REPLAY, "", [this] { m_bench.Playing()->RequestReloadPlugins(); }, [this] { return m_bench.Playing() && m_bench.Playing()->PluginsHost(); });
	Add("run.pause", "studio.command.pause", MI::PAUSE, "F8", [this] { m_bench.Playing()->SetPaused(!m_bench.Playing()->Paused()); }, playing, [this] { return m_bench.Playing() && m_bench.Playing()->Paused(); });
	Add("run.step", "studio.viewport.step", MI::SKIP_NEXT, "F9", [this] { m_bench.Playing()->Step(); }, [this] { return m_bench.Playing() && m_bench.Playing()->Paused(); });
	Add("run.game", "studio.command.game", MI::SPORTS_ESPORTS, "F10", [this] { m_bench.app.FocusGame(); });
	for (size_t i = 0; i < m_workspaces.size(); ++i)
		Add("workspace." + m_workspaces[i].id, m_workspaces[i].title, MI::DASHBOARD, std::format("Ctrl+{}", i + 1), [this, i] { SwitchWorkspace(i); }, {}, [this, i] { return i == m_workspace; });
	for (const auto &panel : m_panels)
		Add("panel." + panel->About().id, panel->About().title, panel->About().icon, "", [this, id = panel->About().id] { ShowPanel(id); }, {}, [this, id = panel->About().id] { return m_dock.Find(id) != Side::Count; });
}

const Shell::Action *Shell::FindAction(std::string_view id) const {
	const auto it = std::ranges::find(m_actions, id, &Action::id);
	return it == m_actions.end() ? nullptr : &*it;
}
void Shell::Run(std::string_view id) {
	const Action *a = FindAction(id);
	if (!a || (a->enabled && !a->enabled()))
		return;
	a->run();
	++m_revision;
}

void Shell::Shortcuts() {
	ui::Context &u = m_bench.context;
	if (m_dialog != Dialog::None)
		return;
	for (const Action &a : m_actions) {
		if (!a.key || a.id == "run.game" || u.Ctrl() != a.ctrl || u.Shift() != a.shift || !u.KeycodePressed(a.key)) // F10 : l'application l'écoute dans toutes ses fenêtres
			continue;
		if (a.id == "edit.undo" || a.id == "edit.redo")
			if (std::ranges::any_of(m_panels, [&](const auto &p) { return m_bench.panelVisible(p->About().id) && p->Typing(); })) // annule dans le champ
				continue;
		Run(a.id);
		return;
	}
	if (u.Ctrl() && u.Shift() && u.KeycodePressed(SDLK_Z) && !u.WantsKeyboard())
		Run("edit.redo");
}

// ── Navigation ──

void Shell::ShowPanel(std::string_view id) {
	Panel *panel = Find(id);
	if (!panel)
		return;
	Side side = m_dock.Find(id);
	if (side == Side::Count) { // une vue centrale (code, définition, modèle…) s'ouvre dans l'espace fait pour elle
		const auto home = std::ranges::find_if(m_workspaces, [&](const Workspace &w) {
			return std::ranges::contains(w.defaults.regions[size_t(Side::Center)].tabs, id);
		});
		if (home != m_workspaces.end()) {
			SwitchWorkspace(size_t(home - m_workspaces.begin()));
			side = m_dock.Find(id);
		}
	}
	if (side == Side::Count) { // absent de cet espace : à sa place d'origine ailleurs, sinon au centre
		side = Side::Center;
		for (const Workspace &w : m_workspaces)
			for (size_t i = 0; i < w.defaults.regions.size(); ++i)
				if (std::ranges::contains(w.defaults.regions[i].tabs, id))
					side = Side(i);
		ui::DockState state = m_dock.Capture();
		state.regions[size_t(side)].tabs.emplace_back(id);
		m_dock.Apply(state, m_catalog);
	}
	if (m_maximized && *m_maximized != side)
		m_maximized.reset();
	m_dock.Show(side, true);
	m_dock.Activate(side, id);
	if (panel->HasDocument())
		m_document = std::string(id);
	++m_revision;
}

bool Shell::ShowWorkspace(std::string_view id) {
	for (size_t i = 0; i < m_workspaces.size(); ++i)
		if (m_workspaces[i].id == id) {
			SwitchWorkspace(i);
			return true;
		}
	return false;
}
void Shell::SwitchWorkspace(size_t index) {
	if (index != m_workspace) {
		m_workspaces[m_workspace].layout = m_dock.Capture();
		m_workspace = index;
		m_maximized.reset();
		m_dock.Apply(m_workspaces[index].layout, m_catalog);
		if (const std::string_view center = m_dock.Active(Side::Center); !center.empty())
			m_document = std::string(center);
	}
	++m_revision;
}
void Shell::Maximize(std::string_view panel) {
	if (panel.empty()) {
		m_maximized.reset();
	} else {
		ShowPanel(panel);
		m_maximized = m_dock.Find(panel);
	}
	++m_revision;
}
void Shell::SaveLayout() {
	m_workspaces[m_workspace].layout = m_dock.Capture();
	if (!SaveWorkspaces(m_layoutFile, m_workspaces, m_workspaces[m_workspace].id))
		core::log::Warn("studio : disposition non enregistrée dans {}", m_layoutFile.string());
}

void Shell::MoveTab(std::string_view id, Side to) {
	ui::DockState state = m_dock.Capture();
	for (ui::DockRegionState &region : state.regions)
		if (const auto it = std::ranges::find(region.tabs, id); it != region.tabs.end()) {
			const size_t at = size_t(it - region.tabs.begin());
			region.tabs.erase(it);
			if (region.active == id)
				region.active = region.tabs.empty() ? std::string() : region.tabs[std::min(at, region.tabs.size() - 1)];
		}
	if (to != Side::Count) {
		ui::DockRegionState &region = state.regions[size_t(to)];
		region.tabs.emplace_back(id);
		region.active = std::string(id);
		region.visible = true;
	}
	m_dock.Apply(state, m_catalog);
	++m_revision;
}
void Shell::CloseTab(std::string_view id) { MoveTab(id, Side::Count); }

void Shell::OpenFile(const fs::path &file, int line, int column, bool show) {
	m_script->Open(file, line, column, show);
	++m_revision;
}

/// Compile (et essaie) le plugin du fichier ouvert, sinon tous ceux qui ont du code.
void Shell::Build(bool test) {
	if (m_bench.app.builder.Running())
		return;
	std::vector<fs::path> folders;
	const CodeDocument *doc = m_script->Current();
	const auto &plugins = m_bench.app.content.plugins.Plugins();
	for (const voxel::PluginInfo &p : plugins)
		if (doc && doc->plugin == p.id && !p.sources.empty())
			folders = {p.directory};
	if (folders.empty())
		for (const voxel::PluginInfo &p : plugins)
			if (p.enabled && !p.sources.empty())
				folders.push_back(p.directory);
	for (const auto &panel : m_panels) // compiler ce qui est affiché
		panel->SaveAll();
	m_bench.app.BuildPlugins(folders, test);
	ShowPanel("terminal");
}

void Shell::FilesChanged(const FileChanges &changes) {
	m_bench.ForgetTextures();
	m_bench.RefreshFiles();
	for (const auto &panel : m_panels)
		panel->FilesChanged(changes);
}
void Shell::BuildFinished() { m_script->BuildFinished(); }
void Shell::ReleaseGame() {
	for (const auto &panel : m_panels)
		panel->GameReleased();
	m_bench.worker.WaitIdle();
}

void Shell::RequestClose() {
	m_unsaved.clear();
	for (const auto &panel : m_panels)
		std::ranges::move(panel->Unsaved(), std::back_inserter(m_unsaved));
	if (m_unsaved.empty())
		m_closed = true;
	else
		Open(Dialog::Unsaved);
}

// ── Construction ──

ui::WidgetBuilder Shell::Region(Side side) {
	const std::string active(m_dock.Active(side));
	ui::WidgetBuilder tabs = ui::Flow().Class("dock-tabs").Gap(2.f).Padding(math::Sides{4.f, 3.f, 4.f, 0.f}).MinHeight(kTabsHeight).Shrink(0.f).AlignItems(ui::Align::Center);
	const auto item = [](std::string_view key, std::function<void()> run, bool enabled = true) {
		ui::MenuItem m;
		m.label = std::string(ui::Tr(key));
		m.action = std::move(run);
		m.enabled = enabled;
		return m;
	};
	for (const ui::DockTab &t : m_dock.Tabs(side)) {
		ui::WidgetBuilder tab = ui::Row().Class("dock-tab").Height(kTabsHeight - 5.f).Gap(6.f).Padding(math::Sides{10.f, 0.f, 10.f, 0.f}).AlignItems(ui::Align::Center).Shrink(0.f);
		if (t.id == active)
			tab.Class("selected");
		tab.Child(ui::ImageView(t.icon).Width(16.f).Height(16.f).Shrink(0.f).PassThrough());
		tab.Child(ui::Text(std::string(ui::Tr(t.title))).FontSize(12.5f).PassThrough());
		if (const Panel *panel = Find(t.id); panel && panel->Marked())
			tab.Child(ui::Box().Class("dirty-dot").Width(7.f).Height(7.f).PassThrough());
		tab.Cursor(sdl3::SystemCursor::POINTER).Draggable(t.id).OnMouseEvent([this, side, id = t.id](const ui::PointerEvent &e) {
			if (e.kind != ui::PointerEvent::Kind::Click)
				return;
			if (e.button == sdl3::MouseButton::Middle)
				CloseTab(id);
			else if (e.button == sdl3::MouseButton::Left)
				m_later.push_back([this, side, id] {
					m_dock.Activate(side, id);
					if (const Panel *p = Find(id); p && p->HasDocument())
						m_document = id;
					++m_revision;
				});
		});
		std::vector<ui::MenuItem> menu;
		static constexpr std::pair<Side, std::string_view> kMoves[] = {{Side::Left, "studio.dock.move_left"}, {Side::Center, "studio.dock.move_center"}, {Side::Right, "studio.dock.move_right"}, {Side::Bottom, "studio.dock.move_bottom"}};
		for (const auto &[to, key] : kMoves)
			menu.push_back(item(key, [this, to, id = t.id] { MoveTab(id, to); }, to != side));
		menu.push_back({.label = {}, .shortcut = {}, .separator = true, .radioGroup = {}, .action = {}});
		menu.push_back(item("studio.command.maximize", [this, id = t.id] { m_maximized ? Maximize({}) : Maximize(id); }));
		menu.push_back(item("ui.action.close", [this, id = t.id] { CloseTab(id); }));
		tab.ContextMenu(std::move(menu));
		tabs.Child(std::move(tab));
	}
	std::vector<ui::MenuItem> more;
	for (const ui::DockTab &t : m_catalog)
		if (m_dock.Find(t.id) == Side::Count)
			more.push_back(item(t.title, [this, side, id = t.id] { MoveTab(id, side); }));
	if (!more.empty())
		tabs.Child(ui::ToolButton(Ico(MI::ADD)).Width(24.f).Height(24.f).Tooltip(ui::Tr("studio.dock.add")).DropMenu(std::move(more)));
	tabs.DropTarget([this, side](std::string id) { m_later.push_back([this, side, id] { MoveTab(id, side); }); });

	// Le panneau se dessine lui-même dans cette boîte.
	ui::WidgetBuilder body = ui::Column().Id(std::string(kRegions[size_t(side)])).Grow().MinHeight(0.f).Justify(ui::Justify::Center);
	if (const Panel *panel = Find(active); !panel)
		body.Child(ui::EmptyState(Ico(MI::DASHBOARD), ui::Tr("studio.dock.empty"), ui::Tr("studio.dock.empty.text")));
	else if (panel->About().needsWorld && !m_hasGame)
		body.Child(ui::EmptyState(Ico(panel->About().icon), ui::Tr("studio.right.no_world"), ui::Tr("studio.right.no_world.text")))
			.Child(ui::Row().Justify(ui::Justify::Center).Child(ui::Button(ui::Tr("studio.command.game")).Class("small").Class("primary").OnClick([this] { Run("run.game"); })));
	return ui::Column().Class("dock-region").Grow().MinWidth(0.f).MinHeight(0.f).Children({std::move(tabs), std::move(body)});
}

ui::WidgetBuilder Shell::Dock(float width, float height) {
	m_splits.clear();
	if (m_maximized)
		return Region(*m_maximized);
	const bool left = m_dock.Visible(Side::Left), right = m_dock.Visible(Side::Right), bottom = m_dock.Visible(Side::Bottom);
	const auto split = [this](std::string id, ui::FlexDirection direction, float ratio, ui::WidgetBuilder a, ui::WidgetBuilder b) {
		ratio = std::clamp(ratio, 0.05f, 0.95f);
		m_splits.push_back({id, ratio});
		return ui::Splitter().Id(std::move(id)).FlexDirection(direction).Value(ratio).Grow().MinHeight(0.f).MinWidth(0.f).Children({std::move(a), std::move(b)});
	};
	const float leftWidth = left ? m_dock.Size(Side::Left) : 0.f;
	ui::WidgetBuilder middle = Region(Side::Center);
	if (right)
		middle = split("split.right", ui::FlexDirection::Row, 1.f - m_dock.Size(Side::Right) / std::max(1.f, width - leftWidth), std::move(middle), Region(Side::Right));
	if (left)
		middle = split("split.left", ui::FlexDirection::Row, leftWidth / std::max(1.f, width), Region(Side::Left), std::move(middle));
	if (bottom)
		middle = split("split.bottom", ui::FlexDirection::Column, 1.f - m_dock.Size(Side::Bottom) / std::max(1.f, height), std::move(middle), Region(Side::Bottom));
	return middle;
}

/// Reprend les séparateurs déplacés à la souris.
void Shell::ReadSplitters(float width, float height) {
	for (Split &s : m_splits) {
		const ui::Widget w = m_ui->Find(s.id);
		if (!w || std::fabs(w->value - s.value) < 1e-4f)
			continue;
		s.value = w->value;
		const float leftWidth = m_dock.Visible(Side::Left) ? m_dock.Size(Side::Left) : 0.f;
		if (s.id == "split.left")
			m_dock.SetSize(Side::Left, std::clamp(width * s.value, kMinRegion, width - kMinRegion));
		else if (s.id == "split.right")
			m_dock.SetSize(Side::Right, std::clamp((width - leftWidth) * (1.f - s.value), kMinRegion, width - kMinRegion));
		else
			m_dock.SetSize(Side::Bottom, std::clamp(height * (1.f - s.value), 80.f, height - 80.f));
	}
}

std::vector<ui::Menu> Shell::Menus() {
	const auto menu = [this](std::string_view title, std::initializer_list<std::string_view> ids) {
		ui::Menu m;
		m.title = std::string(ui::Tr(title));
		for (const std::string_view id : ids) {
			ui::MenuItem item;
			if (id.empty()) {
				item.separator = true;
			} else if (const Action *a = FindAction(id)) {
				item.label = std::string(ui::Tr(a->title));
				item.shortcut = a->shortcut;
				item.checkable = bool(a->checked);
				item.checked = a->checked && a->checked();
				item.enabled = !a->enabled || a->enabled();
				item.action = [this, name = a->id] { m_later.push_back([this, name] { Run(name); }); };
			}
			m.items.push_back(std::move(item));
		}
		return m;
	};
	std::vector<ui::Menu> out = {
		menu("studio.menu.file", {"file.new_plugin", "file.open", "", "file.save", "file.save_all", "", "file.close"}),
		menu("studio.menu.edit", {"edit.undo", "edit.redo", "", "view.palette"}),
		menu("studio.menu.view", {"view.left", "view.right", "view.bottom", "view.maximize", "", "view.reset"}),
		menu("studio.menu.run", {"run.build", "run.test", "run.check", "", "run.pause", "run.step", "run.reload", "", "run.game"}),
	};
	ui::Menu panels;
	panels.title = std::string(ui::Tr("studio.menu.panels"));
	ui::MenuItem spaces;
	spaces.label = std::string(ui::Tr("studio.menu.workspaces"));
	for (const Action &a : m_actions) {
		const bool space = a.id.starts_with("workspace.");
		if (!space && !a.id.starts_with("panel."))
			continue;
		ui::MenuItem item;
		item.label = std::string(ui::Tr(a.title));
		item.shortcut = a.shortcut;
		item.checkable = true;
		item.checked = a.checked();
		item.action = [this, name = a.id] { m_later.push_back([this, name] { Run(name); }); };
		(space ? spaces.children : panels.items).push_back(std::move(item));
	}
	panels.items.insert(panels.items.begin(), std::move(spaces));
	out.push_back(std::move(panels));
	return out;
}

ui::WidgetBuilder Shell::TitleBar() {
	const auto button = [this](std::string id, MI icon, std::string_view command) {
		const Action *a = FindAction(command);
		const std::string title(ui::Tr(a->title));
		return ui::ToolButton(Ico(icon)).Id(std::move(id)).Tooltip(a->shortcut.empty() ? title : std::format("{} ({})", title, a->shortcut)).Selected(a->checked && a->checked())
			.OnClick([this, name = a->id] { m_later.push_back([this, name] { Run(name); }); });
	};
	return ui::Row().Id("titlebar").Class("titlebar").Height(kTitleHeight).Shrink(0.f).Gap(4.f).Padding(math::Sides{12.f, 0.f, 0.f, 0.f}).AlignItems(ui::Align::Center).Children({
		ui::ImageView(Ico(MI::VIEW_IN_AR)).Width(22.f).Height(22.f).Shrink(0.f).Color(style::kBrand).PassThrough(),
		ui::MenuBar().Id("title.menu").Menus(Menus()).Height(30.f).Margin(math::Sides{6.f, 0.f, 0.f, 0.f}).Shrink(0.f),
		ui::Label(std::format("Voxelia Studio — {}", ui::Tr(m_workspaces[m_workspace].title))).Class("title").FontSize(13.f).Grow().MinWidth(0.f).Ellipsis().TextAlign(ui::TextAlign::Center).PassThrough(),
		ui::Row().Id("title.tools").Gap(2.f).Shrink(0.f).AlignItems(ui::Align::Center).Margin(math::Sides{0.f, 0.f, 6.f, 0.f}).Children({
			button("title.open", MI::SEARCH, "file.open"),
			button("title.palette", MI::TERMINAL, "view.palette"),
			ui::Box().Class("bar-separator").Width(1.f).Height(18.f).Margin(math::Sides{4.f, 0.f, 4.f, 0.f}),
			button("title.left", MI::VERTICAL_SPLIT, "view.left"),
			button("title.bottom", MI::HORIZONTAL_SPLIT, "view.bottom"),
			button("title.right", MI::VIEW_SIDEBAR, "view.right"),
			ui::Box().Class("bar-separator").Width(1.f).Height(18.f).Margin(math::Sides{4.f, 0.f, 4.f, 0.f}),
			button("title.game", MI::SPORTS_ESPORTS, "run.game"),
		}),
		ui::WindowControls(m_chrome.Maximized(), [this](ui::FrameAction action) {
			m_later.push_back([this, action] {
				if (m_chrome.Apply(action))
					RequestClose();
				++m_revision;
			});
		}),
	});
}

ui::WidgetBuilder Shell::Toolbar() {
	const auto button = [this](std::string_view command, MI icon, bool *enabled) {
		const Action *a = FindAction(command);
		const std::string title(ui::Tr(a->title));
		ui::WidgetBuilder w = ui::ToolButton(Ico(icon)).Id("tool." + a->id).Tooltip(a->shortcut.empty() ? title : std::format("{} ({})", title, a->shortcut)).OnClick([this, name = a->id] { m_later.push_back([this, name] { Run(name); }); });
		return enabled ? w.BindEnabled(*enabled) : w;
	};
	const auto line = [] { return ui::Box().Class("bar-separator").Width(1.f).Height(20.f).Margin(math::Sides{6.f, 0.f, 6.f, 0.f}); };
	const auto wide = [this](std::string_view command, MI icon, std::string_view label) {
		const Action *a = FindAction(command);
		return ui::Button(ui::Tr(label)).Id("tool." + a->id).Icon(Ico(icon)).Class("small").Tooltip(std::format("{} ({})", ui::Tr(a->title), a->shortcut)).BindEnabled(m_canBuild).OnClick([this, name = a->id] { m_later.push_back([this, name] { Run(name); }); });
	};
	return ui::Row().Class("toolbar").Height(kToolbarHeight).Shrink(0.f).Gap(3.f).Padding(math::Sides{10.f, 0.f, 10.f, 0.f}).AlignItems(ui::Align::Center).Children({
		button("file.save", MI::SAVE, &m_canSave),
		button("file.save_all", MI::LIBRARY_ADD_CHECK, nullptr),
		line(),
		button("edit.undo", MI::UNDO, &m_canUndo),
		button("edit.redo", MI::REDO, &m_canRedo),
		line(),
		wide("run.build", MI::BUILD, "studio.toolbar.build.short"),
		wide("run.test", MI::SCIENCE, "studio.toolbar.test.short"),
		ui::Spacer(),
		button("run.pause", m_paused ? MI::PLAY_ARROW : MI::PAUSE, &m_hasGame),
		button("run.step", MI::SKIP_NEXT, &m_paused),
		button("run.reload", MI::REPLAY, &m_canReload),
		ui::Spacer(),
		button("file.new_plugin", MI::EXTENSION, nullptr),
		button("view.reset", MI::RESTART_ALT, nullptr),
	});
}

ui::WidgetBuilder Shell::Activities() {
	ui::WidgetBuilder bar = ui::Column().Class("activities").Width(kActivityWidth).Shrink(0.f).Gap(4.f).Padding(math::Sides{5.f, 8.f, 5.f, 8.f});
	for (size_t i = 0; i < m_workspaces.size(); ++i) {
		const Workspace &w = m_workspaces[i];
		ui::WidgetBuilder entry = ui::Column().Id("workspace." + w.id).Class("activity").Height(54.f).Shrink(0.f).Gap(3.f).Justify(ui::Justify::Center).AlignItems(ui::Align::Center);
		if (i == m_workspace)
			entry.Class("selected");
		bar.Child(entry.Tooltip(std::format("{} (Ctrl+{})", ui::Tr(w.tooltip), i + 1)).OnClick([this, i] { m_later.push_back([this, i] { SwitchWorkspace(i); }); }).Children({
			ui::ImageView(w.icon).Width(22.f).Height(22.f).PassThrough(),
			ui::Text(std::string(ui::Tr(w.title))).FontSize(10.5f).Ellipsis().PassThrough(),
		}));
	}
	return bar;
}

ui::WidgetBuilder Shell::StatusBar() {
	const ui::Theme &th = m_ui->GetTheme();
	return ui::Row().Class("studio-status").Height(kStatusHeight).Shrink(0.f).Gap(10.f).Padding(math::Sides{10.f, 0.f, 10.f, 0.f}).AlignItems(ui::Align::Center).Children({
		ui::Row().Class("status-item").Id("status.problems").Gap(5.f).Height(22.f).Padding(math::Sides{6.f, 0.f, 6.f, 0.f}).AlignItems(ui::Align::Center).Shrink(0.f).Tooltip(ui::Tr("studio.problems"))
			.OnClick([this] { m_later.push_back([this] { ShowPanel("problems"); }); }).Children({
				ui::ImageView(Ico(MI::ERROR)).Width(14.f).Height(14.f).Color(th.danger).PassThrough(),
				ui::Label("").Bind(m_errors).FontSize(12.f).PassThrough(),
				ui::ImageView(Ico(MI::WARNING)).Width(14.f).Height(14.f).Color(th.warning).PassThrough(),
				ui::Label("").Bind(m_warnings).FontSize(12.f).PassThrough(),
			}),
		ui::Label("").Bind(m_status).FontSize(12.f).Ellipsis().Grow().MinWidth(0.f),
		ui::Label("").Bind(m_where).Class("muted").FontSize(12.f).Ellipsis().Shrink(1.f),
		ui::Box().Class("bar-separator").Width(1.f).Height(14.f),
		ui::Label("").Bind(m_game).FontSize(12.f).Color(m_hasGame ? th.success : th.textDim).Ellipsis().Shrink(1.f),
	});
}

uint64_t Shell::Key(float width, float height) const {
	ui::Signature key;
	key.Add(width).Add(height).Add(m_revision).Add(m_workspace).Add(ui::I18n().Version()).Add(m_hasGame).Add(m_paused).Add(m_chrome.Maximized()).Add(m_maximized ? int(*m_maximized) : -1);
	for (size_t i = 0; i < size_t(Side::Count); ++i) {
		key.Add(m_dock.Visible(Side(i))).Add(m_dock.Active(Side(i)));
		for (const ui::DockTab &t : m_dock.Tabs(Side(i)))
			key.Add(t.id);
	}
	for (const auto &panel : m_panels)
		key.Add(panel->Marked());
	// États montrés par les menus.
	key.Add(m_canSave).Add(m_canUndo).Add(m_canRedo).Add(m_canBuild).Add(m_canReload).Add(m_script->HasDocument());
	return key.value;
}

ui::WidgetBuilder Shell::Build(float width, float height) {
	const float dockHeight = height - kTitleHeight - kToolbarHeight - kStatusHeight;
	return ui::Column().Width(width).Height(height).Children({
		TitleBar(),
		Toolbar(),
		ui::Row().Grow().MinHeight(0.f).AlignItems(ui::Align::Stretch).Children({
			Activities(),
			ui::Column().Grow().MinWidth(0.f).MinHeight(0.f).Child(Dock(width - kActivityWidth, dockHeight)),
		}),
		StatusBar(),
	});
}

void Shell::Frame(float dt) {
	ui::Context &u = m_bench.context;
	const float width = u.Canvas().Width(), height = u.Canvas().Height();
	Shortcuts();

	// ── Services et panneaux ──
	m_bench.Update();
	const bool typing = std::ranges::any_of(m_panels, [](const auto &p) { return p->Host().Typing(); });
	m_bench.models->Update(m_bench.worker, u, typing || m_dialog != Dialog::None || u.WantsKeyboard(), dt);
	m_bench.worldgen->Update(m_bench.Playing());
	const bool avatarShown = std::ranges::any_of(m_panels, [&](const auto &p) { return p->About().id.starts_with("avatar_") && m_bench.panelVisible(p->About().id); });
	m_bench.avatar->Update(dt, avatarShown, typing || m_dialog != Dialog::None || u.WantsKeyboard());
	if (const auto at = m_bench.worldgen->TakeFocus()) { // simulation lancée : la montrer
		(void)ShowWorkspace("world");
		ShowPanel("viewport");
		m_bench.selected = m_bench.follow = {};
		m_bench.viewport.SetTarget(*at);
	}
	for (std::string text : {m_bench.worldgen->TakeStatus(), m_bench.models->TakeStatus(), m_bench.avatar->TakeStatus()})
		if (!text.empty())
			m_bench.SetStatus(std::move(text));
	if (m_bench.models->TakeTexturesChanged())
		m_bench.ForgetTextures();
	for (const auto &panel : m_panels)
		panel->Update(dt);
	for (const auto &action : std::exchange(m_later, {}))
		action();

	// ── État montré par la coquille ──
	const Panel *doc = Document();
	Game *game = m_bench.Playing();
	m_canSave = doc && doc->Dirty();
	m_canUndo = doc && doc->CanUndo();
	m_canRedo = doc && doc->CanRedo();
	m_canBuild = !m_bench.app.builder.Running();
	m_hasGame = game != nullptr;
	m_paused = game && game->Paused();
	m_canReload = game && game->PluginsHost();
	m_status = i18n::Localize(m_bench.Status());
	m_where = doc ? doc->Where() : std::string();
	m_game = game ? i18n::Fmt(game->Paused() ? "studio.status.game_paused" : "studio.status.game", game->WorldInfo().name, game->Ecs().EntityCount(), game->World().LoadedChunkCount())
				  : std::string(ui::Tr("studio.console.no_game"));
	const auto errors = std::ranges::count(m_bench.Problems(), false, &Problem::warning);
	m_errors = std::to_string(errors);
	m_warnings = std::to_string(std::ssize(m_bench.Problems()) - errors);

	const float dockWidth = width - kActivityWidth, dockHeight = height - kTitleHeight - kToolbarHeight - kStatusHeight;
	(void)m_ui->Rebuild(Key(width, height), [&] { return Build(width, height); });

	// ── Affichage : la couche sous la souris passe en dernier, un menu ouvert bloque les autres ──
	struct Layer {
		Panel *panel = nullptr; // nul : la coquille
		Rect area;
	};
	std::vector<Layer> layers;
	for (size_t i = 0; i < size_t(Side::Count); ++i) {
		const Side side = Side(i);
		if (m_maximized ? *m_maximized != side : side != Side::Center && !m_dock.Visible(side))
			continue;
		Panel *panel = Find(m_dock.Active(side));
		const ui::Widget box = m_ui->Find(kRegions[i]);
		if (!panel || !box || (panel->About().needsWorld && !m_hasGame))
			continue;
		if (const Rect r = box.Bounds(); r.w > 1 && r.h > 1)
			layers.push_back({panel, r});
	}
	layers.push_back({nullptr, {0, 0, width, height}});
	const auto host = [this](const Layer &l) -> ui::Ui & { return l.panel ? l.panel->Host() : *m_ui; };
	const auto popup = std::ranges::find_if(layers, [&](const Layer &l) { return host(l).PopupOpen(); });
	const auto under = popup != layers.end() ? popup : std::ranges::find_if(layers, [&](const Layer &l) { return u.MouseIn(l.area); });
	if (u.MousePressed(sdl3::MouseButton::Left) && popup == layers.end() && m_dialog == Dialog::None && under != layers.end() && under->panel) {
		m_bench.models->SetFocused(false);
		if (under->panel->HasDocument())
			m_document = under->panel->About().id;
	}
	if (under != layers.end())
		std::rotate(under, under + 1, layers.end());
	const bool modal = m_dialog != Dialog::None;
	for (size_t i = 0; i < layers.size(); ++i) {
		const Layer &l = layers[i];
		const bool blocked = modal || (popup != layers.end() && i + 1 < layers.size());
		host(l).SetBlocked(blocked);
		if (l.panel) {
			u.SetBlocked(blocked);
			l.panel->Present(l.area, dt);
			u.SetBlocked(false);
		} else {
			m_ui->Present(dt);
		}
	}
	ReadSplitters(dockWidth, dockHeight);
	static constexpr std::string_view kInteractive[] = {"title.menu", "title.tools"};
	m_chrome.Update(ui::FrameLayoutOf(*m_ui, {0, 0, width, height}, "titlebar", kInteractive), u.Canvas().Scale());

	if (m_dialog != Dialog::None) {
		(void)m_overlay->Rebuild(ui::Signature{}.Add(m_dialog).Add(m_dialogRevision).Add(width).Add(height).Add(ui::I18n().Version()).value, [&] { return BuildDialog(width, height); });
		m_overlay->Present(dt);
	}
}

// ── Palette et dialogues ──

void Shell::Open(Dialog dialog) {
	m_dialog = dialog;
	++m_dialogRevision;
	m_query.clear();
	m_chosen = 0;
	if (dialog == Dialog::Commands || dialog == Dialog::Files)
		FillPalette();
}
void Shell::Dismiss() {
	m_dialog = Dialog::None;
	++m_dialogRevision;
}

void Shell::FillPalette() {
	m_entries.clear();
	m_chosen = 0;
	const std::string query = Lower(m_query);
	std::vector<std::pair<int, Entry>> found;
	if (m_dialog == Dialog::Commands) {
		for (const Action &a : m_actions) {
			const std::string title(ui::Tr(a.title));
			const std::string_view group = a.id.starts_with("panel.") ? ui::Tr("studio.menu.panels") : a.id.starts_with("workspace.") ? ui::Tr("studio.menu.workspaces") : std::string_view{};
			if (const int score = Score(Lower(title), query); score >= 0)
				found.emplace_back(score, Entry{title, a.shortcut.empty() ? std::string(group) : a.shortcut, a.icon, !a.enabled || a.enabled(), [this, id = a.id] { Run(id); }});
		}
	} else {
		if (const auto *files = m_bench.Files())
			for (const auto &[name, file] : files->files)
				if (const int score = Score(Lower(name), query); score >= 0)
					found.emplace_back(score, Entry{file.filename().string(), name, Ico(MI::DESCRIPTION), true, [this, file] { OpenFile(file); }});
		if (!query.empty() && m_bench.findDefinitions)
			for (const auto &[key, name] : m_bench.findDefinitions(m_query, 60))
				found.emplace_back(Score(Lower(name), query) + 50, Entry{name, key.substr(0, key.find(' ')), Ico(MI::DATA_OBJECT), true, [this, key] { m_bench.openDefinition(key, {}); }});
	}
	std::ranges::stable_sort(found, std::greater{}, &std::pair<int, Entry>::first);
	for (auto &[_, entry] : found | std::views::take(200))
		m_entries.push_back(std::move(entry));
}
void Shell::Choose(size_t index) {
	if (index >= m_entries.size() || !m_entries[index].enabled)
		return;
	const auto run = m_entries[index].run;
	Dismiss();
	m_later.push_back(run);
}

ui::WidgetBuilder Shell::Palette(float width, float height) {
	ui::CellGridOptions grid;
	grid.count = m_entries.size();
	grid.cellHeight = 32.f;
	grid.gap = 0.f;
	grid.paint = [this, th = m_overlay->GetTheme()](sdl3::Canvas &c, const Rect &r, size_t i, bool hovered) {
		if (i >= m_entries.size())
			return;
		const Entry &e = m_entries[i];
		if (hovered || i == m_chosen)
			c.FillRoundRect(r, 6, i == m_chosen ? sdl3::WithAlpha(th.accent, 80) : th.widgetHover);
		const sdl3::Color color = e.enabled ? th.text : th.textDim;
		c.Icon({r.x + 10, r.y + 7, 18, 18}, e.icon, color, 17);
		const float detail = std::min(c.MeasureText(e.detail, 12), r.w * 0.5f);
		c.Text(r.x + 38, r.y + 7, c.Ellipsize(e.title, r.w - detail - 62, 14), color, 14);
		c.Text(r.Right() - detail - 12, r.y + 9, c.Ellipsize(e.detail, detail + 2, 12), th.textDim, 12);
	};
	grid.onClick = [this](size_t i, const ui::PointerEvent &) { m_later.push_back([this, i] { Choose(i); }); };
	const float w = std::min(680.f, width - 40.f), h = std::min(440.f, height - 120.f);
	return ui::Column().Class("palette").Width(w).Height(h).Gap(8.f).Padding(10.f).Children({
		ui::LineEdit().Icon(ui::icons::Codepoint(ui::icons::MaterialIcons::SEARCH)).Id("palette.query").Bind(m_query).AutoFocus().Height(34.f).Shrink(0.f).Placeholder(ui::Tr(m_dialog == Dialog::Commands ? "studio.palette.commands" : "studio.palette.files"))
			.OnEdited([this] {
				FillPalette();
				++m_dialogRevision;
			})
			.OnSubmit([this] { m_later.push_back([this] { Choose(m_chosen); }); })
			.OnKeyEvent([this](const ui::KeyEvent &e) {
				if (e.kind == ui::KeyEvent::Kind::Up)
					return;
				if (e.keycode == SDLK_ESCAPE)
					m_later.push_back([this] { Dismiss(); });
				else if (e.keycode == SDLK_DOWN && m_chosen + 1 < m_entries.size())
					++m_chosen;
				else if (e.keycode == SDLK_UP && m_chosen > 0)
					--m_chosen;
			}),
		m_entries.empty() ? ui::Column().Grow().Justify(ui::Justify::Center).Child(ui::EmptyState(Ico(MI::SEARCH), ui::Tr("studio.palette.empty")))
						  : ui::Scroll().Id("palette.list").Grow().MinHeight(0.f).Child(ui::CellGrid(std::move(grid))),
	});
}

ui::WidgetBuilder Shell::BuildDialog(float width, float height) {
	ui::WidgetBuilder root = ui::Box().Id("overlay").Display(ui::Display::Stack).Width(width).Height(height);
	const auto later = [this](std::function<void()> run) { return [this, run = std::move(run)] { m_later.push_back(run); }; };
	if (m_dialog == Dialog::Commands || m_dialog == Dialog::Files) {
		root.Child(ui::Box().Class("scrim").Width(width).Height(height).OnClick(later([this] { Dismiss(); })));
		return root.Child(ui::Column().Width(width).Padding(math::Sides{0.f, 60.f, 0.f, 0.f}).AlignItems(ui::Align::Center).PassThrough().Child(Palette(width, height)));
	}
	const auto cancel = later([this] { Dismiss(); });
	const auto modal = [&](std::string title, float h) { return ui::Modal().Id("dialog").Title(std::move(title)).Width(std::min(540.f, width - 40.f)).Height(h).OnClose(cancel); };
	const auto field = [](std::string_view label, std::string id, std::string &value, bool focus = false) {
		return ui::Column().Grow().Gap(3.f).Children({ui::Label(ui::Tr(label)).Class("muted").FontSize(12.f), ui::LineEdit().Id(std::move(id)).Bind(value).AutoFocus(focus)});
	};
	if (m_dialog == Dialog::Confirm)
		return root.Child(modal(m_confirm.title, 200.f).Child(ui::Column().Gap(12.f).Padding(4.f).Children({
			ui::Label(m_confirm.text).WordWrap(),
			ui::Spacer(),
			ui::Row().Gap(8.f).Children({ui::Spacer(), ui::Button(ui::Tr("ui.action.cancel")).Class("small").OnClick(cancel), ui::Button(m_confirm.action).Class("small").Class("danger").OnClick(later([this] {
				const auto run = m_confirm.run;
				Dismiss();
				run();
			}))}),
		})));
	if (m_dialog == Dialog::Unsaved) {
		ui::WidgetBuilder list = ui::Column().Gap(3.f);
		for (const std::string &name : m_unsaved)
			list.Child(ui::Label("• " + name).FontSize(13.f).Ellipsis());
		return root.Child(modal(std::string(ui::Tr("studio.close.title")), 300.f).Child(ui::Column().Gap(10.f).Padding(4.f).Children({
			ui::Label(ui::Tr("studio.close.text")).WordWrap(),
			ui::Scroll().Height(120.f).Child(std::move(list)),
			ui::Spacer(),
			ui::Row().Gap(8.f).Children({
				ui::Button(ui::Tr("studio.close.discard")).Class("small").Class("danger").OnClick(later([this] {
					Dismiss();
					m_closed = true;
				})),
				ui::Spacer(),
				ui::Button(ui::Tr("ui.action.cancel")).Class("small").OnClick(cancel),
				ui::Button(ui::Tr("studio.close.save")).Class("small").Class("primary").OnClick(later([this] {
					Dismiss();
					for (const auto &panel : m_panels)
						panel->SaveAll();
					RequestClose(); // un enregistrement refusé garde la fenêtre ouverte
				})),
			}),
		})));
	}
	std::vector<std::string> kinds;
	for (const voxel::PluginKindName &k : voxel::kPluginKinds)
		kinds.emplace_back(ui::Tr(std::format("plugin.kind.{}", k.name)));
	ui::WidgetBuilder form = ui::Column().Gap(8.f).Padding(4.f).Children({
		ui::Label(ui::Tr("studio.newmod.subtitle")).Class("muted").FontSize(12.f).WordWrap(),
		ui::Row().Gap(12.f).Children({field("studio.newmod.id", "newmod.id", m_plugin.id, true), field("studio.newmod.name", "newmod.name", m_plugin.name)}),
		ui::Row().Gap(12.f).Children({field("studio.newmod.author", "newmod.author", m_plugin.author), field("studio.newmod.version", "newmod.version", m_plugin.version)}),
		ui::Row().Children({field("studio.newmod.description", "newmod.desc", m_plugin.description)}),
		ui::Column().Gap(3.f).Children({
			ui::Label(ui::Tr("schema.plugin.kind")).Class("muted").FontSize(12.f),
			ui::ComboBox().Id("newmod.kind").Options(std::move(kinds)).SelectedIndex(m_plugin.kind).OnChange([this](int i) {
				m_plugin.kind = std::clamp(i, 0, int(voxel::kPluginKinds.size()) - 1);
				++m_dialogRevision;
			}),
			ui::Label(ui::Tr(std::format("plugin.kind.{}.help", voxel::kPluginKinds[size_t(m_plugin.kind)].name))).Class("muted").FontSize(12.f).WordWrap(),
		}),
		ui::Spacer(),
	});
	if (!m_plugin.error.empty())
		form.Child(ui::Label(ui::TrF("studio.newmod.error", i18n::Localize(m_plugin.error))).Color(m_overlay->GetTheme().danger).FontSize(12.f).WordWrap());
	form.Child(ui::Row().Gap(8.f).Children({ui::Spacer(), ui::Button(ui::Tr("studio.newmod.cancel")).Class("small").OnClick(cancel),
											 ui::Button(ui::Tr("studio.newmod.create")).Class("small").Class("primary").OnClick(later([this] { CreatePlugin(); }))}));
	return root.Child(modal(std::string(ui::Tr("studio.newmod.title")), 470.f).Child(std::move(form)));
}

void Shell::CreatePlugin() {
	App &app = m_bench.app;
	const auto made = CreateStarterPlugin(app.opt.plugins, m_plugin.id, m_plugin.name, m_plugin.description, m_plugin.author, m_plugin.version, voxel::kPluginKinds[size_t(m_plugin.kind)].name);
	if (!made) {
		m_plugin.error = made.Error();
		++m_dialogRevision;
		return;
	}
	// Liste des plugins à jour tout de suite ; le contenu sera rechargé au prochain monde.
	voxel::PluginManager fresh;
	(void)fresh.Discover(app.opt.plugins, app.PluginChoice());
	std::vector<voxel::PluginInfo> next = fresh.Plugins();
	for (voxel::PluginInfo &p : next)
		if (const voxel::PluginInfo *known = app.content.plugins.Find(p.id); known && p.blockCount == 0)
			p.blockCount = known->blockCount;
	app.content.LocalizePlugins(next);
	app.content.plugins.Plugins() = std::move(next);
	app.contentDirty = true;
	m_bench.RefreshFiles();
	m_bench.SetStatus(i18n::Msg("studio.newmod.created", m_plugin.id));
	core::log::Info("studio : plugin « {} » créé dans {}", m_plugin.id, made.Value().string());
	Dismiss();
	(void)ShowWorkspace("scripting");
	OpenFile(made.Value() / "src" / "main.cpp");
}

} // namespace voxelia::studio
