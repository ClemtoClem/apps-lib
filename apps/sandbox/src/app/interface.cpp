// interface.cpp — Interface du sandbox entièrement construite statiquement via le
// factory builder (`ui::WidgetBuilder`) : menus, barre d'espaces, barre d'outils,
// dock (splitters + onglets + panneaux), barre d'état, accueil et modales.
// Seuls les widgets visibles sont mis en page et dessinés ; les panneaux dont
// les données changent sont remplacés par un `Ui::Patch` ciblé, le reste de
// l'arbre (et son état : défilement, saisie, focus…) étant conservé.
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

std::string ToolTip(ToolKind k) {
	const char key = modeling::ToolShortcut(k);
	const std::string name(ui::Tr(modeling::ToolName(k)));
	if (key == ' ')
		return ui::TrArg("sandbox.space", name);
	return key ? std::format("{} ({})", name, char(std::toupper(static_cast<unsigned char>(key)))) : name;
}

const char *ToolIconName(ToolKind k) {
	switch (k) {
	case ToolKind::SELECT: return "select";
	case ToolKind::LINE: return "line";
	case ToolKind::RECTANGLE: return "rectangle";
	case ToolKind::CIRCLE: return "circle";
	case ToolKind::POLYGON: return "polygon";
	case ToolKind::PUSH_PULL: return "push_pull";
	case ToolKind::OFFSET: return "offset";
	case ToolKind::FOLLOW_ME: return "follow_me";
	case ToolKind::MOVE: return "move";
	case ToolKind::ROTATE: return "rotate";
	case ToolKind::SCALE: return "scale";
	case ToolKind::ERASER: return "eraser";
	case ToolKind::PAINT: return "paint";
	case ToolKind::TAPE: return "tape";
	}
	return "select";
}

/// Bouton d'outil de la barre (icône SVG teintée ou glyphe Material).
ui::WidgetBuilder ToolbarButton(std::string id, char32_t glyph, std::string_view tooltip) {
	return ui::ToolButton(glyph).Id(std::move(id)).Width(34.f).Height(34.f).Shrink(0.f).Tooltip(tooltip);
}
ui::WidgetBuilder ToolbarButton(std::string id, std::string_view svg, std::string_view tooltip) {
	const std::string path = sdl3::filesystem::LocateResource(std::string("assets/icons/") + std::string(svg) + ".svg").string();
	return ui::ToolButton(path, true).Id(std::move(id)).Width(34.f).Height(34.f).Shrink(0.f).Tooltip(tooltip);
}

