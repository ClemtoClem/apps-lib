// remote.cpp — API JSON de l'application : documents, interface, caméra, outils, mode Jeu, console.
// Les méthodes de la scène elle-même sont dans editor/scene_api.cpp.
//
// Textes de l'API en anglais, sans traduction : ils décrivent un protocole à des programmes. Ce que voit
// l'utilisateur (menu, indicateur, notifications) passe par les catalogues, comme le reste.
#include "sandbox/app/sandbox_app.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <fstream>
#include <iterator>

#include <i18n/i18n.hpp>

#include "sandbox/editor/scene_api.hpp"
#include "ui_kit.hpp"

namespace sandbox {

using remote::Args;
using remote::Done;
using remote::Error;
using remote::ErrorCode;
using remote::Json;
using remote::Object;
using remote::Reply;
using remote::Wait;

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kSummary = "A 3D modeler in the style of SketchUp: scenes made of groups of flat faces, with materials, light, physics and scripts, that can be visited in first person as a small game.";

constexpr std::string_view kGuide = R"(# How a scene works
- One document at a time: a scene file (.scene or .sandbox), which can belong to a project (.project: several scenes, scripts, assets).
- Lengths are meters, angles are degrees. Y is up; the ground is the plane y = 0; front is +Z, right is +X. Points are [x, y, z].
- A scene is made of groups, called entities: a solid with a name, a position, materials and a behavior in the game. Entities have a numeric id. Ids are renumbered when a file is opened: read scene.get again after document.open, and give clear names.
- 'position' is the center of the base of the entity: a shape placed at [0, 0, 0] stands on the ground.
- Entities can have a parent: moving the parent moves its children. Geometry that belongs to no entity is "loose geometry"; prefer entities.
- Materials have a name, a color, a kind, and optionally a procedural pattern or an image and a relief; they are given by name. material.set creates ready-made ones with its preset parameter.
- An entity can carry modifiers (mirror, array, subdivide, bevel): they are recomputed from its base shape and can be changed or removed at any time.
- Behaviors: 'solid' (walls, floors), 'dynamic' (falls and is pushed), 'ghost' (crossed by the player), lights, trigger zones, and a script. catalog.list with category "Scripts" describes the scripting classes; the texts of the catalog are in the language of the interface.

# Working method
1. app.state, then scene.get to see what exists.
2. entity.add_shape and entity.add_prism for volumes; entity.boolean to cut doors and windows; entity.duplicate for repeated elements; face.push_pull to adjust; entity.bevel to round or cut edges; material.set and face.paint for materials.
3. camera.set with view "iso" (or eye and target), then ui.screenshot to look at the result. Look often: a wrong size or position is easy to see and hard to guess.
4. script.set, then script.check; game.play, console.read to see the messages and errors of the scripts, game.stop.
5. document.save with an absolute path; document.export for a glTF, OBJ, STL or PLY file; render.image for a finished picture.
Each change is one undo step (document.undo). Nothing is saved until document.save.

# Drawing with the mouse
The methods above are exact and should be preferred. To use the tools like a person: tool.set, view.project to know where a point of the scene is in the window, ui.click at that place, then tool.measure to type an exact size.

# Precautions
- File paths are absolute. An existing file is only replaced with "overwrite": true.
- Do not open the system file dialogs (menus Open, Save as, Export): they are outside of the application and cannot be driven. document.open, document.save and document.export do the same work.
- The user may be working at the same time: read again before a large change, and do not discard work that is not yours.
- During the game the scene is a copy: changes made meanwhile appear at the next game.play.

# Interface
Panels: viewport (3D view), overlay (2D layer drawn over the game), script (script editor), image (last render), render (its settings), entity (inspector of the selection), outliner (tree of the entities), scenes (saved camera views), materials, tags, files, assets, commands (history), console. panels.show brings one to the front.
)";

/// Outils, dans l'ordre de `modeling::ALL_TOOLS`.
constexpr std::array<std::string_view, std::size(modeling::ALL_TOOLS)> kToolIds = {"select", "line", "rectangle", "circle", "polygon", "push_pull", "offset", "follow_me", "move", "rotate", "scale", "eraser", "paint", "tape"};

/// Vues standard, dans l'ordre de `StandardView`.
constexpr std::array<std::string_view, 7> kViewIds = {"iso", "top", "bottom", "front", "back", "left", "right"};

