// Ressources du projet : scènes, objets, modèles, sons, scripts, images ; à glisser dans la vue ou
// à double-cliquer.
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <sstream>

#include <sdl3/io/filesystem.hpp>

#include "ui_kit.hpp"

namespace sandbox {

namespace fs = std::filesystem;

void SandboxApp::ScanAssets() {
	m_assets.clear();
	m_assetsFor = m_path;
	std::error_code ec;
	const auto scan = [&](const fs::path &root, bool project) {
		if (!fs::is_directory(root, ec))
			return;
		for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
			if (ec || it.depth() > 3)
				break;
			if (!it->is_regular_file(ec))
				continue;
			const fs::path &p = it->path();
			const std::string ext = Lower(p.extension().string());
			Asset a;
			a.path = p.string();
			a.name = fs::relative(p, root, ec).generic_string();
			if (ext == ".gltf" || ext == ".glb" || ext == ".model")
				a.kind = Asset::Kind::Model;
			else if (project && ext == ".scene")
				a.kind = Asset::Kind::Scene;
			else if (project && ext == ".object")
				a.kind = Asset::Kind::Object;
			else if (project && (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".webp"))
				a.kind = Asset::Kind::Image;
			else if (project && ext == ".script")
				a.kind = Asset::Kind::Script;
			else
				continue;
			m_assets.push_back(std::move(a));
		}
	};
	if (m_project)
		scan(m_project->Folder(), true);
	else if (!m_path.empty())
		scan(fs::path(m_path).parent_path(), true);
	scan(sdl3::filesystem::LocateResource("assets/models"), false);
	for (const std::string &file : m_sound.Files())
		m_assets.push_back({Asset::Kind::Sound, file, file, file});
	std::ranges::stable_sort(m_assets, {}, &Asset::kind);
}

void SandboxApp::InsertFile(const std::string &path) {
	const math::FVector3 t = m_editor.camera.Target();
	const math::FVector3 at{t.x, 0.f, t.z};
	if (Lower(fs::path(path).extension().string()) == ".object") {
		m_editor.Checkpoint("sandbox.insert.object");
		const auto r = m_editor.Doc().InsertObject(path, at);
		if (r.IsError())
			return Say(r.Error(), Tone::Danger, 5.f);
		m_editor.ClearSelection();
		m_editor.SelectEntity(r.Value());
	} else if (const auto r = m_editor.ImportModel(String(path), at, m_importScale); r.IsError()) {
		return Say(r.Error(), Tone::Danger, 5.f);
	}
	ShowPanel("viewport");
}

void SandboxApp::AssignFile(const std::string &path) {
	const std::string ext = Lower(fs::path(path).extension().string());
	std::error_code ec;
	const String relative(m_path.empty() ? fs::path(path).generic_string() : fs::relative(path, fs::path(m_path).parent_path(), ec).generic_string());
	if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".webp") {
		if (m_workspace == "overlay") {
			if (const Item2D *it = m_editor.Doc().Overlay().Find(m_item2D); it && it->shape == Shape2D::Image)
				return EditItem2D(m_item2D, "sandbox.image", false, [&](Item2D &i) { i.image = relative; });
			return Say("sandbox.select.an.image.item", Tone::Warning);
		}
		return EditMaterial("sandbox.image", false, [&](modeling::Material &m) { m.image = relative; });
	}
	const Entity *target = OnlySelected();
	if (!target)
		return Say("sandbox.select.a.group", Tone::Warning);
	if (ext == ".script") {
		std::ifstream in(path, std::ios::binary);
		if (!in)
			return Say(ui::TrF("sandbox.cannot.read", path), Tone::Danger, 5.f);
		std::stringstream text;
		text << in.rdbuf();
		EditEntity(target->id, "sandbox.assign.script", false, [&](Entity &e) {
			e.behavior.scriptFile = relative;
			e.behavior.script = String(text.str());
		});
	} else { // un son : nom de fichier de assets/sounds
		EditEntity(target->id, "sandbox.assign.sound", false, [&](Entity &e) { e.behavior.sound = String(fs::path(path).filename().string()); });
	}
	Say(ui::TrF("sandbox.assigned", fs::path(path).filename().string(), Shown(m_editor.Doc().Find(target->id)->name)), Tone::Success);
}