ui::WidgetBuilder ToolbarSeparator() {
	return ui::Separator().Vertical().Width(6.f).Height(30.f).Shrink(0.f).Margin(math::Sides{3.f, 0.f, 3.f, 0.f});
}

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
	ui::MenuItem mirrorMenu(std::string(ui::Tr("sandbox.mirror")), "", false, false, false, "", nullptr);
	mirrorMenu.children = {
		Item("sandbox.mirror.x", "", [this] { (void)m_editor.MirrorSelection(0); }),
		Item("sandbox.mirror.y", "", [this] { (void)m_editor.MirrorSelection(1); }),
		Item("sandbox.mirror.z", "", [this] { (void)m_editor.MirrorSelection(2); }),
		kSep,
		Item("sandbox.mirror.copy.x", "", [this] { (void)m_editor.MirrorSelection(0, true); }),
		Item("sandbox.mirror.copy.y", "", [this] { (void)m_editor.MirrorSelection(1, true); }),
		Item("sandbox.mirror.copy.z", "", [this] { (void)m_editor.MirrorSelection(2, true); }),
	};
	ui::MenuItem boolMenu(std::string(ui::Tr("sandbox.boolean")), "", false, false, false, "", nullptr);
	boolMenu.children = {
		Item("sandbox.boolean.union", "", [this] { (void)m_editor.BooleanSelection(modeling::BooleanOp::Union); }),
		Item("sandbox.boolean.subtract", "", [this] { (void)m_editor.BooleanSelection(modeling::BooleanOp::Subtract); }),
		Item("sandbox.boolean.intersect", "", [this] { (void)m_editor.BooleanSelection(modeling::BooleanOp::Intersect); }),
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
		Item("sandbox.radial.array", "", [this] { (void)m_editor.RadialArraySelection(6, 1); }),
		mirrorMenu,
		boolMenu,
		Item("sandbox.loft", "", [this] { (void)m_editor.LoftSelection(); }),
		Item("sandbox.proxy.bounding.box", "", [this] { (void)m_editor.ProxySelection(); }),
		Item("sandbox.simplify.coplanar.faces", "", [this] { (void)m_editor.SimplifySelection(); }),
		Item("sandbox.bake.lighting.sun", "", [this] { (void)m_editor.BakeLighting(); }),
		Item("sandbox.bake.occlusion", "", [this] { (void)m_editor.BakeOcclusion(); }),
		Item("sandbox.remove.baked.lighting", "", [this] { m_editor.ClearBake(); }),
		kSep,
		Item("sandbox.fit.uv", "", [this] { m_editor.FitUvSelection(); }),
		Item("sandbox.reset.uv", "", [this] { m_editor.ResetUvSelection(); }),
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
		Item("sandbox.structure.left", "", [this] { m_dock.Show(ui::DockLayout::Side::Left, !m_dock.Visible(ui::DockLayout::Side::Left)); RequestDockRebuild(); }, true, m_dock.Visible(ui::DockLayout::Side::Left)),
		Item("sandbox.inspector.right", "", [this] { m_dock.Show(ui::DockLayout::Side::Right, !m_dock.Visible(ui::DockLayout::Side::Right)); RequestDockRebuild(); }, true, m_dock.Visible(ui::DockLayout::Side::Right)),
		Item("sandbox.bottom.row", "", [this] { m_dock.Show(ui::DockLayout::Side::Bottom, !m_dock.Visible(ui::DockLayout::Side::Bottom)); RequestDockRebuild(); }, true, m_dock.Visible(ui::DockLayout::Side::Bottom)),
		kSep,
		Item("sandbox.reset.layout", "", [this] { ResetLayout(); }),
	};
	std::vector<ui::MenuItem> camera = {
		Item("sandbox.iso", ShortcutLabel("vue.iso"), [this] { DispatchAction("vue.iso"); }),
		Item("sandbox.top", ShortcutLabel("vue.dessus"), [this] { DispatchAction("vue.dessus"); }),
		Item("sandbox.front", ShortcutLabel("vue.face"), [this] { DispatchAction("vue.face"); }),
		Item("sandbox.right", ShortcutLabel("vue.droite"), [this] { DispatchAction("vue.droite"); }),
		Item("sandbox.back", ShortcutLabel("vue.arriere"), [this] { DispatchAction("vue.arriere"); }),
		Item("sandbox.left", ShortcutLabel("vue.gauche"), [this] { DispatchAction("vue.gauche"); }),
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
		Item("sandbox.line", ShortcutLabel(ToolActionId(ToolKind::LINE)), [this] { DispatchAction(ToolActionId(ToolKind::LINE)); }),
		Item("sandbox.rectangle", ShortcutLabel(ToolActionId(ToolKind::RECTANGLE)), [this] { DispatchAction(ToolActionId(ToolKind::RECTANGLE)); }),
		Item("sandbox.circle", ShortcutLabel(ToolActionId(ToolKind::CIRCLE)), [this] { DispatchAction(ToolActionId(ToolKind::CIRCLE)); }),
		Item("sandbox.polygon", "", [this] { m_editor.SetTool(ToolKind::POLYGON); }),
		kSep,
	};
	ui::MenuItem blockoutMenu(std::string(ui::Tr("sandbox.insert.primitive.blockout")), "", false, false, false, "", nullptr);
	blockoutMenu.children = {
		Item("sandbox.box", "", [this] { (void)m_editor.InsertBlockout(BlockoutKind::Box); }),
		Item("sandbox.sphere", "", [this] { (void)m_editor.InsertBlockout(BlockoutKind::Sphere); }),
		Item("sandbox.cylinder", "", [this] { (void)m_editor.InsertBlockout(BlockoutKind::Cylinder); }),
		Item("sandbox.pyramid", "", [this] { (void)m_editor.InsertBlockout(BlockoutKind::Pyramid); }),
		Item("sandbox.capsule", "", [this] { (void)m_editor.InsertBlockout(BlockoutKind::Capsule); }),
		Item("sandbox.stairs", "", [this] { (void)m_editor.InsertBlockout(BlockoutKind::Stairs); }),
		Item("sandbox.arc", "", [this] { (void)m_editor.InsertBlockout(BlockoutKind::Arch); }),
		Item("sandbox.ramp", "", [this] { (void)m_editor.InsertBlockout(BlockoutKind::Ramp); }),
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
	std::vector<ui::MenuItem> settings = {
		Item("sandbox.keyboard.shortcuts", "", [this] { m_showShortcuts = true; }),
		kSep,
		Item("sandbox.automatically.split.large.files", "", [this] { m_splitFiles = !m_splitFiles; SaveSettings(); }, true, m_splitFiles),
	};
	ui::MenuItem sizeMenu(std::string(ui::Tr("sandbox.maximum.file.size")), "", false, false, false, "", nullptr);
	sizeMenu.children = {
		Item("sandbox.50.mb", "", [this] { m_splitMaxMb = 50; SaveSettings(); }, true, m_splitMaxMb == 50, "split-size"),
		Item("sandbox.100.mb", "", [this] { m_splitMaxMb = 100; SaveSettings(); }, true, m_splitMaxMb == 100, "split-size"),
		Item("sandbox.250.mb", "", [this] { m_splitMaxMb = 250; SaveSettings(); }, true, m_splitMaxMb == 250, "split-size"),
		Item("sandbox.500.mb", "", [this] { m_splitMaxMb = 500; SaveSettings(); }, true, m_splitMaxMb == 500, "split-size"),
	};
	settings.push_back(std::move(sizeMenu));
	ui::MenuItem languageMenu(std::string(ui::Tr("sandbox.language")), "", false, false, false, "", nullptr);
	for (const i18n::LanguageInfo &l : i18n::Languages())
		languageMenu.children.push_back(Item(std::string(l.name), "", [this, code = std::string(l.code)] { m_pendingLanguage = code; }, true,
											 ui::CurrentLanguage() == l.code, "language"));
	settings.push_back(kSep);
	settings.push_back(std::move(languageMenu));

	return ui::MenuBar().Id("menu").Menus({
		{std::string(ui::Tr("sandbox.file")), std::move(file)},
		{std::string(ui::Tr("sandbox.edit")), std::move(edit)},
		{std::string(ui::Tr("sandbox.view")), std::move(view)},
		{std::string(ui::Tr("sandbox.camera")), std::move(camera)},
		{std::string(ui::Tr("sandbox.draw")), std::move(draw)},
		{std::string(ui::Tr("sandbox.tools")), std::move(tools)},
		{std::string(ui::Tr("sandbox.play")), std::move(play)},
		{std::string(ui::Tr("sandbox.settings")), std::move(settings)},
		{std::string(ui::Tr("sandbox.help")), std::move(help)},
	}).Height(kMenuH).Background(Theme().title);
}