/// Commandes qui ouvrent une boîte faite pour l'utilisateur, ou qui ont une méthode plus sûre.
constexpr std::pair<std::string_view, std::string_view> kInstead[] = {
	{"file.new", "document.new"}, {"file.open", "document.open"}, {"file.save_as", "document.save"}, {"file.export", "document.export"}, {"file.quit", "app.quit"},
	{"game.play", "game.play"},	  {"game.stop", "game.stop"},	  {"render.start", "render.image"},	 {"render.save", "render.image"},	   {"array.linear", "entity.duplicate"},
};
std::string_view InsteadOf(std::string_view action) {
	const auto it = std::ranges::find(kInstead, action, &std::pair<std::string_view, std::string_view>::first);
	return it == std::end(kInstead) ? std::string_view{} : it->second;
}

std::string ReadFile(const fs::path &path) {
	std::ifstream in(path, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), {}};
}

Error UnsavedError() { return {ErrorCode::Refused, "the current scene has unsaved changes: call document.save, or pass \"discard\": true to lose them"}; }
const Error kLoading{ErrorCode::Refused, "a file is already being opened; try again"};

remote::Param Discard() { return remote::Flag("discard", "Lose the unsaved changes").Default(false); }
remote::Param Overwrite() { return remote::Flag("overwrite", "Replace existing files").Default(false); }

} // namespace

// ── Service ─────────────────────────────────────────────────────────────────

void SandboxApp::SetupRemote() {
	m_service = std::make_unique<remote::AppService>(*this, "sandbox", std::string(kSummary));
	m_service->Driver().AddLayer("main", [this] { return m_ui.get(); });
	m_service->Driver().AddLayer("game", [this] { return m_gameUi.get(); }); // interfaces des scripts, devant
	remote::Api &api = m_service->Methods();
	std::string guide(kGuide);
	guide += remote::UiDriver::Guide();
	api.SetGuide(std::move(guide));
	RegisterSceneApi(api, m_editor);
	RemoteDocuments(api);
	RemoteInterface(api);
	RemoteView(api);
	RemoteGame(api);
	// Modification de la scène : l'accueil laisse la place à l'éditeur, les champs de saisie sont relus.
	api.onCall = [this](const remote::Method &m) {
		if (m.effect != remote::Effect::Change || m.name.starts_with("ui.") || m.name.starts_with("app."))
			return;
		m_remoteTouched = true;
		if (!m.name.starts_with("document."))
			m_home = false;
	};
}

void SandboxApp::OnBeforeEvents() {
	if (!m_service)
		return;
	m_service->BeforeEvents();
	if (!std::exchange(m_remoteTouched, false))
		return;
	m_panelKeys.clear(); // panneaux refaits ; leurs champs comparent d'eux-mêmes leur source
}

void SandboxApp::SetRemote(bool on) {
	if (on == m_service->Running())
		return;
	if (!on) {
		m_service->Stop();
		Say("sandbox.remote.off");
	} else if (const auto path = m_launch.remoteFolder.empty() ? m_service->Start() : m_service->Start(m_launch.remoteFolder); path) {
		Say("sandbox.remote.on", Tone::Success);
	} else {
		Say(ui::TrF("sandbox.remote.failed", path.Error()), Tone::Danger, 6.f);
	}
}

remote::Task SandboxApp::RemoteAfter(int frames, std::function<Json()> reply) {
	for (int i = 0; i < frames; ++i)
		co_yield Wait();
	co_yield Done(reply());
}

// ── Documents ───────────────────────────────────────────────────────────────

Json SandboxApp::RemoteDocument() const {
	return Object({{"title", m_path.empty() ? std::string(ui::Tr("sandbox.untitled")) : fs::path(m_path).stem().string()},
				   {"path", m_path.empty() ? remote::Value(nullptr) : remote::Value(fs::absolute(m_path).lexically_normal().string())},
				   {"project", m_project ? remote::Value(fs::absolute(m_project->File()).lexically_normal().string()) : remote::Value(nullptr)},
				   {"modified", m_editor.Modified()},
				   {"undo_steps", m_editor.Undos().UndoCount()},
				   {"redo_steps", m_editor.Undos().RedoCount()},
				   {"entity_count", m_editor.Doc().Entities().size()}});
}

remote::Task SandboxApp::RemoteLoad(std::function<void()> start) {
	StopGame();
	const uint64_t before = m_loadCount;
	start();
	while (m_loadCount == before)
		co_yield Wait();
	if (!m_loadError.empty()) {
		co_yield Done(Error{ErrorCode::Failed, Shown(m_loadError)});
		co_return;
	}
	for (int i = 0; i < 2; ++i)
		co_yield Wait();
	co_yield Done(RemoteDocument());
}

