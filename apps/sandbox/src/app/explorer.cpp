// Explorateur de fichiers du projet : arbre des dossiers, fichiers en vignettes, actions selon le
// type (ouvrir, éditer, insérer, importer, attribuer) ; double-clic : action principale.
#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>

#include <sdl3/io/filesystem.hpp>

#include "ui_kit.hpp"

namespace sandbox {

namespace {

namespace fs = std::filesystem;

enum class FileKind : uint8_t { Folder, Project, Scene, Script, Json, Object, Model, Sound, Image, Other };

FileKind KindOf(const fs::path &p) {
	const std::string ext = Lower(p.extension().string());
	if (ext == ".project")
		return FileKind::Project;
	if (ext == ".scene" || ext == ".sandbox")
		return FileKind::Scene;
	if (ext == ".script")
		return FileKind::Script;
	if (ext == ".json")
		return FileKind::Json;
	if (ext == ".object")
		return FileKind::Object;
	if (ext == ".model" || ext == ".gltf" || ext == ".glb")
		return FileKind::Model;
	if (ext == ".ogg" || ext == ".wav" || ext == ".mp3" || ext == ".flac")
		return FileKind::Sound;
	if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".webp")
		return FileKind::Image;
	return FileKind::Other;
}

char32_t IconOf(FileKind k) {
	switch (k) {
	case FileKind::Folder: return Ico(MI::FOLDER);
	case FileKind::Project:
	case FileKind::Model: return Ico(MI::VIEW_IN_AR);
	case FileKind::Scene: return Ico(MI::DASHBOARD);
	case FileKind::Script: return Ico(MI::CODE);
	case FileKind::Object: return Ico(MI::CATEGORY);
	case FileKind::Sound: return Ico(MI::VOLUME_UP);
	case FileKind::Image: return Ico(MI::IMAGE);
	case FileKind::Json:
	case FileKind::Other: break;
	}
	return Ico(MI::DESCRIPTION);
}

/// Verbe de l'action principale d'un fichier ; vide : aucune.
std::string_view VerbOf(FileKind k) {
	switch (k) {
	case FileKind::Folder:
	case FileKind::Project:
	case FileKind::Scene: return "sandbox.open.3";
	case FileKind::Script:
	case FileKind::Json: return "sandbox.edit";
	case FileKind::Object: return "sandbox.insert";
	case FileKind::Model: return "sandbox.import";
	case FileKind::Sound:
	case FileKind::Image: return "sandbox.assign";
	case FileKind::Other: break;
	}
	return {};
}

/// Fichiers lisibles comme texte dans l'éditeur du centre.
bool IsText(FileKind k) { return k == FileKind::Script || k == FileKind::Json || k == FileKind::Project || k == FileKind::Scene || k == FileKind::Object; }

} // namespace

fs::path SandboxApp::ExplorerRoot() const {
	if (m_project)
		return m_project->Folder();
	if (!m_path.empty())
		return fs::path(m_path).parent_path();
	return sdl3::filesystem::LocateResource("apps/sandbox/projects");
}

void SandboxApp::OpenFileInEditor(const std::string &path) {
	for (size_t i = 0; i < m_files.size(); ++i)
		if (m_files[i].path == path) {
			m_activeFile = int(i);
			ShowPanel("script");
			return;
		}
	std::ifstream in(path, std::ios::binary);
	if (!in)
		return Say(ui::TrF("sandbox.cannot.read", path), Tone::Danger);
	std::stringstream text;
	text << in.rdbuf();
	m_files.push_back({path, String(text.str()), String(text.str())});
	m_activeFile = int(m_files.size()) - 1;
	ShowPanel("script");
}

bool SandboxApp::SaveOpenFile() {
	if (!FileActive())
		return false;
	OpenFile &f = m_files[size_t(m_activeFile)];
	std::ofstream out(f.path, std::ios::binary | std::ios::trunc);
	if (!out) {
		Say(ui::TrF("sandbox.cannot.write", f.path), Tone::Danger);
		return false;
	}
	out.write(f.text.data(), std::streamsize(f.text.size()));
	f.saved = f.text;
	// Les scripts de la scène qui viennent de ce fichier sont relus (même contenu partout).
	std::error_code ec;
	const fs::path scene = m_path.empty() ? fs::path() : fs::path(m_path).parent_path();
	const auto same = [&](const String &rel) { return !rel.IsEmpty() && fs::equivalent(scene / rel.c_str(), f.path, ec); };
	Document &doc = m_editor.Doc();
	if (same(doc.Game().scriptFile))
		doc.Game().script = f.text;
	for (Entity &e : doc.Entities())
		if (same(e.behavior.scriptFile))
			e.behavior.script = f.text;
	m_paramsKey.clear(); // paramètres relus
	Say(ui::TrF("sandbox.saved", fs::path(f.path).filename().string()), Tone::Success);
	return true;
}