// ── Barre d'outils et barre d'état (constructeurs statiques) ─────────────────

ui::WidgetBuilder SandboxApp::MakeToolbar() {
	ui::WidgetBuilder bar = ui::Row().Id("toolbar").Height(kToolbarH).Background(Theme().title).AlignItems(ui::Align::Center).Gap(2.f)
								 .Padding(math::Sides{8.f, 4.f, 8.f, 4.f}).BindVisible(m_toolbarVisible);
	bar.Child(ToolbarButton("tb.new", icon::NewFile, ui::Tr("sandbox.new.ctrl.n")).OnClick([this] { NewDocument(); }));
	bar.Child(ToolbarButton("tb.open", ui::icons::Codepoint(ui::icons::MaterialIcons::FOLDER), ui::Tr("sandbox.open.ctrl.o")).OnClick([this] { OpenDocument(); }));
	bar.Child(ToolbarButton("tb.save", ui::icons::Codepoint(ui::icons::MaterialIcons::SAVE), ui::Tr("sandbox.save.ctrl.s")).OnClick([this] { SaveDocument(false); }));
	bar.Child(ToolbarSeparator());

	// Groupe « modélisation » (masqué sur les onglets Script / Vue 2D).
	ui::WidgetBuilder std = ui::Row().Id("tb.standard").AlignItems(ui::Align::Center).Gap(2.f);
	const auto toolButton = [&](ToolKind k) {
		ui::WidgetBuilder b = ToolbarButton("tb.tool." + std::to_string(int(k)), std::string_view(ToolIconName(k)), ToolTip(k))
								  .Selected(m_editor.ToolKind() == k && m_navTool == Nav::None)
								  .OnClick([this, k] { m_editor.SetTool(k); m_navTool = Nav::None; });
		std.Child(std::move(b));
	};
	// Groupes : sélection/peinture, dessin, modification, transformation, mesure.
	toolButton(ToolKind::SELECT);
	toolButton(ToolKind::ERASER);
	toolButton(ToolKind::PAINT);
	std.Child(ToolbarSeparator());
	toolButton(ToolKind::LINE);
	toolButton(ToolKind::RECTANGLE);
	toolButton(ToolKind::CIRCLE);
	toolButton(ToolKind::POLYGON);
	std.Child(ToolbarSeparator());
	toolButton(ToolKind::PUSH_PULL);
	toolButton(ToolKind::FOLLOW_ME);
	toolButton(ToolKind::OFFSET);
	std.Child(ToolbarSeparator());
	toolButton(ToolKind::MOVE);
	toolButton(ToolKind::ROTATE);
	toolButton(ToolKind::SCALE);
	std.Child(ToolbarSeparator());
	toolButton(ToolKind::TAPE);
	std.Child(ToolbarSeparator());
	std.Child(ToolbarButton("tb.nav.orbit", std::string_view("orbit"), ui::Tr("sandbox.orbit.o.or.drag.with.the.mouse.wheel"))
				 .Selected(m_navTool == Nav::Orbit).OnClick([this] { m_navTool = m_navTool == Nav::Orbit ? Nav::None : Nav::Orbit; }));
	std.Child(ToolbarButton("tb.nav.pan", std::string_view("pan"), ui::Tr("sandbox.pan.h.or.shift.wheel.drag"))
				 .Selected(m_navTool == Nav::Pan).OnClick([this] { m_navTool = m_navTool == Nav::Pan ? Nav::None : Nav::Pan; }));
	std.Child(ToolbarButton("tb.zoom.extents", std::string_view("zoom_extents"), ui::Tr("sandbox.zoom.extents.shift.z"))
				 .OnClick([this] { m_editor.camera.ZoomExtents(m_editor.Doc().Bounds(), m_viewport.Aspect()); }));
	std.Child(ToolbarSeparator());
	std.Child(ui::Button(std::string(ui::Tr("sandbox.iso"))).Id("tb.view.iso").Height(30.f).OnClick([this] { SetView(StandardView::Iso); }));
	std.Child(ui::Button(std::string(ui::Tr("sandbox.top"))).Id("tb.view.top").Height(30.f).OnClick([this] { SetView(StandardView::Top); }));
	std.Child(ui::Button(std::string(ui::Tr("sandbox.front"))).Id("tb.view.front").Height(30.f).OnClick([this] { SetView(StandardView::Front); }));
	std.Child(ui::Button(std::string(ui::Tr("sandbox.right"))).Id("tb.view.right").Height(30.f).OnClick([this] { SetView(StandardView::Right); }));
	std.Child(ui::Button(std::string(ui::Tr("sandbox.parallel"))).Id("tb.projection").Height(30.f)
				 .OnClick([this] { m_editor.camera.SetOrthographic(!m_editor.camera.Orthographic()); }));
	std.Child(ToolbarSeparator());
	std.Child(ToolbarButton("tb.group", icon::Group, ui::Tr("sandbox.group.ctrl.g")).OnClick([this] { (void)m_editor.GroupSelection(); }));
	std.Child(ToolbarButton("tb.explode", icon::Explode, ui::Tr("sandbox.explode.group")).OnClick([this] { (void)m_editor.ExplodeSelection(); }));
	std.Child(ToolbarSeparator());
	std.Child(ToolbarButton("tb.shadows", ui::icons::Codepoint(ui::icons::MaterialIcons::WB_SUNNY), ui::Tr("sandbox.shadows"))
				 .Selected(m_display.shadows).OnClick([this] { m_display.shadows = !m_display.shadows; }));
	std.Child(ToolbarButton("tb.xray", icon::XRay, ui::Tr("sandbox.x.ray")).Selected(m_display.xray).OnClick([this] { m_display.xray = !m_display.xray; }));
	bar.Child(std::move(std));
	bar.Child(BuildScriptToolsRow().Id("tb.script").Height(kToolbarH - 8.f).BindVisible(m_scriptToolsVisible));
	bar.Child(BuildOverlayToolsRow().Id("tb.overlay").Height(kToolbarH - 8.f).BindVisible(m_overlayToolsVisible));
	bar.Child(ToolbarSeparator());
	bar.Child(ToolbarButton("tb.play", ui::icons::Codepoint(ui::icons::MaterialIcons::PLAY_ARROW), ui::Tr("sandbox.play.walkthrough.f5"))
				 .OnClick([this] { m_game ? StopGame() : StartGame(); }));
	bar.Child(ToolbarSeparator());
	bar.Child(ToolbarButton("tb.undo", ui::icons::Codepoint(ui::icons::MaterialIcons::UNDO), ui::Tr("sandbox.undo.ctrl.z")).OnClick([this] { (void)m_editor.Undo(); }));
	bar.Child(ToolbarButton("tb.redo", ui::icons::Codepoint(ui::icons::MaterialIcons::REDO), ui::Tr("sandbox.redo.ctrl.y")).OnClick([this] { (void)m_editor.Redo(); }));
	bar.Child(ToolbarSeparator());
	bar.Child(ToolbarButton("tb.help", ui::icons::Codepoint(ui::icons::MaterialIcons::HELP_OUTLINE), ui::Tr("sandbox.tools.and.features.catalogue"))
				 .OnClick([this] { m_showCatalog = true; }));
	return bar;
}