remote::Outcome SandboxApp::RemoteSave(fs::path path, bool overwrite) {
	if (path.empty())
		path = m_path;
	if (path.empty())
		return Err(Error{ErrorCode::InvalidParams, "this document has no file yet: give 'path'"});
	if (path.extension() != ".scene" && path.extension() != ".sandbox")
		path += ".scene";
	std::error_code ec;
	const bool own = !m_path.empty() && fs::equivalent(m_path, path, ec);
	if (const auto problem = own ? std::nullopt : remote::CheckOutputPath(path, overwrite))
		return Err(*problem);
	if (!own && !overwrite) { // les scripts gardés dans des fichiers sont écrits à côté de la scène
		std::vector<std::string> replaced;
		const auto check = [&](const String &file, const String &source) {
			if (file.IsEmpty())
				return;
			const fs::path target = path.parent_path() / file.c_str();
			if (fs::exists(target, ec) && ReadFile(target) != std::string_view(source))
				replaced.push_back(target.lexically_normal().string());
		};
		const Document &doc = m_editor.Doc();
		check(doc.Game().scriptFile, doc.Game().script);
		for (const Entity &e : doc.Entities())
			check(e.behavior.scriptFile, e.behavior.script);
		if (!replaced.empty())
			return Err(Error{ErrorCode::Refused, "saving here would replace other script files: choose another folder, or pass \"overwrite\": true", Object({{"files", remote::Strings(replaced)}})});
	}
	const std::string previous = std::exchange(m_path, path.string());
	if (const Option<String> error = WriteDocument()) {
		m_path = previous;
		return Err(Error{ErrorCode::Failed, Shown(*error)});
	}
	return Ok(RemoteDocument());
}

void SandboxApp::RemoteDocuments(remote::Api &api) {
	api.Read("document.get", "The current document: title, file, project, unsaved changes, and the files opened recently.", {}, [this](const Args &) -> Reply {
		Json out = RemoteDocument();
		remote::Put(out, "recent_files", remote::Strings(m_recent));
		return out;
	});
	api.Change("document.new", "Replaces the current scene with an empty one. Refused if it has unsaved changes, unless 'discard' is true.", {Discard()}, [this](const Args &a) -> Reply {
		if (m_loading)
			return kLoading;
		if (m_editor.Modified() && !a.Bool("discard"))
			return UnsavedError();
		StopGame();
		NewDocument();
		return RemoteDocument();
	});
	api.Change("document.open", "Opens a scene (.scene, .sandbox), a project (.project: its active scene) or the folder of a project, in place of the current scene. Refused if it has unsaved changes, unless 'discard' is true.",
			   {remote::Text("path", "Absolute path").Required(), Discard()}, [this](const Args &a) -> Reply {
				   const fs::path path = a.Str("path");
				   std::error_code ec;
				   if (!path.is_absolute())
					   return Error{ErrorCode::InvalidParams, std::format("the path must be absolute: {}", path.string())};
				   if (!fs::exists(path, ec))
					   return Error{ErrorCode::NotFound, std::format("no such file: {}", path.string())};
				   if (!fs::is_directory(path, ec) && path.extension() != ".scene" && path.extension() != ".sandbox" && path.extension() != ".project")
					   return Error{ErrorCode::InvalidParams, "a document ends with .scene, .sandbox or .project; use entity.import for a model"};
				   if (m_loading)
					   return kLoading;
				   if (m_editor.Modified() && !a.Bool("discard"))
					   return UnsavedError();
				   return RemoteLoad([this, path] { Load(path.string()); });
			   });
	api.Change("document.save", "Saves the scene. The scripts that are kept in files are written too, at their place relative to the scene.",
			   {remote::Text("path", "Absolute path of the file (.scene). Default: the file of the document"), Overwrite()}, [this](const Args &a) -> Reply { return RemoteSave(a.Str("path"), a.Bool("overwrite")); });
	api.Change("document.export", "Writes the visible scene in a model file: .gltf (one node per entity, physical materials, images beside it), or .obj, .stl, .ply (triangles in one mesh).", {remote::Text("path", "Absolute path; its extension chooses the format").Required(), Overwrite()}, [this](const Args &a) -> Reply {
		const fs::path path = a.Str("path");
		if (path.extension() != ".gltf" && path.extension() != ".obj" && path.extension() != ".stl" && path.extension() != ".ply")
			return Error{ErrorCode::InvalidParams, "the path must end with .gltf, .obj, .stl or .ply"};
		if (const auto problem = remote::CheckOutputPath(path, a.Bool("overwrite")))
			return *problem;
		if (const Option<String> error = ExportTo(path.string()))
			return Error{ErrorCode::Failed, Shown(*error)};
		std::error_code ec;
		return Object({{"path", path.string()}, {"bytes", fs::file_size(path, ec)}});
	});
	api.Change("project.create", "Creates a project (index, first scene with a ground, scene script) in the new folder <folder>/<name> and opens it. If this project exists, it is only opened.",
			   {remote::Text("folder", "Absolute path of the existing folder that will contain it").Required(), remote::Text("name", "Name of the project and of its folder").Required(), Discard()}, [this](const Args &a) -> Reply {
				   const fs::path folder = a.Str("folder");
				   std::error_code ec;
				   if (!folder.is_absolute() || !fs::is_directory(folder, ec))
					   return Error{ErrorCode::InvalidParams, std::format("not the absolute path of a folder: {}", folder.string())};
				   const std::string name = a.Str("name");
				   if (name.empty() || name.starts_with('.') || name.find_first_of("/\\:") != std::string::npos)
					   return Error{ErrorCode::InvalidParams, "the name must not be empty, start with a dot, or contain / \\ :"};
				   if (const fs::path root = folder / name; fs::exists(root, ec) && !fs::exists(root / (name + ".project"), ec))
					   return Error{ErrorCode::Refused, std::format("{} exists and is not a project; choose another name", root.string())};
				   if (m_loading)
					   return kLoading;
				   if (m_editor.Modified() && !a.Bool("discard"))
					   return UnsavedError();
				   return RemoteLoad([this, folder, name] { CreateProject(folder.string(), name); });
			   });
}

