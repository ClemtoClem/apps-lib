// Écran d'accueil : rouvrir un projet récent, ouvrir un
// exemple ou un projet existant, ou en créer un ; l'éditeur s'affiche ensuite.
#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>

#include <sdl3/io/dialog.hpp>
#include <sdl3/io/filesystem.hpp>

#include "ui_kit.hpp"

namespace sandbox {

namespace {

namespace fs = std::filesystem;
constexpr size_t kMaxRecent = 12;

fs::path RecentFile() {
	return fs::path(sdl3::filesystem::AppDataDir("sandbox").c_str()) / "recent.txt";
}

/// Nom affiché d'un projet ou d'une scène : son index (`nom.project`) ou son fichier.
std::string DisplayName(const fs::path &path) {
	if (path.extension() == ".project")
		if (auto p = sandbox::Project::Load(path))
			return std::string(p.Value().name);
	return path.stem().string();
}

} // namespace

void SandboxApp::LoadRecent() {
	m_recent.clear();
	std::ifstream in(RecentFile());
	std::error_code ec;
	for (std::string line; std::getline(in, line);)
		if (!line.empty() && fs::exists(line, ec) && std::ranges::find(m_recent, line) == m_recent.end())
			m_recent.push_back(line);
}

void SandboxApp::AddRecent(const std::string &path) {
	std::error_code ec;
	const std::string full = fs::absolute(path, ec).lexically_normal().string();
	std::erase(m_recent, full);
	m_recent.insert(m_recent.begin(), full);
	if (m_recent.size() > kMaxRecent)
		m_recent.resize(kMaxRecent);
	SaveRecent();
}

void SandboxApp::SaveRecent() const {
	const fs::path file = RecentFile();
	std::error_code ec;
	fs::create_directories(file.parent_path(), ec);
	std::ofstream out(file, std::ios::trunc);
	for (const std::string &r : m_recent)
		out << r << '\n';
}

void SandboxApp::CreateProject(const std::string &folder, const std::string &name) {
	if (m_loading.exchange(true))
		return; // un chargement est déjà en cours
	m_loadingLabel = std::string(ui::Tr("sandbox.creating.project"));
	// La construction et l'enregistrement se font en arrière-plan : l'interface reste fluide.
	jobs::ThreadPool::Global().Submit([this, folder, name] {
		LoadOutcome outcome = CreateProjectOutcome(folder, name);
		std::lock_guard lock(m_loadMutex);
		m_loadResult = std::move(outcome);
		m_loading = false;
	});
}

ui::WidgetBuilder SandboxApp::BuildHomePanel() {
	const ui::Theme &th = m_ui->GetTheme();
	// Une ligne à deux étages : nom, chemin.
	const auto entry = [&](MI icon, const std::string &path, std::string id) {
		ui::WidgetBuilder row = ui::Row().Id(std::move(id)).Class("list-row").Height(48.f).Shrink(0.f).Gap(12.f).Padding(math::Sides{12.f, 0.f, 8.f, 0.f}).AlignItems(ui::Align::Center).Cursor(sdl3::SystemCursor::POINTER).Tooltip(path).OnClick([this, path] { Load(path); });
		return row.Children({
			ui::ImageView(Ico(icon)).Width(22.f).Height(22.f).Shrink(0.f).Color(th.accent).PassThrough(),
			ui::Column().Grow().MinWidth(0.f).Gap(2.f).PassThrough().Children({
				ui::Text(DisplayName(path)).FontSize(13.5f).Bold().Ellipsis().PassThrough(),
				ui::Text(path).Class("muted").FontSize(11.5f).Ellipsis().PassThrough(),
			}),
		});
	};
	ui::WidgetBuilder recent = ui::Column().Gap(2.f);
	for (size_t i = 0; i < m_recent.size(); ++i)
		recent.Child(entry(fs::path(m_recent[i]).extension() == ".project" ? MI::FOLDER : MI::DASHBOARD, m_recent[i], std::format("home.recent.{}", i)).Child(MiniButton(MI::CLOSE, ui::Tr("sandbox.forget"), [this, path = m_recent[i]] {
			m_later.push_back([this, path] {
				std::erase(m_recent, path);
				SaveRecent();
			});
		})));
	if (m_recent.empty())
		recent.Child(ui::Box().Padding(12.f).Child(Hint(ui::Tr("sandbox.no.recent.project"))));
	std::vector<std::string> samples;
	std::error_code ec;
	for (const auto &dir : fs::directory_iterator(sdl3::filesystem::LocateResource("apps/sandbox/projects"), ec))
		if (dir.is_directory(ec))
			for (const auto &f : fs::directory_iterator(dir.path(), ec))
				if (f.path().extension() == ".project")
					samples.push_back(f.path().string());
	std::ranges::sort(samples);
	ui::WidgetBuilder examples = ui::Column().Gap(2.f);
	for (size_t i = 0; i < samples.size(); ++i)
		examples.Child(entry(MI::SCHOOL, samples[i], std::format("home.example.{}", i)));

	const auto card = [&](std::string_view title, MI icon, ui::WidgetBuilder body) { return ui::Card({.id = {}, .title = std::string(ui::Tr(title)), .icon = Ico(icon), .iconColor = th.accent}, std::move(body)); };
	const auto action = [](std::string id, std::string_view title, MI icon, std::function<void()> run) { return ui::Button(ui::Tr(title)).Id(std::move(id)).Icon(Ico(icon)).Height(32.f).OnClick(std::move(run)); };
	const auto caption = [](std::string_view key) { return ui::Text(ui::Tr(key)).Class("muted").FontSize(12.f); };
	const auto create = [this] { CreateProject(m_newFolder, m_newName); };
	ui::WidgetBuilder right = ui::Column().Gap(12.f).Width(350.f).Shrink(0.f).Children({
		card("sandbox.start", MI::BOLT, ui::Column().Gap(7.f).Children({
			action("home.open", "sandbox.open.a.project", MI::FOLDER_OPEN, [this] { OpenDocument(); }).Class("primary"),
			action("home.empty", "sandbox.empty.scene.no.project", MI::NOTE_ADD, [this] { m_later.push_back([this] { NewDocument(); }); }),
			action("home.catalog", "sandbox.tools.and.features.catalogue", MI::HELP_OUTLINE, [this] { m_showCatalog = true; }),
			action("home.shortcuts", "sandbox.keyboard.shortcuts", MI::KEYBOARD, [this] { m_showShortcuts = true; }),
		})),
		card("sandbox.new.project", MI::CREATE_NEW_FOLDER, ui::Column().Gap(6.f).Children({
			caption("sandbox.name"),
			ui::LineEdit().Id("home.name").Bind(m_newName).Placeholder(ui::Tr("sandbox.project.name")).Height(30.f).OnSubmit(create),
			caption("sandbox.folder"),
			ui::Row().Gap(6.f).AlignItems(ui::Align::Center).Children({
				ui::LineEdit().Id("home.folder").Bind(m_newFolder).Placeholder(ui::Tr("sandbox.parent.folder")).Grow().MinWidth(0.f).Height(30.f),
				ui::ToolButton(Ico(MI::FOLDER_OPEN)).Width(30.f).Height(30.f).Shrink(0.f).Tooltip(ui::Tr("sandbox.browse")).OnClick([this] { sdl3::dialog::ShowOpenFolder(Answer(3), Window(), String(m_newFolder)); }),
			}),
			ui::Label("").BindText([this] { return ui::TrF("sandbox.will.create.project.scenes.main.scene.and.scripts", m_newFolder, m_newName, m_newName); }).Class("muted").WordWrap().FontSize(11.5f),
			action("home.create", "sandbox.create.project", MI::ADD, create).Class("primary"),
		})),
	});
	return Scrolling("home").Child(ui::Row().Justify(ui::Justify::Center).Child(ui::Column().Gap(18.f).Padding(28.f).Width(1080.f).MinWidth(0.f).Children({
		ui::Row().Gap(14.f).AlignItems(ui::Align::Center).Children({
			ui::ImageView(Ico(MI::VIEW_IN_AR)).Width(44.f).Height(44.f).Shrink(0.f).Color(th.accent),
			ui::Column().Gap(3.f).Grow().MinWidth(0.f).Children({
				ui::Text("Sandbox").FontSize(25.f).Bold(),
				ui::Text(ui::Tr("sandbox.modeler.and.game.editor.open.a.project.to.start")).Class("muted").FontSize(13.f).Ellipsis(),
			}),
		}),
		ui::Row().Gap(16.f).AlignItems(ui::Align::Start).Children({
			ui::Column().Gap(12.f).Grow().MinWidth(0.f).Children({card("sandbox.recent.projects", MI::HISTORY, std::move(recent)), card("sandbox.examples", MI::SCHOOL, std::move(examples))}),
			std::move(right),
		}),
	})));
}

} // namespace sandbox