ui::WidgetBuilder SandboxApp::MakeStatusBar() {
	return ui::Row().Id("status").Height(kStatusH).Background(Theme().title).AlignItems(ui::Align::Center).Gap(10.f)
		.Padding(math::Sides{8.f, 0.f, 8.f, 0.f}).BindVisible(m_statusVisible)
		.Children({
			ui::Label("").Id("status.tool").Bind(m_statusTool).Bold().FontSize(13.f),
			ui::Label("").Id("status.hint").Bind(m_statusHint).Grow().Ellipsis().FontSize(13.f),
			ui::Label("").Id("status.measure").Bind(m_statusMeasure).Width(212.f).Height(kStatusH - 6.f).Padding(math::Sides{8.f, 4.f, 8.f, 4.f})
				.Background(Theme().widget).BorderRadius(math::Corners(4.f)).Ellipsis().FontSize(12.f),
		});
}

// ── Dock statique (splitters + onglets + panneau actif) ─────────────────────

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
	RequestDockRebuild();
}

void SandboxApp::ResetLayout() {
	if (m_workspaces.empty())
		return;
	m_workspaces[m_workspaceIndex].layout = m_workspaces[m_workspaceIndex].defaults;
	m_dock.Apply(m_workspaces[m_workspaceIndex].layout, PanelCatalog());
	CaptureLayout();
	RequestDockRebuild();
}