// ── Interface ───────────────────────────────────────────────────────────────

Json SandboxApp::RemoteState() {
	const auto tool = std::ranges::find(modeling::ALL_TOOLS, m_editor.EffectiveTool());
	std::vector<std::string> panels, unsaved;
	for (const Side side : {Side::Left, Side::Center, Side::Right, Side::Bottom})
		if (m_dock.Visible(side) && !m_dock.Active(side).empty() && !m_game && !m_home)
			panels.emplace_back(m_dock.Active(side));
	for (const OpenFile &f : m_files)
		if (f.Dirty())
			unsaved.push_back(f.path);
	const char *mode = m_loading ? "loading" : m_game ? "game" : m_home ? "home" : "editor";
	Json out = Object({{"mode", mode},
					   {"document", RemoteDocument()},
					   {"tool", kToolIds[size_t(tool - std::begin(modeling::ALL_TOOLS))]},
					   {"tool_busy", m_editor.ToolBusy()},
					   {"status", Object({{"text", m_statusHint}, {"error", m_statusError}, {"measure", m_editor.MeasureInput().IsEmpty() ? Shown(m_editor.Preview().measure) : std::string(m_editor.MeasureInput())}})},
					   {"selection", remote::List(m_editor.SelectedEntities(), [](EntityId id) { return remote::Value(id); })},
					   {"selected_faces", m_editor.Selection().faces.size()},
					   {"visible_panels", remote::Strings(panels)},
					   {"language", ui::CurrentLanguage()}});
	if (!unsaved.empty())
		remote::Put(out, "unsaved_script_files", remote::Strings(unsaved));
	if (Covered())
		remote::Put(out, "dialog", m_unsaved ? "unsaved" : m_palette.IsOpen() ? "palette" : m_entry.open ? "entry" : m_showShortcuts ? "shortcuts" : "catalog");
	if (Rendering())
		remote::Put(out, "rendering", true);
	return out;
}

