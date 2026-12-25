// Explorateur de fichiers du projet (région du bas, comme l'ancienne version) : arbre des
// dossiers, fichiers en vignettes, actions selon le type (ouvrir, éditer, insérer, importer,
// attribuer) ; double-clic : action principale.
#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>

#include <sdl3/io/filesystem.hpp>

#include "sandbox/app/sandbox_app.hpp"

namespace sandbox {

namespace {

namespace fs = std::filesystem;
using ui::icons::MaterialIcons;

enum class FileKind : uint8_t { Folder, Project, Scene, Script, Json, Object, Model, Sound, Image, Other };

FileKind KindOf(const fs::path &p) {
	std::string ext = p.extension().string();
	std::ranges::transform(ext, ext.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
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
	case FileKind::Folder: return ui::icons::Codepoint(MaterialIcons::FOLDER);
	case FileKind::Project: return ui::icons::Codepoint(MaterialIcons::VIEW_IN_AR);
	case FileKind::Scene: return ui::icons::Codepoint(MaterialIcons::DASHBOARD);
	case FileKind::Script: return ui::icons::Codepoint(MaterialIcons::CODE);
	case FileKind::Json: return ui::icons::Codepoint(MaterialIcons::DESCRIPTION);
	case FileKind::Object: return ui::icons::Codepoint(MaterialIcons::CATEGORY);
	case FileKind::Model: return ui::icons::Codepoint(MaterialIcons::VIEW_IN_AR);
	case FileKind::Sound: return ui::icons::Codepoint(MaterialIcons::VOLUME_UP);
	case FileKind::Image: return ui::icons::Codepoint(MaterialIcons::IMAGE);
	default: return ui::icons::Codepoint(MaterialIcons::DESCRIPTION);
	}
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
	if (!in) {
		Ui().Notify("Impossible de lire " + path, Theme().danger, 4.f);
		return;
	}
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
		Ui().Notify("Impossible d'écrire " + f.path, Theme().danger, 4.f);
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
	Ui().Notify("Enregistré : " + fs::path(f.path).filename().string(), Theme().success);
	return true;
}

ui::WidgetBuilder SandboxApp::BuildExplorerPanel() {
	Editor &ed = m_editor;
	const ui::Theme &th = Theme();
	std::error_code ec;
	const fs::path root = ExplorerRoot();
	if (m_explorerDir.empty() || !fs::is_directory(m_explorerDir, ec) || fs::relative(m_explorerDir, root, ec).string().starts_with(".."))
		m_explorerDir = root.string();
	ui::WidgetBuilder col = ui::Column().Gap(4);
	col.Child(ui::Section(ui::Tr("sandbox.files"), ui::icons::Codepoint(MaterialIcons::FOLDER)));
	ui::WidgetBuilder body = ui::Row().Gap(8).Grow();
	// ── Arbre des dossiers (colonne gauche) ──
	ui::WidgetBuilder tree = ui::Column().Gap(1).Width(210.f);
	std::function<void(const fs::path &, int)> folder = [&](const fs::path &dir, int depth) {
		const bool on = dir.string() == m_explorerDir;
		const bool open = m_explorerOpen.contains(dir.string()) || depth == 0;
		const std::string label = depth == 0 ? (m_project ? std::string(m_project->name) : dir.filename().string()) : dir.filename().string();
		tree.Child(ui::Row().Gap(4).AlignItems(ui::Align::Center).Padding(math::Sides{4.f + float(depth) * 12.f, 2.f, 4.f, 2.f})
					   .Background(on ? sdl3::WithAlpha(th.accent, 60) : th.widget)
					   .Children({
						   ui::ToolButton(ui::icons::Codepoint(open ? MaterialIcons::FOLDER_OPEN : MaterialIcons::FOLDER)).Width(20.f).Height(20.f)
							   .Icon(ui::icons::Codepoint(open ? MaterialIcons::FOLDER_OPEN : MaterialIcons::FOLDER))
							   .OnClick([this, dir] {
								   m_explorerDir = dir.string();
								   if (!m_explorerOpen.erase(dir.string()))
									   m_explorerOpen.insert(dir.string());
								   m_explorerSel.clear();
							   }),
						   ui::Selectable(label).Grow().Selected(on).FontSize(12.f).OnClick([this, dir] {
							   m_explorerDir = dir.string();
							   if (!m_explorerOpen.erase(dir.string()))
								   m_explorerOpen.insert(dir.string());
							   m_explorerSel.clear();
						   }),
					   }));
		if (!open)
			return;
		std::vector<fs::path> children;
		for (const auto &entry : fs::directory_iterator(dir, ec))
			if (entry.is_directory(ec) && !entry.path().filename().string().starts_with("."))
				children.push_back(entry.path());
		std::ranges::sort(children);
		for (const fs::path &child : children)
			folder(child, depth + 1);
	};
	folder(root, 0);
	body.Child(ui::Scroll().Width(214.f).Grow().Child(std::move(tree)));
	// ── Fichiers du dossier courant (droite) ──
	std::vector<fs::path> entries;
	for (const auto &entry : fs::directory_iterator(m_explorerDir, ec))
		if (!entry.path().filename().string().starts_with("."))
			entries.push_back(entry.path());
	std::ranges::sort(entries, [&](const fs::path &a, const fs::path &b) {
		const bool da = fs::is_directory(a, ec), db = fs::is_directory(b, ec);
		return da != db ? da : a.filename() < b.filename();
	});
	const fs::path selected = m_explorerSel;
	const FileKind kind = m_explorerSel.empty() ? FileKind::Other : KindOf(selected);
	Entity *target = ed.SelectedEntities().size() == 1 ? ed.Doc().Find(ed.SelectedEntities().front()) : nullptr;
	const auto open = [&](const fs::path &p, FileKind k) {
		switch (k) {
		case FileKind::Project:
		case FileKind::Scene: Load(p.string()); break;
		case FileKind::Script:
		case FileKind::Json: OpenFileInEditor(p.string()); break;
		case FileKind::Object: {
			const math::FVector3 t = ed.camera.Target();
			ed.Checkpoint("Insérer un objet");
			if (auto r = ed.Doc().InsertObject(p, {t.x, 0.f, t.z}); r.IsError())
				Ui().Notify(std::string(r.Error()), Theme().danger, 5.f);
			else {
				ed.ClearSelection();
				ed.SelectEntity(r.Value());
			}
			break;
		}
		case FileKind::Model: {
			const math::FVector3 t = ed.camera.Target();
			if (auto r = ed.ImportModel(String(p.string()), {t.x, 0.f, t.z}, m_importScale); r.IsError())
				Ui().Notify(std::string(r.Error()), Theme().danger, 5.f);
			break;
		}
		default: break;
		}
	};
	ui::WidgetBuilder right = ui::Column().Grow().Gap(4);
	const std::string where = fs::relative(m_explorerDir, root, ec).generic_string();
	ui::WidgetBuilder head = ui::Row().Gap(6).AlignItems(ui::Align::Center);
	head.Child(ui::Label(where == "." ? "/" : "/" + where).Color(th.textDim).FontSize(12.f).Grow().Ellipsis());
	head.Child(ui::LineEdit().Id("explorer.filter").Bind(m_explorerFilter).Placeholder(ui::Tr("sandbox.filter.files")).Width(140.f).Height(26.f));
	if (!m_explorerSel.empty()) {
		if (kind == FileKind::Project || kind == FileKind::Scene)
			head.Child(ui::Button(ui::Tr("sandbox.open.3")).FontSize(11.f).Height(24.f).OnClick([open, selected, kind] { open(selected, kind); }));
		if (IsText(kind))
			head.Child(ui::Button(ui::Tr("sandbox.edit")).FontSize(11.f).Height(24.f).OnClick([this, selected] { OpenFileInEditor(selected.string()); }));
		if (kind == FileKind::Object)
			head.Child(ui::Button(ui::Tr("sandbox.insert")).FontSize(11.f).Height(24.f).OnClick([open, selected, kind] { open(selected, kind); }));
		if (kind == FileKind::Model)
			head.Child(ui::Button(ui::Tr("sandbox.import")).FontSize(11.f).Height(24.f).OnClick([open, selected, kind] { open(selected, kind); }));
		const fs::path scene = m_path.empty() ? fs::path() : fs::path(m_path).parent_path();
		if (kind == FileKind::Script && target)
			head.Child(ui::Button(ui::Tr("sandbox.assign.to.group")).FontSize(11.f).Height(24.f).OnClick([this, selected, scene] {
				Editor &e = m_editor;
				if (e.SelectedEntities().size() != 1)
					return;
				Entity *t = e.Doc().Find(e.SelectedEntities().front());
				if (!t)
					return;
				e.Checkpoint("Attribuer un script");
				t = e.Doc().Find(t->id);
				std::ifstream in(selected, std::ios::binary);
				std::stringstream text;
				text << in.rdbuf();
				std::error_code ec2;
				t->behavior.scriptFile = String(fs::relative(selected, scene, ec2).generic_string());
				t->behavior.script = String(text.str());
				e.Doc().Touch();
			}));
		if (kind == FileKind::Sound && target)
			head.Child(ui::Button(ui::Tr("sandbox.assign.to.group")).FontSize(11.f).Height(24.f).OnClick([this, selected] {
				Editor &e = m_editor;
				if (e.SelectedEntities().size() != 1)
					return;
				Entity *t = e.Doc().Find(e.SelectedEntities().front());
				if (!t)
					return;
				e.Checkpoint("Attribuer un son");
				e.Doc().Find(e.SelectedEntities().front())->behavior.sound = String(selected.filename().string());
				e.Doc().Touch();
			}));
		if (kind == FileKind::Image) {
			Item2D *image = ed.Doc().Overlay().Find(m_item2D);
			head.Child(ui::Button(ui::Tr("sandbox.assign.to.2d.image")).FontSize(11.f).Height(24.f).Disabled(!(image && image->shape == Shape2D::Image))
						   .OnClick([this, selected, scene] {
							   Editor &e = m_editor;
							   Item2D *it = e.Doc().Overlay().Find(m_item2D);
							   if (!it || it->shape != Shape2D::Image)
								   return;
							   e.Change("Image (2D)", false);
							   std::error_code ec2;
							   it->image = String(fs::relative(selected, scene, ec2).generic_string());
						   }));
		}
	}
	right.Child(std::move(head));
	ui::WidgetBuilder flow = ui::Flow().Gap(6.f);
	size_t shown = 0;
	for (const fs::path &p : entries) {
		const bool isDir = fs::is_directory(p, ec);
		const FileKind fk = isDir ? FileKind::Folder : KindOf(p);
		const std::string stem = p.stem().string();
		if (!m_explorerFilter.empty() && stem.find(m_explorerFilter) == std::string::npos)
			continue;
		++shown;
		const bool on = p.string() == m_explorerSel;
		ui::WidgetBuilder tile = ui::Column().Width(104.f).Height(78.f).Gap(1.f).AlignItems(ui::Align::Center).Padding(4.f)
									 .Background(on ? sdl3::WithAlpha(th.accent, 60) : th.widget).BorderRadius(math::Corners(6.f));
		tile.Child(ui::Selectable(stem).Icon(IconOf(fk)).Grow().Selected(on).FontSize(11.5f).Tooltip(p.filename().string())
					   .OnClick([this, p, isDir] {
						   m_explorerSel = isDir ? std::string() : p.string();
						   if (isDir)
							   m_explorerDir = p.string();
					   }));
		tile.Child(ui::Button(isDir ? std::string(ui::Tr("sandbox.folder.lower")) : std::string(p.extension().string())).FontSize(10.f).Height(20.f)
					   .OnClick([this, p, isDir, fk, open] {
						   if (isDir) {
							   m_explorerOpen.insert(p.string());
							   m_explorerDir = p.string();
							   m_explorerSel.clear();
						   } else {
							   m_explorerSel = p.string();
							   open(p, fk);
						   }
					   }));
		flow.Child(std::move(tile));
	}
	if (shown == 0)
		right.Child(ui::Label(ui::Tr("sandbox.empty.folder")).Color(th.textDim).FontSize(12.f));
	else
		right.Child(std::move(flow));
	body.Child(std::move(right));
	col.Child(std::move(body));
	return col;
}

} // namespace sandbox