void SandboxApp::MoveDockTab(std::string_view id, ui::DockLayout::Side to) {
	const auto from = m_dock.Find(id);
	if (from == ui::DockLayout::Side::Count || from == to)
		return;
	const ui::DockTab *found = nullptr;
	std::vector<ui::DockTab> src = m_dock.Tabs(from);
	for (const ui::DockTab &t : src)
		if (t.id == id)
			found = &t;
	if (!found)
		return;
	ui::DockTab movedTab = *found;
	src.erase(std::remove_if(src.begin(), src.end(), [&](const ui::DockTab &t) { return t.id == id; }), src.end());
	m_dock.SetTabs(from, std::move(src));
	std::vector<ui::DockTab> dst = m_dock.Tabs(to);
	dst.push_back(std::move(movedTab));
	m_dock.SetTabs(to, std::move(dst));
	m_dock.Show(to, true);
	m_dock.Activate(to, id);
	CaptureLayout();
	RequestDockRebuild();
}

ui::WidgetBuilder SandboxApp::MakeWorkspaceBar() {
	ui::WidgetBuilder bar = ui::Row().Gap(2).AlignItems(ui::Align::Center).Padding(math::Sides(8.f, 2.f));
	for (size_t i = 0; i < m_workspaces.size(); ++i) {
		const ui::DockWorkspace &w = m_workspaces[i];
		bar.Child(ui::ToggleButton(ui::Tr(w.title)).Id("ws." + w.id).Class("workspace").Icon(w.icon).Selected(i == m_workspaceIndex)
					  .Tooltip(std::string(ui::Tr(w.tooltip))).Height(kMenuH - 4.f).OnClick([this, i] { m_pendingWorkspace = i; }));
	}
	return bar;
}

ui::WidgetBuilder SandboxApp::MakePanel(std::string_view id) {
	const std::string sid(id);
	if (id == "viewport") {
		return ui::Custom([this](ui::Context &u) {
			const sdl3::FRect r = u.Remaining();
			m_view = r;
			m_viewShown = true;
			if (sdl3::Texture *tex = m_viewport.View())
				Canvas().Image(*tex, m_view);
			HandleViewport(m_view);
			DrawViewportOverlay(m_view);
		}).Id("panel.viewport").Grow().Ref(m_viewportSheet);
	}
	if (id == "overlay") {
		return ui::Custom([this](ui::Context &u) {
			const sdl3::FRect r = u.Remaining();
			DrawOverlayEditor(r);
		}).Id("panel.overlay").Grow();
	}
	if (id == "script")
		return BuildScriptWorkspacePanel().Id("panel.script").Grow();
	// Panneaux défilants : inspecteur, structure, matériaux, ressources…
	ui::WidgetBuilder body;
	if (id == "entity")
		body = BuildEntityPanelWidget();
	else if (id == "outliner")
		body = BuildOutlinerPanel();
	else if (id == "materials")
		body = BuildMaterialsPanel();
	else if (id == "tags")
		body = BuildTagsPanelWidget();
	else if (id == "scenes")
		body = BuildScenesPanelWidget();
	else if (id == "commands")
		body = BuildCommandsPanelWidget();
	else if (id == "assets")
		body = BuildAssetsPanel();
	else if (id == "console")
		body = BuildConsolePanelWidget();
	else if (id == "files")
		body = BuildExplorerPanel();
	return ui::Scroll().Id("panel." + sid).Grow().Padding(8.f).Child(std::move(body));
}

