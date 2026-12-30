// Coquille de l'application : barre de titre, espaces de travail, dock, barres d'outils, barre d'état,
// dialogues, et compositions liées au document que partagent les panneaux.
#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <ranges>

#include <sdl3/io/filesystem.hpp>

#include "ui_kit.hpp"

namespace sandbox {

namespace {

using modeling::ToolKind;
using Side = ui::DockLayout::Side;

constexpr float kTitleHeight = 38.f, kBarHeight = 38.f, kStatusHeight = 26.f, kActivityWidth = 62.f, kTabsHeight = 32.f, kMinRegion = 180.f;
constexpr float kRailButton = 32.f;
constexpr int kWorkspacesVersion = 4;
constexpr std::string_view kWorkTabs[] = {"viewport", "overlay", "script", "image"};
constexpr std::pair<Side, std::string_view> kMoves[] = {{Side::Left, "sandbox.dock.left"}, {Side::Center, "sandbox.dock.center"}, {Side::Right, "sandbox.dock.right"}, {Side::Bottom, "sandbox.dock.bottom"}};

bool IsWorkTab(std::string_view id) { return std::ranges::contains(kWorkTabs, id); }

/// Outils de la barre verticale, par familles ; un nom vide est une séparation.
constexpr std::pair<std::string_view, std::string_view> kRail[] = {
	{"tool.select", "select"}, {"tool.eraser", "eraser"}, {"tool.paint", "paint"}, {"", ""},
	{"sketch.toggle", "line"}, {"tool.line", "line"}, {"tool.rectangle", "rectangle"}, {"tool.circle", "circle"}, {"tool.polygon", "polygon"}, {"", ""},
	{"tool.push_pull", "push_pull"}, {"tool.follow_me", "follow_me"}, {"tool.offset", "offset"}, {"", ""},
	{"tool.move", "move"}, {"tool.rotate", "rotate"}, {"tool.scale", "scale"}, {"tool.tape", "tape"}, {"", ""},
	{"nav.orbit", "orbit"}, {"nav.pan", "pan"}, {"view.extents", "zoom_extents"},
};

const ui::MenuItem kSeparation{.label = {}, .shortcut = {}, .separator = true, .radioGroup = {}, .action = {}};

} // namespace

void SandboxApp::Say(std::string_view text, Tone tone, float seconds) {
	const ui::Theme &th = Theme();
	Ui().Notify(Shown(text), tone == Tone::Danger ? th.danger : tone == Tone::Warning ? th.warning : tone == Tone::Success ? th.success : th.info, seconds);
}

// ── Dispositions ────────────────────────────────────────────────────────────

std::vector<ui::DockTab> SandboxApp::PanelCatalog() const {
	const auto tab = [](std::string_view id, std::string_view title, MI icon) { return ui::DockTab{std::string(id), std::string(title), Ico(icon), false, true}; };
	return {
		tab("outliner", "sandbox.structure", MI::ACCOUNT_TREE), tab("scenes", "sandbox.scenes", MI::PHOTO_CAMERA), tab("tags", "sandbox.tags", MI::LABEL),
		tab("viewport", "sandbox.3d.view", MI::VIEW_IN_AR),		tab("overlay", "sandbox.2d.view", MI::BRUSH),	   tab("script", "sandbox.script", MI::CODE),
		tab("image", "sandbox.image", MI::IMAGE),				tab("entity", "sandbox.inspector", MI::TUNE),	   tab("materials", "sandbox.materials", MI::PALETTE),
		tab("render", "sandbox.rendering", MI::CAMERA),			tab("files", "sandbox.files", MI::FOLDER),		   tab("assets", "sandbox.assets", MI::PERM_MEDIA),
		tab("commands", "sandbox.history", MI::HISTORY),		tab("console", "sandbox.console", MI::TERMINAL),
	};
}

std::vector<ui::DockWorkspace> SandboxApp::DefaultWorkspaces() {
	using ui::DockRegion;
	const auto ws = [](std::string id, std::string_view title, MI icon, std::string_view tip, ui::DockState layout) { return ui::MakeDockWorkspace(std::move(id), std::string(title), Ico(icon), std::string(tip), std::move(layout)); };
	return {
		ws("modeling", "sandbox.modeling", MI::VIEW_IN_AR, "sandbox.3d.model.structure.inspector.materials.files",
		   {{DockRegion({"outliner", "scenes", "tags"}, "outliner", 318), DockRegion({"viewport", "overlay", "script"}, "viewport", 0), DockRegion({"entity", "materials"}, "entity", 340), DockRegion({"files", "assets", "commands", "console"}, "files", 190, false)}}),
		ws("materials", "sandbox.materials", MI::PALETTE, "sandbox.materials.and.rendering.palette.textures",
		   {{DockRegion({"outliner", "tags"}, "outliner", 262), DockRegion({"viewport", "image"}, "viewport", 0), DockRegion({"materials", "entity"}, "materials", 380), DockRegion({"assets", "files"}, "assets", 210, false)}}),
		ws("rendering", "sandbox.rendering", MI::CAMERA, "sandbox.workspace.rendering.tip",
		   {{DockRegion({"scenes", "outliner"}, "scenes", 270), DockRegion({"image", "viewport"}, "image", 0), DockRegion({"render", "materials", "entity"}, "render", 360), DockRegion({"console", "files"}, "console", 170, false)}}),
		ws("scripting", "sandbox.script.play", MI::CODE, "sandbox.group.and.scene.scripts.walkthrough.console",
		   {{DockRegion({"files", "outliner"}, "outliner", 260), DockRegion({"script", "viewport"}, "script", 0), DockRegion({"entity", "scenes"}, "entity", 340), DockRegion({"console", "commands"}, "console", 200)}}),
		ws("drawing", "sandbox.2d.layer", MI::BRUSH, "sandbox.2d.drawing.over.the.scene",
		   {{DockRegion({"outliner", "scenes"}, "outliner", 250), DockRegion({"overlay", "viewport"}, "overlay", 0), DockRegion({"entity", "materials"}, "entity", 330), DockRegion({"assets", "console"}, "assets", 170, false)}}),
	};
}

std::filesystem::path SandboxApp::WorkspacesFile() { return std::filesystem::path(sdl3::filesystem::AppConfigFile("sandbox", "workspaces.json").c_str()); }

void SandboxApp::LoadWorkspaces() {
	m_workspaces = DefaultWorkspaces();
	std::string active = m_workspaces.front().id;
	ui::LoadDockWorkspaces(WorkspacesFile(), m_workspaces, active, kWorkspacesVersion); // absent : défauts
	const auto it = std::ranges::find(m_workspaces, active, &ui::DockWorkspace::id);
	m_workspaceIndex = it == m_workspaces.end() ? 0 : size_t(it - m_workspaces.begin());
	m_dock.Apply(m_workspaces[m_workspaceIndex].layout, PanelCatalog());
}

void SandboxApp::CaptureLayout() {
	if (m_workspaces.empty())
		return;
	m_workspaces[m_workspaceIndex].layout = m_dock.Capture();
	(void)ui::SaveDockWorkspaces(WorkspacesFile(), m_workspaces, m_workspaces[m_workspaceIndex].id, kWorkspacesVersion);
}

void SandboxApp::SwitchWorkspace(size_t index) {
	if (index >= m_workspaces.size() || index == m_workspaceIndex)
		return;
	m_workspaces[m_workspaceIndex].layout = m_dock.Capture();
	m_workspaceIndex = index;
	m_maximized.reset();
	m_dock.Apply(m_workspaces[index].layout, PanelCatalog());
	CaptureLayout();
}

void SandboxApp::ResetLayout() {
	m_maximized.reset();
	m_workspaces[m_workspaceIndex].layout = m_workspaces[m_workspaceIndex].defaults;
	m_dock.Apply(m_workspaces[m_workspaceIndex].layout, PanelCatalog());
	CaptureLayout();
}

void SandboxApp::MoveDockTab(std::string_view id, Side to) {
	const std::string name(id); // `id` peut désigner l'onglet que l'on retire
	ui::DockState state = m_dock.Capture();
	for (ui::DockRegionState &region : state.regions)
		if (const auto it = std::ranges::find(region.tabs, name); it != region.tabs.end()) {
			const size_t at = size_t(it - region.tabs.begin());
			region.tabs.erase(it);
			if (region.active == name)
				region.active = region.tabs.empty() ? std::string() : region.tabs[std::min(at, region.tabs.size() - 1)];
		}
	if (to != Side::Count) {
		ui::DockRegionState &region = state.regions[size_t(to)];
		region.tabs.push_back(name);
		region.active = name;
		region.visible = true;
	}
	m_dock.Apply(state, PanelCatalog());
	CaptureLayout();
}

void SandboxApp::ShowPanel(std::string_view id) {
	Side side = m_dock.Find(id);
	if (side == Side::Count) { // absent de l'espace courant : ajouté à sa région habituelle
		side = Side::Center;
		for (const ui::DockWorkspace &w : m_workspaces | std::views::reverse)
			for (size_t i = 0; i < w.defaults.regions.size(); ++i)
				if (std::ranges::contains(w.defaults.regions[i].tabs, id))
					side = Side(i);
		MoveDockTab(id, side);
	}
	if (m_maximized && *m_maximized != side)
		m_maximized.reset();
	m_dock.Show(side);
	m_dock.Activate(side, id);
	if (IsWorkTab(id))
		m_workspace = std::string(id);
}

// ── Dock ────────────────────────────────────────────────────────────────────

ui::WidgetBuilder SandboxApp::Region(Side side) {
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
		const std::string id = t.id;
		ui::WidgetBuilder tab = ui::Row().Id("tab." + id).Class("dock-tab").Height(kTabsHeight - 5.f).Gap(6.f).Padding(math::Sides{10.f, 0.f, 10.f, 0.f}).AlignItems(ui::Align::Center).Shrink(0.f);
		if (id == active)
			tab.Class("selected");
		tab.Child(ui::ImageView(t.icon).Width(16.f).Height(16.f).Shrink(0.f).PassThrough());
		tab.Child(ui::Text(ui::Tr(t.title)).FontSize(12.5f).PassThrough());
		if (id == "script")
			tab.Child(ui::Box().Class("dirty-dot").Width(7.f).Height(7.f).PassThrough().BindShown([this] { return std::ranges::any_of(m_files, &OpenFile::Dirty); }));
		tab.Cursor(sdl3::SystemCursor::POINTER).Draggable(id).DragLabel(std::string(ui::Tr(t.title))).OnMouseEvent([this, side, id](const ui::PointerEvent &e) {
			if (e.kind != ui::PointerEvent::Kind::Click)
				return;
			if (e.button == sdl3::MouseButton::Middle)
				m_later.push_back([this, id] { MoveDockTab(id, Side::Count); });
			else if (e.button == sdl3::MouseButton::Left)
				m_dock.Activate(side, id);
		});
		std::vector<ui::MenuItem> menu;
		for (const auto &[to, key] : kMoves)
			menu.push_back(item(key, [this, to, id] { m_later.push_back([this, to, id] { MoveDockTab(id, to); }); }, to != side));
		menu.push_back(kSeparation);
		menu.push_back(item(m_maximized ? "sandbox.dock.restore" : "sandbox.maximize.view", [this, side, id] {
			m_dock.Activate(side, id);
			m_maximized = m_maximized ? std::nullopt : std::optional(side);
		}));
		menu.push_back(item("sandbox.close", [this, id] { m_later.push_back([this, id] { MoveDockTab(id, Side::Count); }); }));
		tab.ContextMenu(std::move(menu));
		tabs.Child(std::move(tab));
	}
	std::vector<ui::MenuItem> more;
	for (const ui::DockTab &t : PanelCatalog())
		if (m_dock.Find(t.id) == Side::Count)
			more.push_back(item(t.title, [this, side, id = t.id] { m_later.push_back([this, side, id] { MoveDockTab(id, side); }); }));
	if (!more.empty())
		tabs.Child(ui::ToolButton(Ico(MI::ADD)).Id(std::format("dock.add.{}", int(side))).Width(24.f).Height(24.f).Tooltip(ui::Tr("sandbox.dock.add")).DropMenu(std::move(more)));
	tabs.DropTarget([this, side](std::string id) {
		if (m_dock.Find(id) != Side::Count)
			m_later.push_back([this, side, id] { MoveDockTab(id, side); });
	});
	ui::WidgetBuilder body = active.empty() ? ui::Column().Grow().Justify(ui::Justify::Center).Child(ui::EmptyState(Ico(MI::DASHBOARD), ui::Tr("sandbox.dock.empty"), ui::Tr("sandbox.dock.empty.help"))) : MakePanel(active);
	return ui::Column().Class("dock-region").Grow().MinWidth(0.f).MinHeight(0.f).OverflowX(ui::Overflow::Hidden).OverflowY(ui::Overflow::Hidden).Children({std::move(tabs), std::move(body)});
}