ui::WidgetBuilder SandboxApp::BuildExplorerPanel() {
	const ui::Theme &th = m_ui->GetTheme();
	std::error_code ec;
	const fs::path root = ExplorerRoot();
	if (m_explorerDir.empty() || !fs::is_directory(m_explorerDir, ec) || fs::relative(m_explorerDir, root, ec).string().starts_with(".."))
		m_explorerDir = root.string();
	const auto enter = [this](const std::string &dir) {
		m_explorerDir = dir;
		m_explorerOpen.insert(dir);
		m_explorerSel.clear();
	};
	const auto open = [this, enter](const std::string &path, FileKind kind) {
		if (kind == FileKind::Folder)
			return enter(path);
		m_later.push_back([this, path, kind] {
			if (kind == FileKind::Project || kind == FileKind::Scene)
				OpenPath(path);
			else if (kind == FileKind::Script || kind == FileKind::Json)
				OpenFileInEditor(path);
			else if (kind == FileKind::Object || kind == FileKind::Model)
				InsertFile(path);
			else if (kind != FileKind::Other)
				AssignFile(path);
		});
	};

	// ── Arbre des dossiers ──
	ui::WidgetBuilder tree = ui::Column().Gap(1.f).Padding(5.f);
	const std::function<void(const fs::path &, int)> folder = [&](const fs::path &dir, int depth) {
		const std::string path = dir.string();
		const bool unfolded = depth == 0 || m_explorerOpen.contains(path);
		std::vector<fs::path> children;
		for (const auto &entry : fs::directory_iterator(dir, ec))
			if (entry.is_directory(ec) && !entry.path().filename().string().starts_with("."))
				children.push_back(entry.path());
		std::ranges::sort(children);
		ui::WidgetBuilder row = ui::Row().Class("list-row").Height(26.f).Shrink(0.f).Gap(5.f).Padding(math::Sides{4.f + float(depth) * 13.f, 0.f, 6.f, 0.f}).AlignItems(ui::Align::Center).Cursor(sdl3::SystemCursor::POINTER).OnClick([enter, path] { enter(path); });
		if (path == m_explorerDir)
			row.Class("selected");
		row.Child(children.empty() || depth == 0 ? ui::Box().Width(16.f).Shrink(0.f).PassThrough() : ui::ToolButton(Ico(unfolded ? MI::EXPAND_MORE : MI::CHEVRON_RIGHT)).Width(16.f).Height(22.f).Shrink(0.f).OnClick([this, path] {
			if (!m_explorerOpen.erase(path))
				m_explorerOpen.insert(path);
		}));
		row.Child(ui::ImageView(Ico(unfolded ? MI::FOLDER_OPEN : MI::FOLDER)).Width(16.f).Height(16.f).Shrink(0.f).Color(th.accent).PassThrough());
		row.Child(ui::Text(depth == 0 && m_project ? std::string(m_project->name) : dir.filename().string()).FontSize(12.5f).Ellipsis().Grow().MinWidth(0.f).PassThrough());
		tree.Child(std::move(row));
		if (unfolded && depth < 12)
			for (const fs::path &child : children)
				folder(child, depth + 1);
	};
	folder(root, 0);

	// ── Fichiers du dossier courant ──
	struct File {
		fs::path path;
		FileKind kind;
	};
	const std::string needle = Lower(m_explorerFilter);
	std::vector<File> files;
	for (const auto &entry : fs::directory_iterator(m_explorerDir, ec))
		if (const std::string name = entry.path().filename().string(); !name.starts_with(".") && (needle.empty() || Lower(name).contains(needle)))
			files.push_back({entry.path(), entry.is_directory(ec) ? FileKind::Folder : KindOf(entry.path())});
	std::ranges::sort(files, [](const File &a, const File &b) { return (a.kind == FileKind::Folder) != (b.kind == FileKind::Folder) ? a.kind == FileKind::Folder : a.path.filename() < b.path.filename(); });
	ui::WidgetBuilder flow = ui::Flow().Gap(5.f).Padding(8.f);
	for (const File &f : files) {
		const std::string path = f.path.string();
		ui::WidgetBuilder tile = ui::Column().Class("tile").Width(98.f).Height(76.f).Gap(5.f).Padding(6.f).Justify(ui::Justify::Center).AlignItems(ui::Align::Center).Cursor(sdl3::SystemCursor::POINTER).Tooltip(f.path.filename().string());
		if (path == m_explorerSel)
			tile.Class("selected");
		tile.OnMouseEvent([this, open, path, kind = f.kind](const ui::PointerEvent &e) {
			if (e.kind != ui::PointerEvent::Kind::Press || e.button != sdl3::MouseButton::Left)
				return;
			m_explorerSel = path;
			if (e.clicks == 2)
				open(path, kind);
		});
		if (f.kind != FileKind::Folder)
			tile.Draggable("file:" + path).DragLabel(f.path.filename().string());
		std::vector<ui::MenuItem> menu;
		if (const std::string_view verb = VerbOf(f.kind); !verb.empty())
			menu.push_back(Action(verb, [open, path, kind = f.kind] { open(path, kind); }));
		if (f.kind == FileKind::Script)
			menu.push_back(Action("sandbox.assign.to.group", [this, path] { AssignFile(path); }, OnlySelected() != nullptr));
		if (IsText(f.kind) && f.kind != FileKind::Script && f.kind != FileKind::Json)
			menu.push_back(Action("sandbox.edit.as.text", [this, path] { m_later.push_back([this, path] { OpenFileInEditor(path); }); }));
		if (!menu.empty())
			tile.ContextMenu(std::move(menu));
		flow.Child(tile.Children({
			ui::ImageView(IconOf(f.kind)).Width(28.f).Height(28.f).Shrink(0.f).Color(f.kind == FileKind::Folder ? th.accent : th.textDim).PassThrough(),
			ui::Text(f.path.filename().string()).FontSize(11.5f).Ellipsis().Width(86.f).TextAlign(ui::TextAlign::Center).PassThrough(),
		}));
	}
	const std::string where = fs::relative(m_explorerDir, root, ec).generic_string();
	const FileKind chosen = m_explorerSel.empty() ? FileKind::Other : fs::is_directory(m_explorerSel, ec) ? FileKind::Folder : KindOf(m_explorerSel);
	const std::string_view verb = VerbOf(chosen);
	ui::WidgetBuilder bar = PanelBar().Children({
		ui::ToolButton(Ico(MI::ARROW_UPWARD)).Id("explorer.up").Width(27.f).Height(27.f).Shrink(0.f).Tooltip(ui::Tr("sandbox.parent.folder")).Disabled(where == ".").OnClick([this, enter] { enter(fs::path(m_explorerDir).parent_path().string()); }),
		ui::Text(where == "." ? std::string("/") : "/" + where).Class("muted").FontSize(12.f).Ellipsis().Grow().MinWidth(0.f),
		SmallButton(ui::Tr(verb.empty() ? "sandbox.open.3" : verb), [open, path = m_explorerSel, chosen] { open(path, chosen); }).Id("explorer.open").Disabled(verb.empty()),
		ui::LineEdit().Id("explorer.filter").Bind(m_explorerFilter).Placeholder(ui::Tr("sandbox.filter.files")).Icon(Ico(MI::SEARCH)).Width(190.f).Height(27.f),
		ui::ToolButton(Ico(MI::REFRESH)).Id("explorer.refresh").Width(27.f).Height(27.f).Shrink(0.f).Tooltip(ui::Tr("sandbox.refresh")).OnClick([this] { ++m_uiRevision; }),
	});
	return ui::Column().Grow().MinHeight(0.f).Children({
		std::move(bar),
		ui::Row().Grow().MinHeight(0.f).AlignItems(ui::Align::Stretch).Children({
			ui::Scroll().Id("explorer.tree").Class("activities").Width(218.f).Shrink(0.f).Child(std::move(tree)),
			ui::Scroll().Id("explorer.files").Grow().MinWidth(0.f).Child(files.empty() ? ui::Box().Padding(12.f).Child(Hint(ui::Tr("sandbox.empty.folder"))) : std::move(flow)),
		}),
	});
}

} // namespace sandbox