ui::WidgetBuilder SandboxApp::MakeDock() {
	using Side = ui::DockLayout::Side;
	const auto region = [&](Side side) -> ui::WidgetBuilder {
		const auto &tabs = m_dock.Tabs(side);
		const std::string active = std::string(m_dock.Active(side));
		ui::WidgetBuilder strip = ui::Row().Gap(1.f).Padding(math::Sides{4.f, 3.f, 4.f, 3.f}).Background(Theme().title).AlignItems(ui::Align::Center);
		for (const ui::DockTab &t : tabs) {
			const bool on = t.id == active;
			strip.Child(ui::ToggleButton(t.title).Id("tab." + t.id).Class("docktab").Icon(t.icon).Selected(on).Height(25.f).FontSize(12.f)
							.Tooltip(t.title).Draggable(t.id).OnClick([this, side, id = t.id] {
								m_dock.Activate(side, id);
								if (id == "viewport" || id == "overlay" || id == "script")
									m_workspace = id;
								RequestDockRebuild();
							}));
		}
		ui::WidgetBuilder content = active.empty() ? ui::Box() : MakePanel(active);
		return ui::Column().Grow().OverflowX(ui::Overflow::Hidden).OverflowY(ui::Overflow::Hidden)
			.DropTarget([this, side](std::string payload) { MoveDockTab(payload, side); })
			.Children({std::move(strip), ui::Box().Grow().OverflowX(ui::Overflow::Hidden).OverflowY(ui::Overflow::Hidden).Child(std::move(content))});
	};
	ui::WidgetBuilder area = region(Side::Center);
	if (m_dock.Visible(Side::Right))
		area = ui::Splitter().Id("dock.split.right").FlexDirection(ui::FlexDirection::Row).Bind(m_dockRatioRight).Grow()
				   .Children({std::move(area), region(Side::Right)});
	if (m_dock.Visible(Side::Left))
		area = ui::Splitter().Id("dock.split.left").FlexDirection(ui::FlexDirection::Row).Bind(m_dockRatioLeft).Grow()
				   .Children({region(Side::Left), std::move(area)});
	if (m_dock.Visible(Side::Bottom))
		area = ui::Splitter().Id("dock.split.bottom").FlexDirection(ui::FlexDirection::Column).Bind(m_dockRatioBottom).Grow()
				   .Children({std::move(area), region(Side::Bottom)});
	return area.Id("dock").Grow().BindVisible(m_editorVisible);
}

// ── Mise à jour ciblée des panneaux ─────────────────────────────────────────

uint64_t SandboxApp::PanelKey(std::string_view id) {
	uint64_t sig = 1469598103934665603ull;
	const auto add = [&sig](uint64_t x) { sig = (sig ^ x) * 1099511628211ull; };
	const auto addStr = [&add](std::string_view sv) {
		add(uint64_t(sv.size()));
		for (char ch : sv)
			add(uint64_t(static_cast<unsigned char>(ch)));
	};
	const auto addHash = [&add](const auto &v) { add(uint64_t(std::hash<std::decay_t<decltype(v)>>{}(v))); };
	const auto addInt = [&add](auto v) { add(uint64_t(int64_t(v))); };
	const Document &doc = m_editor.Doc();
	if (id != "script" && id != "viewport")
		add(doc.Revision());
	if (id == "entity") {
		addStr(m_workspace);
		addInt(m_editor.Context());
		addHash(m_lockRatio);
		addInt(int(m_display.quality));
		addInt(m_display.triangleBudget);
		for (EntityId e : m_editor.SelectedEntities())
			add(e);
		for (modeling::FaceId f : m_editor.Selection().faces)
			add(f);
		for (modeling::EdgeId e : m_editor.Selection().edges)
			add(~e);
		addStr(m_scriptCheck);
		addInt(m_scriptErrorLine);
		addStr(m_paramsKey);
		addInt(m_item2D);
		addInt(m_paintTerrain);
		addStr(m_newTag);
		if (m_workspace != "overlay" && m_editor.SelectedEntities().size() == 1)
			if (const Entity *e = doc.Find(m_editor.SelectedEntities().front())) {
				addInt(e->visible);
				addInt(e->locked);
				addStr(e->name.c_str());
			}
	} else if (id == "outliner") {
		addStr(m_outlinerFilter);
		addInt(m_editor.Context());
		for (EntityId e : m_editor.SelectedEntities())
			add(e);
		for (EntityId e : m_collapsed)
			add(e);
	} else if (id == "materials") {
		add(m_editor.material);
		add(doc.Materials().size());
		for (const modeling::Material &m : doc.Materials()) {
			addStr(m.name.c_str());
			addInt(int(m.kind));
			addHash(m.color.r);
			addHash(m.color.g);
			addHash(m.color.b);
			addHash(m.textureScale);
		}
	} else if (id == "tags") {
		add(doc.Tags().size());
		for (const Tag &t : doc.Tags()) {
			addStr(t.name.c_str());
			addInt(t.visible);
		}
		for (const Entity &e : doc.Entities())
			addInt(e.tag);
	} else if (id == "scenes") {
		add(doc.Views().size());
		for (const SceneView &v : doc.Views()) {
			addStr(v.name.c_str());
			addInt(v.orthographic);
		}
	} else if (id == "commands") {
		add(m_editor.Undos().UndoCount());
		add(m_editor.Undos().RedoCount());
	} else if (id == "console") {
		add(m_log.size());
		addInt(m_logErrorsOnly);
		if (!m_log.empty())
			addStr(m_log.back().text);
	} else if (id == "assets") {
		addStr(m_assetFilter);
		add(m_assets.size());
		addStr(m_path);
		for (const Asset &a : m_assets)
			addStr(a.path);
		if (m_editor.SelectedEntities().size() == 1)
			add(m_editor.SelectedEntities().front());
		addHash(m_importScale);
	} else if (id == "files") {
		addStr(m_explorerDir);
		addStr(m_explorerSel);
		addStr(m_explorerFilter);
		addStr(m_path);
		for (const std::string &d : m_explorerOpen)
			addStr(d);
		if (m_editor.SelectedEntities().size() == 1)
			add(m_editor.SelectedEntities().front());
	} else if (id == "script") {
		addStr(m_scriptCheck);
		addInt(m_scriptErrorLine);
		addHash(m_codeFontSize);
		addInt(m_activeFile);
		add(m_files.size());
		std::string label;
		const auto [source, file] = EditedScript(&label);
		addStr(label);
		addStr(file->c_str());
		for (const OpenFile &f : m_files) {
			addStr(f.path);
			addInt(f.Dirty());
		}
		// Seules les déclarations (class / fn) reconstruisent la liste « Structure ».
		std::string_view text = *source;
		for (size_t at = 0; at <= text.size();) {
			const size_t end = std::min(text.find('\n', at), text.size());
			std::string_view line = text.substr(at, end - at);
			at = end + 1;
			while (!line.empty() && (line.front() == ' ' || line.front() == '\t'))
				line.remove_prefix(1);
			if (line.starts_with("fn ") || line.starts_with("class "))
				addStr(line);
		}
		for (EntityId e : m_editor.SelectedEntities())
			add(e);
	} else if (id == "overlay") {
		addInt(m_item2D);
		addInt(m_paintTerrain);
		addHash(m_overlaySnap);
		add(m_items2D.size());
	}
	return sig;
}
void SandboxApp::UpdatePanels() {
	if (!m_ui || m_home || m_game)
		return;
	static constexpr std::array<std::string_view, 12> kPanels = {"entity", "outliner", "materials", "tags", "scenes", "commands",
																"console", "assets", "files", "script", "overlay", "viewport"};
	for (std::string_view id : kPanels) {
		const std::string key = "panel." + std::string(id);
		if (!m_ui->Find(key))
			continue;
		const uint64_t sig = PanelKey(id);
		auto it = m_panelKeys.find(key);
		if (it != m_panelKeys.end() && it->second == sig)
			continue;
		if (id == "viewport")
			continue; // canevas : jamais reconstruit (état de navigation conservé)
		if (m_ui->Patch(key, MakePanel(id)))
			m_panelKeys[key] = sig;
	}
}