void SandboxApp::RemoteInterface(remote::Api &api) {
	const auto state = [this] { return RemoteState(); };
	api.Read("app.state", "Mode (home, editor, game, loading), current document, tool, message of the status bar, selection, visible panels, open dialog.", {}, [this](const Args &) -> Reply { return RemoteState(); });
	api.Change("app.quit", "Quits the application. Refused if the scene or a script file has unsaved changes, unless 'discard' is true.", {Discard()}, [this](const Args &a) -> Reply {
		if (!a.Bool("discard") && (m_editor.Modified() || std::ranges::any_of(m_files, &OpenFile::Dirty)))
			return Error{ErrorCode::Refused, "there are unsaved changes: save them, or pass \"discard\": true to lose them", RemoteState()};
		m_unsaved = nullptr;
		m_remoteQuit = 2; // la réponse part avant la fermeture
		return Object({{"quitting", true}});
	});
	api.Read("actions.list", "Lists the commands of the menus and tools: id, title as shown in the interface (in its language), keyboard shortcut, whether they apply now, and whether a toggle is on.", {remote::Text("query", "Only the commands whose id or title contains this text")}, [this](const Args &a) -> Reply {
		Json out = dataio::Node::MakeArray();
		const std::string query = Lower(a.Str("query"));
		for (const Command &c : m_commands) {
			const std::string label(ui::Tr(c.title));
			if (!Lower(c.id).contains(query) && !Lower(label).contains(query))
				continue;
			Json one = Object({{"id", c.id}, {"label", label}, {"enabled", !c.enabled || c.enabled()}});
			if (c.checked)
				remote::Put(one, "checked", c.checked());
			if (const std::string keys = ShortcutLabel(c.id); !keys.empty())
				remote::Put(one, "shortcut", keys);
			if (const std::string_view instead = InsteadOf(c.id); !instead.empty())
				remote::Put(one, "use_instead", instead);
			out->Push(std::move(one));
		}
		return Object({{"actions", out}});
	});
	api.Change("actions.run", "Runs a command of actions.list, as if it were chosen in a menu.", {remote::Text("action", "Id of the command").Required()}, [this, state](const Args &a) -> Reply {
		const std::string id(CurrentActionId(a.Str("action")));
		const Command *command = FindCommand(id);
		if (!command) {
			std::vector<std::string> known;
			for (const Command &c : m_commands)
				known.push_back(c.id);
			return Error{ErrorCode::NotFound, std::format("no action '{}'", id), Object({{"closest", remote::Strings(remote::Closest(id, known))}})};
		}
		if (const std::string_view instead = InsteadOf(id); !instead.empty())
			return Error{ErrorCode::Refused, std::format("call {} instead of this command", instead)};
		if (id == "file.save" && m_path.empty() && !(m_workspace == "script" && FileActive()))
			return Error{ErrorCode::Refused, "this document has no file yet: call document.save with a path"};
		if (m_game)
			return Error{ErrorCode::Refused, "the game is running: call game.stop first"};
		if (!RunCommand(id))
			return Error{ErrorCode::Refused, std::format("'{}' does not apply now: check the selection and app.state", id), RemoteState()};
		return RemoteAfter(2, state);
	});
	std::vector<std::string> panels;
	for (const ui::DockTab &tab : PanelCatalog())
		panels.push_back(tab.id);
	api.Change("panels.show", "Brings a panel to the front.", {remote::Text("panel", "Panel").OneOf(std::move(panels)).Required()}, [this, state](const Args &a) -> Reply {
		if (m_game)
			return Error{ErrorCode::Refused, "the panels are hidden during the game: call game.stop first"};
		ShowPanel(a.Str("panel"));
		return RemoteAfter(3, state);
	});
	api.Read("catalog.list", "The help of the application: tools, notions, scripting classes and callbacks, in the language of the interface.", {remote::Text("category", "Only this category, for example 'Scripts'; the answer lists them all"), remote::Text("query", "Only the entries that contain this text")}, [this](const Args &a) -> Reply {
		Json out = dataio::Node::MakeArray();
		std::vector<std::string> categories;
		for (const ui::CatalogEntry &e : m_catalog.entries)
			if (std::ranges::find(categories, e.category) == categories.end())
				categories.push_back(e.category);
		for (const size_t i : m_catalog.Search(a.Str("query")))
			if (const ui::CatalogEntry &e = m_catalog.entries[i]; !a.Has("category") || e.category == a.Str("category"))
				out->Push(Object({{"id", e.id}, {"category", e.category}, {"name", e.name}, {"summary", e.summary}, {"description", e.description}}));
		return Object({{"entries", out}, {"categories", remote::Strings(categories)}});
	});
}

// ── Caméra, outils ──────────────────────────────────────────────────────────

Json SandboxApp::RemoteCamera() const {
	const SceneView v = m_editor.camera.Save(String());
	Json out = Object({{"eye", PointJson(v.eye)}, {"target", PointJson(v.target)}, {"fov", v.fovDegrees}, {"orthographic", v.orthographic}});
	if (m_viewShown)
		remote::Put(out, "view_in_window", remote::RectJson(m_view));
	return out;
}