ui::WidgetBuilder SandboxApp::BuildAssetsPanel() {
	if (m_assetsFor != m_path)
		ScanAssets();
	const ui::Theme &th = m_ui->GetTheme();
	const Entity *target = OnlySelected();
	static constexpr std::array<std::pair<std::string_view, MI>, 6> kKinds = {{{"sandbox.assets.scenes", MI::DASHBOARD}, {"sandbox.assets.objects", MI::CATEGORY}, {"sandbox.assets.models", MI::VIEW_IN_AR}, {"sandbox.sounds", MI::VOLUME_UP}, {"sandbox.assets.scripts", MI::CODE}, {"sandbox.assets.images", MI::IMAGE}}};
	ui::WidgetBuilder bar = PanelBar().Children({
		ui::LineEdit().Id("asset.filter").Bind(m_assetFilter).Placeholder(ui::Tr("sandbox.filter.assets")).Icon(Ico(MI::SEARCH)).Height(27.f).Grow().MinWidth(80.f),
		ui::Text(ui::Tr("sandbox.import.scale")).Class("muted").FontSize(12.f).Shrink(0.f),
		ui::SpinBox(0.001f, 1000.f, 0.05f).Id("asset.scale").Bind(m_importScale).ShowValue(3, " ×").Width(96.f).Height(26.f).Shrink(0.f),
		ui::ToolButton(Ico(MI::REFRESH)).Id("asset.refresh").Width(27.f).Height(27.f).Shrink(0.f).Tooltip(ui::Tr("sandbox.refresh")).OnClick([this] {
			ScanAssets();
			++m_uiRevision;
		}),
		SmallButton(ui::Tr("sandbox.save.group.as.object"), [this] {
			const Entity *e = OnlySelected();
			if (!e || !m_project)
				return;
			const std::string name = std::string(e->name) + ".object";
			const fs::path file = m_project->Folder() / "objects" / name;
			if (const auto error = m_editor.Doc().SaveObject(e->id, file))
				return Say(*error, Tone::Danger, 5.f);
			sandbox::Project::AddUnique(m_project->objects, m_project->Relative(file));
			if (const auto error = m_project->Save())
				Say(*error, Tone::Danger, 5.f);
			else
				Say(ui::TrF("sandbox.object.saved", name), Tone::Success);
			ScanAssets();
			++m_uiRevision;
		}).Id("asset.save").Icon(Ico(MI::SAVE)).Disabled(!m_project || !target),
	});
	ui::WidgetBuilder page = ui::Column().Gap(8.f).Padding(8.f);
	const std::string needle = Lower(m_assetFilter);
	bool any = false;
	for (size_t kind = 0; kind < kKinds.size(); ++kind) {
		std::vector<const Asset *> found;
		for (const Asset &a : m_assets)
			if (size_t(a.kind) == kind && (needle.empty() || Lower(a.name).contains(needle)))
				found.push_back(&a);
		if (found.empty())
			continue;
		any = true;
		page.Child(Card(std::format("assets.{}", kind), kKinds[kind].first, kKinds[kind].second, [&] {
			ui::WidgetBuilder flow = ui::Flow().Gap(4.f);
			for (size_t i = 0; i < found.size(); ++i) {
				const Asset &a = *found[i];
				const auto use = [this, path = a.path, k = a.kind] {
					m_later.push_back([this, path, k] {
						if (k == Asset::Kind::Scene)
							OpenPath(path);
						else if (k == Asset::Kind::Object || k == Asset::Kind::Model)
							InsertFile(path);
						else
							AssignFile(path);
					});
				};
				const std::string_view verb = a.kind == Asset::Kind::Scene ? "sandbox.open.3" : a.kind == Asset::Kind::Object || a.kind == Asset::Kind::Model ? "sandbox.insert" : "sandbox.assign";
				ui::WidgetBuilder row = ListRow(Ico(kKinds[kind].second), a.name, th.accent);
				row.Id(std::format("asset.{}.{}", kind, i)).Width(248.f).Tooltip(std::format("{}\n{}", a.path, ui::Tr("sandbox.asset.help"))).Draggable("file:" + a.path).DragLabel(fs::path(a.path).filename().string()).OnMouseEvent([use](const ui::PointerEvent &e) {
					if (e.kind == ui::PointerEvent::Kind::Press && e.button == sdl3::MouseButton::Left && e.clicks == 2)
						use();
				});
				row.Child(MiniButton(a.kind == Asset::Kind::Scene ? MI::FOLDER_OPEN : a.kind == Asset::Kind::Object || a.kind == Asset::Kind::Model ? MI::ADD : MI::CHECK, ui::Tr(verb), use));
				std::vector<ui::MenuItem> menu{Action(verb, use)};
				if (a.kind == Asset::Kind::Script)
					menu.push_back(Action("sandbox.edit", [this, path = a.path] { m_later.push_back([this, path] { OpenFileInEditor(path); }); }));
				row.ContextMenu(std::move(menu));
				flow.Child(std::move(row));
			}
			return flow;
		}, std::to_string(found.size())));
	}
	if (!any)
		page.Child(ui::EmptyState(Ico(MI::PERM_MEDIA), ui::Tr("sandbox.assets"), ui::Tr("sandbox.no.asset")));
	return Sheet(std::move(bar), std::move(page), "assets.scroll");
}

} // namespace sandbox
