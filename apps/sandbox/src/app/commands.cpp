// Commandes de l'application : un seul registre (identifiant, titre, icône, action, état) d'où viennent les
// menus, les barres d'outils, la palette, les raccourcis configurables et la liste rendue aux requêtes JSON.
#include <algorithm>
#include <cctype>
#include <format>

#include "sandbox/app/sandbox_app.hpp"

namespace sandbox {

namespace {

using sdl3::keyboard::Key;
using MI = ui::icons::MaterialIcons;
using modeling::ToolKind;

/// Touche d'un caractère imprimable (a–z, 0–9, espace) ; UNKNOWN sinon.
Key KeyForChar(char c) {
	if (c >= 'a' && c <= 'z')
		return static_cast<Key>(static_cast<uint32_t>(Key::A) + static_cast<uint32_t>(c - 'a'));
	if (c >= '0' && c <= '9')
		return static_cast<Key>(static_cast<uint32_t>(Key::Digit0) + static_cast<uint32_t>(c - '0'));
	return c == ' ' ? Key::SPACE : Key::UNKNOWN;
}

/// Touche de modification (Ctrl / Maj / Alt / Super) : jamais une action en soi.
bool IsModifierKey(Key key) {
	return key == Key::LCTRL || key == Key::RCTRL || key == Key::LSHIFT || key == Key::RSHIFT || key == Key::LALT || key == Key::RALT || key == Key::LGUI || key == Key::RGUI;
}

/// Touche imprimable (produit du texte) : traitée par la boucle de texte, pas par les combinaisons.
bool IsPrintableKey(Key key) {
	const uint32_t k = static_cast<uint32_t>(key);
	return k >= 32 && k <= 126;
}

/// Identifiants des réglages enregistrés avant la refonte de l'interface.
constexpr std::pair<std::string_view, std::string_view> kFormerIds[] = {
	{"fichier.nouveau", "file.new"}, {"fichier.ouvrir", "file.open"}, {"fichier.enregistrer", "file.save"}, {"fichier.enregistrer_sous", "file.save_as"}, {"fichier.quitter", "file.quit"},
	{"edition.annuler", "edit.undo"}, {"edition.retablir", "edit.redo"}, {"edition.tout_selectionner", "edit.select_all"}, {"edition.effacer", "edit.delete"}, {"edition.grouper", "edit.group"},
	{"edition.dupliquer", "edit.duplicate"}, {"edition.echap", "edit.escape"}, {"camera.zoom_etendu", "view.extents"}, {"jeu.jouer", "game.play"}, {"nav.orbite", "nav.orbit"},
	{"nav.panoramique", "nav.pan"}, {"vue.iso", "view.iso"}, {"vue.dessus", "view.top"}, {"vue.face", "view.front"}, {"vue.droite", "view.right"}, {"vue.arriere", "view.back"},
	{"vue.gauche", "view.left"}, {"outil.esquisse", "sketch.toggle"}, {"outil.revolution", "sketch.revolve"}, {"outil.selection", "tool.select"}, {"outil.ligne", "tool.line"},
	{"outil.rectangle", "tool.rectangle"}, {"outil.cercle", "tool.circle"}, {"outil.polygone", "tool.polygon"}, {"outil.pousser_tirer", "tool.push_pull"}, {"outil.decalage", "tool.offset"},
	{"outil.suivez_moi", "tool.follow_me"}, {"outil.deplacer", "tool.move"}, {"outil.rotation", "tool.rotate"}, {"outil.echelle", "tool.scale"}, {"outil.gomme", "tool.eraser"},
	{"outil.peinture", "tool.paint"}, {"outil.metre", "tool.tape"},
};

/// Ce que l'utilisateur tape comme longueur : la valeur comprise, ou la raison du refus.
ui::EntryReading ReadLength(const std::string &text) {
	const auto q = modeling::ParseQuantity(text, modeling::MeasureKind::Length);
	if (q.IsError())
		return {false, std::string(ui::Tr(std::string_view(q.Error())))};
	return {q.Value().si > 0.0, std::string(modeling::FormatLength(float(q.Value().si)))};
}
ui::EntryReading ReadCount(const std::string &text, int lo, int hi) {
	const int n = std::atoi(text.c_str());
	return {n >= lo && n <= hi, std::format("{} – {}", lo, hi)};
}

} // namespace

std::string_view CurrentActionId(std::string_view id) noexcept {
	const auto it = std::ranges::find(kFormerIds, id, &std::pair<std::string_view, std::string_view>::first);
	return it == std::end(kFormerIds) ? id : it->second;
}

const char *ToolActionId(ToolKind k) noexcept {
	switch (k) {
	case ToolKind::SELECT: return "tool.select";
	case ToolKind::LINE: return "tool.line";
	case ToolKind::RECTANGLE: return "tool.rectangle";
	case ToolKind::CIRCLE: return "tool.circle";
	case ToolKind::POLYGON: return "tool.polygon";
	case ToolKind::PUSH_PULL: return "tool.push_pull";
	case ToolKind::OFFSET: return "tool.offset";
	case ToolKind::FOLLOW_ME: return "tool.follow_me";
	case ToolKind::MOVE: return "tool.move";
	case ToolKind::ROTATE: return "tool.rotate";
	case ToolKind::SCALE: return "tool.scale";
	case ToolKind::ERASER: return "tool.eraser";
	case ToolKind::PAINT: return "tool.paint";
	case ToolKind::TAPE: return "tool.tape";
	}
	return "tool.select";
}

// ── Registre ────────────────────────────────────────────────────────────────

void SandboxApp::Add(std::string id, std::string_view title, MI icon, ui::KeyChord chord, std::function<void()> run, std::function<bool()> enabled, std::function<bool()> checked) {
	m_keys.Add(id, chord);
	m_commands.push_back({std::move(id), std::string(title), ui::icons::Codepoint(icon), std::move(run), std::move(enabled), std::move(checked)});
}

const SandboxApp::Command *SandboxApp::FindCommand(std::string_view id) const {
	const auto it = std::ranges::find(m_commands, id, &Command::id);
	return it == m_commands.end() ? nullptr : &*it;
}

bool SandboxApp::CommandEnabled(std::string_view id) const {
	const Command *c = FindCommand(id);
	return c && (!c->enabled || c->enabled());
}

bool SandboxApp::RunCommand(std::string_view id) {
	const Command *c = FindCommand(id);
	if (!c || (c->enabled && !c->enabled()))
		return false;
	c->run();
	return true;
}

std::string SandboxApp::ShortcutLabel(std::string_view action) const {
	const ui::KeyMap::Binding *b = m_keys.Find(action);
	return b && b->chord.Valid() ? b->chord.ToString() : std::string();
}

std::string SandboxApp::CommandTip(std::string_view id) const {
	const Command *c = FindCommand(id);
	const std::string title(c ? ui::Tr(c->title) : id), key = ShortcutLabel(id);
	return key.empty() ? title : std::format("{} ({})", title, key);
}

void SandboxApp::AddCommands() {
	Editor &ed = m_editor;
	// États partagés.
	const auto editing = [this] { return !m_game && !m_home; };
	const auto groups = [this] { return !m_game && !m_home && !m_editor.SelectedEntities().empty(); };
	const auto oneGroup = [this] { return !m_game && !m_home && m_editor.SelectedEntities().size() == 1; };
	const auto twoGroups = [this] { return !m_game && !m_home && m_editor.SelectedEntities().size() == 2; };
	const auto severalGroups = [this] { return !m_game && !m_home && m_editor.SelectedEntities().size() >= 2; };
	const auto anything = [this] { return !m_game && !m_home && (!m_editor.SelectedEntities().empty() || !m_editor.Selection().IsEmpty()); };
	const auto faces = [this] { return !m_game && !m_home && !m_editor.Selection().faces.empty(); };
	const auto edges = [this] { return !m_game && !m_home && !m_editor.Selection().edges.empty(); };
	const auto selected = [this] { return m_editor.SelectedEntities().front(); };

	// ── Fichier ──
	Add("file.new", "sandbox.new", MI::NOTE_ADD, {Key::N, true}, [this] { AskUnsaved([this] { NewDocument(); }); });
	Add("file.open", "sandbox.open", MI::FOLDER_OPEN, {Key::O, true}, [this] { AskUnsaved([this] { OpenDocument(); }); });
	Add("file.save", "sandbox.save", MI::SAVE, {Key::S, true}, [this] {
		if (m_workspace == "script" && FileActive())
			(void)SaveOpenFile(); // fichier ouvert dans l'éditeur du centre
		else
			SaveDocument(false);
	}, editing);
	Add("file.save_as", "sandbox.save.as", MI::SAVE_AS, {Key::S, true, true}, [this] { SaveDocument(true); }, editing);
	Add("file.export", "sandbox.export", MI::FILE_DOWNLOAD, {Key::E, true}, [this] { ExportModelDialog(); }, editing);
	Add("file.home", "sandbox.home.projects", MI::HOME, {}, [this] { m_home = true; }, editing);
	Add("file.quit", "sandbox.quit", MI::CLOSE, {Key::Q, true}, [this] { AskUnsaved([this] { Leave(); }); });

	// ── Édition ──
	Add("edit.undo", "sandbox.undo", MI::UNDO, {Key::Z, true}, [&ed] { (void)ed.Undo(); }, [this, editing] { return editing() && m_editor.Undos().CanUndo(); });
	Add("edit.redo", "sandbox.redo", MI::REDO, {Key::Y, true}, [&ed] { (void)ed.Redo(); }, [this, editing] { return editing() && m_editor.Undos().CanRedo(); });
	Add("edit.select_all", "sandbox.select.all", MI::SELECT_ALL, {Key::A, true}, [&ed] { ed.SelectAll(); }, editing);
	Add("edit.deselect", "sandbox.deselect", MI::DESELECT, {}, [&ed] { ed.ClearSelection(); }, anything);
	Add("edit.escape", "sandbox.cancel.operation", MI::CANCEL, {Key::ESCAPE}, [this] {
		m_navTool = Nav::None;
		m_editor.Escape();
	}, editing);
	Add("edit.delete", "sandbox.delete", MI::DELETE, {Key::DELETE}, [&ed] { (void)ed.DeleteSelection(); }, anything);
	Add("edit.duplicate", "sandbox.duplicate", MI::CONTENT_COPY, {Key::D, true}, [&ed] { (void)ed.DuplicateSelection(); }, groups);
	Add("edit.group", "sandbox.group", MI::GROUP_WORK, {Key::G, true}, [&ed] { (void)ed.GroupSelection(); }, [this, anything] { return anything() && m_editor.Context() == kRootId; });
	Add("edit.explode", "sandbox.explode", MI::CALL_SPLIT, {Key::G, true, true}, [&ed] { (void)ed.ExplodeSelection(); }, groups);
	Add("edit.open_group", "sandbox.open.group", MI::LOGIN, {}, [&ed, selected] { (void)ed.OpenGroup(selected()); }, oneGroup);
	Add("edit.close_group", "sandbox.close.group", MI::LOGOUT, {}, [&ed] { ed.CloseGroup(); }, [this, editing] { return editing() && m_editor.Context() != kRootId; });
	Add("edit.make_component", "sandbox.make.component", MI::WIDGETS, {}, [&ed] { (void)ed.MakeComponent(); }, oneGroup);
	Add("edit.make_unique", "sandbox.make.unique", MI::LOOKS_ONE, {}, [&ed] { (void)ed.MakeUnique(); }, oneGroup);

	// ── Esquisse et outils ──
	Add("sketch.toggle", "sandbox.sketch", MI::DRAW, {Key::K}, [this] {
		if (m_editor.SketchMode())
			m_editor.EndSketch();
		else
			(void)m_editor.BeginSketch(); // sur le plan du sol, outil Ligne
		m_navTool = Nav::None;
	}, editing, [this] { return m_editor.SketchMode(); });
	Add("sketch.revolve", "sandbox.revolve", MI::THREED_ROTATION, {Key::J}, [this] {
		if (const Result<EntityId, String> made = m_editor.RevolveSketchProfile(); made.IsError())
			Say(made.Error(), Tone::Danger);
		m_navTool = Nav::None;
	}, [this, editing] { return editing() && m_editor.SketchMode(); });
	static constexpr std::pair<ToolKind, MI> kTools[] = {
		{ToolKind::SELECT, MI::NEAR_ME}, {ToolKind::LINE, MI::EDIT}, {ToolKind::RECTANGLE, MI::CROP_SQUARE}, {ToolKind::CIRCLE, MI::RADIO_BUTTON_UNCHECKED}, {ToolKind::POLYGON, MI::PENTAGON},
		{ToolKind::PUSH_PULL, MI::PUBLISH}, {ToolKind::OFFSET, MI::FILTER_NONE}, {ToolKind::FOLLOW_ME, MI::GESTURE}, {ToolKind::MOVE, MI::OPEN_WITH}, {ToolKind::ROTATE, MI::ROTATE_RIGHT},
		{ToolKind::SCALE, MI::ZOOM_OUT_MAP}, {ToolKind::ERASER, MI::AUTO_FIX_HIGH}, {ToolKind::PAINT, MI::FORMAT_COLOR_FILL}, {ToolKind::TAPE, MI::STRAIGHTEN}};
	for (const auto &[kind, icon] : kTools) {
		const char sc = modeling::ToolShortcut(kind);
		Add(ToolActionId(kind), modeling::ToolName(kind), icon, {sc ? KeyForChar(char(std::tolower(static_cast<unsigned char>(sc)))) : Key::UNKNOWN}, [this, kind] {
			m_editor.SetTool(kind);
			m_navTool = Nav::None;
		}, editing, [this, kind] { return m_navTool == Nav::None && m_editor.EffectiveTool() == kind; });
	}
	Add("nav.orbit", "sandbox.orbit", MI::THREED_ROTATION, {Key::O}, [this] { m_navTool = m_navTool == Nav::Orbit ? Nav::None : Nav::Orbit; }, editing, [this] { return m_navTool == Nav::Orbit; });
	Add("nav.pan", "sandbox.pan", MI::PAN_TOOL, {Key::H}, [this] { m_navTool = m_navTool == Nav::Pan ? Nav::None : Nav::Pan; }, editing, [this] { return m_navTool == Nav::Pan; });

	// ── Modélisation ──
	Add("model.fillet", "sandbox.fillet", MI::ROUNDED_CORNER, {Key::F, false, true}, [this] { AskBevel(true); }, edges);
	Add("model.chamfer", "sandbox.chamfer", MI::CHANGE_HISTORY, {Key::C, false, true}, [this] { AskBevel(false); }, edges);
	Add("model.union", "sandbox.boolean.union", MI::JOIN_FULL, {}, [&ed] { (void)ed.BooleanSelection(modeling::BooleanOp::Union); }, twoGroups);
	Add("model.subtract", "sandbox.boolean.subtract", MI::JOIN_LEFT, {}, [&ed] { (void)ed.BooleanSelection(modeling::BooleanOp::Subtract); }, twoGroups);
	Add("model.intersect", "sandbox.boolean.intersect", MI::JOIN_INNER, {}, [&ed] { (void)ed.BooleanSelection(modeling::BooleanOp::Intersect); }, twoGroups);
	Add("model.loft", "sandbox.loft", MI::FILTER_HDR, {}, [&ed] { (void)ed.LoftSelection(); }, [this, editing] { return editing() && m_editor.Selection().faces.size() == 2; });
	Add("model.simplify", "sandbox.simplify.coplanar.faces", MI::AUTO_FIX_HIGH, {}, [&ed] { (void)ed.SimplifySelection(); }, editing);
	Add("model.proxy", "sandbox.proxy.bounding.box", MI::CROP_SQUARE, {}, [&ed] { (void)ed.ProxySelection(); }, groups);
	Add("model.to_mesh", "sandbox.convert.to.mesh", MI::GRID_ON, {}, [&ed, selected] { (void)ed.ConvertToMesh(selected()); }, [this, oneGroup] {
		const Entity *e = oneGroup() ? m_editor.Doc().Find(m_editor.SelectedEntities().front()) : nullptr;
		return e && e->bodyId != 0;
	});
	Add("model.check", "sandbox.check.model", MI::FACT_CHECK, {}, [this] { CheckModel(); }, editing);
	static constexpr std::string_view kAxisIds[] = {"x", "y", "z"};
	static constexpr std::string_view kMirror[] = {"sandbox.mirror.x", "sandbox.mirror.y", "sandbox.mirror.z"}, kMirrorCopy[] = {"sandbox.mirror.copy.x", "sandbox.mirror.copy.y", "sandbox.mirror.copy.z"},
									  kDistribute[] = {"sandbox.along.x", "sandbox.along.y", "sandbox.along.z"};
	for (int axis = 0; axis < 3; ++axis) {
		const std::string id(kAxisIds[axis]);
		Add("mirror." + id, kMirror[axis], MI::FLIP, {}, [&ed, axis] { (void)ed.MirrorSelection(axis); }, anything);
		Add("mirror.copy_" + id, kMirrorCopy[axis], MI::FLIP, {}, [&ed, axis] { (void)ed.MirrorSelection(axis, true); }, anything);
		Add("distribute." + id, kDistribute[axis], MI::ALIGN_HORIZONTAL_LEFT, {}, [&ed, axis] { ed.DistributeSelection(axis); }, [this, editing] { return editing() && m_editor.SelectedEntities().size() >= 3; });
	}
	static constexpr std::tuple<std::string_view, std::string_view, Align3D> kAligns[] = {
		{"left", "sandbox.left.x", Align3D::Left}, {"center_x", "sandbox.center.x", Align3D::CenterX}, {"right", "sandbox.right.x", Align3D::Right},
		{"bottom", "sandbox.bottom.y", Align3D::Bottom}, {"center_y", "sandbox.center.y", Align3D::CenterY}, {"top", "sandbox.top.y", Align3D::Top},
		{"back", "sandbox.back.z", Align3D::Back}, {"center_z", "sandbox.center.z", Align3D::CenterZ}, {"front", "sandbox.front.z", Align3D::Front}};
	for (const auto &[id, title, how] : kAligns)
		Add("align." + std::string(id), title, MI::ALIGN_HORIZONTAL_LEFT, {}, [&ed, h = how] { ed.AlignSelection(h); }, severalGroups);
	Add("array.linear", "sandbox.linear.array", MI::VIEW_COLUMN, {}, [this] { AskArray(false); }, anything);
	Add("array.radial", "sandbox.radial.array", MI::BLUR_CIRCULAR, {}, [this] { AskArray(true); }, anything);
	Add("uv.fit", "sandbox.fit.uv", MI::CROP_FREE, {}, [&ed] { ed.FitUvSelection(); }, faces);
	Add("uv.reset", "sandbox.reset.uv", MI::RESTART_ALT, {}, [&ed] { ed.ResetUvSelection(); }, faces);
	Add("bake.sun", "sandbox.bake.lighting.sun", MI::WB_SUNNY, {}, [&ed] { (void)ed.BakeLighting(); }, editing);
	Add("bake.occlusion", "sandbox.bake.occlusion", MI::TONALITY, {}, [&ed] { (void)ed.BakeOcclusion(); }, editing);
	Add("bake.clear", "sandbox.remove.baked.lighting", MI::LAYERS_CLEAR, {}, [&ed] { ed.ClearBake(); }, editing);

	// ── Modificateurs non destructifs ──
	static constexpr std::tuple<std::string_view, std::string_view, MI> kModifiers[] = {
		{"mirror", "sandbox.modifier.mirror", MI::FLIP}, {"array", "sandbox.modifier.array", MI::GRID_VIEW}, {"subdivide", "sandbox.modifier.subdivide", MI::BLUR_ON}, {"bevel", "sandbox.modifier.bevel", MI::ROUNDED_CORNER}};
	for (const auto &[kind, title, icon] : kModifiers)
		Add("modifier." + std::string(kind), title, icon, {}, [this, k = kind, selected] {
			(void)m_editor.AddModifier(selected(), k);
			m_inspectorTab = kModifierTab;
			ShowPanel("entity");
		}, oneGroup);
	Add("modifier.apply", "sandbox.modifier.apply", MI::DONE_ALL, {}, [&ed, selected] { (void)ed.ApplyModifiers(selected()); }, [this, oneGroup] {
		const Entity *e = oneGroup() ? m_editor.Doc().Find(m_editor.SelectedEntities().front()) : nullptr;
		return e && !e->modifiers.empty();
	});

	// ── Primitives ──
	static constexpr std::tuple<std::string_view, std::string_view, MI, BlockoutKind> kShapes[] = {
		{"box", "sandbox.box", MI::VIEW_IN_AR, BlockoutKind::Box}, {"sphere", "sandbox.sphere", MI::PUBLIC, BlockoutKind::Sphere}, {"cylinder", "sandbox.cylinder", MI::STORAGE, BlockoutKind::Cylinder},
		{"pyramid", "sandbox.pyramid", MI::CHANGE_HISTORY, BlockoutKind::Pyramid}, {"capsule", "sandbox.capsule", MI::MEDICATION, BlockoutKind::Capsule}, {"stairs", "sandbox.stairs", MI::STAIRS, BlockoutKind::Stairs},
		{"arch", "sandbox.arc", MI::ARCHITECTURE, BlockoutKind::Arch}, {"ramp", "sandbox.ramp", MI::SIGNAL_CELLULAR4_BAR, BlockoutKind::Ramp}, {"human", "sandbox.human.figure.1.8.m", MI::ACCESSIBILITY, BlockoutKind::Human}};
	for (const auto &[id, title, icon, kind] : kShapes)
		Add("insert." + std::string(id), title, icon, {}, [&ed, k = kind] { (void)ed.InsertBlockout(k); }, editing);

	// ── Vue ──
	static constexpr std::tuple<std::string_view, std::string_view, Key, StandardView> kViews[] = {
		{"iso", "sandbox.iso", Key::Digit1, StandardView::Iso}, {"top", "sandbox.top", Key::Digit2, StandardView::Top}, {"front", "sandbox.front", Key::Digit3, StandardView::Front},
		{"right", "sandbox.right", Key::Digit4, StandardView::Right}, {"back", "sandbox.back", Key::Digit5, StandardView::Back}, {"left", "sandbox.left", Key::Digit6, StandardView::Left}};
	for (const auto &[id, title, key, view] : kViews)
		Add("view." + std::string(id), title, MI::VIDEOCAM, {key}, [this, v = view] { SetView(v); }, editing);
	Add("view.extents", "sandbox.zoom.extents", MI::CENTER_FOCUS_STRONG, {Key::Z, false, true}, [this] { m_editor.camera.ZoomExtents(m_editor.Doc().Bounds(), m_viewport.Aspect()); }, editing);
	Add("view.orthographic", "sandbox.parallel.projection", MI::GRID_VIEW, {}, [this] { m_editor.camera.SetOrthographic(!m_editor.camera.Orthographic()); }, editing, [this] { return m_editor.camera.Orthographic(); });
	Add("view.save_camera", "sandbox.add.scene", MI::ADD_A_PHOTO, {}, [this] {
		m_editor.Checkpoint("sandbox.add.scene");
		m_editor.Doc().Views().push_back(m_editor.camera.Save(String(ui::TrF("sandbox.scene.numbered", m_editor.Doc().Views().size() + 1))));
		m_editor.Doc().Touch();
		ShowPanel("scenes");
	}, editing);
	const auto display = [&](std::string id, std::string_view title, MI icon, bool DisplayOptions::*field) {
		Add("view." + id, title, icon, {}, [this, field] { m_display.*field = !(m_display.*field); }, editing, [this, field] { return m_display.*field; });
	};
	display("edges", "sandbox.edges", MI::BORDER_STYLE, &DisplayOptions::edges);
	display("axes", "sandbox.axes", MI::CONTROL_CAMERA, &DisplayOptions::axes);
	display("shadows", "sandbox.shadows", MI::WB_SUNNY, &DisplayOptions::shadows);
	display("lamps", "sandbox.lamps", MI::LIGHTBULB, &DisplayOptions::lamps);
	display("sky", "sandbox.sky", MI::CLOUD, &DisplayOptions::sky);
	display("xray", "sandbox.x.ray", MI::BLUR_ON, &DisplayOptions::xray);

	// ── Rendu et jeu ──
	Add("render.start", "sandbox.render.start", MI::CAMERA, {Key::F12}, [this] { StartRender(); }, [this, editing] { return editing() && !Rendering(); });
	Add("render.stop", "sandbox.render.stop", MI::STOP, {}, [this] { StopRender(); }, [this] { return Rendering(); });
	Add("render.save", "sandbox.render.save", MI::SAVE_ALT, {}, [this] { SavePictureDialog(); }, [this] { return !m_picture.Empty(); });
	Add("game.play", "sandbox.play.walkthrough", MI::PLAY_ARROW, {Key::F5}, [this] { StartGame(); }, editing);
	Add("game.stop", "sandbox.stop", MI::STOP, {}, [this] { StopGame(); }, [this] { return m_game != nullptr; });

	// ── Fenêtre ──
	Add("window.palette", "sandbox.command.palette", MI::TERMINAL, {Key::P, true, true}, [this] { OpenPalette(); });
	const auto region = [&](std::string id, std::string_view title, MI icon, ui::KeyChord chord, Side side) {
		Add("window." + id, title, icon, chord, [this, side] {
			m_maximized.reset();
			m_dock.Show(side, !m_dock.Visible(side));
		}, editing, [this, side] { return m_dock.Visible(side); });
	};
	region("left", "sandbox.structure.left", MI::VERTICAL_SPLIT, {Key::B, true}, Side::Left);
	region("right", "sandbox.inspector.right", MI::VIEW_SIDEBAR, {Key::B, true, true}, Side::Right);
	region("bottom", "sandbox.bottom.row", MI::HORIZONTAL_SPLIT, {Key::J, true}, Side::Bottom);
	Add("window.maximize", "sandbox.maximize.view", MI::FULLSCREEN, {Key::F11}, [this] {
		if (m_maximized)
			m_maximized.reset();
		else if (const Side side = m_dock.Find(m_workspace); side != Side::Count)
			m_maximized = side;
	}, editing, [this] { return m_maximized.has_value(); });
	Add("window.reset", "sandbox.reset.layout", MI::RESTART_ALT, {}, [this] { ResetLayout(); }, editing);
	for (size_t i = 0; i < m_workspaces.size(); ++i)
		Add("workspace." + m_workspaces[i].id, m_workspaces[i].title, MI::DASHBOARD, {static_cast<Key>(static_cast<uint32_t>(Key::Digit1) + uint32_t(i)), true}, [this, i] { SwitchWorkspace(i); }, editing, [this, i] { return i == m_workspaceIndex; });
	for (const ui::DockTab &t : PanelCatalog()) {
		Add("panel." + t.id, t.title, MI::DASHBOARD, {}, [this, id = t.id] { ShowPanel(id); }, editing, [this, id = t.id] { return m_dock.Find(id) != Side::Count; });
		m_commands.back().icon = t.icon;
	}

	// ── Réglages et aide ──
	Add("settings.shortcuts", "sandbox.keyboard.shortcuts", MI::KEYBOARD, {}, [this] { m_showShortcuts = true; });
	Add("settings.split", "sandbox.automatically.split.large.files", MI::CALL_SPLIT, {}, [this] {
		m_splitFiles = !m_splitFiles;
		SaveSettings();
	}, {}, [this] { return m_splitFiles; });
	Add("settings.remote", "sandbox.remote.control", MI::SENSORS, {}, [this] { SetRemote(!m_service->Running()); }, {}, [this] { return m_service && m_service->Running(); });
	Add("help.catalog", "sandbox.tools.and.features.catalogue", MI::HELP_OUTLINE, {Key::F1}, [this] { m_showCatalog = true; });
	Add("help.about", "sandbox.about.sandbox", MI::INFO, {}, [this] { Say("sandbox.about.text", Tone::Info, 6.f); });
}

sdl3::FRect SandboxApp::EntryAnchor() {
	// Sous le pointeur dans la vue ; appelée d'un menu, d'une barre ou d'un raccourci : au milieu de la vue.
	const float x = Ui().MouseX(), y = Ui().MouseY();
	if (m_view.Contains(x, y) || m_view.w < 8.f)
		return {x, y, 2.f, 14.f};
	return {m_view.x + m_view.w * 0.5f - 152.f, m_view.y + m_view.h * 0.3f, 2.f, 14.f};
}

void SandboxApp::OpenPalette() {
	std::vector<ui::CommandPalette::Entry> entries;
	for (const Command &c : m_commands) {
		const std::string_view space = c.id.starts_with("panel.") ? ui::Tr("sandbox.panels") : c.id.starts_with("workspace.") ? ui::Tr("sandbox.workspaces") : c.id.starts_with("insert.") ? ui::Tr("sandbox.insert") : c.id.starts_with("modifier.") ? ui::Tr("sandbox.modifiers") : c.id.starts_with("align.") ? ui::Tr("sandbox.align") : c.id.starts_with("distribute.") ? ui::Tr("sandbox.distribute") : std::string_view{};
		const std::string key = ShortcutLabel(c.id);
		entries.push_back({.title = std::string(ui::Tr(c.title)), .detail = key.empty() ? std::string(space) : key, .icon = c.icon, .enabled = !c.enabled || c.enabled(), .run = [this, id = c.id] { (void)RunCommand(id); }});
	}
	m_palette.Open(std::move(entries));
}

// ── Saisies d'une valeur ────────────────────────────────────────────────────

void SandboxApp::AskBevel(bool round) {
	std::vector<ui::EntryField> fields{{.label = std::string(ui::Tr(round ? "sandbox.radius" : "sandbox.setback")), .text = m_bevelSize, .read = ReadLength}};
	if (round)
		fields.push_back({.label = std::string(ui::Tr("sandbox.segments")), .text = std::to_string(m_bevelSegments), .read = [](const std::string &s) { return ReadCount(s, 1, 32); }});
	const ui::EntryModel &e = m_entry;
	m_entry.Open(std::string(ui::Tr(round ? "sandbox.fillet" : "sandbox.chamfer")), std::move(fields), EntryAnchor(), [this, round, &e] {
		m_bevelSize = e.fields[0].text;
		if (round)
			m_bevelSegments = std::atoi(e.fields[1].text.c_str());
		ApplyBevel(round);
	});
	m_entry.acceptUnchanged = true;
}

void SandboxApp::ApplyBevel(bool round) {
	const Result<size_t, String> made = m_editor.BevelSelection(round, String(m_bevelSize), m_bevelSegments);
	if (made.IsError())
		Say(made.Error(), Tone::Danger);
}

void SandboxApp::AskArray(bool radial) {
	std::vector<ui::EntryField> fields{{.label = std::string(ui::Tr("sandbox.copies")), .text = radial ? "6" : "3", .read = [](const std::string &s) { return ReadCount(s, 2, 200); }}};
	fields.push_back({.label = std::string(ui::Tr("sandbox.axis.letter")), .text = radial ? "Y" : "X", .read = [](const std::string &s) {
		return ui::EntryReading{s.size() == 1 && std::string_view("xyzXYZ").find(s[0]) != std::string_view::npos, "X, Y, Z"};
	}});
	const ui::EntryModel &e = m_entry;
	m_entry.Open(std::string(ui::Tr(radial ? "sandbox.radial.array" : "sandbox.linear.array")), std::move(fields), EntryAnchor(), [this, radial, &e] {
		const int count = std::atoi(e.fields[0].text.c_str()), axis = std::tolower(static_cast<unsigned char>(e.fields[1].text[0])) - 'x';
		(void)(radial ? m_editor.RadialArraySelection(count, axis) : m_editor.ArraySelection(count, axis));
	});
	m_entry.acceptUnchanged = true;
}

// ── Clavier ─────────────────────────────────────────────────────────────────

void SandboxApp::DispatchLetter(char c) {
	const Key key = KeyForChar(c);
	const std::string_view action = key == Key::UNKNOWN ? std::string_view{} : m_keys.Match(key, false, false, false);
	// Les vues (chiffres 1 à 6) ne valent qu'avec l'outil Sélection : ailleurs, un chiffre va à la boîte de mesures.
	if (action.empty() || (action.starts_with("view.") && m_editor.EffectiveTool() != ToolKind::SELECT))
		return;
	(void)RunCommand(action);
}

void SandboxApp::HandleKeyboard() {
	ui::Context &u = Ui();
	if (u.WantsKeyboard() || u.MenuOpen() || m_palette.IsOpen() || m_entry.open || (m_ui && (m_ui->HasKeyboardFocus() || m_ui->PopupOpen()))) {
		// Dans un champ, seuls restent les raccourcis qui ne servent pas à écrire.
		if (!m_palette.IsOpen() && !m_entry.open && u.Ctrl())
			for (const SDL_Keycode kc : Events().PressedKeycodes())
				if (const std::string_view action = m_keys.Match(static_cast<Key>(kc), true, u.Shift(), u.Alt()); action == "file.save" || action.starts_with("window.") || action.starts_with("workspace."))
					(void)RunCommand(action);
		return;
	}
	Editor &ed = m_editor;
	// Touches de la boîte de mesures (saisie de texte, non configurables).
	if (u.KeycodePressed(SDLK_RETURN) || u.KeycodePressed(SDLK_KP_ENTER))
		ed.SubmitMeasure();
	if (u.KeycodePressed(SDLK_BACKSPACE))
		ed.Backspace();
	for (const SDL_Keycode kc : Events().PressedKeycodes()) {
		const Key key = static_cast<Key>(kc);
		if (IsModifierKey(key))
			continue;
		if (!u.Ctrl() && !u.Shift() && !u.Alt() && IsPrintableKey(key))
			continue; // sans modificateur : passe par la boucle de texte
		if (const std::string_view action = m_keys.Match(key, u.Ctrl(), u.Shift(), u.Alt()); !action.empty()) {
			if (action == "edit.delete" && m_workspace == "overlay")
				return; // la vue 2D efface son élément
			(void)RunCommand(action);
			return;
		}
	}
	const std::string_view text = u.TextInput();
	if (text.empty() || ed.TypeText(text))
		return;
	for (const char ch : text)
		DispatchLetter(char(std::tolower(static_cast<unsigned char>(ch))));
}

// ── Raccourcis configurables ────────────────────────────────────────────────

void SandboxApp::HandleShortcutCapture() {
	if (m_shortcutCapture.empty())
		return;
	ui::Context &u = Ui();
	if (m_ui && m_ui->HasFocus("shortcut.search"))
		return; // l'utilisateur tape dans la recherche, pas une nouvelle combinaison
	if (u.KeycodePressed(SDLK_ESCAPE)) {
		m_shortcutCapture.clear();
		return;
	}
	for (const SDL_Keycode kc : Events().PressedKeycodes()) {
		const Key key = static_cast<Key>(kc);
		const ui::KeyChord chord{key, u.Ctrl(), u.Shift(), u.Alt()};
		if (IsModifierKey(key) || !chord.Valid())
			continue;
		if (const std::string_view conflict = m_keys.Conflict(chord, m_shortcutCapture); !conflict.empty()) {
			const Command *other = FindCommand(conflict);
			Say(ui::TrF("sandbox.shortcut.conflict", other ? ui::Tr(other->title) : conflict), Tone::Danger);
		} else {
			(void)m_keys.Set(m_shortcutCapture, chord);
			SaveSettings();
		}
		m_shortcutCapture.clear();
		return;
	}
}

ui::WidgetBuilder SandboxApp::BuildShortcutsModal() {
	const ui::Theme &th = m_ui->GetTheme();
	ui::WidgetBuilder modal = ui::Modal().Id("modal.shortcuts").Title(ui::Tr("sandbox.keyboard.shortcuts")).Width(780.f).Height(620.f).OnClose([this] { m_showShortcuts = false; });
	ui::WidgetBuilder list = ui::Column().Gap(2.f);
	for (const ui::KeyMap::Binding &b : m_keys.Bindings()) {
		const Command *command = FindCommand(b.action);
		const std::string title(command ? ui::Tr(command->title) : std::string_view(b.action)), chord = b.chord.Valid() ? b.chord.ToString() : "—", action = b.action;
		if (ui::FuzzyScore(title, m_shortcutFilter) < 0 && ui::FuzzyScore(chord, m_shortcutFilter) < 0)
			continue;
		const bool capturing = m_shortcutCapture == b.action;
		ui::WidgetBuilder row = ui::Row().Class("list-row").Gap(8.f).AlignItems(ui::Align::Center).Height(34.f).Shrink(0.f).Padding(math::Sides{8.f, 0.f, 6.f, 0.f});
		if (capturing)
			row.Class("selected");
		if (command && command->icon)
			row.Child(ui::ImageView(command->icon).Class("muted").Width(17.f).Height(17.f));
		row.Child(ui::Text(title).Grow().MinWidth(0.f).Ellipsis().FontSize(13.f));
		if (capturing)
			row.Child(ui::Text(ui::Tr("sandbox.press.a.key")).Color(th.warning).FontSize(12.5f))
				.Child(ui::Button(ui::Tr("sandbox.cancel")).Class("small").OnClick([this] { m_shortcutCapture.clear(); }));
		else
			row.Child(ui::Text(chord).Class("muted").FontSize(12.5f))
				.Child(ui::Button(ui::Tr("sandbox.modify")).Id("shortcut.edit." + action).Class("small").OnClick([this, action] {
					m_ui->ClearFocus();
					m_shortcutCapture = action;
				}))
				.Child(ui::ToolButton(ui::icons::Codepoint(MI::RESTART_ALT)).Width(26.f).Height(26.f).Tooltip(ui::Tr("sandbox.reset.default")).Disabled(b.chord == b.defaultChord).OnClick([this, action] {
					m_keys.Reset(action);
					SaveSettings();
				}));
		list.Child(std::move(row));
	}
	modal.Children({
		ui::Label(ui::Tr("sandbox.shortcuts.help")).Class("muted").FontSize(12.f).WordWrap(),
		ui::LineEdit().Id("shortcut.search").Icon(ui::icons::Codepoint(MI::SEARCH)).Bind(m_shortcutFilter).Height(32.f).Shrink(0.f).Placeholder(ui::Tr("sandbox.search.action.placeholder")),
		ui::Scroll().Id("shortcut.list").Grow().MinHeight(0.f).Child(std::move(list)),
		ui::Row().Gap(8.f).Shrink(0.f).Children({
			ui::Button(ui::Tr("sandbox.reset.all")).Class("small").OnClick([this] {
				m_keys.ResetAll();
				SaveSettings();
			}),
			ui::Spacer(),
			ui::Button(ui::Tr("sandbox.close")).Class("small").Class("primary").OnClick([this] { m_showShortcuts = false; }),
		}),
	});
	return modal;
}

} // namespace sandbox