void SandboxApp::RemoteView(remote::Api &api) {
	std::vector<std::string> tools(kToolIds.begin(), kToolIds.end()), views(kViewIds.begin(), kViewIds.end());
	const auto camera = [this] { return RemoteCamera(); };
	api.Read("camera.get", "Position of the camera, and place of the 3D view in the window.", {}, [this](const Args &) -> Reply { return RemoteCamera(); });
	api.Change("camera.set", "Moves the camera: a standard view that frames the whole scene (or some entities), or an exact position. What is not given is kept.",
			   {remote::Text("view", "Standard view").OneOf(std::move(views)), remote::ArrayOf("entities", remote::Type::Int, "With 'view': frame these entities only"), remote::ArrayOf("eye", remote::Type::Number, "[x, y, z] of the eye"), remote::ArrayOf("target", remote::Type::Number, "[x, y, z] looked at"),
				remote::Number("fov", "Vertical field of view, in degrees").Between(10, 120), remote::Flag("orthographic", "Parallel projection")},
			   [this, camera](const Args &a) -> Reply {
				   NavCamera &cam = m_editor.camera;
				   SceneView next = cam.Save(String());
				   if (a.Has("view") && (a.Has("eye") || a.Has("target")))
					   return Error{ErrorCode::InvalidParams, "give either 'view', or 'eye' and 'target'"};
				   for (const auto &[name, value] : {std::pair("eye", &next.eye), std::pair("target", &next.target)})
					   if (a.Has(name)) {
						   const auto p = ReadPoint(a.Node(name), name);
						   if (!p)
							   return p.Error();
						   *value = *p;
					   }
				   if ((next.eye - next.target).Length() < 0.2f)
					   return Error{ErrorCode::InvalidParams, "the eye must be at least 0.2 m away from the target"};
				   math::FAABB box = m_editor.Doc().Bounds();
				   if (const std::vector<Json> ids = a.Items("entities"); !ids.empty()) {
					   for (size_t i = 0; i < ids.size(); ++i) {
						   const Entity *e = ids[i]->AsInt() > 0 ? m_editor.Doc().Find(EntityId(ids[i]->AsInt())) : nullptr;
						   if (!e)
							   return Error{ErrorCode::NotFound, std::format("no entity {}; see scene.get", ids[i]->AsInt())};
						   const math::FAABB b = m_editor.Doc().WorldBounds(*e);
						   box = i == 0 ? b : math::FAABB{{std::min(box.min.x, b.min.x), std::min(box.min.y, b.min.y), std::min(box.min.z, b.min.z)}, {std::max(box.max.x, b.max.x), std::max(box.max.y, b.max.y), std::max(box.max.z, b.max.z)}};
					   }
				   }
				   next.fovDegrees = a.Float("fov", next.fovDegrees);
				   next.orthographic = a.Bool("orthographic", next.orthographic);
				   cam.Restore(next);
				   const float aspect = m_view.w > 1.f && m_view.h > 1.f ? m_view.w / m_view.h : 1.6f;
				   if (const auto it = std::ranges::find(kViewIds, a.Str("view")); it != kViewIds.end())
					   cam.SetView(StandardView(it - kViewIds.begin()), box, aspect);
				   else if (a.Has("entities"))
					   cam.ZoomExtents(box, aspect);
				   return RemoteAfter(2, camera);
			   });
	api.Change("view.add", "Saves the current camera as a named view of the document. The game starts from the view whose name starts with 'Départ'.", {remote::Text("name", "Name of the view").Required()}, [this](const Args &a) -> Reply {
		m_editor.Checkpoint("sandbox.add.scene");
		m_editor.Doc().Views().push_back(m_editor.camera.Save(String(a.Str("name"))));
		m_editor.Doc().Touch();
		return Object({{"views", remote::List(m_editor.Doc().Views(), [](const SceneView &v) { return remote::Value(v.name); })}});
	});
	api.Change("view.show", "Moves the camera to a named view of the document.", {remote::Text("name", "Name given by scene.get").Required()}, [this, camera](const Args &a) -> Reply {
		const auto &all = m_editor.Doc().Views();
		const auto it = std::ranges::find_if(all, [&](const SceneView &v) { return v.name == a.Str("name"); });
		if (it == all.end())
			return Error{ErrorCode::NotFound, std::format("no view '{}'", a.Str("name")), Object({{"views", remote::List(all, [](const SceneView &v) { return remote::Value(v.name); })}})};
		m_editor.camera.Restore(*it);
		return RemoteAfter(2, camera);
	});
	api.Read("view.project", "Tells where points of the scene are in the window, for ui.click, ui.drag and ui.screenshot.", {remote::ArrayOf("points", remote::Type::Array, "Points [x, y, z] in meters").Required()}, [this](const Args &a) -> Reply {
		if (!m_viewShown || m_game || m_home)
			return Error{ErrorCode::Refused, "the 3D view is not visible: call panels.show with 'viewport'"};
		Json out = dataio::Node::MakeArray();
		for (const Json &item : a.Items("points")) {
			const auto p = ReadPoint(item, "points");
			if (!p)
				return p.Error();
			const auto at = Project(*p, m_view);
			if (at)
				out->Push(Object({{"x", std::round(at->x * 10.f) / 10.f}, {"y", std::round(at->y * 10.f) / 10.f}, {"visible", m_view.Contains(at->x, at->y)}}));
			else
				out->Push(Object({{"behind_camera", true}}));
		}
		return Object({{"points", out}});
	});
	api.Change("render.image", "Computes a final image of the scene from the current camera and writes it: .png, .jpg or .webp. What is not given comes from the render settings of the document (scene.get), which are not changed.",
			   {remote::Text("path", "Absolute path of the image").Required(), Overwrite(), remote::Text("engine", "'raster': real time, about a second; 'pathtrace': indirect light and soft shadows, slower").OneOf({"raster", "pathtrace"}), remote::Int("width", "Pixels").Between(16, 8192), remote::Int("height", "Pixels").Between(16, 8192),
				remote::Int("samples", "Path tracing: samples per pixel").Between(1, 65536), remote::Int("bounces", "Path tracing: light bounces").Between(0, 32), remote::Flag("transparent", "Path tracing: transparent background"),
				remote::Number("max_seconds", "Path tracing: stops there and writes the image with the samples done").Between(1, 50).Default(40)},
			   [this](const Args &a) -> Reply {
				   const fs::path path = a.Str("path");
				   if (const std::string e = Lower(path.extension().string()); e != ".png" && e != ".jpg" && e != ".jpeg" && e != ".webp")
					   return Error{ErrorCode::InvalidParams, "the path must end with .png, .jpg or .webp"};
				   if (const auto problem = remote::CheckOutputPath(path, a.Bool("overwrite")))
					   return *problem;
				   if (m_game)
					   return Error{ErrorCode::Refused, "the game is running: call game.stop first"};
				   if (Rendering())
					   return Error{ErrorCode::Refused, "an image is already being computed"};
				   RenderSettings settings = m_editor.Doc().Render();
				   if (a.Has("engine"))
					   settings.engine = a.Str("engine") == "pathtrace" ? RenderEngine::PathTrace : RenderEngine::Raster;
				   for (const auto &[name, field] : {std::pair("width", &RenderSettings::width), std::pair("height", &RenderSettings::height), std::pair("samples", &RenderSettings::samples), std::pair("bounces", &RenderSettings::bounces)})
					   if (a.Has(name))
						   settings.*field = int(a.Int(name));
				   settings.transparent = a.Bool("transparent", settings.transparent);
				   return RemoteRender(path, settings, a.Number("max_seconds"));
			   });
	api.Change("tool.set", "Chooses the modeling tool, used by ui.click in the 3D view.", {remote::Text("tool", "Tool").OneOf(std::move(tools)).Required()}, [this](const Args &a) -> Reply {
		if (m_game)
			return Error{ErrorCode::Refused, "the game is running: call game.stop first"};
		const auto it = std::ranges::find(kToolIds, a.Str("tool"));
		ShowPanel("viewport");
		(void)RunCommand(ToolActionId(modeling::ALL_TOOLS[size_t(it - kToolIds.begin())]));
		return RemoteAfter(2, [this] { return RemoteState(); });
	});
	api.Change("tool.measure", "Types an exact size for the operation in progress, or corrects the one just finished, then validates it: '2.5', '4;3' for a rectangle, '45' for an angle.", {remote::Text("value", "Size, as typed in the measurement box").Required()}, [this](const Args &a) -> Reply {
		if (!m_editor.TypeText(a.Str("value")))
			return Error{ErrorCode::Refused, "the current tool does not wait for a size", RemoteState()};
		m_editor.SubmitMeasure();
		return RemoteAfter(2, [this] { return RemoteState(); });
	});
}

