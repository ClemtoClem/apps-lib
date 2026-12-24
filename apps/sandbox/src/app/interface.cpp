// interface.cpp — Interface retenue du sandbox : menus, barre d'outils, dock et
// barre d'état, construits une fois depuis la fabrique `ui::WidgetBuilder`
// (builder factory). Seule la structure change : le contenu des panneaux reste
// dessiné par le contexte immédiat, enveloppé dans des feuilles `ui::Custom`.
#include <algorithm>
#include <array>
#include <cctype>
#include <format>

#include <sdl3/io/filesystem.hpp>

#include "sandbox/app/sandbox_app.hpp"

namespace sandbox {

namespace {

using modeling::ToolKind;

constexpr float kMenuH = 30.f, kToolbarH = 42.f, kStatusH = 28.f;

/// Item de menu (champs de `ui::MenuItem` : libellé, raccourci, séparateur,
/// coche, état, groupe radio, action).
ui::MenuItem Item(std::string label, std::string shortcut, std::function<void()> action, bool checkable = false,
				  bool checked = false, std::string group = {}) {
	return ui::MenuItem{std::string(ui::Tr(label)), std::move(shortcut), false, checkable, checked, std::move(group), std::move(action)};
}
const ui::MenuItem kSep{"", "", true, false, false, "", nullptr};

/// Les dix outils du menu « Outils » (radio), dans l'ordre de la barre.
constexpr std::array<ToolKind, 10> kTools = {ToolKind::SELECT,   ToolKind::ERASER,   ToolKind::PAINT,	  ToolKind::MOVE, ToolKind::ROTATE,
											 ToolKind::SCALE,	 ToolKind::PUSH_PULL, ToolKind::FOLLOW_ME, ToolKind::OFFSET, ToolKind::TAPE};

} // namespace

// ── Menus ────────────────────────────────────────────────────────────────────

ui::WidgetBuilder SandboxApp::MakeMenus() {
	std::vector<ui::MenuItem> file = {
		Item("sandbox.new", ShortcutLabel("fichier.nouveau"), [this] { DispatchAction("fichier.nouveau"); }),
		Item("sandbox.open", ShortcutLabel("fichier.ouvrir"), [this] { DispatchAction("fichier.ouvrir"); }),
		Item("sandbox.save", ShortcutLabel("fichier.enregistrer"), [this] { DispatchAction("fichier.enregistrer"); }),
		Item("sandbox.save.as", ShortcutLabel("fichier.enregistrer_sous"), [this] { DispatchAction("fichier.enregistrer_sous"); }),
		kSep,
		Item("sandbox.home.projects", "", [this] { m_home = true; }),
		Item("sandbox.export.as.obj", "", [this] { ExportObj(); }),
		kSep,
		Item("sandbox.quit", ShortcutLabel("fichier.quitter"), [this] { DispatchAction("fichier.quitter"); }),
	};
	// Aligner / répartir les groupes sélectionnés (sous-menus d'Édition).
	ui::MenuItem alignMenu(std::string(ui::Tr("sandbox.align")), "", false, false, false, "", nullptr);
	alignMenu.children = {
		Item("sandbox.left.x", "", [this] { m_editor.AlignSelection(Align3D::Left); }),
		Item("sandbox.center.x", "", [this] { m_editor.AlignSelection(Align3D::CenterX); }),
		Item("sandbox.right.x", "", [this] { m_editor.AlignSelection(Align3D::Right); }),
		kSep,
		Item("sandbox.bottom.y", "", [this] { m_editor.AlignSelection(Align3D::Bottom); }),
		Item("sandbox.center.y", "", [this] { m_editor.AlignSelection(Align3D::CenterY); }),
		Item("sandbox.top.y", "", [this] { m_editor.AlignSelection(Align3D::Top); }),
		kSep,
		Item("sandbox.back.z", "", [this] { m_editor.AlignSelection(Align3D::Back); }),
		Item("sandbox.center.z", "", [this] { m_editor.AlignSelection(Align3D::CenterZ); }),
		Item("sandbox.front.z", "", [this] { m_editor.AlignSelection(Align3D::Front); }),
	};
	ui::MenuItem distributeMenu(std::string(ui::Tr("sandbox.distribute")), "", false, false, false, "", nullptr);
	distributeMenu.children = {
		Item("sandbox.along.x", "", [this] { m_editor.DistributeSelection(0); }),
		Item("sandbox.along.y", "", [this] { m_editor.DistributeSelection(1); }),
		Item("sandbox.along.z", "", [this] { m_editor.DistributeSelection(2); }),
	};
	std::vector<ui::MenuItem> edit = {
		Item("sandbox.undo", ShortcutLabel("edition.annuler"), [this] { DispatchAction("edition.annuler"); }),
		Item("sandbox.redo", ShortcutLabel("edition.retablir"), [this] { DispatchAction("edition.retablir"); }),
		kSep,
		Item("sandbox.select.all", ShortcutLabel("edition.tout_selectionner"), [this] { DispatchAction("edition.tout_selectionner"); }),
		Item("sandbox.deselect", ShortcutLabel("edition.echap"), [this] { m_editor.ClearSelection(); }),
		Item("sandbox.delete", ShortcutLabel("edition.effacer"), [this] { DispatchAction("edition.effacer"); }),
		kSep,
		Item("sandbox.group", ShortcutLabel("edition.grouper"), [this] { DispatchAction("edition.grouper"); }),
		Item("sandbox.explode", "", [this] { (void)m_editor.ExplodeSelection(); }),
		Item("sandbox.duplicate", ShortcutLabel("edition.dupliquer"), [this] { DispatchAction("edition.dupliquer"); }),
		Item("sandbox.duplicate.in.a.row.3.x", "", [this] { (void)m_editor.ArraySelection(3, 0); }),
		Item("sandbox.duplicate.in.a.row.5.y", "", [this] { (void)m_editor.ArraySelection(5, 1); }),
		Item("sandbox.duplicate.in.a.row.5.z", "", [this] { (void)m_editor.ArraySelection(5, 2); }),
		Item("sandbox.proxy.bounding.box", "", [this] { (void)m_editor.ProxySelection(); }),
		Item("sandbox.simplify.coplanar.faces", "", [this] { (void)m_editor.SimplifySelection(); }),
		Item("sandbox.bake.lighting.sun", "", [this] { (void)m_editor.BakeLighting(); }),
		Item("sandbox.remove.baked.lighting", "", [this] { m_editor.ClearBake(); }),
		kSep,
		Item("sandbox.check.model", "", [this] { CheckModel(); }),
		alignMenu,
		distributeMenu,
		Item("sandbox.open.group", "", [this] {
			if (m_editor.SelectedEntities().size() == 1)
				(void)m_editor.OpenGroup(m_editor.SelectedEntities().front());
		}),
		Item("sandbox.close.group", "", [this] { m_editor.CloseGroup(); }),
		kSep,
		Item("sandbox.make.component", "", [this] { (void)m_editor.MakeComponent(); }),
		Item("sandbox.make.unique", "", [this] { (void)m_editor.MakeUnique(); }),
	};
	std::vector<ui::MenuItem> view = {
		Item("sandbox.edges", "", [this] { m_display.edges = !m_display.edges; }, true, m_display.edges),
		Item("sandbox.axes", "", [this] { m_display.axes = !m_display.axes; }, true, m_display.axes),
		Item("sandbox.shadows", "", [this] { m_display.shadows = !m_display.shadows; }, true, m_display.shadows),
		Item("sandbox.sky", "", [this] { m_display.sky = !m_display.sky; }, true, m_display.sky),
		Item("sandbox.x.ray", "", [this] { m_display.xray = !m_display.xray; }, true, m_display.xray),
		kSep,
		Item("sandbox.structure.left", "", [this] { m_dock.Show(ui::DockLayout::Side::Left, !m_dock.Visible(ui::DockLayout::Side::Left)); }, true, m_dock.Visible(ui::DockLayout::Side::Left)),
		Item("sandbox.inspector.right", "", [this] { m_dock.Show(ui::DockLayout::Side::Right, !m_dock.Visible(ui::DockLayout::Side::Right)); }, true, m_dock.Visible(ui::DockLayout::Side::Right)),
		Item("sandbox.bottom.row", "", [this] { m_dock.Show(ui::DockLayout::Side::Bottom, !m_dock.Visible(ui::DockLayout::Side::Bottom)); }, true, m_dock.Visible(ui::DockLayout::Side::Bottom)),
		kSep,
		Item("sandbox.reset.layout", "", [this] { ResetLayout(); }),
	};
	std::vector<ui::MenuItem> camera = {
		Item("sandbox.iso",     ShortcutLabel("vue.iso"),     [this] { DispatchAction("vue.iso"); }),
		Item("sandbox.top",  ShortcutLabel("vue.dessus"),  [this] { DispatchAction("vue.dessus"); }),
		Item("sandbox.front",    ShortcutLabel("vue.face"),    [this] { DispatchAction("vue.face"); }),
		Item("sandbox.right",  ShortcutLabel("vue.droite"),  [this] { DispatchAction("vue.droite"); }),
		Item("sandbox.back", ShortcutLabel("vue.arriere"), [this] { DispatchAction("vue.arriere"); }),
		Item("sandbox.left",  ShortcutLabel("vue.gauche"),  [this] { DispatchAction("vue.gauche"); }),
		kSep,
		Item("sandbox.perspective", "", [this] { m_editor.camera.SetOrthographic(false); }, true, !m_editor.camera.Orthographic(), "projection"),
		Item("sandbox.parallel.projection", "", [this] { m_editor.camera.SetOrthographic(true); }, true, m_editor.camera.Orthographic(), "projection"),
		kSep,
		Item("sandbox.zoom.extents", ShortcutLabel("camera.zoom_etendu"), [this] { DispatchAction("camera.zoom_etendu"); }),
		Item("sandbox.add.scene", "", [this] {
			m_editor.Checkpoint("sandbox.add.scene");
			m_editor.Doc().Views().push_back(m_editor.camera.Save(String::Format("Scène {}", m_editor.Doc().Views().size() + 1)));
			ShowPanel("scenes");
		}),
	};
	std::vector<ui::MenuItem> draw = {
		Item("sandbox.line",     ShortcutLabel(ToolActionId(ToolKind::LINE)),      [this] { DispatchAction(ToolActionId(ToolKind::LINE)); }),
		Item("sandbox.rectangle", ShortcutLabel(ToolActionId(ToolKind::RECTANGLE)), [this] { DispatchAction(ToolActionId(ToolKind::RECTANGLE)); }),
		Item("sandbox.circle",    ShortcutLabel(ToolActionId(ToolKind::CIRCLE)),    [this] { DispatchAction(ToolActionId(ToolKind::CIRCLE)); }),
		Item("sandbox.polygon",  "", [this] { m_editor.SetTool(ToolKind::POLYGON); }),
		kSep,
	};
	// Blockout (« white box / grey box ») : primitives neutres insérées d'un clic.
	ui::MenuItem blockoutMenu(std::string(ui::Tr("sandbox.insert.primitive.blockout")), "", false, false, false, "", nullptr);
	blockoutMenu.children = {
		Item("sandbox.box",    "", [this] { (void)m_editor.InsertBlockout(BlockoutKind::Box); }),
		Item("sandbox.sphere",   "", [this] { (void)m_editor.InsertBlockout(BlockoutKind::Sphere); }),
		Item("sandbox.cylinder", "", [this] { (void)m_editor.InsertBlockout(BlockoutKind::Cylinder); }),
		Item("sandbox.pyramid", "", [this] { (void)m_editor.InsertBlockout(BlockoutKind::Pyramid); }),
		Item("sandbox.capsule",  "", [this] { (void)m_editor.InsertBlockout(BlockoutKind::Capsule); }),
		Item("sandbox.stairs", "", [this] { (void)m_editor.InsertBlockout(BlockoutKind::Stairs); }),
		Item("sandbox.arc",    "", [this] { (void)m_editor.InsertBlockout(BlockoutKind::Arch); }),
		Item("sandbox.ramp",    "", [this] { (void)m_editor.InsertBlockout(BlockoutKind::Ramp); }),
		kSep,
		Item("sandbox.human.figure.1.8.m", "", [this] { (void)m_editor.InsertBlockout(BlockoutKind::Human); }),
	};
	draw.push_back(std::move(blockoutMenu));
	std::vector<ui::MenuItem> tools;
	for (ToolKind k : kTools)
		tools.push_back(Item(modeling::ToolName(k), ShortcutLabel(ToolActionId(k)), [this, k] {
			DispatchAction(ToolActionId(k));
		}, true, m_editor.ToolKind() == k, "tool"));
	std::vector<ui::MenuItem> play = {
		Item("sandbox.play.walkthrough", ShortcutLabel("jeu.jouer"), [this] { DispatchAction("jeu.jouer"); }),
		Item("sandbox.stop", "Échap", [this] { StopGame(); }),
		kSep,
		Item("sandbox.behaviours.and.settings", "", [this] { ShowPanel("entity"); }),
	};
	std::vector<ui::MenuItem> help = {
		Item("sandbox.catalogue", "", [this] { m_showCatalog = true; }),
		Item("sandbox.keyboard.shortcuts", "", [this] { m_showShortcuts = true; }),
		Item("sandbox.about.sandbox", "", [this] { Ui().Notify("Sandbox 2 — modeleur à la SketchUp sur apps-lib (sdl3, SDL_GPU)", Theme().info, 5.f); }),
	};
	// Réglages généraux : raccourcis clavier, fractionnement automatique des fichiers volumineux.
	std::vector<ui::MenuItem> settings = {
		Item("sandbox.keyboard.shortcuts", "", [this] { m_showShortcuts = true; }),
		kSep,
		Item("sandbox.automatically.split.large.files", "", [this] { m_splitFiles = !m_splitFiles; SaveSettings(); }, true, m_splitFiles),
	};
	ui::MenuItem sizeMenu(std::string(ui::Tr("sandbox.maximum.file.size")), "", false, false, false, "", nullptr);
	sizeMenu.children = {
		Item("sandbox.50.mb",  "", [this] { m_splitMaxMb = 50; SaveSettings();  }, true, m_splitMaxMb == 50,  "split-size"),
		Item("sandbox.100.mb", "", [this] { m_splitMaxMb = 100; SaveSettings(); }, true, m_splitMaxMb == 100, "split-size"),
		Item("sandbox.250.mb", "", [this] { m_splitMaxMb = 250; SaveSettings(); }, true, m_splitMaxMb == 250, "split-size"),
		Item("sandbox.500.mb", "", [this] { m_splitMaxMb = 500; SaveSettings(); }, true, m_splitMaxMb == 500, "split-size"),
	};
	settings.push_back(std::move(sizeMenu));
	// Langue de l'interface (catalogues découverts dans apps/sandbox/i18n ou lang).
	ui::MenuItem languageMenu(std::string(ui::Tr("sandbox.language")), "", false, false, false, "", nullptr);
	for (const i18n::LanguageInfo &l : i18n::Languages())
		languageMenu.children.push_back(Item(std::string(l.name), "", [this, code = std::string(l.code)] { m_pendingLanguage = code; }, true,
											 ui::CurrentLanguage() == l.code, "language"));
	settings.push_back(kSep);
	settings.push_back(std::move(languageMenu));

	return ui::MenuBar().Id("menu").Menus({
		{std::string(ui::Tr("sandbox.file")),   std::move(file)},
		{std::string(ui::Tr("sandbox.edit")),   std::move(edit)},
		{std::string(ui::Tr("sandbox.view")), std::move(view)},
		{std::string(ui::Tr("sandbox.camera")),    std::move(camera)},
		{std::string(ui::Tr("sandbox.draw")),    std::move(draw)},
		{std::string(ui::Tr("sandbox.tools")),    std::move(tools)},
		{std::string(ui::Tr("sandbox.play")),       std::move(play)},
		{std::string(ui::Tr("sandbox.settings")),  std::move(settings)},
		{std::string(ui::Tr("sandbox.help")),      std::move(help)},
	}).Height(kMenuH).Background(Theme().title);
}

// ── Barre d'outils et barre d'état (contenu immédiat, enveloppé) ──────────────

ui::WidgetBuilder SandboxApp::MakeToolbar() {
	return ui::Custom([this](ui::Context &u) { DrawToolbar(u.Remaining()); }).Height(kToolbarH).Background(Theme().title);
}

ui::WidgetBuilder SandboxApp::MakeStatusBar() {
	return ui::Custom([this](ui::Context &u) { DrawStatus(u.Remaining()); }).Height(kStatusH);
}

// ── Dock et espaces de travail (inspirés du Studio de Voxelia) ─────────────────

std::vector<ui::DockTab> SandboxApp::PanelCatalog() const {
	using MI = ui::icons::MaterialIcons;
	const auto tab = [](std::string_view id, std::string_view title, MI icon) {
		return ui::DockTab{std::string(id), std::string(ui::Tr(title)), ui::icons::Codepoint(icon), false, false};
	};
	return {
		tab("outliner", "sandbox.structure", MI::ACCOUNT_TREE), tab("scenes", "sandbox.scenes", MI::PHOTO_CAMERA),
		tab("viewport", "sandbox.3d.view", MI::VIEW_IN_AR),		tab("overlay", "sandbox.2d.view", MI::BRUSH),
		tab("script", "sandbox.script", MI::CODE),				tab("entity", "sandbox.inspector", MI::TUNE),
		tab("materials", "sandbox.materials", MI::PALETTE),		tab("tags", "sandbox.tags", MI::LABEL),
		tab("files", "sandbox.files", MI::FOLDER),			tab("assets", "sandbox.assets", MI::PERM_MEDIA),
		tab("commands", "sandbox.commands", MI::HISTORY),		tab("console", "sandbox.console", MI::TERMINAL),
	};
}

std::vector<ui::DockWorkspace> SandboxApp::DefaultWorkspaces() {
	using MI = ui::icons::MaterialIcons;
	using ui::DockRegion;
	const auto ws = [](std::string id, std::string_view title, MI icon, std::string_view tip, ui::DockState layout) {
		return ui::MakeDockWorkspace(std::move(id), std::string(title), ui::icons::Codepoint(icon), std::string(tip), std::move(layout));
	};
	return {
		ws("modeling", "sandbox.modeling", MI::VIEW_IN_AR, "sandbox.3d.model.structure.inspector.materials.files",
		   {{DockRegion({"outliner", "scenes"}, "outliner", 270), DockRegion({"viewport", "overlay", "script"}, "viewport", 0),
			 DockRegion({"entity", "materials", "tags"}, "entity", 340), DockRegion({"files", "assets", "commands", "console"}, "files", 190)}}),
		ws("materials", "sandbox.materials", MI::PALETTE, "sandbox.materials.and.rendering.palette.textures",
		   {{DockRegion({"outliner", "tags"}, "outliner", 240), DockRegion({"viewport"}, "viewport", 0),
			 DockRegion({"materials", "entity"}, "materials", 380), DockRegion({"assets", "files"}, "assets", 210)}}),
		ws("scripting", "sandbox.script.play", MI::CODE, "sandbox.group.and.scene.scripts.walkthrough.console",
		   {{DockRegion({"files", "outliner"}, "files", 260), DockRegion({"script", "viewport"}, "script", 0),
			 DockRegion({"entity", "scenes"}, "entity", 340), DockRegion({"console", "commands"}, "console", 220)}}),
		ws("drawing", "sandbox.2d.layer", MI::BRUSH, "sandbox.2d.drawing.over.the.scene",
		   {{DockRegion({"outliner", "scenes"}, "outliner", 250), DockRegion({"overlay", "viewport"}, "overlay", 0),
			 DockRegion({"entity", "materials"}, "entity", 320), DockRegion({"assets", "console"}, "assets", 170, false)}}),
	};
}

std::filesystem::path SandboxApp::WorkspacesFile() { return std::filesystem::path(sdl3::filesystem::AppConfigFile("sandbox", "workspaces.json").c_str()); }

namespace {
constexpr int kWorkspacesVersion = 1;
} // namespace

void SandboxApp::LoadWorkspaces() {
	m_workspaces = DefaultWorkspaces();
	std::string active = m_workspaces.front().id;
	ui::LoadDockWorkspaces(WorkspacesFile(), m_workspaces, active, kWorkspacesVersion); // absent : défauts
	m_workspaceIndex = 0;
	for (size_t i = 0; i < m_workspaces.size(); ++i)
		if (m_workspaces[i].id == active)
			m_workspaceIndex = i;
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
	m_dock.Apply(m_workspaces[index].layout, PanelCatalog());
	CaptureLayout(); // persiste l'espace actif
}

void SandboxApp::ResetLayout() {
	if (m_workspaces.empty())
		return;
	m_workspaces[m_workspaceIndex].layout = m_workspaces[m_workspaceIndex].defaults;
	m_dock.Apply(m_workspaces[m_workspaceIndex].layout, PanelCatalog());
	CaptureLayout();
}

ui::WidgetBuilder SandboxApp::MakeWorkspaceBar() {
	// Espaces de travail (comme l'en-tête du Studio) : icône + nom, l'actif en surbrillance.
	ui::WidgetBuilder bar = ui::Row().Gap(2).AlignItems(ui::Align::Center).Padding(math::Sides(8.f, 2.f));
	for (size_t i = 0; i < m_workspaces.size(); ++i) {
		const ui::DockWorkspace &w = m_workspaces[i];
		bar.Child(ui::ToggleButton(ui::Tr(w.title)).Id("ws." + w.id).Class("workspace").Icon(w.icon).Selected(i == m_workspaceIndex)
					  .Tooltip(std::string(ui::Tr(w.tooltip))).Height(kMenuH - 4.f).OnClick([this, i] { m_pendingWorkspace = i; }));
	}
	return bar;
}

void SandboxApp::DrawDock(ui::Context &u, const sdl3::FRect &area) {
	m_dock.Draw(u, area, [this, &u](ui::DockLayout::Side, const sdl3::FRect &r, std::string_view id) { DrawPanel(u, id, r); });
}

void SandboxApp::DrawPanel(ui::Context &u, std::string_view id, const sdl3::FRect &r) {
	if (id == "viewport") { // vue 3D : rendu, navigation, surcouche d'inférence
		m_view = r;
		m_viewShown = true;
		if (sdl3::Texture *tex = m_viewport.View())
			Canvas().Image(*tex, m_view);
		HandleViewport(m_view);
		DrawViewportOverlay(m_view);
		return;
	}
	if (id == "overlay") // calque 2D
		return DrawOverlayEditor(r);
	if (id == "script") // éditeur de scripts pleine taille
		return DrawScriptWorkspace(r);
	if (id == "files") // explorateur de fichiers (déjà défilant)
		return DrawExplorer(r);
	// Panneaux en colonne (défilement vertical) : inspecteur, structure…
	m_inspecting = id == "entity";
	u.BeginScroll(std::format("panel-{}", id), r, {.axes = ui::ScrollAxes::Vertical});
	if (id == "entity")
		DrawEntityPanel();
	else if (id == "outliner")
		DrawOutliner();
	else if (id == "materials")
		DrawMaterials();
	else if (id == "tags")
		DrawTags();
	else if (id == "scenes")
		DrawScenes();
	else if (id == "commands")
		DrawCommands();
	else if (id == "assets")
		DrawAssets();
	else if (id == "console")
		DrawConsole();
	m_inspecting = false;
	u.EndScroll();
}

// ── Montage ──────────────────────────────────────────────────────────────────

void SandboxApp::BuildInterface() {
	SetNotificationOffset(kMenuH + kToolbarH + 12.f); // notifications sous les menus et la barre d'outils
	if (m_workspaces.empty())
		LoadWorkspaces();
	else // langue changée : titres des onglets retraduits, disposition conservée
		m_dock.Apply(m_dock.Capture(), PanelCatalog());
	m_ui->Root(ui::Column().Children({
		ui::Row().AlignItems(ui::Align::Center).Background(Theme().title).Children({MakeMenus().Grow(), MakeWorkspaceBar()}),
		MakeToolbar().Ref(m_toolbar),
		ui::Custom([this](ui::Context &u) { DrawDock(u, u.Remaining()); }).Grow().Ref(m_editorBody),
		// Corps alternatifs : partie à la première personne, et accueil.
		ui::Custom([this](sdl3::Canvas &c, const sdl3::FRect &content) {
			m_view = content;
			if (sdl3::Texture *tex = m_viewport.View())
				c.Image(*tex, m_view);
			DrawGameHud(m_view);
		}).Grow().Hidden().Ref(m_gameBody),
		ui::Custom([this](ui::Context &u) { DrawHome(u.Remaining()); }).Grow().Hidden().Ref(m_homeBody),
		MakeStatusBar().Ref(m_status),
	}));
}

void SandboxApp::SyncMenuChecks() {
	if (!m_ui)
		return;
	SyncMenuShortcuts();
	ui::Widget menu = m_ui->Find("menu");
	if (!menu || menu->menus.size() < 6)
		return;
	if (menu->menus.size() > 2 && menu->menus[2].items.size() > 8) {
		menu->menus[2].items[0].checked = m_display.edges;
		menu->menus[2].items[1].checked = m_display.axes;
		menu->menus[2].items[2].checked = m_display.shadows;
		menu->menus[2].items[3].checked = m_display.sky;
		menu->menus[2].items[4].checked = m_display.xray;
		menu->menus[2].items[6].checked = m_dock.Visible(ui::DockLayout::Side::Left);
		menu->menus[2].items[7].checked = m_dock.Visible(ui::DockLayout::Side::Right);
		menu->menus[2].items[8].checked = m_dock.Visible(ui::DockLayout::Side::Bottom);
	}
	if (menu->menus.size() > 3 && menu->menus[3].items.size() > 8) {
		menu->menus[3].items[7].checked = !m_editor.camera.Orthographic();
		menu->menus[3].items[8].checked = m_editor.camera.Orthographic();
	}
	if (menu->menus.size() > 5)
		for (size_t i = 0; i < kTools.size() && i < menu->menus[5].items.size(); ++i)
			menu->menus[5].items[i].checked = m_editor.ToolKind() == kTools[i];
	// Espace de travail actif (barre de l'en-tête).
	for (size_t i = 0; i < m_workspaces.size(); ++i)
		if (ui::Widget w = m_ui->Find("ws." + m_workspaces[i].id))
			w.SetChecked(i == m_workspaceIndex);
}

void SandboxApp::SyncMenuShortcuts() {
	if (!m_ui)
		return;
	ui::Widget menu = m_ui->Find("menu");
	if (!menu || menu->menus.size() < 6)
		return;
	const auto set = [&](size_t mi, size_t ii, std::string_view action) {
		if (mi < menu->menus.size() && ii < menu->menus[mi].items.size())
			menu->menus[mi].items[ii].shortcut = ShortcutLabel(action);
	};
	set(0, 0, "fichier.nouveau");
	set(0, 1, "fichier.ouvrir");
	set(0, 2, "fichier.enregistrer");
	set(0, 3, "fichier.enregistrer_sous");
	set(0, 8, "fichier.quitter");
	set(1, 0, "edition.annuler");
	set(1, 1, "edition.retablir");
	set(1, 3, "edition.tout_selectionner");
	set(1, 4, "edition.echap");
	set(1, 5, "edition.effacer");
	set(1, 7, "edition.grouper");
	set(1, 9, "edition.dupliquer");
	set(3, 0, "vue.iso");
	set(3, 1, "vue.dessus");
	set(3, 2, "vue.face");
	set(3, 3, "vue.droite");
	set(3, 4, "vue.arriere");
	set(3, 5, "vue.gauche");
	set(3, 10, "camera.zoom_etendu");
	set(4, 0, ToolActionId(ToolKind::LINE));
	set(4, 1, ToolActionId(ToolKind::RECTANGLE));
	set(4, 2, ToolActionId(ToolKind::CIRCLE));
	if (menu->menus.size() > 5)
		for (size_t i = 0; i < kTools.size() && i < menu->menus[5].items.size(); ++i)
			menu->menus[5].items[i].shortcut = ShortcutLabel(ToolActionId(kTools[i]));
	set(6, 0, "jeu.jouer");
}

void SandboxApp::SyncVisibility() {
	if (m_editorBody)
		m_editorBody->hidden = m_game || m_home;
	if (m_gameBody)
		m_gameBody->hidden = !m_game;
	if (m_homeBody)
		m_homeBody->hidden = !m_home;
	if (m_toolbar)
		m_toolbar->hidden = m_home;
	if (m_status)
		m_status->hidden = m_home;
}

} // namespace sandbox
