// Écran d'accueil du sandbox (comme l'ancienne version) : rouvrir un projet récent, ouvrir un
// exemple ou un projet existant, ou en créer un ; l'éditeur s'affiche ensuite.
#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>

#include <sdl3/io/dialog.hpp>
#include <sdl3/io/filesystem.hpp>

#include "sandbox/app/sandbox_app.hpp"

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
	const fs::path file = RecentFile();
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
	namespace fs = std::filesystem;
	using MI = ui::icons::MaterialIcons;
	const ui::Theme &th = Theme();
	ui::WidgetBuilder page = ui::Column().Gap(14.f).MaxWidth(1040.f).Grow().AlignSelf(ui::Align::Center);
	ui::WidgetBuilder title = ui::Row().Gap(12.f).AlignItems(ui::Align::Center).Children({
		ui::ImageView(ui::icons::Codepoint(MI::VIEW_IN_AR)).Width(42.f).Height(42.f).Color(th.accent),
		ui::Column().Gap(1.f).Grow().Children({
			ui::Label("Sandbox").FontSize(24.f).Bold(),
			ui::Label(ui::Tr("sandbox.modeler.and.game.editor.open.a.project.to.start")).Color(th.textDim).FontSize(13.f).Ellipsis(),
		}),
	});
	page.Child(std::move(title));
	ui::WidgetBuilder left = ui::Column().Gap(5.f).Grow();
	left.Child(ui::Section(ui::Tr("sandbox.recent.projects"), ui::icons::Codepoint(MI::HISTORY)));
	if (m_recent.empty())
		left.Child(ui::Label(ui::Tr("sandbox.no.recent.project")).Color(th.textDim).FontSize(12.f));
	for (const std::string &path : m_recent) {
		const fs::path p(path);
		const MI icon = p.extension() == ".project" ? MI::FOLDER : MI::DASHBOARD;
		left.Child(ui::MenuButton(DisplayName(p), path, ui::icons::Codepoint(icon)).Height(46.f).OnClick([this, path] { Load(path); }));
	}
	left.Child(ui::Section(ui::Tr("sandbox.examples"), ui::icons::Codepoint(MI::SCHOOL)));
	std::error_code ec;
	for (const auto &dir : fs::directory_iterator(sdl3::filesystem::LocateResource("apps/sandbox/projects"), ec))
		if (dir.is_directory(ec))
			for (const auto &f : fs::directory_iterator(dir.path(), ec))
				if (f.path().extension() == ".project") {
					const std::string path = f.path().string();
					left.Child(ui::MenuButton(DisplayName(f.path()), path, ui::icons::Codepoint(MI::SCHOOL)).Height(46.f)
								   .OnClick([this, path] { Load(path); }));
				}
	ui::WidgetBuilder right = ui::Column().Gap(5.f).Width(350.f);
	right.Child(ui::Section(ui::Tr("sandbox.open.2"), ui::icons::Codepoint(MI::FOLDER_OPEN)));
	right.Child(ui::PrimaryButton(ui::Tr("sandbox.open.a.project")).Height(34.f).OnClick([this] { OpenDocument(); }));
	right.Child(ui::Button(ui::Tr("sandbox.empty.scene.no.project")).Height(30.f).OnClick([this] { NewDocument(); }));
	right.Child(ui::Section(ui::Tr("sandbox.help"), ui::icons::Codepoint(MI::HELP_OUTLINE)));
	right.Child(ui::Button(ui::Tr("sandbox.tools.and.features.catalogue")).Height(30.f).OnClick([this] { m_showCatalog = true; }));
	right.Child(ui::Button(ui::Tr("sandbox.keyboard.shortcuts")).Height(30.f).OnClick([this] { m_showShortcuts = true; }));
	right.Child(ui::Section(ui::Tr("sandbox.new.project"), ui::icons::Codepoint(MI::CREATE_NEW_FOLDER)));
	right.Child(ui::Label(ui::Tr("sandbox.name")).Color(th.textDim).FontSize(12.f));
	right.Child(ui::LineEdit().Id("home-name").Bind(m_newName).Placeholder(ui::Tr("sandbox.project.name")).Height(30.f));
	right.Child(ui::Label(ui::Tr("sandbox.folder")).Color(th.textDim).FontSize(12.f));
	right.Child(ui::Row().Gap(6.f).AlignItems(ui::Align::Center).Children({
		ui::LineEdit().Id("home-folder").Bind(m_newFolder).Placeholder(ui::Tr("sandbox.parent.folder")).Grow().Height(30.f),
		ui::Button(ui::Tr("sandbox.browse")).Height(30.f).OnClick([this] {
			sdl3::dialog::ShowOpenFolder(
				[this](const sdl3::DialogResult &r, int) {
					if (r.Ok()) {
						std::lock_guard lock(m_dialogMutex);
						m_dialogResult = {3, std::string(r.First())};
					}
				},
				Window(), String(m_newFolder));
		}),
	}));
	right.Child(ui::Label("").Bind(m_homeInfo).WordWrap().Color(th.textDim).FontSize(11.f));
	right.Child(ui::PrimaryButton(ui::Tr("sandbox.create.project")).Height(34.f).OnClick([this] { CreateProject(m_newFolder, m_newName); }));
	page.Child(ui::Row().Gap(20.f).AlignItems(ui::Align::Start).Children({std::move(left), std::move(right)}));
	return page;
}

} // namespace sandbox