remote::Task SandboxApp::RemoteRender(fs::path path, RenderSettings settings, double seconds) {
	StartRender(settings);
	while (Rendering() && m_tracer.Seconds() < seconds)
		co_yield Wait();
	const bool traced = settings.engine == RenderEngine::PathTrace, finished = !Rendering();
	if (!finished)
		StopRender();
	for (int i = 0; i < 2; ++i) // dernière image reprise par `UpdateRender`
		co_yield Wait();
	if (!m_renderError.empty()) {
		co_yield Done(Error{ErrorCode::Failed, m_renderError});
		co_return;
	}
	if (const Option<String> error = SavePicture(m_picture, path)) {
		co_yield Done(Error{ErrorCode::Failed, Shown(*error)});
		co_return;
	}
	Json out = Object({{"path", path.string()}, {"width", m_picture.width}, {"height", m_picture.height}, {"engine", RenderEngineName(settings.engine)}, {"finished", finished}});
	if (traced) {
		remote::Put(out, "samples", m_tracer.Samples());
		remote::Put(out, "seconds", std::round(m_tracer.Seconds() * 10.0) / 10.0);
	}
	co_yield Done(std::move(out));
}

// ── Mode Jeu, console ───────────────────────────────────────────────────────

Json SandboxApp::RemoteConsole(size_t limit, bool errorsOnly) const {
	std::vector<const game::GameMessage *> found;
	for (auto it = m_log.rbegin(); it != m_log.rend() && found.size() < limit; ++it)
		if (it->error || !errorsOnly)
			found.push_back(&*it);
	std::ranges::reverse(found);
	return Object({{"messages", remote::List(found, [](const game::GameMessage *m) {
						Json out = Object({{"text", m->text}, {"time", std::round(m->time * 100.0) / 100.0}});
						if (m->error)
							remote::Put(out, "error", true);
						if (m->script)
							remote::Put(out, "entity", m->source);
						if (m->line > 0)
							remote::Put(out, "line", m->line);
						return out;
					})}});
}