// ── Montage ──────────────────────────────────────────────────────────────────

void SandboxApp::BuildInterface() {
	SetNotificationOffset(kMenuH + kToolbarH + 12.f); // notifications sous les menus et la barre d'outils
	if (m_workspaces.empty())
		LoadWorkspaces();
	else // langue changée : titres des onglets retraduits, disposition conservée
		m_dock.Apply(m_dock.Capture(), PanelCatalog());
	m_homeVisible = m_home;
	m_homeKeyData = {};
	m_panelKeys.clear();
	ui::WidgetBuilder root = ui::Box().Id("root").Display(ui::Display::Stack).Width(ui::Length::Pct(100.f)).Height(ui::Length::Pct(100.f));
	ui::WidgetBuilder main = ui::Column().Id("main").Width(ui::Length::Pct(100.f)).Height(ui::Length::Pct(100.f)).Children({
		ui::Row().Id("menurow").AlignItems(ui::Align::Center).Background(Theme().title).Children({MakeMenus().Grow(), MakeWorkspaceBar()}),
		MakeToolbar(),
		MakeDock(),
		ui::Custom([this](sdl3::Canvas &c, const sdl3::FRect &content) {
			m_view = content;
			if (sdl3::Texture *tex = m_viewport.View())
				c.Image(*tex, m_view);
			DrawGameHud(m_view);
		}).Id("gameBody").Grow().BindVisible(m_gameVisible),
		ui::Box().Id("homeBody").Grow().BindVisible(m_homeVisible),
		MakeStatusBar(),
	});
	root.Child(std::move(main));
	if (m_showCatalog)
		root.Child(BuildCatalogModal());
	if (m_showShortcuts)
		root.Child(BuildShortcutsModal());
	if (m_loading.load())
		root.Child(BuildLoadingOverlay());
	m_ui->Root(std::move(root));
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

void SandboxApp::SyncToolbar() {
	if (!m_ui)
		return;
	const bool editing = !m_game && !m_home;
	const bool scriptTab = editing && m_workspace == "script";
	const bool overlayTab = editing && m_workspace == "overlay";
	m_scriptToolsVisible = scriptTab;
	m_overlayToolsVisible = overlayTab;
	m_toolbarVisible = !m_home;
	m_statusVisible = !m_home;
	m_editorVisible = !m_game && !m_home;
	m_gameVisible = m_game != nullptr;
	if (ui::Widget w = m_ui->Find("tb.standard"))
		w.SetVisible(editing && !scriptTab && !overlayTab);
	for (modeling::ToolKind k : modeling::ALL_TOOLS)
		if (ui::Widget w = m_ui->Find("tb.tool." + std::to_string(int(k))))
			w.SetChecked(m_editor.ToolKind() == k && m_navTool == Nav::None);
	if (ui::Widget w = m_ui->Find("tb.nav.orbit"))
		w.SetChecked(m_navTool == Nav::Orbit);
	if (ui::Widget w = m_ui->Find("tb.nav.pan"))
		w.SetChecked(m_navTool == Nav::Pan);
	if (ui::Widget w = m_ui->Find("tb.projection"))
		w.SetText(std::string(ui::Tr(m_editor.camera.Orthographic() ? "sandbox.parallel" : "sandbox.perspective")));
	if (ui::Widget w = m_ui->Find("tb.shadows"))
		w.SetChecked(m_display.shadows);
	if (ui::Widget w = m_ui->Find("tb.xray"))
		w.SetChecked(m_display.xray);
	if (ui::Widget w = m_ui->Find("tb.group"))
		w.SetEnabled(!m_editor.Selection().IsEmpty() && m_editor.Context() == kRootId);
	if (ui::Widget w = m_ui->Find("tb.explode"))
		w.SetEnabled(!m_editor.SelectedEntities().empty());
	if (ui::Widget w = m_ui->Find("tb.undo")) {
		w.SetEnabled(m_editor.Undos().CanUndo());
		w.SetTooltip(m_editor.Undos().CanUndo() ? ui::TrArg("sandbox.undo.ctrl.z", m_editor.Undos().UndoLabel().c_str()) : std::string(ui::Tr("sandbox.undo")));
	}
	if (ui::Widget w = m_ui->Find("tb.redo"))
		w.SetEnabled(m_editor.Undos().CanRedo());
	if (ui::Widget w = m_ui->Find("tb.play")) {
		w.SetIcon(ui::icons::Codepoint(m_game ? ui::icons::MaterialIcons::STOP : ui::icons::MaterialIcons::PLAY_ARROW));
		w.SetTooltip(std::string(ui::Tr(m_game ? "sandbox.stop.walkthrough.esc" : "sandbox.play.walkthrough.f5")));
	}
	// Le menu joue aussi le rôle de radio pour l'outil actif.
	if (ui::Widget menu = m_ui->Find("menu"); menu && menu->menus.size() > 5)
		for (size_t i = 0; i < kTools.size() && i < menu->menus[5].items.size(); ++i)
			menu->menus[5].items[i].checked = m_editor.ToolKind() == kTools[i];
}

void SandboxApp::UpdateStatusText() {
	if (m_game) {
		const game::GameSession &g = *m_game;
		const math::FVector3 feet = g.PlayerFeet();
		m_statusTool = std::string(ui::Tr("sandbox.visit"));
		m_statusMeasure.clear();
		m_statusHint = std::format("{:.0f} s · position {:.1f} ; {:.1f} ; {:.1f} · {} script(s) · Échap : retour à l'édition (le document est intact)",
								   g.Time(), feet.x, feet.y, feet.z, g.ScriptCount());
		m_statusError = false;
	} else {
		const modeling::ToolPreview p = m_editor.Preview();
		m_statusTool = m_navTool == Nav::Orbit ? std::string(ui::Tr("sandbox.orbit"))
						: m_navTool == Nav::Pan ? std::string(ui::Tr("sandbox.pan"))
												: std::string(ui::Tr(modeling::ToolName(m_editor.ToolKind())));
		m_statusHint = !m_editor.Status().IsEmpty() ? std::string(m_editor.Status())
													: std::string(ui::Tr(std::string_view(p.hint)));
		m_statusError = m_editor.StatusIsError();
		const bool typing = !m_editor.MeasureInput().IsEmpty();
		std::string value = typing ? std::string(m_editor.MeasureInput()) + "▏" : std::string(p.measure);
		const bool prompt = value.empty() && m_editor.ToolKind() != modeling::ToolKind::SELECT && m_navTool == Nav::None;
		if (prompt)
			value = std::string(ui::Tr(m_editor.ToolKind() == modeling::ToolKind::RECTANGLE ? "sandbox.type.width.height" : "sandbox.type.a.dimension"));
		m_statusMeasure = value;
	}
	if (!m_ui)
		return;
	if (ui::Widget w = m_ui->Find("status.hint"))
		w.SetColor(m_statusError ? Theme().danger : Theme().textDim);
	if (ui::Widget w = m_ui->Find("status.measure")) {
		w.SetVisible(!m_game);
		w.SetColor(m_editor.MeasureInput().IsEmpty() ? Theme().textDim : Theme().text);
	}
}

void SandboxApp::SyncVisibility() {
	m_homeVisible = m_home;
	m_editorVisible = !m_game && !m_home;
	m_gameVisible = m_game != nullptr;
	m_toolbarVisible = !m_home;
	m_statusVisible = !m_home;
	m_scriptToolsVisible = !m_game && !m_home && m_workspace == "script";
	m_overlayToolsVisible = !m_game && !m_home && m_workspace == "overlay";
}

} // namespace sandbox