ui::WidgetBuilder SandboxApp::Dock(float width, float height) {
	m_splits.clear();
	m_splits.reserve(3); // les séparateurs gardent l'adresse de leur part
	if (m_maximized)
		return Region(*m_maximized);
	const bool left = m_dock.Visible(Side::Left), right = m_dock.Visible(Side::Right), bottom = m_dock.Visible(Side::Bottom);
	const auto split = [this](std::string id, ui::FlexDirection direction, float ratio, ui::WidgetBuilder a, ui::WidgetBuilder b) {
		ratio = std::clamp(ratio, 0.05f, 0.95f);
		SplitPlace &place = m_splits.emplace_back(id, ratio, ratio); // liée : une fenêtre redimensionnée garde les largeurs, pas les proportions
		return ui::Splitter().Id(std::move(id)).FlexDirection(direction).Bind(place.ratio).Grow().MinHeight(0.f).MinWidth(0.f).Children({std::move(a), std::move(b)});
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

void SandboxApp::ReadSplitters(float width, float height) {
	for (SplitPlace &s : m_splits) {
		if (std::fabs(s.ratio - s.seen) < 1e-4f)
			continue;
		s.seen = s.ratio;
		const float leftWidth = m_dock.Visible(Side::Left) ? m_dock.Size(Side::Left) : 0.f;
		if (s.id == "split.left")
			m_dock.SetSize(Side::Left, std::clamp(width * s.ratio, kMinRegion, std::max(kMinRegion, width - kMinRegion)));
		else if (s.id == "split.right")
			m_dock.SetSize(Side::Right, std::clamp((width - leftWidth) * (1.f - s.ratio), kMinRegion, std::max(kMinRegion, width - kMinRegion)));
		else
			m_dock.SetSize(Side::Bottom, std::clamp(height * (1.f - s.ratio), 80.f, std::max(80.f, height - 80.f)));
	}
}

// ── Menus et barres ─────────────────────────────────────────────────────────

std::vector<ui::MenuItem> SandboxApp::MenuItems(std::initializer_list<std::string_view> ids) {
	std::vector<ui::MenuItem> out;
	for (const std::string_view id : ids) {
		const Command *c = id.empty() ? nullptr : FindCommand(id);
		if (!c) {
			out.push_back(kSeparation);
			continue;
		}
		ui::MenuItem item;
		item.label = std::string(ui::Tr(c->title));
		item.shortcut = ShortcutLabel(id);
		item.checkable = bool(c->checked);
		item.checked = c->checked && c->checked();
		item.enabled = !c->enabled || c->enabled();
		item.action = [this, name = c->id] { m_later.push_back([this, name] { (void)RunCommand(name); }); };
		out.push_back(std::move(item));
	}
	return out;
}

ui::MenuItem SandboxApp::SubMenu(std::string_view title, std::vector<ui::MenuItem> items) const {
	ui::MenuItem m;
	m.label = std::string(ui::Tr(title));
	m.children = std::move(items);
	return m;
}

std::vector<ui::MenuItem> SandboxApp::LanguageItems() {
	std::vector<ui::MenuItem> out;
	for (const i18n::LanguageInfo &l : i18n::Languages()) {
		ui::MenuItem m;
		m.label = std::string(l.name);
		m.checkable = true;
		m.checked = ui::CurrentLanguage() == l.code;
		m.radioGroup = "language";
		m.action = [this, code = std::string(l.code)] { m_pendingLanguage = code; };
		out.push_back(std::move(m));
	}
	return out;
}

uint64_t SandboxApp::MenuKey() const {
	ui::Signature key;
	for (const Command &c : m_commands)
		key.Add(!c.enabled || c.enabled()).Add(c.checked && c.checked());
	return key.Add(m_splitMaxMb).value;
}

ui::WidgetBuilder SandboxApp::MenuBar() {
	const auto menu = [](std::string_view title, std::vector<ui::MenuItem> items) { return ui::Menu{std::string(ui::Tr(title)), std::move(items)}; };
	const auto with = [](std::vector<ui::MenuItem> items, std::initializer_list<ui::MenuItem> more) {
		items.insert(items.end(), more);
		return items;
	};
	std::vector<ui::MenuItem> sizes, spaces, panels;
	for (const uint64_t mb : {50u, 100u, 250u, 500u}) {
		ui::MenuItem m;
		m.label = ui::TrF("sandbox.size.mb", mb);
		m.checkable = true;
		m.checked = m_splitMaxMb == mb;
		m.radioGroup = "split-size";
		m.action = [this, mb] {
			m_splitMaxMb = mb;
			SaveSettings();
		};
		sizes.push_back(std::move(m));
	}
	for (const Command &c : m_commands)
		if (c.id.starts_with("workspace.") || c.id.starts_with("panel."))
			(c.id.starts_with("panel.") ? panels : spaces).push_back(MenuItems({c.id}).front());
	return ui::MenuBar().Id("title.menu").Height(28.f).Shrink(0.f).Menus({
		menu("sandbox.file", MenuItems({"file.new", "file.open", "file.home", "", "file.save", "file.save_as", "file.export", "", "file.quit"})),
		menu("sandbox.edit", MenuItems({"edit.undo", "edit.redo", "", "edit.select_all", "edit.deselect", "edit.delete", "edit.duplicate", "", "edit.group", "edit.explode", "edit.open_group", "edit.close_group", "", "edit.make_component", "edit.make_unique", "", "window.palette"})),
		menu("sandbox.draw", with(MenuItems({"sketch.toggle", "sketch.revolve", "", "tool.line", "tool.rectangle", "tool.circle", "tool.polygon", ""}),
								  {SubMenu("sandbox.insert.primitive.blockout", MenuItems({"insert.box", "insert.sphere", "insert.cylinder", "insert.pyramid", "insert.capsule", "insert.stairs", "insert.arch", "insert.ramp", "", "insert.human"}))})),
		menu("sandbox.model", with(MenuItems({"model.fillet", "model.chamfer", "", "model.union", "model.subtract", "model.intersect", "model.loft", ""}),
								   {SubMenu("sandbox.modifiers", MenuItems({"modifier.mirror", "modifier.array", "modifier.subdivide", "modifier.bevel", "", "modifier.apply"})),
									SubMenu("sandbox.mirror", MenuItems({"mirror.x", "mirror.y", "mirror.z", "", "mirror.copy_x", "mirror.copy_y", "mirror.copy_z"})),
									SubMenu("sandbox.array", MenuItems({"array.linear", "array.radial"})),
									SubMenu("sandbox.align", MenuItems({"align.left", "align.center_x", "align.right", "", "align.bottom", "align.center_y", "align.top", "", "align.back", "align.center_z", "align.front"})),
									SubMenu("sandbox.distribute", MenuItems({"distribute.x", "distribute.y", "distribute.z"})),
									SubMenu("sandbox.uv.editing", MenuItems({"uv.fit", "uv.reset"})),
									SubMenu("sandbox.bake", MenuItems({"bake.sun", "bake.occlusion", "", "bake.clear"})), kSeparation, MenuItems({"model.simplify"}).front(), MenuItems({"model.proxy"}).front(),
									MenuItems({"model.to_mesh"}).front(), MenuItems({"model.check"}).front()})),
		menu("sandbox.tools", MenuItems({"tool.select", "tool.eraser", "tool.paint", "", "tool.push_pull", "tool.follow_me", "tool.offset", "", "tool.move", "tool.rotate", "tool.scale", "tool.tape", "", "nav.orbit", "nav.pan"})),
		menu("sandbox.view", with({SubMenu("sandbox.camera", MenuItems({"view.iso", "view.top", "view.front", "view.right", "view.back", "view.left", "", "view.orthographic"}))},
								  {MenuItems({"view.extents"}).front(), MenuItems({"view.save_camera"}).front(), kSeparation, MenuItems({"view.edges"}).front(), MenuItems({"view.axes"}).front(), MenuItems({"view.shadows"}).front(), MenuItems({"view.lamps"}).front(),
								   MenuItems({"view.sky"}).front(), MenuItems({"view.xray"}).front()})),
		menu("sandbox.play", MenuItems({"game.play", "game.stop", "", "render.start", "render.stop", "render.save"})),
		menu("sandbox.window", with({SubMenu("sandbox.workspaces", std::move(spaces)), SubMenu("sandbox.panels", std::move(panels)), kSeparation},
									{MenuItems({"window.left"}).front(), MenuItems({"window.right"}).front(), MenuItems({"window.bottom"}).front(), MenuItems({"window.maximize"}).front(), kSeparation, MenuItems({"window.reset"}).front()})),
		menu("sandbox.settings", with(MenuItems({"settings.shortcuts", "", "settings.split"}), {SubMenu("sandbox.maximum.file.size", std::move(sizes)), kSeparation, SubMenu("sandbox.language", LanguageItems()), kSeparation, MenuItems({"settings.remote"}).front()})),
		menu("sandbox.help", MenuItems({"help.catalog", "settings.shortcuts", "", "help.about"})),
	});
}

ui::WidgetBuilder SandboxApp::CommandButton(std::string_view command, float size) {
	const Command *c = FindCommand(command);
	ui::WidgetBuilder b = ui::ToolButton(c->icon).Id("cmd." + c->id).Width(size).Height(size).Shrink(0.f).Tooltip(CommandTip(command)).OnClick([this, id = c->id] { m_later.push_back([this, id] { (void)RunCommand(id); }); });
	if (c->enabled)
		b.BindActive(c->enabled);
	if (c->checked)
		b.BindChecked(c->checked);
	return b;
}

ui::WidgetBuilder SandboxApp::DropButton(std::string id, MI icon, std::string_view tip, std::vector<ui::MenuItem> items) {
	return ui::Row().Id(std::move(id)).Class("drop-button").Height(30.f).Shrink(0.f).Padding(math::Sides{6.f, 0.f, 2.f, 0.f}).AlignItems(ui::Align::Center).Cursor(sdl3::SystemCursor::POINTER).Tooltip(ui::Tr(tip)).DropMenu(std::move(items)).Children({
		ui::ImageView(Ico(icon)).Width(18.f).Height(18.f).PassThrough(),
		ui::ImageView(Ico(MI::ARROW_DROP_DOWN)).Class("muted").Width(16.f).Height(16.f).PassThrough(),
	});
}

ui::WidgetBuilder SandboxApp::TitleBar() {
	ui::WidgetBuilder tools = ui::Row().Id("title.tools").Gap(2.f).Shrink(0.f).AlignItems(ui::Align::Center).Margin(math::Sides{0.f, 0.f, 6.f, 0.f});
	tools.Child(CommandButton("window.palette", 28.f)).Child(BarLine());
	for (const std::string_view id : {"window.left", "window.bottom", "window.right"})
		tools.Child(CommandButton(id, 28.f));
	tools.Child(BarLine());
	if (m_game)
		tools.Child(ui::Button(ui::Tr("sandbox.stop")).Id("title.play").Icon(Ico(MI::STOP)).Class("small").Class("danger").Tooltip(ui::Tr("sandbox.stop.walkthrough.esc")).OnClick([this] { m_later.push_back([this] { StopGame(); }); }));
	else
		tools.Child(ui::Button(ui::Tr("sandbox.play.short")).Id("title.play").Icon(Ico(MI::PLAY_ARROW)).Class("small").Class("success").Tooltip(CommandTip("game.play")).BindActive([this] { return CommandEnabled("game.play"); }).OnClick([this] { m_later.push_back([this] { (void)RunCommand("game.play"); }); }));
	return ui::Row().Id("titlebar").Class("titlebar").Height(kTitleHeight).Shrink(0.f).Gap(4.f).Padding(math::Sides{12.f, 0.f, 0.f, 0.f}).AlignItems(ui::Align::Center).Children({
		ui::ImageView(Ico(MI::VIEW_IN_AR)).Width(21.f).Height(21.f).Shrink(0.f).Color(m_ui->GetTheme().accent).PassThrough(),
		MenuBar(),
		ui::Row().Grow().MinWidth(0.f).Gap(7.f).Justify(ui::Justify::Center).AlignItems(ui::Align::Center).PassThrough().Children({
			ui::Text("").Class("title").BindText([this] { return m_docTitle; }).FontSize(13.f).MinWidth(0.f).Ellipsis().PassThrough(),
			ui::Box().Class("dirty-dot").Width(7.f).Height(7.f).Shrink(0.f).PassThrough().BindShown([this] { return m_editor.Modified(); }),
		}),
		std::move(tools),
		ui::WindowControls(Maximized(), [this](ui::FrameAction action) { m_later.push_back([this, action] { ApplyFrameAction(action); }); }),
	});
}

ui::WidgetBuilder SandboxApp::Activities() {
	ui::WidgetBuilder bar = ui::Column().Class("activities").Width(kActivityWidth).Shrink(0.f).Gap(4.f).Padding(math::Sides{4.f, 8.f, 4.f, 8.f});
	const auto entry = [](std::string id, char32_t icon, std::string_view title, const std::string &tip, bool on, std::function<void()> run) {
		ui::WidgetBuilder e = ui::Column().Id(std::move(id)).Class("activity").Height(52.f).Shrink(0.f).Gap(3.f).Justify(ui::Justify::Center).AlignItems(ui::Align::Center).Cursor(sdl3::SystemCursor::POINTER).Tooltip(tip).OnClick(std::move(run));
		if (on)
			e.Class("selected");
		return e.Children({
			ui::ImageView(icon).Width(21.f).Height(21.f).PassThrough(),
			ui::Text(ui::Tr(title)).FontSize(10.f).Ellipsis().TextAlign(ui::TextAlign::Center).PassThrough(),
		});
	};
	for (size_t i = 0; i < m_workspaces.size(); ++i) {
		const ui::DockWorkspace &w = m_workspaces[i];
		const std::string key = ShortcutLabel("workspace." + w.id);
		const std::string tip(ui::Tr(w.tooltip));
		bar.Child(entry("ws." + w.id, w.icon, "sandbox.workspace." + w.id, key.empty() ? tip : std::format("{} ({})", tip, key), i == m_workspaceIndex, [this, i] { m_later.push_back([this, i] { SwitchWorkspace(i); }); }));
	}
	bar.Child(ui::Spacer());
	bar.Child(entry("ws.home", Ico(MI::HOME), "sandbox.home", CommandTip("file.home"), false, [this] { m_later.push_back([this] { (void)RunCommand("file.home"); }); }));
	return bar;
}

int SandboxApp::RailColumns() const noexcept { return m_view.h > 0.f && m_view.h < float(std::size(kRail)) * kRailButton ? 2 : 1; }

ui::WidgetBuilder SandboxApp::ToolRail() {
	const int columns = RailColumns();
	ui::WidgetBuilder rail = ui::Column().Gap(2.f).Padding(math::Sides{4.f, 5.f, 4.f, 5.f}).AlignItems(ui::Align::Center);
	ui::WidgetBuilder family = ui::Flow().Gap(1.f).Width(kRailButton * float(columns) + float(columns - 1));
	const auto flush = [&] { rail.Child(std::exchange(family, ui::Flow().Gap(1.f).Width(kRailButton * float(columns) + float(columns - 1)))); };
	for (const auto &[command, svg] : kRail) {
		if (command.empty()) {
			flush();
			rail.Child(ui::Box().Class("bar-separator").Height(1.f).Width(kRailButton * float(columns) - 8.f).Margin(math::Sides{0.f, 3.f, 0.f, 3.f}));
			continue;
		}
		const Command *c = FindCommand(command);
		ui::WidgetBuilder b = command == "sketch.toggle" ? ui::ToolButton(Ico(MI::DRAW)) : ui::ToolButton(sdl3::filesystem::LocateResource(std::format("assets/icons/{}.svg", svg)).string(), true);
		b.Id("cmd." + c->id).Width(kRailButton).Height(kRailButton).Shrink(0.f).Tooltip(CommandTip(command)).OnClick([this, id = c->id] { (void)RunCommand(id); });
		if (c->checked)
			b.BindChecked(c->checked);
		family.Child(std::move(b));
	}
	flush();
	return ui::Scroll().Id("view.rail").Class("tool-rail").Width(kRailButton * float(columns) + float(columns - 1) + 10.f).Shrink(0.f).Child(std::move(rail));
}

ui::WidgetBuilder SandboxApp::ViewportBar() {
	ui::WidgetBuilder bar = ui::Row().Id("view.bar").Class("toolbar").Height(kBarHeight).Shrink(0.f).Gap(2.f).Padding(math::Sides{8.f, 0.f, 8.f, 0.f}).AlignItems(ui::Align::Center).OverflowX(ui::Overflow::Hidden);
	const auto buttons = [&](std::initializer_list<std::string_view> ids) {
		for (const std::string_view id : ids)
			bar.Child(CommandButton(id));
	};
	buttons({"edit.undo", "edit.redo"});
	bar.Child(BarLine());
	bar.Child(DropButton("view.insert", MI::ADD_BOX, "sandbox.insert.primitive.blockout", MenuItems({"insert.box", "insert.sphere", "insert.cylinder", "insert.pyramid", "insert.capsule", "insert.stairs", "insert.arch", "insert.ramp", "", "insert.human"})));
	buttons({"edit.group", "edit.explode"});
	bar.Child(BarLine());
	buttons({"model.fillet", "model.chamfer"});
	bar.Child(DropButton("view.boolean", MI::JOIN_FULL, "sandbox.boolean", MenuItems({"model.union", "model.subtract", "model.intersect", "", "model.loft"})));
	bar.Child(DropButton("view.modifiers", MI::LAYERS, "sandbox.modifiers", MenuItems({"modifier.mirror", "modifier.array", "modifier.subdivide", "modifier.bevel", "", "modifier.apply"})));
	bar.Child(BarLine());
	bar.Child(DropButton("view.mirror", MI::FLIP, "sandbox.mirror", MenuItems({"mirror.x", "mirror.y", "mirror.z", "", "mirror.copy_x", "mirror.copy_y", "mirror.copy_z"})));
	bar.Child(DropButton("view.array", MI::GRID_VIEW, "sandbox.array", MenuItems({"array.linear", "array.radial"})));
	bar.Child(DropButton("view.align", MI::ALIGN_HORIZONTAL_LEFT, "sandbox.align", MenuItems({"align.left", "align.center_x", "align.right", "", "align.bottom", "align.center_y", "align.top", "", "align.back", "align.center_z", "align.front", "", "distribute.x", "distribute.y", "distribute.z"})));
	bar.Child(ui::Spacer());
	bar.Child(DropButton("view.cameras", MI::VIDEOCAM, "sandbox.camera", MenuItems({"view.iso", "view.top", "view.front", "view.right", "view.back", "view.left", "", "view.orthographic", "view.save_camera"})));
	bar.Child(DropButton("view.display", MI::VISIBILITY, "sandbox.display", MenuItems({"view.edges", "view.axes", "view.shadows", "view.lamps", "view.sky", "view.xray"})));
	buttons({"window.maximize"});
	return bar;
}

ui::WidgetBuilder SandboxApp::ViewportPanel() {
	// Barre de l'esquisse : outils de tracé, révolution, fin.
	static constexpr std::tuple<SketchToolKind, std::string_view, std::string_view> kSketchTools[] = {
		{SketchToolKind::Select, "select", "sandbox.select"}, {SketchToolKind::Line, "line", "sandbox.line"}, {SketchToolKind::Rectangle, "rectangle", "sandbox.rectangle"}, {SketchToolKind::Circle, "circle", "sandbox.circle"}};
	ui::WidgetBuilder sketch = ui::Row().Id("view.sketch").Class("toolbar").Height(kBarHeight).Shrink(0.f).Gap(3.f).Padding(math::Sides{10.f, 0.f, 8.f, 0.f}).AlignItems(ui::Align::Center).BindShown([this] { return m_editor.SketchMode(); });
	sketch.Child(ui::Text(ui::Tr("sandbox.sketch")).Bold().FontSize(12.5f).Color(m_ui->GetTheme().accent).Margin(math::Sides{0.f, 0.f, 6.f, 0.f}));
	for (const auto &[kind, svg, title] : kSketchTools)
		sketch.Child(ui::ToolButton(sdl3::filesystem::LocateResource(std::format("assets/icons/{}.svg", svg)).string(), true).Id(std::format("sketch.tool.{}", svg)).Width(30.f).Height(30.f).Shrink(0.f).Tooltip(ui::Tr(title))
						 .BindChecked([this, k = kind] { return m_editor.SketchMode() && m_editor.ActiveSketchTool() == k; }).OnClick([this, k = kind] { m_editor.SetSketchTool(k); }));
	sketch.Child(BarLine()).Child(CommandButton("sketch.revolve"));
	sketch.Child(ui::Text(ui::Tr("sandbox.sketch.help")).Class("muted").FontSize(12.f).Grow().MinWidth(0.f).Ellipsis().Margin(math::Sides{6.f, 0.f, 6.f, 0.f}));
	sketch.Child(ui::Button(ui::Tr("sandbox.sketch.finish")).Id("sketch.finish").Icon(Ico(MI::CHECK)).Class("small").Class("primary").OnClick([this] { m_editor.EndSketch(); }));
	return ui::Column().Id("panel.viewport").Grow().MinHeight(0.f).Children({
		ViewportBar(),
		std::move(sketch),
		ui::Row().Grow().MinHeight(0.f).AlignItems(ui::Align::Stretch).Children({
			ToolRail(),
			ui::Custom([this](ui::Context &u) {
				m_view = u.Remaining();
				m_viewShown = true;
				if (sdl3::Texture *tex = m_viewport.View())
					Canvas().Image(*tex, m_view);
				if (!Covered())
					HandleViewport(m_view);
				DrawViewportOverlay(m_view);
			}).Id("viewport.canvas").Grow().MinWidth(0.f),
		}),
	});
}

ui::WidgetBuilder SandboxApp::StatusBar() {
	const ui::Theme &th = m_ui->GetTheme();
	return ui::Row().Id("status").Class("statusbar").Height(kStatusHeight).Shrink(0.f).Gap(10.f).Padding(math::Sides{12.f, 0.f, 8.f, 0.f}).AlignItems(ui::Align::Center).Children({
		ui::Text("").Id("status.tool").BindText([this] { return m_statusTool; }).Bold().FontSize(12.f).Shrink(0.f).BindShown([this] { return !m_home; }),
		ui::Text("").Id("status.hint").BindText([this] { return m_statusHint; }).Class("muted").FontSize(12.f).Ellipsis().Grow().MinWidth(0.f),
		ui::Row().Class("chip").Id("status.measure").Height(20.f).Gap(5.f).Shrink(0.f).Padding(math::Sides{8.f, 0.f, 8.f, 0.f}).AlignItems(ui::Align::Center).Tooltip(ui::Tr("sandbox.measure.tip")).BindShown([this] { return !m_statusMeasure.empty(); }).Children({
			ui::ImageView(Ico(MI::STRAIGHTEN)).Class("muted").Width(13.f).Height(13.f),
			ui::Text("").Id("status.measure.text").BindText([this] { return m_statusMeasure; }).FontSize(12.f),
		}),
		ui::Text("").Id("status.scene").BindText([this] { return m_statusScene; }).Class("muted").FontSize(11.5f).Shrink(0.f),
		ui::Row().Class("status-item").Id("status.remote").Height(20.f).Gap(4.f).Shrink(0.f).Padding(math::Sides{6.f, 0.f, 6.f, 0.f}).AlignItems(ui::Align::Center).Tooltip(ui::Tr("sandbox.remote.status.hint")).BindShown([this] { return m_service->Running(); }).Children({
			ui::ImageView(Ico(MI::SENSORS)).Color(th.success).Width(14.f).Height(14.f),
			ui::Text("").BindText([this] { return ui::TrF("sandbox.remote.status", m_service->Clients()); }).FontSize(11.5f),
		}),
		ui::Row().Class("status-item").Id("status.language").Height(20.f).Gap(4.f).Shrink(0.f).Padding(math::Sides{6.f, 0.f, 6.f, 0.f}).AlignItems(ui::Align::Center).Cursor(sdl3::SystemCursor::POINTER).Tooltip(ui::Tr("sandbox.language")).DropMenu(LanguageItems()).Children({
			ui::ImageView(Ico(MI::LANGUAGE)).Class("muted").Width(14.f).Height(14.f).PassThrough(),
			ui::Text(ui::CurrentLanguage()).FontSize(11.5f).PassThrough(),
		}),
	});
}

// ── Panneaux ────────────────────────────────────────────────────────────────

ui::WidgetBuilder SandboxApp::MakePanel(std::string_view id) {
	m_panelKeys[std::string(id)] = PanelKey(id);
	const std::string name = "panel." + std::string(id);
	const auto page = [&](ui::WidgetBuilder body) { return Scrolling(name).Child(ui::Column().Gap(8.f).Padding(8.f).Child(std::move(body))); };
	if (id == "viewport")
		return ViewportPanel();
	if (id == "overlay")
		return BuildOverlayPanel().Id(name);
	if (id == "script")
		return BuildScriptPanel().Id(name);
	if (id == "image")
		return BuildImagePanel().Id(name);
	if (id == "entity")
		return BuildInspector().Id(name);
	if (id == "outliner")
		return BuildOutlinerPanel().Id(name);
	if (id == "materials")
		return BuildMaterialsPanel().Id(name);
	if (id == "files")
		return BuildExplorerPanel().Id(name);
	if (id == "assets")
		return BuildAssetsPanel().Id(name);
	if (id == "console")
		return BuildConsolePanel().Id(name);
	if (id == "commands")
		return BuildHistoryPanel().Id(name);
	if (id == "render")
		return page(BuildRenderPanel());
	if (id == "scenes")
		return page(BuildScenesPanel());
	return page(BuildTagsPanel());
}

uint64_t SandboxApp::PanelKey(std::string_view id) {
	const Document &doc = m_editor.Doc();
	ui::Signature key;
	key.Add(m_uiRevision);
	const auto selection = [&] {
		for (const EntityId e : m_editor.SelectedEntities())
			key.Add(e);
	};
	const auto script = [&] {
		std::string label;
		const auto [source, file] = EditedScript(&label);
		key.Add(label).Add(std::string_view(*file)).Add(m_scriptCheck).Add(m_scriptErrorLine);
		return std::string_view(*source);
	};
	if (id == "viewport")
		return key.Add(RailColumns()).value;
	if (id == "entity") {
		key.Add(doc.Revision()).Add(m_workspace == "overlay").Add(m_editor.Context()).Add(m_inspectorTab).Add(m_item2D).Add(m_paintTerrain).Add(m_soundFiles.size());
		selection();
		key.Add(m_editor.Selection().faces.size()).Add(m_editor.Selection().edges.size());
		for (const modeling::FaceId f : m_editor.Selection().faces)
			key.Add(f);
		for (const modeling::EdgeId e : m_editor.Selection().edges)
			key.Add(e);
		for (const uint32_t i : m_items2D)
			key.Add(i);
		if (m_inspectorTab == kScriptTab)
			key.Add(std::hash<std::string_view>{}(script()));
	} else if (id == "outliner") {
		key.Add(m_outlinerFilter).Add(m_editor.Context()).Add(m_collapsed.size()).Add(doc.Root().FaceCount());
		selection();
		for (const EntityId e : m_collapsed)
			key.Add(e);
		for (const Entity &e : doc.Entities())
			key.Add(e.id).Add(std::string_view(e.name)).Add(e.parent).Add(e.visible).Add(e.locked).Add(e.tag).Add(e.component).Add(e.model.FaceCount()).Add(e.modifiers.size()).Add(e.bodyId);
	} else if (id == "materials") {
		key.Add(m_editor.material).Add(doc.Materials().size()).Add(m_materialFilter).Add(doc.Revision());
	} else if (id == "render") {
		key.Add(int(doc.Render().engine)).Add(Rendering());
	} else if (id == "image") {
		key.Add(Rendering()).Add(m_picture.Empty());
	} else if (id == "tags") {
		for (const Tag &t : doc.Tags())
			key.Add(std::string_view(t.name)).Add(t.visible);
		for (const Entity &e : doc.Entities())
			key.Add(e.tag);
	} else if (id == "scenes") {
		for (const SceneView &v : doc.Views())
			key.Add(std::string_view(v.name)).Add(v.orthographic);
	} else if (id == "commands") {
		key.Add(m_editor.Undos().UndoCount()).Add(m_editor.Undos().RedoCount()).Add(doc.Revision());
	} else if (id == "console") {
		key.Add(m_log.size()).Add(m_logErrorsOnly);
		if (!m_log.empty())
			key.Add(m_log.back().text).Add(m_log.back().time);
	} else if (id == "assets") {
		key.Add(m_assetFilter).Add(m_assets.size()).Add(m_assetsFor).Add(m_path).Add(m_item2D);
		selection();
	} else if (id == "files") {
		key.Add(m_explorerDir).Add(m_explorerSel).Add(m_explorerFilter).Add(m_path).Add(m_item2D);
		for (const std::string &d : m_explorerOpen)
			key.Add(d);
		selection();
	} else if (id == "script") {
		// Seules les déclarations (class, fn) changent la liste « Structure ».
		std::string_view text = script();
		for (size_t at = 0; at <= text.size();) {
			const size_t end = std::min(text.find('\n', at), text.size());
			std::string_view line = text.substr(at, end - at);
			at = end + 1;
			line.remove_prefix(std::min(line.find_first_not_of(" \t"), line.size()));
			if (line.starts_with("fn ") || line.starts_with("class "))
				key.Add(line).Add(at);
		}
		key.Add(m_codeFontSize).Add(ScriptIdentity());
		for (const OpenFile &f : m_files)
			key.Add(f.path);
		for (const Entity &e : doc.Entities())
			if (!e.behavior.script.IsEmpty() || !e.behavior.scriptFile.IsEmpty())
				key.Add(e.id).Add(std::string_view(e.name));
		selection();
	} else if (id == "overlay") {
		key.Add(m_item2D != 0);
	}
	return key.value;
}

void SandboxApp::UpdatePanels() {
	for (const Side side : {Side::Left, Side::Center, Side::Right, Side::Bottom}) {
		if (m_maximized ? *m_maximized != side : !m_dock.Visible(side) && side != Side::Center)
			continue;
		const std::string id(m_dock.Active(side));
		if (id.empty() || m_panelKeys[id] == PanelKey(id))
			continue;
		(void)m_ui->Patch("panel." + id, MakePanel(id));
	}
}

// ── Image ───────────────────────────────────────────────────────────────────

uint64_t SandboxApp::ShellKey(float width, float height) const {
	ui::Signature key;
	key.Add(width).Add(height).Add(ui::I18n().Version()).Add(Maximized()).Add(m_game != nullptr).Add(m_home).Add(m_loading.load()).Add(m_workspaceIndex).Add(m_maximized ? int(*m_maximized) : -1);
	key.Add(m_palette.Version()).Add(m_entry.version).Add(bool(m_unsaved)).Add(m_showCatalog).Add(m_showShortcuts);
	for (size_t i = 0; i < size_t(Side::Count); ++i) {
		key.Add(m_dock.Visible(Side(i))).Add(m_dock.Active(Side(i)));
		for (const ui::DockTab &t : m_dock.Tabs(Side(i)))
			key.Add(t.id);
	}
	if (m_home)
		for (const std::string &r : m_recent)
			key.Add(r);
	if (m_showCatalog)
		key.Add(m_catalogFilter).Add(m_catalogSelected);
	if (m_showShortcuts) {
		key.Add(m_shortcutFilter).Add(m_shortcutCapture);
		for (const ui::KeyMap::Binding &b : m_keys.Bindings())
			key.Add(uint32_t(b.chord.key)).Add(b.chord.ctrl).Add(b.chord.shift).Add(b.chord.alt);
	}
	return key.value;
}

ui::WidgetBuilder SandboxApp::BuildShell(float width, float height) {
	const float bodyHeight = height - kTitleHeight - kStatusHeight;
	ui::WidgetBuilder middle = ui::Row().Grow().MinHeight(0.f).AlignItems(ui::Align::Stretch);
	if (m_game)
		middle.Child(ui::Custom([this](sdl3::Canvas &c, const sdl3::FRect &content) {
			m_view = content;
			if (sdl3::Texture *tex = m_viewport.View())
				c.Image(*tex, m_view);
			DrawGameHud(m_view);
		}).Id("game.view").Grow());
	else if (m_home)
		middle.Child(BuildHomePanel());
	else
		middle.Child(Activities()).Child(ui::Column().Id("dock").Grow().MinWidth(0.f).MinHeight(0.f).Child(Dock(width - kActivityWidth, bodyHeight)));
	ui::WidgetBuilder root = ui::Box().Id("root").Display(ui::Display::Stack).Width(width).Height(height);
	root.Child(ui::Column().Width(width).Height(height).Children({TitleBar(), std::move(middle), StatusBar()}));
	if (m_showCatalog)
		root.Child(BuildCatalogModal());
	if (m_showShortcuts)
		root.Child(BuildShortcutsModal());
	if (m_unsaved)
		root.Child(BuildUnsavedModal());
	if (m_loading.load())
		root.Child(BuildLoadingOverlay());
	if (m_palette.IsOpen())
		root.Child(m_palette.Build(m_ui->GetTheme(), width, height, ui::Tr("sandbox.search.action.placeholder"), ui::Tr("sandbox.no.command.found")));
	if (m_entry.open)
		root.Child(ui::EntryBubble(m_entry, m_ui->GetTheme()));
	return root;
}

void SandboxApp::OnRender(const sdl3::FRect &area, double) {
	for (const auto &action : std::exchange(m_later, {}))
		action();
	if (const auto run = m_palette.TakeChosen())
		run();
	m_viewShown = false;
	m_thumbnailBudget = 3;
	if (!m_game && !m_home) {
		// Onglet de travail : celui de la région centrale, sinon le premier affiché ailleurs.
		std::string_view work = m_dock.Active(m_maximized.value_or(Side::Center));
		for (const Side side : {Side::Left, Side::Right, Side::Bottom})
			if (!IsWorkTab(work) && !m_maximized && m_dock.Visible(side))
				work = m_dock.Active(side);
		if (IsWorkTab(work))
			m_workspace = std::string(work);
	}
	UpdateRender();
	UpdateStatusText();
	const bool rebuilt = m_ui->Rebuild(ShellKey(area.w, area.h), [&] { return BuildShell(area.w, area.h); });
	if (const uint64_t menus = MenuKey(); rebuilt)
		m_menuKey = menus;
	else if (menus != m_menuKey && !m_ui->PopupOpen()) {
		m_menuKey = menus;
		(void)m_ui->Patch("title.menu", MenuBar());
		if (m_ui->Find("view.bar"))
			(void)m_ui->Patch("view.bar", ViewportBar());
	}
	if (!m_game && !m_home)
		UpdatePanels();
	if (ui::Widget hint = m_ui->Find("status.hint"))
		hint.SetColor(m_statusError ? m_ui->GetTheme().danger : m_ui->GetTheme().textDim);
	m_viewportSheet = m_ui->Find("viewport.canvas");
	UpdateToolCursor();
	m_ui->Present(FrameSeconds(), area);
	ReadSplitters(area.w - kActivityWidth, area.h - kTitleHeight - kStatusHeight);
	static constexpr std::string_view kInteractive[] = {"title.menu", "title.tools"};
	SetFrameLayout(ui::FrameLayoutOf(*m_ui, area, "titlebar", kInteractive));
	SyncFields();	  // champs et couleurs modifiés pendant cette image
	SyncScriptText(); // texte des scripts repoussé vers le document
}

void SandboxApp::UpdateStatusText() {
	m_statusError = false;
	m_statusMeasure.clear();
	if (m_home) {
		m_statusHint = std::string(ui::Tr("sandbox.modeler.and.game.editor.open.a.project.to.start"));
		m_statusScene.clear();
		return;
	}
	if (m_game) {
		const math::FVector3 feet = m_game->PlayerFeet();
		m_statusTool = std::string(ui::Tr("sandbox.visit"));
		m_statusHint = ui::TrF("sandbox.visit.status", std::format("{:.0f}", m_game->Time()), std::format("{:.1f} ; {:.1f} ; {:.1f}", feet.x, feet.y, feet.z), m_game->ScriptCount());
	} else {
		const modeling::ToolPreview p = m_editor.Preview();
		const ToolKind tool = m_editor.EffectiveTool();
		if (m_navTool != Nav::None)
			m_statusTool = std::string(ui::Tr(m_navTool == Nav::Orbit ? "sandbox.orbit" : "sandbox.pan"));
		else if (m_editor.SketchMode())
			m_statusTool = std::format("{} · {}", ui::Tr("sandbox.sketch"), Shown(m_editor.SketchExtrudePending() ? "sandbox.extrusion" : SketchToolName(m_editor.ActiveSketchTool())));
		else
			m_statusTool = std::string(ui::Tr(modeling::ToolName(tool)));
		m_statusHint = Shown(!m_editor.Status().IsEmpty() ? std::string_view(m_editor.Status()) : std::string_view(p.hint));
		m_statusError = m_editor.StatusIsError();
		if (!m_editor.MeasureInput().IsEmpty())
			m_statusMeasure = std::string(m_editor.MeasureInput()) + "▏";
		else if (!p.measure.IsEmpty())
			m_statusMeasure = Shown(p.measure);
		else if (tool != ToolKind::SELECT && m_navTool == Nav::None)
			m_statusMeasure = std::string(ui::Tr(tool == ToolKind::RECTANGLE ? "sandbox.type.width.height" : "sandbox.type.a.dimension"));
	}
	const size_t groups = m_editor.SelectedEntities().size(), faces = m_editor.Selection().faces.size(), edges = m_editor.Selection().edges.size();
	const std::string rate = std::format("{:.0f}", Fps()), triangles = std::to_string(m_viewport.Stats().triangles);
	if (groups)
		m_statusScene = ui::TrF("sandbox.status.groups", groups, triangles, rate);
	else if (faces + edges)
		m_statusScene = ui::TrF("sandbox.status.faces", faces, edges, triangles, rate);
	else
		m_statusScene = ui::TrF("sandbox.status.scene", m_editor.Doc().Entities().size(), triangles, rate);
}

// ── Dialogues ───────────────────────────────────────────────────────────────

bool SandboxApp::Unsaved() const { return m_editor.Modified() || std::ranges::any_of(m_files, &OpenFile::Dirty); }

void SandboxApp::AskUnsaved(std::function<void()> then) {
	if (Unsaved())
		m_unsaved = std::move(then);
	else
		then();
}

ui::WidgetBuilder SandboxApp::BuildUnsavedModal() {
	ui::WidgetBuilder modal = ui::Modal().Id("modal.unsaved").Title(ui::Tr("sandbox.unsaved.title")).Width(480.f).Height(150.f).OnClose([this] { m_unsaved = nullptr; });
	std::string names = m_editor.Modified() ? m_docTitle : std::string();
	for (const OpenFile &f : m_files)
		if (f.Dirty())
			names += (names.empty() ? "" : ", ") + std::filesystem::path(f.path).filename().string();
	modal.Child(ui::Label(ui::TrF("sandbox.unsaved.text", names)).WordWrap().FontSize(13.f).Grow());
	modal.Child(ui::Row().Gap(8.f).Shrink(0.f).Children({
		ui::Button(ui::Tr("sandbox.cancel")).Id("unsaved.cancel").Class("small").OnClick([this] { m_unsaved = nullptr; }),
		ui::Spacer(),
		ui::Button(ui::Tr("sandbox.unsaved.discard")).Id("unsaved.discard").Class("small").Class("danger").OnClick([this] { m_later.push_back(std::exchange(m_unsaved, nullptr)); }),
		ui::Button(ui::Tr("sandbox.save")).Id("unsaved.save").Class("small").Class("primary").OnClick([this] {
			m_later.push_back([this, then = std::exchange(m_unsaved, nullptr)] {
				for (size_t i = 0; i < m_files.size(); ++i)
					if (m_files[i].Dirty()) {
						const int active = std::exchange(m_activeFile, int(i));
						const bool saved = SaveOpenFile();
						m_activeFile = active;
						if (!saved)
							return; // message déjà affiché, rien n'est perdu
					}
				if (!m_editor.Modified()) {
					then();
				} else if (m_path.empty()) {
					m_afterSave = then;
					SaveDocument(true);
				} else if (const Option<String> error = WriteDocument()) {
					Say(*error, Tone::Danger, 6.f);
				} else {
					then();
				}
			});
		}),
	}));
	return modal;
}

ui::WidgetBuilder SandboxApp::BuildLoadingOverlay() {
	return ui::Modal().Id("modal.loading").Title("").CloseButton(false).Width(320.f).Height(112.f).Child(ui::Row().Gap(14.f).AlignItems(ui::Align::Center).Grow().Children({
		ui::Spinner().Width(40.f).Height(40.f),
		ui::Label(m_loadingLabel).Grow().WordWrap().FontSize(14.f),
	}));
}

void SandboxApp::Leave() {
	SaveSettings();
	m_leaving = true;
	RequestQuit();
}

void SandboxApp::AskText(std::string_view title, std::string_view text, std::function<void(const std::string &)> done) {
	m_entry.Open(Shown(title), {{.label = {}, .text = std::string(text), .read = [](const std::string &s) { return ui::EntryReading{!s.empty(), {}}; }}}, {Ui().MouseX(), Ui().MouseY(), 2.f, 14.f},
				 [this, done = std::move(done)] { done(m_entry.fields[0].text); });
}

void SandboxApp::AskName(EntityId id) {
	if (const Entity *e = m_editor.Doc().Find(id))
		AskText("sandbox.rename", e->name, [this, id](const std::string &name) { EditEntity(id, "sandbox.rename", false, [&](Entity &t) { t.name = String(name); }); });
}

// ── Compositions liées au document ──────────────────────────────────────────

ui::WidgetBuilder SandboxApp::Card(std::string id, std::string_view title, MI icon, const std::function<ui::WidgetBuilder()> &body, std::string detail, std::vector<ui::WidgetBuilder> actions, bool dim) {
	const bool open = !m_closedCards.contains(id);
	return ui::Card({.id = id, .title = Shown(title), .icon = Ico(icon), .iconColor = m_ui->GetTheme().accent, .detail = std::move(detail), .open = open, .dim = dim, .actions = std::move(actions), .onToggle = [this, id] {
		if (!m_closedCards.erase(id))
			m_closedCards.insert(id);
		++m_uiRevision;
	}}, open ? body() : ui::Box());
}

ui::WidgetBuilder SandboxApp::SliderOf(std::string_view label, std::string undo, std::function<float *()> at, float lo, float hi, int decimals, std::string_view suffix) {
	return ui::PropertyRow(label, ui::Slider(lo, hi).BindValue([at] {
		const float *v = at();
		return v ? *v : 0.f;
	}, [this, at, undo = std::move(undo)](float v) {
		if (!at())
			return;
		if (!undo.empty())
			m_editor.Change(String(undo), true);
		*at() = v; // relu : l'annulation a pu déplacer le document
		if (!undo.empty())
			m_editor.Doc().Touch();
	}).ShowValue(decimals, suffix).Width(kControlWidth));
}

ui::WidgetBuilder SandboxApp::SwitchOf(std::string_view label, std::string undo, std::function<bool *()> at) {
	return ui::PropertyRow(label, ui::Switch().BindChecked([at] {
		const bool *v = at();
		return v && *v;
	}, [this, at, undo = std::move(undo)](bool on) {
		if (!at())
			return;
		if (!undo.empty())
			m_editor.Change(String(undo), false);
		*at() = on;
		if (!undo.empty())
			m_editor.Doc().Touch();
	}));
}

ui::WidgetBuilder SandboxApp::ChoiceOf(std::string_view label, std::vector<std::string> options, std::function<int()> get, std::function<void(int)> set) {
	return ui::PropertyRow(label, ui::ComboBox().Options(std::move(options)).BindIndex(std::move(get), std::move(set)).Width(kControlWidth).Height(26.f));
}

ui::WidgetBuilder SandboxApp::TextField(std::string id, uint64_t target, std::function<std::string()> get, std::function<void(const std::string &)> set, bool live) {
	auto [it, fresh] = m_texts.try_emplace(id);
	TextEntry &e = it->second;
	const std::string source = get();
	if (fresh || e.target != target || source != e.source)
		e.value = e.shown = e.source = source;
	e.target = target;
	e.get = std::move(get);
	e.set = std::move(set);
	e.live = live;
	ui::WidgetBuilder field = ui::LineEdit().Id(id).Bind(e.value).Height(28.f);
	if (!live) {
		const auto commit = [this, id] {
			TextEntry &t = m_texts[id];
			if (t.value == t.shown)
				return;
			t.set(t.value);
			t.value = t.shown = t.source = t.get(); // une valeur refusée laisse la place à celle du document
		};
		field.OnSubmit(commit).OnLoseFocus(commit);
	}
	return field;
}

ui::WidgetBuilder SandboxApp::ColorField(std::string id, std::string_view label, uint64_t target, std::function<modeling::Color()> get, std::function<void(modeling::Color)> set) {
	auto [it, fresh] = m_colors.try_emplace(id);
	ColorEntry &e = it->second;
	if (fresh || e.target != target)
		e.value = e.shown = ToGfx(get());
	e.target = target;
	e.get = std::move(get);
	e.set = std::move(set);
	const bool open = m_openColors.contains(id);
	ui::WidgetBuilder swatch = ui::Custom([&e](sdl3::Canvas &c, const sdl3::FRect &r) {
		c.FillRoundRect(r, 5.f, e.value);
		c.StrokeRoundRect(r, 5.f, sdl3::Rgba(255, 255, 255, 60));
	}).Id(id + ".swatch").Width(kControlWidth).Height(24.f).Cursor(sdl3::SystemCursor::POINTER).Tooltip(ui::Tr("sandbox.color.edit")).OnClick([this, id] {
		if (!m_openColors.erase(id))
			m_openColors.insert(id);
		++m_uiRevision;
	});
	ui::WidgetBuilder col = ui::Column().Gap(6.f).Child(ui::PropertyRow(label, std::move(swatch)));
	if (open)
		col.Child(ui::ColorPicker(id, e.value, 130.f));
	return col;
}

void SandboxApp::SyncFields() {
	for (auto &[id, e] : m_texts) {
		if (!m_ui->Find(id))
			continue;
		const std::string source = e.get();
		if (e.live && e.value != e.shown) {
			e.shown = e.value;
			e.set(e.value);
			e.source = e.get();
		} else if (source != e.source) { // changé ailleurs : annulation, requête, autre panneau
			e.value = e.shown = e.source = source;
		}
	}
	for (auto &[id, e] : m_colors) {
		if (!m_ui->Find(id + ".swatch"))
			continue;
		if (!(e.value == e.shown)) {
			e.shown = e.value;
			e.set(ToModel(e.value));
		} else {
			e.value = e.shown = ToGfx(e.get());
		}
	}
}

void SandboxApp::EditEntity(EntityId id, std::string_view undo, bool merge, const std::function<void(Entity &)> &edit) {
	if (!m_editor.Doc().Find(id))
		return;
	m_editor.Change(String(undo), merge);
	edit(*m_editor.Doc().Find(id));
	m_editor.Doc().Touch();
}

} // namespace sandbox