Json SandboxApp::RemoteGameState() const {
	Json out = Object({{"playing", m_game != nullptr}});
	if (m_game) {
		remote::Put(out, "time", std::round(m_game->Time() * 100.0) / 100.0);
		remote::Put(out, "player", PointJson(m_game->PlayerFeet()));
		remote::Put(out, "scripts", m_game->ScriptCount());
	}
	remote::Put(out, "errors", m_gameErrors);
	return out;
}

void SandboxApp::RemoteGame(remote::Api &api) {
	api.Change("game.play", "Starts the game on a copy of the scene, waits, and returns its state with its first messages. The mouse stays free, so that the user keeps the pointer.",
			   {remote::Number("wait", "Seconds of game before the answer").Between(0, 30).Default(1)}, [this](const Args &a) -> Reply {
				   if (m_game)
					   return Error{ErrorCode::Refused, "the game is already running", RemoteGameState()};
				   const size_t before = m_log.size();
				   StartGame();
				   m_game->SetMouseFree(true);
				   return RemotePlay(a.Number("wait"), before);
			   });
	api.Change("game.stop", "Stops the game and goes back to the editor; the scene is unchanged.", {}, [this](const Args &) -> Reply {
		if (!m_game)
			return Error{ErrorCode::Refused, "the game is not running"};
		StopGame();
		return RemoteAfter(2, [this] { return RemoteState(); });
	});
	api.Read("game.state", "Tells whether the game runs, its time, the position of the player and the number of errors.", {}, [this](const Args &) -> Reply { return RemoteGameState(); });
	api.Read("console.read", "Last messages of the console, oldest first: prints and errors of the scripts, warnings.", {remote::Int("limit", "Most messages returned").Between(1, 1000).Default(50), remote::Flag("errors_only", "Only the errors").Default(false)},
			 [this](const Args &a) -> Reply { return RemoteConsole(size_t(a.Int("limit")), a.Bool("errors_only")); });
	api.Read("script.check", "Checks the syntax of a script without running it: the given source, or the script of an entity (0: the scene).", {remote::Text("source", "Source code"), remote::Int("entity", "Id of the group; 0 is the scene").AtLeast(0)}, [this](const Args &a) -> Reply {
		if (a.Has("source") == a.Has("entity"))
			return Error{ErrorCode::InvalidParams, "give either 'source' or 'entity'"};
		std::string source = a.Str("source");
		if (a.Has("entity")) {
			const Entity *e = a.Int("entity") > 0 ? m_editor.Doc().Find(EntityId(a.Int("entity"))) : nullptr;
			if (!e && a.Int("entity") != 0)
				return Error{ErrorCode::NotFound, std::format("no entity {}; see scene.get", a.Int("entity"))};
			source = std::string(e ? e->behavior.script : m_editor.Doc().Game().script);
		}
		script::Interpreter checker;
		const auto checked = checker.Check(source, "script");
		if (checked.IsOk())
			return Object({{"valid", true}});
		return Object({{"valid", false}, {"error", checked.Error().Format()}, {"line", checked.Error().line}});
	});
}

remote::Task SandboxApp::RemotePlay(double seconds, size_t logged) {
	while (m_game && m_game->Time() < seconds)
		co_yield Wait();
	for (int i = 0; i < 2; ++i) // les messages du dernier pas sont versés dans la console à l'image suivante
		co_yield Wait();
	Json out = RemoteGameState();
	remote::Put(out, "messages", RemoteConsole(std::max<size_t>(1, m_log.size() > logged ? m_log.size() - logged : 50), false)->Get("messages"));
	co_yield Done(std::move(out));
}

} // namespace sandbox
