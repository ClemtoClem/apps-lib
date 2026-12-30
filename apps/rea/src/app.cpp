// Application REA : interface dockable multi-formats et analyse interactive.
#include "reaapp/app.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <format>
#include <fstream>
#include <map>
#include <set>
#include <unordered_map>

#include <i18n/i18n.hpp>

namespace reaapp {

namespace {

std::string Lower(std::string_view s) {
	std::string out(s);
	for (char &c : out)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return out;
}

bool ContainsNoCase(std::string_view haystack, std::string_view needle) {
	if (needle.empty())
		return true;
	return Lower(haystack).find(Lower(needle)) != std::string::npos;
}

std::string_view ArchLabel(rea::Arch arch) {
	return rea::ArchName(arch);
}

} // namespace

bool ReaApp::OnInit() {
	i18n::SetupOptions setup;
	setup.appName = "rea";
	setup.source = "fr";
	setup.fallback = "en";
	setup.preferred = ui::SystemLanguages();
	if (!m_launch.language.empty())
		setup.language = m_launch.language;
	(void)i18n::Setup(setup);

	m_dock.SetTabs(ui::DockLayout::Side::Left, {{"symbols", std::string(i18n::Tr("tab.symbols")), ui::icons::Codepoint(ui::icons::MaterialIcons::LIST)},
											  {"sections", std::string(i18n::Tr("tab.sections"))}});
	m_dock.SetTabs(ui::DockLayout::Side::Center, {{"code", std::string(i18n::Tr("tab.code")), ui::icons::Codepoint(ui::icons::MaterialIcons::CODE)},
												{"entites", std::string(i18n::Tr("tab.entites"))},
												{"entropie", std::string(i18n::Tr("tab.entropie"))}});
	m_dock.SetTabs(ui::DockLayout::Side::Right, {
		{"apercu", std::string(i18n::Tr("tab.apercu"))},
		{"graphe", std::string(i18n::Tr("tab.graphe")), ui::icons::Codepoint(ui::icons::MaterialIcons::TIMELINE)},
		{"appels", std::string(i18n::Tr("tab.appels"))},
		{"references", std::string(i18n::Tr("tab.references"))},
		{"metadonnees", std::string(i18n::Tr("tab.metadonnees"))},
		{"externes", std::string(i18n::Tr("tab.externes"))},
		{"chaines", std::string(i18n::Tr("tab.chaines"))},
		{"octets", std::string(i18n::Tr("tab.octets"))},
		{"securite", std::string(i18n::Tr("tab.securite"))},
		{"signatures", std::string(i18n::Tr("tab.signatures"))},
		{"outils", std::string(i18n::Tr("tab.outils"))},
		{"entete", std::string(i18n::Tr("tab.entete"))},
	});
	m_dock.Show(ui::DockLayout::Side::Bottom, false);
	m_dock.SetSize(ui::DockLayout::Side::Left, 270.f);
	m_dock.SetSize(ui::DockLayout::Side::Right, 360.f);
	m_tools = rea::DetectTools();
	m_project.arch = m_launch.arch;
	SetupRemote();
	if (m_launch.remote)
		SetRemote(true);
	if (!m_launch.open.empty())
		Load(m_launch.open);
	return true;
}

void ReaApp::OnShutdown() { m_service.reset(); }

bool ReaApp::OnCloseRequested() { return true; }

void ReaApp::OnBeforeEvents() {
	if (m_service)
		m_service->BeforeEvents();
	ApplyRemoteTouched();
}

void ReaApp::ApplyRemoteTouched() {
	if (!std::exchange(m_remoteTouched, false))
		return;
	m_renameBuf.clear();
	m_commentBuf.clear();
}

void ReaApp::OnUpdate(double) {
	if (m_remoteQuit > 0 && --m_remoteQuit == 0)
		RequestQuit();
	if (Events().KeyScan(SDL_SCANCODE_ESCAPE).IsJustPressed()) {
		if (!m_prompt.empty()) {
			m_prompt.clear();
			m_promptPath.clear();
		} else {
			RequestQuit();
		}
		return;
	}
	if (!m_prompt.empty())
		return;
	if (Events().Alt()) {
		if (Events().KeyScan(SDL_SCANCODE_LEFT).IsJustPressed())
			GoBack();
		if (Events().KeyScan(SDL_SCANCODE_RIGHT).IsJustPressed())
			GoForward();
	}
	if (Events().Ctrl()) {
		if (Events().KeyScan(SDL_SCANCODE_G).IsJustPressed() && m_loaded)
			m_prompt = "goto";
		if (Events().KeyScan(SDL_SCANCODE_S).IsJustPressed() && m_loaded) {
			if (m_projectPath.empty())
				m_prompt = "saveas";
			else
				SaveProjectTo(m_projectPath);
		}
		if (Events().KeyScan(SDL_SCANCODE_O).IsJustPressed())
			m_prompt = "open";
	}
}

void ReaApp::TitleButtons(std::vector<ui::FrameButton> &left, std::vector<ui::FrameButton> &) {
	left.push_back({.id = "back", .icon = ui::icons::Codepoint(ui::icons::MaterialIcons::ARROW_BACK), .tooltip = std::string(i18n::Tr("title.back")), .enabled = !m_back.empty()});
	left.push_back({.id = "fwd", .icon = ui::icons::Codepoint(ui::icons::MaterialIcons::ARROW_FORWARD), .tooltip = std::string(i18n::Tr("title.forward")), .enabled = !m_forward.empty()});
}

void ReaApp::OnTitleButton(std::string_view id) {
	if (id == "back")
		GoBack();
	else if (id == "fwd")
		GoForward();
}

bool ReaApp::Load(const std::string &path, bool keepProject) {
	auto loaded = rea::Binary::Load(path);
	if (loaded.IsError()) {
		m_error = std::string(loaded.Error().View());
		if (!m_loaded)
			m_loaded = false;
		return false;
	}
	const rea::Project previous = m_project;
	m_binary = std::move(loaded.Value());
	m_analysis = rea::AnalyzeBinary(*m_binary);
	m_loaded = true;
	m_path = path;
	m_error.clear();
	m_info.clear();
	m_toolMessage.clear();
	m_selected = 0;
	m_focusAddr = 0;
	m_back.clear();
	m_forward.clear();
	m_linearBuilt = false;
	m_linearLines.clear();
	m_entityFilter.clear();
	m_stringQuery.clear();
	m_functionQuery.clear();
	if (!keepProject)
		m_project = rea::Project{};
	else
		m_project = previous;
	m_project.binaryPath = path;
	if (m_binary->Architecture() != rea::Arch::Unknown)
		m_project.arch = m_binary->Architecture();
	else if (!keepProject)
		m_project.arch = m_launch.arch;
	m_tools = rea::DetectTools();
	m_remoteTouched = true;
	return true;
}

bool ReaApp::UsesLinearDisassembly() const {
	if (!m_binary)
		return false;
	if (m_binary->Format() == rea::BinaryFormat::Raw || m_binary->Format() == rea::BinaryFormat::Firmware)
		return true;
	for (const rea::AnalyzedFunction &f : m_analysis.functions)
		if (!f.instructions.empty())
			return false;
	if (m_binary->Architecture() == rea::Arch::Unknown)
		return false;
	for (const rea::BinarySection &s : m_binary->Sections())
		if (s.executable && s.fileSize > 0)
			return true;
	return false;
}

void ReaApp::LoadLinear() {
	m_linearLines.clear();
	if (!m_binary)
		return;
	const rea::Binary &bin = *m_binary;
	rea::Arch arch = bin.Architecture() != rea::Arch::Unknown ? bin.Architecture() : m_project.arch;
	if (m_binary->Format() == rea::BinaryFormat::Raw)
		arch = m_project.arch;
	m_linearArch = arch;
	const uint8_t *data = nullptr;
	size_t size = 0;
	uint64_t base = 0;
	const uint64_t requested = m_launch.length;
	if (bin.Format() != rea::BinaryFormat::Raw && bin.Format() != rea::BinaryFormat::Firmware) {
		for (const rea::BinarySection &s : bin.Sections()) {
			if (!s.executable || s.fileSize == 0)
				continue;
			const std::string_view bytes = bin.Bytes(s);
			if (!bytes.empty()) {
				data = reinterpret_cast<const uint8_t *>(bytes.data());
				size = bytes.size();
				base = s.address;
				break;
			}
		}
	}
	if (!data) {
		data = bin.Raw().data();
		size = bin.Raw().size();
		base = bin.BaseAddress() != 0 ? bin.BaseAddress() : m_launch.base;
		if (bin.Format() == rea::BinaryFormat::Raw)
			base = m_launch.base;
	}
	if (requested > 0)
		size = std::min<size_t>(size, size_t(requested));
	else
		size = std::min<size_t>(size, size_t(1) << 18); // 256 Kio par défaut pour rester réactif
	m_linearLines = rea::Disassemble(data, size, base, arch);
	m_linearBuilt = true;
}

void ReaApp::SetRemote(bool on) {
	if (!m_service)
		return;
	if (!on) {
		m_service->Stop();
	} else {
		const auto path = m_launch.remoteFolder.empty() ? m_service->Start() : m_service->Start(m_launch.remoteFolder);
		if (!path)
			m_error = path.Error();
		else
			m_remoteStatusShown = true;
	}
}

void ReaApp::NewProject() {
	m_loaded = false;
	m_binary.reset();
	m_analysis = {};
	m_linearLines.clear();
	m_linearBuilt = false;
	m_path.clear();
	m_error.clear();
	m_info.clear();
	m_toolMessage.clear();
	m_project = rea::Project{};
	m_projectPath.clear();
	m_back.clear();
	m_forward.clear();
	m_remoteTouched = true;
}

void ReaApp::SaveProjectTo(const std::string &path) {
	if (m_binary)
		m_project.binaryPath = m_path;
	if (m_project.Save(path)) {
		m_projectPath = path;
		m_error.clear();
	} else {
		m_error = i18n::Fmt("error.save", path);
	}
}

void ReaApp::OpenProject(const std::string &path) {
	auto project = rea::Project::Load(path);
	if (project.IsError()) {
		m_error = std::string(project.Error().View());
		return;
	}
	const rea::Project loaded = std::move(project.Value());
	m_project = loaded;
	m_projectPath = path;
	if (!loaded.binaryPath.empty()) {
		const std::string binary = loaded.binaryPath;
		(void)Load(binary, true);
		m_project = loaded;
	} else {
		NewProject();
	}
}

bool ReaApp::SelectFunction(uint64_t address) {
	for (size_t i = 0; i < m_analysis.functions.size(); ++i)
		if (m_analysis.functions[i].address == address) {
			NavigateTo(int(i), address);
			m_dock.Activate(ui::DockLayout::Side::Center, "code");
			return true;
		}
	for (size_t i = 0; i < m_analysis.functions.size(); ++i) {
		const rea::AnalyzedFunction &f = m_analysis.functions[i];
		if (address >= f.address && address < f.address + std::max<uint64_t>(f.size, 1)) {
			NavigateTo(int(i), address);
			m_dock.Activate(ui::DockLayout::Side::Center, "code");
			return true;
		}
	}
	return false;
}

bool ReaApp::SelectFunctionByName(std::string_view name) {
	for (size_t i = 0; i < m_analysis.functions.size(); ++i)
		if (m_analysis.functions[i].name == name) {
			NavigateTo(int(i), m_analysis.functions[i].address);
			m_dock.Activate(ui::DockLayout::Side::Center, "code");
			return true;
		}
	return false;
}

bool ReaApp::ShowTab(std::string_view tab) {
	for (const std::string_view id : {"symbols", "sections"})
		if (tab == id) {
			m_dock.Activate(ui::DockLayout::Side::Left, tab);
			return true;
		}
	for (const std::string_view id : {"code", "entites", "entropie"})
		if (tab == id) {
			m_dock.Activate(ui::DockLayout::Side::Center, tab);
			return true;
		}
	for (const std::string_view id : {"apercu", "graphe", "appels", "references", "metadonnees", "externes", "chaines", "octets", "securite", "signatures", "outils", "entete"})
		if (tab == id) {
			m_dock.Activate(ui::DockLayout::Side::Right, tab);
			return true;
		}
	return false;
}

void ReaApp::CloseDocument() { NewProject(); }

void ReaApp::SelectByAddress(uint64_t addr) { SelectFunction(addr); }

std::string ReaApp::NameOf(uint64_t addr) const {
	for (const rea::AnalyzedFunction &f : m_analysis.functions)
		if (f.address == addr)
			return f.name;
	return std::format("sub_{:x}", addr);
}

std::string ReaApp::DisplayName(const rea::AnalyzedFunction &f) const {
	if (const rea::Annotation *a = m_project.Find(f.address); a && !a->name.empty())
		return a->name;
	return f.name;
}

std::string_view ReaApp::CommentFor(uint64_t address) const {
	if (const rea::Annotation *a = m_project.Find(address))
		return a->comment;
	return {};
}

void ReaApp::NavigateTo(int func, uint64_t focus) {
	if (func < 0 || size_t(func) >= m_analysis.functions.size())
		return;
	m_back.push_back({m_selected, m_focusAddr});
	if (m_back.size() > 64)
		m_back.erase(m_back.begin());
	m_forward.clear();
	m_selected = func;
	m_focusAddr = focus;
}

void ReaApp::GoBack() {
	if (m_back.empty())
		return;
	m_forward.push_back({m_selected, m_focusAddr});
	const NavLocation loc = m_back.back();
	m_back.pop_back();
	m_selected = loc.func;
	m_focusAddr = loc.focus;
}

void ReaApp::GoForward() {
	if (m_forward.empty())
		return;
	m_back.push_back({m_selected, m_focusAddr});
	const NavLocation loc = m_forward.back();
	m_forward.pop_back();
	m_selected = loc.func;
	m_focusAddr = loc.focus;
}

void ReaApp::GoToAddress(const std::string &text) {
	const char *p = text.c_str();
	int base = 10;
	if (text.starts_with("0x") || text.starts_with("0X")) {
		base = 16;
		p += 2;
	}
	char *end = nullptr;
	const uint64_t address = std::strtoull(p, &end, base);
	if (end == p) {
		m_error = i18n::Fmt("error.invalidAddress", text);
		return;
	}
	int best = -1;
	for (size_t i = 0; i < m_analysis.functions.size(); ++i) {
		const rea::AnalyzedFunction &f = m_analysis.functions[i];
		if (address >= f.address && address < f.address + std::max<uint64_t>(f.size, 1)) {
			best = int(i);
			break;
		}
	}
	if (best < 0) {
		m_error = i18n::Fmt("error.noFunctionAt", address);
		return;
	}
	NavigateTo(best, address);
	m_dock.Activate(ui::DockLayout::Side::Center, "code");
}

void ReaApp::ExportCTo(const std::string &dir) {
	if (!m_loaded)
		return;
	const auto result = rea::ExportC(m_analysis, dir);
	if (result.IsOk())
		m_info = i18n::Fmt("info.exportC", result.Value(), dir);
	else
		m_error = std::string(result.Error().View());
}

void ReaApp::ExportReportTo(const std::string &path, std::string_view format) {
	if (!m_binary)
		return;
	const auto result = rea::ExportReport(*m_binary, m_analysis, path, format, &m_project);
	if (result.IsOk())
		m_info = i18n::Fmt("info.exportReport", result.Value(), path);
	else
		m_error = std::string(result.Error().View());
}

void ReaApp::OnRender(const sdl3::FRect &area, double) {
	ui::Context &u = Ui();
	const ui::Theme &th = u.Style();
	u.BeginColumn(area);
	DrawMenu(u);
	if (!m_loaded) {
		DrawLoadPrompt(u);
		u.EndColumn();
		return;
	}
	if (!m_prompt.empty()) {
		DrawPathPrompt(u);
		u.Space(4);
	}
	if (m_binary) {
		const std::string_view format = rea::FormatName(m_binary->Format());
		u.Label(i18n::Fmt("summary.binary", m_path, format, m_binary->ArchNameString(), m_binary->EntryPoint(), m_analysis.functions.size(), m_analysis.strings.size()), th.textDim, 12);
		if (RemoteActive())
			u.Label(i18n::Fmt("remote.status", RemoteClients()), th.accent, 12);
		if (!m_error.empty())
			u.Label(m_error, th.danger, 12);
		if (!m_info.empty())
			u.Label(m_info, th.success, 12);
		if (!m_toolMessage.empty())
			u.Label(m_toolMessage, th.info, 12);
	}
	u.Space(4);
	const sdl3::FRect content = u.Remaining();
	m_dock.Draw(u, content, [this](ui::DockLayout::Side, const sdl3::FRect &r, std::string_view tab) { DrawDockTab(r, tab); });
	u.EndColumn();
}

void ReaApp::DrawLoadPrompt(ui::Context &u) {
	const ui::Theme &th = u.Style();
	u.Heading(i18n::Tr("load.heading"));
	u.Label(i18n::Tr("load.subtitle"), th.textDim);
	u.Space(8);
	u.Label(i18n::Tr("load.pathLabel"));
	bool submitted = false;
	if (u.TextInput("path", m_loadPath, &submitted, i18n::Tr("load.pathPlaceholder")))
		(void)0;
	if (submitted && !m_loadPath.empty())
		Load(m_loadPath);
	if (!m_error.empty())
		u.Label(m_error, th.danger);
	u.Space(12);
	u.Label(i18n::Tr("load.hint"), th.textDim, 12);
}

void ReaApp::DrawMenu(ui::Context &u) {
	const bool loaded = m_loaded;
	std::vector<ui::MenuEntry> file = {
		{std::string(i18n::Tr("menu.newProject")), "", true, false},
		{std::string(i18n::Tr("menu.open")), "Ctrl+O", true, false},
		{std::string(i18n::Tr("menu.openProject")), "", true, false},
		{"", "", true, false},
		{std::string(i18n::Tr("menu.save")), "Ctrl+S", loaded, false},
		{std::string(i18n::Tr("menu.saveAs")), "", loaded, false},
		{"", "", true, false},
		{std::string(i18n::Tr("menu.quit")), "Ctrl+Q", true, false},
	};
	std::vector<ui::MenuEntry> nav = {
		{std::string(i18n::Tr("menu.goto")), "Ctrl+G", loaded, false},
		{std::string(i18n::Tr("menu.back")), "Alt+←", !m_back.empty(), false},
		{std::string(i18n::Tr("menu.forward")), "Alt+→", !m_forward.empty(), false},
	};
	const rea::Arch archs[] = {rea::Arch::X86_64, rea::Arch::X86, rea::Arch::Arm, rea::Arch::Thumb, rea::Arch::AArch64, rea::Arch::Mips32, rea::Arch::RiscV32, rea::Arch::RiscV64};
	std::vector<ui::MenuEntry> archMenu;
	for (rea::Arch a : archs)
		archMenu.push_back({std::string(ArchLabel(a)), "", loaded, m_project.arch == a});
	std::vector<ui::MenuEntry> exportMenu = {
		{std::string(i18n::Tr("menu.exportC")), "", loaded, false},
		{std::string(i18n::Tr("menu.exportJson")), "", loaded, false},
		{std::string(i18n::Tr("menu.exportMd")), "", loaded, false},
	};
	std::vector<ui::MenuEntry> toolsMenu = {
		{std::string(i18n::Tr("menu.toolJadx")), "", loaded, false},
		{std::string(i18n::Tr("menu.toolApktool")), "", loaded, false},
		{std::string(i18n::Tr("menu.toolGhidra")), "", loaded, false},
		{std::string(i18n::Tr("menu.toolFrida")), "", loaded, false},
		{"", "", true, false},
		{std::string(i18n::Tr("menu.remote")), "", true, RemoteActive()},
	};
	const ui::BarMenu menus[] = {
		{i18n::Tr("menu.file"), file},
		{i18n::Tr("menu.navigation"), nav},
		{i18n::Tr("menu.architecture"), archMenu},
		{i18n::Tr("menu.export"), exportMenu},
		{i18n::Tr("menu.tools"), toolsMenu},
	};
	const sdl3::FRect bar = u.Next(24);
	const ui::MenuChoice choice = u.MenuBar(bar, menus);
	if (choice.menu == 0) {
		switch (choice.item) {
		case 0: NewProject(); break;
		case 1: m_prompt = "open"; break;
		case 2: m_prompt = "openproject"; break;
		case 4: if (m_projectPath.empty()) m_prompt = "saveas"; else SaveProjectTo(m_projectPath); break;
		case 5: m_prompt = "saveas"; break;
		case 7: RequestQuit(); break;
		default: break;
		}
	} else if (choice.menu == 1) {
		if (choice.item == 0) m_prompt = "goto";
		else if (choice.item == 1) GoBack();
		else if (choice.item == 2) GoForward();
	} else if (choice.menu == 2) {
		if (choice.item >= 0 && choice.item < 8 && m_project.arch != archs[choice.item]) {
			m_project.arch = archs[choice.item];
			m_linearBuilt = false;
		}
	} else if (choice.menu == 3) {
		if (choice.item == 0) m_prompt = "export";
		else if (choice.item == 1) m_prompt = "exportjson";
		else if (choice.item == 2) m_prompt = "exportmd";
	} else if (choice.menu == 4) {
		if (choice.item == 0) m_prompt = "tooljadx";
		else if (choice.item == 1) m_prompt = "toolapktool";
		else if (choice.item == 2) m_prompt = "toolghidra";
		else if (choice.item == 3) m_prompt = "toolfrida";
		else if (choice.item == 5) SetRemote(!RemoteActive());
	}
}

void ReaApp::DrawPathPrompt(ui::Context &u) {
	const ui::Theme &th = u.Style();
	std::string_view label = i18n::Tr("prompt.path");
	if (m_prompt == "saveas") label = i18n::Tr("prompt.saveAs");
	else if (m_prompt == "openproject") label = i18n::Tr("prompt.openProject");
	else if (m_prompt == "export") label = i18n::Tr("prompt.export");
	else if (m_prompt == "exportjson" || m_prompt == "exportmd") label = i18n::Tr("prompt.exportReport");
	else if (m_prompt == "goto") label = i18n::Tr("prompt.goto");
	else if (m_prompt.starts_with("tool")) label = i18n::Tr("prompt.toolOut");
	u.Label(label, th.info);
	bool submitted = false;
	if (u.TextInput("prompt", m_promptPath, &submitted, m_prompt == "goto" ? i18n::Tr("prompt.gotoPlaceholder") : i18n::Tr("prompt.pathPlaceholder")))
		(void)0;
	u.Row({1, 1});
	if (u.Button(i18n::Tr("button.ok")))
		submitted = true;
	if (u.Button(i18n::Tr("button.cancel"))) {
		m_prompt.clear();
		m_promptPath.clear();
	}
	if (submitted && !m_promptPath.empty()) {
		const std::string target = m_promptPath;
		const std::string kind = m_prompt;
		m_prompt.clear();
		m_promptPath.clear();
		if (kind == "open") Load(target);
		else if (kind == "openproject") OpenProject(target);
		else if (kind == "saveas") SaveProjectTo(target);
		else if (kind == "export") ExportCTo(target);
		else if (kind == "exportjson") ExportReportTo(target, "json");
		else if (kind == "exportmd") ExportReportTo(target, "md");
		else if (kind == "goto") GoToAddress(target);
		else if (kind.starts_with("tool")) {
			const auto run = [&](Result<rea::ProcessResult, String> result) {
				if (result.IsOk())
					m_toolMessage = i18n::Fmt("info.toolDone", kind, result.Value().stdoutText.substr(0, 200));
				else
					m_error = std::string(result.Error().View());
			};
			if (kind == "tooljadx") run(rea::DecompileWithJadx(m_path, target));
			else if (kind == "toolapktool") run(rea::DecodeApkWithApktool(m_path, target));
			else if (kind == "toolghidra") run(rea::DecompileWithGhidra(m_path, target + "-work", target));
			else if (kind == "toolfrida") {
				const rea::ToolCommand cmd = rea::BuildFridaTraceCommand(m_path, target);
				m_toolMessage = cmd.description;
			}
		}
	}
}

// ── Panneau gauche : symboles ────────────────────────────────────────────────

void ReaApp::DrawSymbols(ui::Context &u, const sdl3::FRect &r) {
	u.BeginPanel(r, i18n::Tr("symbols.title"));
	const sdl3::FRect body = u.Remaining();
	if (!m_binary) {
		u.EndPanel();
		return;
	}
	u.BeginColumn(body);
	u.Row({3, 1});
	bool submitted = false;
	if (u.TextInput("funcfilter", m_functionQuery, &submitted, i18n::Tr("symbols.filterPlaceholder")))
		(void)0;
	u.EndColumn();
	const sdl3::FRect listArea = u.Remaining();
	if (m_analysis.functions.empty()) {
		u.Label(i18n::Tr("symbols.empty"), u.Style().textDim);
		u.EndPanel();
		return;
	}
	std::map<std::string, std::vector<size_t>> bySection;
	for (size_t i = 0; i < m_analysis.functions.size(); ++i) {
		const rea::AnalyzedFunction &f = m_analysis.functions[i];
		if (!m_functionQuery.empty() && !ContainsNoCase(f.name, m_functionQuery) && !ContainsNoCase(DisplayName(f), m_functionQuery))
			continue;
		std::string section = "?";
		for (const rea::BinarySection &s : m_binary->Sections())
			if (f.address >= s.address && f.address < s.address + std::max<uint64_t>(s.size, 1)) {
				section = s.name;
				break;
			}
		bySection[section].push_back(i);
	}
	u.BeginScroll("symbols", listArea);
	size_t shown = 0;
	for (const auto &[section, indices] : bySection) {
		const bool collapsed = m_collapsedSections.contains(section);
		const std::string header = std::format("{} {} ({})", collapsed ? "▸" : "▾", section, indices.size());
		if (u.Selectable(header, false, u.Style().textDim)) {
			if (collapsed)
				m_collapsedSections.erase(section);
			else
				m_collapsedSections.insert(section);
		}
		if (collapsed)
			continue;
		for (size_t idx : indices) {
			if (shown++ > 3000) {
				u.Label("…", u.Style().textDim, 12);
				break;
			}
			const rea::AnalyzedFunction &f = m_analysis.functions[idx];
			const std::string label = std::format("  {:<30} 0x{:x}", DisplayName(f), f.address);
			const bool sel = int(idx) == m_selected;
			if (u.Selectable(label, sel, !f.callers.empty() ? u.Style().info : sdl3::Color{}))
				NavigateTo(int(idx), 0);
		}
	}
	u.EndScroll();
	u.EndPanel();
}

void ReaApp::DrawSections(ui::Context &u, const sdl3::FRect &r) {
	u.BeginPanel(r, i18n::Tr("tab.sections"));
	const sdl3::FRect body = u.Remaining();
	u.BeginScroll("sections", body);
	if (m_binary) {
		u.Label(i18n::Fmt("header.sections", m_binary->Sections().size()), u.Style().textDim, 12);
		for (const rea::BinarySection &s : m_binary->Sections()) {
			std::string flags;
			if (s.executable) flags += "X";
			if (s.writable) flags += "W";
			if (s.readable) flags += "R";
			u.Label(std::format("{} 0x{:x} {} {:.2f}{}", s.name, s.address, s.size, s.entropy, flags.empty() ? "" : " [" + flags + "]"), s.executable ? u.Style().accent : u.Style().text, 12);
		}
		if (!m_binary->Segments().empty()) {
			u.Separator();
			u.Label(i18n::Fmt("header.segments", m_binary->Segments().size()), u.Style().textDim, 12);
			for (const rea::BinarySegment &p : m_binary->Segments())
				u.Label(std::format("{} 0x{:x} off=0x{:x} {}+{}", p.name, p.vaddr, p.offset, p.filesz, p.memsz), u.Style().textDim, 11);
		}
	}
	u.EndScroll();
	u.EndPanel();
}

void ReaApp::DrawDockTab(const sdl3::FRect &r, std::string_view tab) {
	ui::Context &u = Ui();
	if (tab == "symbols") {
		DrawSymbols(u, r);
		return;
	}
	if (tab == "sections") {
		DrawSections(u, r);
		return;
	}
	if (tab == "code") {
		DrawCodeView(u, r);
		return;
	}
	if (tab == "graphe") {
		DrawCfg(u, r);
		return;
	}
	u.BeginPanel(r);
	const sdl3::FRect body = u.Remaining();
	u.BeginScroll(std::format("tab-{}", tab), body);
	if (tab == "appels") DrawXrefs(u);
	else if (tab == "references") DrawReferences(u);
	else if (tab == "chaines") DrawStrings(u);
	else if (tab == "octets") DrawBytes(u);
	else if (tab == "securite") DrawSecurity(u);
	else if (tab == "signatures") DrawSignatures(u);
	else if (tab == "entites") DrawEntities(u);
	else if (tab == "entropie") DrawEntropy(u);
	else if (tab == "metadonnees") DrawMetadata(u);
	else if (tab == "externes") DrawExternals(u);
	else if (tab == "outils") DrawTools(u);
	else if (tab == "entete") DrawHeader(u);
	else DrawOverview(u);
	u.EndScroll();
	u.EndPanel();
}

void ReaApp::DrawCodeView(ui::Context &u, const sdl3::FRect &body) {
	if (!m_binary)
		return;
	if (UsesLinearDisassembly()) {
		u.BeginPanel(body, i18n::Tr("panel.listing"));
		const sdl3::FRect listBody = u.Remaining();
		u.BeginScroll("linear", listBody);
		DrawLinear(u);
		u.EndScroll();
		u.EndPanel();
		return;
	}
	if (m_selected < 0 || size_t(m_selected) >= m_analysis.functions.size()) {
		u.BeginPanel(body, i18n::Tr("panel.listing"));
		u.Label(i18n::Tr("code.noFunctions"), u.Style().textDim);
		u.EndPanel();
		return;
	}
	const float split = body.w * 0.55f;
	const float bottomH = 64.f;
	u.BeginPanel({body.x, body.y, split, body.h - bottomH}, i18n::Tr("panel.listing"));
	const sdl3::FRect listBody = u.Remaining();
	u.BeginScroll("listing", listBody);
	DrawListing(u);
	u.EndScroll();
	u.EndPanel();
	u.BeginPanel({body.x + split, body.y, body.w - split, body.h - bottomH}, i18n::Tr("panel.decompiled"));
	const sdl3::FRect decompBody = u.Remaining();
	u.BeginScroll("decompiled", decompBody);
	DrawDecompiled(u);
	u.EndScroll();
	u.EndPanel();
	DrawAnnotations(u, {body.x, body.y + body.h - bottomH, body.w, bottomH});
}

void ReaApp::DrawLinear(ui::Context &u) {
	const ui::Theme &th = u.Style();
	if (!m_binary)
		return;
	if (!m_linearBuilt || m_linearArch != (m_binary->Format() == rea::BinaryFormat::Raw ? m_project.arch : (m_binary->Architecture() != rea::Arch::Unknown ? m_binary->Architecture() : m_project.arch)))
		LoadLinear();
	u.Label(i18n::Fmt("linear.summary", rea::FormatName(m_binary->Format()), rea::ArchName(m_linearArch), m_linearLines.size()), th.textDim, 12);
	u.Separator();
	size_t shown = 0;
	for (const rea::Line &line : m_linearLines) {
		if (shown++ >= 20000) {
			u.Label(i18n::Tr("linear.truncated"), th.warning, 12);
			break;
		}
		const sdl3::Color col = line.mnemonic.starts_with("ret") || line.mnemonic.starts_with("jr") ? th.accent : line.mnemonic.starts_with("call") || line.mnemonic.starts_with("bl") ? th.info : th.text;
		u.Label(std::format("{:08x}  {:<10} {}", line.address, line.mnemonic, line.operands), col, 13);
	}
}

void ReaApp::DrawListing(ui::Context &u) {
	const ui::Theme &th = u.Style();
	const rea::AnalyzedFunction &f = m_analysis.functions[size_t(m_selected)];
	u.Label(i18n::Fmt("listing.summary", DisplayName(f), f.address, f.size, f.calls.size(), f.blocks.size()), th.textDim, 12);
	u.Separator();
	std::unordered_map<uint64_t, std::string> refsAt;
	for (const rea::DataRef &d : f.dataRefs)
		refsAt[d.from] += (refsAt[d.from].empty() ? "" : ", ") + d.what;
	size_t start = 0;
	if (m_focusAddr != 0)
		for (size_t i = 0; i < f.instructions.size(); ++i)
			if (f.instructions[i].address == m_focusAddr) {
				start = i >= 3 ? i - 3 : 0;
				break;
			}
	if (start > 0) {
		u.Label(i18n::Fmt("listing.hiddenBefore", start), th.textDim, 11);
		u.Separator();
	}
	size_t shown = 0;
	for (size_t i = start; i < f.instructions.size(); ++i) {
		if (shown++ >= 5000) {
			u.Label("…", th.textDim, 12);
			break;
		}
		const rea::Instruction &insn = f.instructions[i];
		const bool focused = insn.address == m_focusAddr;
		const sdl3::Color col = focused ? th.warning : insn.isBranch ? th.accent : insn.isCall ? th.info : th.text;
		std::string line = std::format("{:08x}  {:<9} {}", insn.address, insn.mnemonic, insn.operands);
		if (insn.isCall && insn.hasTarget)
			line += "  ; -> " + NameOf(insn.target);
		if (const auto it = refsAt.find(insn.address); it != refsAt.end())
			line += "  ; " + it->second;
		if (focused)
			line = "▶ " + line;
		u.Label(line, col, 13);
		if (const std::string_view c = CommentFor(insn.address); !c.empty())
			u.Label(std::format("    ; {}", c), th.textDim, 12);
	}
}

void ReaApp::DrawDecompiled(ui::Context &u) {
	const ui::Theme &th = u.Style();
	const rea::AnalyzedFunction &f = m_analysis.functions[size_t(m_selected)];
	if (!f.decompilable || f.instructions.empty()) {
		u.Label(i18n::Tr("decompiled.unavailable"), th.textDim);
		return;
	}
	rea::Function fn;
	fn.name = DisplayName(f);
	fn.address = f.address;
	fn.instructions = f.instructions;
	const String code = rea::LiftFunction(fn);
	size_t pos = 0;
	while (pos <= code.size()) {
		const size_t nl = code.find('\n', pos);
		const size_t end = nl == String::npos ? code.size() : nl;
		const std::string_view line(code.data() + pos, end - pos);
		const bool isComment = line.find("//") != std::string_view::npos || line.starts_with("/*");
		u.Label(line, isComment ? th.textDim : th.text, 13);
		if (nl == String::npos)
			break;
		pos = nl + 1;
	}
}

void ReaApp::DrawAnnotations(ui::Context &u, const sdl3::FRect &r) {
	const rea::AnalyzedFunction &f = m_analysis.functions[size_t(m_selected)];
	u.BeginPanel(r, i18n::Tr("panel.annotations"));
	const sdl3::FRect body = u.Remaining();
	u.BeginColumn(body);
	u.Row({1, 1.8f});
	bool rename = false;
	if (u.TextInput("rename", m_renameBuf, &rename, i18n::Tr("annotation.renamePlaceholder")))
		(void)0;
	bool comment = false;
	if (u.TextInput("comment", m_commentBuf, &comment, i18n::Tr("annotation.commentPlaceholder")))
		(void)0;
	if ((rename || comment) && (!m_renameBuf.empty() || !m_commentBuf.empty())) {
		if (!m_renameBuf.empty())
			m_project.Rename(f.address, m_renameBuf);
		if (!m_commentBuf.empty())
			m_project.Comment(f.address, m_commentBuf);
		m_renameBuf.clear();
		m_commentBuf.clear();
	}
	u.EndColumn();
	u.EndPanel();
}

void ReaApp::DrawReferences(ui::Context &u) {
	const ui::Theme &th = u.Style();
	if (m_selected < 0 || size_t(m_selected) >= m_analysis.functions.size()) {
		u.Label(i18n::Tr("common.selectFunction"), th.textDim);
		return;
	}
	const rea::AnalyzedFunction &f = m_analysis.functions[size_t(m_selected)];
	u.Heading(i18n::Tr("references.title"));
	u.Label(i18n::Tr("references.dataLabel"), th.textDim, 12);
	for (const rea::DataRef &d : f.dataRefs)
		u.Label(std::format("  @0x{:x} → 0x{:x}  {}", d.from, d.target, d.what), th.text, 12);
	if (f.dataRefs.empty())
		u.Label(i18n::Tr("references.none"), th.textDim, 12);
	u.Separator();
	u.Label(i18n::Tr("references.callsLabel"), th.textDim, 12);
	for (size_t i = 0; i < f.calls.size(); ++i)
		if (u.Selectable(std::format("  {} @ 0x{:x}", f.callNames[i], f.calls[i]), false, th.info))
			SelectByAddress(f.calls[i]);
	if (f.calls.empty())
		u.Label(i18n::Tr("references.noCalls"), th.textDim, 12);
}

void ReaApp::DrawBytes(ui::Context &u) {
	const ui::Theme &th = u.Style();
	u.Heading(i18n::Tr("bytes.title"));
	if (!m_binary)
		return;
	const uint8_t *data = nullptr;
	size_t size = 0;
	uint64_t base = 0;
	if (m_selected >= 0 && size_t(m_selected) < m_analysis.functions.size()) {
		const rea::AnalyzedFunction &f = m_analysis.functions[size_t(m_selected)];
		uint64_t off = 0;
		if (m_binary->AddressToOffset(f.address, off) && off < m_binary->Raw().size()) {
			data = m_binary->Raw().data() + off;
			size = std::min<size_t>(size_t(f.size ? f.size : 64), m_binary->Raw().size() - size_t(off));
			base = f.address;
		}
	}
	if (!data) {
		data = m_binary->Raw().data();
		size = std::min<size_t>(m_binary->Raw().size(), 512);
		base = m_binary->BaseAddress();
	}
	size = std::min<size_t>(size, 4096);
	for (size_t i = 0; i < size; i += 16) {
		std::string hex, ascii;
		for (size_t j = 0; j < 16 && i + j < size; ++j) {
			const uint8_t b = data[i + j];
			hex += std::format("{:02x} ", b);
			ascii += (b >= 0x20 && b <= 0x7e) ? char(b) : '.';
		}
		u.Label(std::format("{:08x}  {:<48} {}", base + i, hex, ascii), th.text, 12);
	}
}

void ReaApp::DrawCfg(ui::Context &u, const sdl3::FRect &area) {
	const ui::Theme &th = Theme();
	if (m_selected < 0 || size_t(m_selected) >= m_analysis.functions.size())
		return;
	const rea::AnalyzedFunction &f = m_analysis.functions[size_t(m_selected)];
	if (f.blocks.empty()) {
		u.Label(i18n::Tr("cfg.unavailable"), th.textDim);
		return;
	}
	std::unordered_map<uint64_t, const rea::BasicBlock *> byAddr;
	for (const rea::BasicBlock &b : f.blocks)
		byAddr[b.address] = &b;
	const uint64_t entry = f.blocks.front().address;
	std::unordered_map<uint64_t, int> level;
	std::unordered_map<uint64_t, bool> visited;
	std::deque<uint64_t> q;
	for (const rea::BasicBlock &b : f.blocks)
		level[b.address] = 0;
	visited[entry] = true;
	q.push_back(entry);
	while (!q.empty()) {
		const uint64_t cur = q.front();
		q.pop_front();
		const auto it = byAddr.find(cur);
		if (it == byAddr.end())
			continue;
		for (uint64_t v : it->second->successors)
			if (!visited[v]) {
				visited[v] = true;
				level[v] = level[cur] + 1;
				q.push_back(v);
			}
	}
	int maxLevel = 0;
	for (const rea::BasicBlock &b : f.blocks)
		if (visited[b.address])
			maxLevel = std::max(maxLevel, level[b.address]);
	int nextLevel = maxLevel + 1;
	for (const rea::BasicBlock &b : f.blocks)
		if (!visited[b.address])
			level[b.address] = nextLevel++;
	std::map<int, std::vector<const rea::BasicBlock *>> byLevel;
	for (const rea::BasicBlock &b : f.blocks)
		byLevel[level[b.address]].push_back(&b);
	int maxRows = 0;
	for (auto &[lvl, vec] : byLevel) {
		std::sort(vec.begin(), vec.end(), [](const rea::BasicBlock *a, const rea::BasicBlock *b) { return a->address < b->address; });
		maxRows = std::max(maxRows, int(vec.size()));
	}
	const float topPad = 18.f, gapX = 48.f, gapY = 26.f;
	float blockW = 200.f, blockH = 58.f;
	const float neededW = float(byLevel.size()) * (blockW + gapX) + gapX;
	const float neededH = float(maxRows) * (blockH + gapY) + gapY;
	const float scale = std::min({1.f, area.w / neededW, (area.h - topPad) / neededH});
	blockW *= scale;
	blockH *= scale;
	const float gx = gapX * scale, gy = gapY * scale;
	const float fontScale = scale < 0.6f ? 0.8f : 1.f;
	const float originX = area.x + gx, originY = area.y + topPad + gy;
	std::unordered_map<uint64_t, sdl3::FRect> pos;
	for (auto &[l, vec] : byLevel)
		for (size_t i = 0; i < vec.size(); ++i)
			pos[vec[i]->address] = {originX + float(l) * (blockW + gx), originY + float(i) * (blockH + gy), blockW, blockH};
	sdl3::Canvas &c = Canvas();
	const sdl3::Color edge = sdl3::Rgba(96, 132, 190, 200);
	const sdl3::Color backEdge = sdl3::Rgba(236, 180, 72, 220);
	for (const rea::BasicBlock &b : f.blocks) {
		const sdl3::FRect s = pos[b.address];
		for (uint64_t succ : b.successors) {
			const auto tIt = pos.find(succ);
			if (tIt == pos.end())
				continue;
			const sdl3::FRect t = tIt->second;
			const sdl3::Color col = level[succ] <= level[b.address] ? backEdge : edge;
			const float x0 = s.x + s.w * 0.5f, y0 = s.y + s.h, x1 = t.x + t.w * 0.5f, y1 = t.y;
			c.Line(x0, y0, x1, y1, col, 1.5f);
			const float dx = x1 - x0, dy = y1 - y0, len = std::sqrt(dx * dx + dy * dy);
			if (len < 1.f)
				continue;
			const float ux = dx / len, uy = dy / len, ah = 7.f * fontScale;
			c.Line(x1, y1, x1 - ux * ah - uy * ah * 0.5f, y1 - uy * ah + ux * ah * 0.5f, col, 1.5f);
			c.Line(x1, y1, x1 - ux * ah + uy * ah * 0.5f, y1 - uy * ah - ux * ah * 0.5f, col, 1.5f);
		}
	}
	c.Text(area.x + 4.f, area.y + 2.f, i18n::Tr("cfg.hint"), th.textDim, 11.f);
	uint64_t hovered = 0;
	for (const rea::BasicBlock &b : f.blocks)
		if (pos[b.address].Contains(u.MouseX(), u.MouseY()))
			hovered = b.address;
	if (hovered && u.MousePressed(sdl3::MouseButton::Left)) {
		NavigateTo(m_selected, hovered);
		m_dock.Activate(ui::DockLayout::Side::Center, "code");
	}
	for (const rea::BasicBlock &b : f.blocks) {
		const sdl3::FRect r = pos[b.address];
		const bool isEntry = b.address == entry;
		const bool isHover = b.address == hovered;
		c.FillRoundRect(r, 5.f * fontScale, isHover ? sdl3::Rgba(52, 64, 92, 255) : sdl3::Rgba(34, 42, 62, 255));
		if (isEntry)
			c.FillRoundRect({r.x, r.y, r.w, 3.f}, 1.5f, th.accent);
		c.Text(r.x + 6.f, r.y + 6.f, std::format("{:x}", b.address), isEntry ? th.accent : th.text, 12.f * fontScale, sdl3::CanvasFont::Mono);
		std::string mnems;
		for (size_t i = 0; i < b.instructions.size() && i < 3; ++i)
			mnems += (i ? " " : "") + b.instructions[i].mnemonic;
		c.Text(r.x + 6.f, r.y + 24.f, mnems, th.textDim, 11.f * fontScale, sdl3::CanvasFont::Mono);
	}
}

void ReaApp::DrawXrefs(ui::Context &u) {
	const ui::Theme &th = u.Style();
	if (m_selected < 0 || size_t(m_selected) >= m_analysis.functions.size()) {
		u.Label(i18n::Tr("common.selectFunction"), th.textDim);
		return;
	}
	const rea::AnalyzedFunction &f = m_analysis.functions[size_t(m_selected)];
	u.Heading(i18n::Tr("xrefs.title"));
	u.Label(i18n::Fmt("xrefs.callersCount", f.callers.size()), th.textDim, 12);
	for (size_t i = 0; i < f.callers.size(); ++i)
		if (u.Selectable(std::format("{} @ 0x{:x}", f.callerNames[i], f.callers[i]), false, th.warning))
			SelectByAddress(f.callers[i]);
	if (f.callers.empty())
		u.Label(i18n::Tr("xrefs.noCallers"), th.textDim, 12);
	u.Separator();
	u.Label(i18n::Fmt("xrefs.callsCount", f.calls.size()), th.textDim, 12);
	for (size_t i = 0; i < f.calls.size(); ++i)
		if (u.Selectable(std::format("{} @ 0x{:x}", f.callNames[i], f.calls[i]), false, th.info))
			SelectByAddress(f.calls[i]);
	if (f.calls.empty())
		u.Label(i18n::Tr("xrefs.noCalls"), th.textDim, 12);
}

void ReaApp::DrawStrings(ui::Context &u) {
	const ui::Theme &th = u.Style();
	u.Label(i18n::Fmt("strings.count", m_analysis.strings.size()), th.textDim, 12);
	bool submitted = false;
	if (u.TextInput("strfilter", m_stringQuery, &submitted, i18n::Tr("strings.filterPlaceholder")))
		(void)0;
	u.Separator();
	size_t shown = 0;
	for (const rea::StringRef &s : m_analysis.strings) {
		if (!m_stringQuery.empty() && !ContainsNoCase(s.text, m_stringQuery))
			continue;
		if (shown++ >= 2000) {
			u.Label("…", th.textDim, 12);
			break;
		}
		u.Label(std::format("{:<12} 0x{:x}  {}", s.section, s.address, s.text), th.text, 13);
	}
}

void ReaApp::DrawSecurity(ui::Context &u) {
	const ui::Theme &th = u.Style();
	if (!m_binary)
		return;
	const rea::SecurityReport sec = m_binary->Security();
	u.Heading(i18n::Tr("security.title"));
	auto flag = [&](bool on) { return on ? i18n::Tr("security.yes") : i18n::Tr("security.no"); };
	u.Label(i18n::Fmt("security.pie", flag(sec.pie)), sec.pie ? th.success : th.textDim);
	u.Label(i18n::Fmt("security.nx", flag(sec.nx || sec.dep)), sec.nx || sec.dep ? th.success : th.danger);
	const std::string_view relro = sec.relro ? (sec.fullRelro ? i18n::Tr("security.relroFull") : i18n::Tr("security.relroPartial")) : i18n::Tr("security.no");
	u.Label(i18n::Fmt("security.relro", relro, sec.fullRelro ? std::string_view() : std::string_view()), sec.fullRelro ? th.success : sec.relro ? th.warning : th.textDim);
	u.Label(i18n::Fmt("security.canary", flag(sec.stackCanary)), sec.stackCanary ? th.success : th.textDim);
	u.Label(i18n::Fmt("security.fortify", flag(sec.fortify)), sec.fortify ? th.success : th.textDim);
	u.Label(i18n::Fmt("security.cfg", flag(sec.cfg)), sec.cfg ? th.success : th.textDim);
	u.Label(i18n::Fmt("security.seh", flag(sec.seh)), sec.seh ? th.info : th.textDim);
	u.Label(i18n::Fmt("security.signed", flag(sec.signedBinary), sec.signer.empty() ? std::string_view("—") : std::string_view(sec.signer)), sec.signedBinary ? th.success : th.textDim);
	if (!sec.buildId.empty())
		u.Label(i18n::Fmt("security.buildId", sec.buildId), th.info, 12);
	u.Separator();
	const auto imports = m_binary->Imports();
	u.Label(i18n::Fmt("security.imports", imports.size()), th.textDim);
	for (size_t i = 0; i < imports.size() && i < 300; ++i)
		u.Label(std::format("  {}{}", imports[i].name, imports[i].library.empty() ? "" : " (" + imports[i].library + ")"), th.text, 12);
	u.Separator();
	const auto notes = m_binary->Notes();
	u.Label(i18n::Fmt("security.notes", notes.size()), th.textDim);
	for (const rea::BinaryNote &n : notes)
		u.Label(i18n::Fmt("security.noteLine", n.owner, n.type, n.desc.size()), th.text, 12);
}

void ReaApp::DrawSignatures(ui::Context &u) {
	const ui::Theme &th = u.Style();
	u.Heading(i18n::Tr("signatures.title"));
	u.Label(i18n::Fmt("signatures.count", m_analysis.signatures.size()), th.textDim, 12);
	u.Separator();
	if (m_analysis.signatures.empty())
		u.Label(i18n::Tr("signatures.none"), th.textDim);
	for (size_t i = 0; i < m_analysis.signatures.size() && i < 500; ++i)
		u.Label(std::format("{} @ 0x{:x} — {}", m_analysis.signatures[i].name, m_analysis.signatures[i].address, m_analysis.signatures[i].description), th.warning, 13);
	u.Separator();
	u.Label(i18n::Fmt("signatures.yaraCount", m_analysis.yara.size()), th.textDim, 12);
	if (m_analysis.yara.empty())
		u.Label(i18n::Tr("signatures.yaraNone"), th.textDim);
	for (const rea::YaraMatch &m : m_analysis.yara)
		u.Label(std::format("YARA {} — {} occurrence(s)", m.rule, m.strings.size()), th.info, 13);
}

void ReaApp::DrawHeader(ui::Context &u) {
	const ui::Theme &th = u.Style();
	if (!m_binary)
		return;
	u.Heading(i18n::Tr("header.title"));
	u.Label(i18n::Fmt("header.format", rea::FormatName(m_binary->Format()), m_binary->FormatDetail()), th.info, 13);
	u.Label(i18n::Fmt("header.machine", m_binary->ArchNameString(), m_binary->Bits(), m_binary->LittleEndian() ? "LE" : "BE"));
	u.Label(i18n::Fmt("header.entry", m_binary->EntryPoint(), m_binary->BaseAddress()));
	const rea::BinaryIdentity id = m_analysis.identity;
	u.Label(i18n::Fmt("header.identity", id.language, id.toolchain.empty() ? std::string_view("?") : std::string_view(id.toolchain),
					  id.stripped ? i18n::Tr("header.stripped") : i18n::Tr("header.symbols"), id.staticallyLinked ? i18n::Tr("header.static") : i18n::Tr("header.dynamic")),
			th.info, 13);
	if (!m_binary->Interpreter().empty())
		u.Label(i18n::Fmt("header.interpreter", m_binary->Interpreter()), th.textDim, 12);
	u.Label(i18n::Fmt("header.hashes", m_binary->Hashes().sha256, m_binary->Hashes().md5), th.textDim, 11);
	u.Separator();
	u.Label(i18n::Fmt("header.segments", m_binary->Segments().size()), th.textDim);
	for (const rea::BinarySegment &p : m_binary->Segments())
		u.Label(i18n::Fmt("header.segmentLine", p.type, p.offset, p.vaddr, p.filesz, p.memsz), th.text, 12);
	u.Separator();
	u.Label(i18n::Fmt("header.sections", m_binary->Sections().size()), th.textDim);
	for (const rea::BinarySection &s : m_binary->Sections())
		u.Label(i18n::Fmt("header.sectionLine", s.name, s.address, s.size, s.executable ? std::string_view("  [X]") : std::string_view()), s.executable ? th.accent : th.text, 12);
}

void ReaApp::DrawOverview(ui::Context &u) {
	const ui::Theme &th = u.Style();
	if (!m_binary)
		return;
	u.Heading(i18n::Tr("overview.title"));
	u.Label(i18n::Fmt("overview.identity", m_analysis.identity.language, m_analysis.identity.toolchain.empty() ? std::string_view("?") : std::string_view(m_analysis.identity.toolchain)), th.info);
	u.Label(i18n::Fmt("overview.entropy", m_analysis.entropy, m_analysis.highEntropy ? i18n::Tr("overview.highEntropy") : std::string_view()), m_analysis.highEntropy ? th.warning : th.text);
	if (!m_analysis.packer.empty())
		u.Label(i18n::Fmt("overview.packer", m_analysis.packer), th.warning);
	u.Label(i18n::Fmt("overview.counts", m_analysis.functions.size(), m_analysis.strings.size(), m_binary->Imports().size(), m_binary->Exports().size(), m_binary->Entities().size()), th.textDim, 12);
	if (m_analysis.hasDebugInfo)
		u.Label(i18n::Tr("overview.debugInfo"), th.success, 12);
	u.Separator();
	u.Label(i18n::Tr("overview.hashesTitle"), th.textDim, 12);
	u.Label("MD5    " + m_binary->Hashes().md5, th.text, 11);
	u.Label("SHA1   " + m_binary->Hashes().sha1, th.text, 11);
	u.Label("SHA256 " + m_binary->Hashes().sha256, th.text, 11);
	u.Label("CRC32  " + m_binary->Hashes().crc32, th.text, 11);
	u.Separator();
	u.Label(i18n::Tr("overview.securityTitle"), th.textDim, 12);
	const rea::SecurityReport &sec = m_binary->Security();
	auto flag = [&](bool on) { return on ? i18n::Tr("security.yes") : i18n::Tr("security.no"); };
	u.Label(i18n::Fmt("security.pie", flag(sec.pie)) + " · " + std::string(i18n::Tr("security.nx")) + " : " + std::string(flag(sec.nx || sec.dep)) + " · RELRO : " +
				std::string(sec.fullRelro ? i18n::Tr("security.relroFull") : sec.relro ? i18n::Tr("security.relroPartial") : i18n::Tr("security.no")),
			th.text, 12);
	u.Label(std::string(i18n::Tr("security.canary")) + " : " + std::string(flag(sec.stackCanary)) + " · " + std::string(i18n::Tr("security.signed")) + " : " + std::string(flag(sec.signedBinary)),
			th.text, 12);
}

void ReaApp::DrawMetadata(ui::Context &u) {
	const ui::Theme &th = u.Style();
	if (!m_binary)
		return;
	u.Heading(i18n::Tr("metadata.title"));
	if (m_binary->Metadata().empty())
		u.Label(i18n::Tr("metadata.empty"), th.textDim);
	std::string lastGroup;
	for (const rea::BinaryMetadata &m : m_binary->Metadata()) {
		if (m.group != lastGroup) {
			lastGroup = m.group;
			u.Label("[ " + m.group + " ]", th.accent, 13);
		}
		u.Label(std::format("  {} = {}", m.key, m.value), th.text, 12);
	}
	if (!m_binary->Warnings().empty()) {
		u.Separator();
		u.Label(i18n::Tr("metadata.warnings"), th.warning, 12);
		for (const std::string &w : m_binary->Warnings())
			u.Label("  " + w, th.warning, 12);
	}
}

void ReaApp::DrawExternals(ui::Context &u) {
	const ui::Theme &th = u.Style();
	if (!m_binary)
		return;
	u.Heading(i18n::Tr("externals.title"));
	u.Label(i18n::Fmt("externals.dependencies", m_binary->Dependencies().size()), th.textDim, 12);
	for (size_t i = 0; i < m_binary->Dependencies().size() && i < 300; ++i)
		u.Label(std::format("  [{}] {}", m_binary->Dependencies()[i].kind, m_binary->Dependencies()[i].name), th.text, 12);
	u.Separator();
	u.Label(i18n::Fmt("externals.imports", m_binary->Imports().size()), th.textDim, 12);
	for (size_t i = 0; i < m_binary->Imports().size() && i < 500; ++i) {
		const rea::BinaryImport &imp = m_binary->Imports()[i];
		u.Label(std::format("  {}{}{}", imp.name, imp.library.empty() ? "" : " ← " + imp.library, imp.address ? std::format(" @0x{:x}", imp.address) : std::string()), th.text, 12);
	}
	u.Separator();
	u.Label(i18n::Fmt("externals.exports", m_binary->Exports().size()), th.textDim, 12);
	for (size_t i = 0; i < m_binary->Exports().size() && i < 500; ++i) {
		const rea::BinaryExport &e = m_binary->Exports()[i];
		u.Label(std::format("  {} @0x{:x}{}", e.name, e.address, e.forwarded ? " → " + e.forwardTarget : std::string()), th.text, 12);
	}
}

void ReaApp::DrawEntities(ui::Context &u) {
	const ui::Theme &th = u.Style();
	if (!m_binary)
		return;
	u.Label(i18n::Fmt("entities.count", m_binary->Entities().size()), th.textDim, 12);
	bool submitted = false;
	if (u.TextInput("entityfilter", m_entityFilter, &submitted, i18n::Tr("entities.filterPlaceholder")))
		(void)0;
	u.Separator();
	if (m_binary->Entities().empty()) {
		u.Label(i18n::Tr("entities.empty"), th.textDim);
		return;
	}
	size_t shown = 0;
	for (const rea::BinaryEntity &e : m_binary->Entities()) {
		if (!m_entityFilter.empty() && !ContainsNoCase(e.kind, m_entityFilter) && !ContainsNoCase(e.name, m_entityFilter) && !ContainsNoCase(e.detail, m_entityFilter))
			continue;
		if (shown++ >= 3000) {
			u.Label("…", th.textDim, 12);
			break;
		}
		const std::string addr = e.address ? std::format(" @0x{:x}", e.address) : std::string();
		u.Label(std::format("[{}] {}{}{}", e.kind, e.name, addr, e.detail.empty() ? std::string() : " — " + e.detail), e.kind == "method" || e.kind == "function" ? th.info : th.text, 12);
	}
}

void ReaApp::DrawEntropy(ui::Context &u) {
	const ui::Theme &th = u.Style();
	u.Heading(i18n::Tr("entropy.title"));
	u.Label(i18n::Fmt("entropy.overall", m_analysis.entropy, m_analysis.highEntropy ? i18n::Tr("overview.highEntropy") : std::string_view()), m_analysis.highEntropy ? th.warning : th.text);
	u.Separator();
	u.Label(i18n::Tr("entropy.regions"), th.textDim, 12);
	for (size_t i = 0; i < m_analysis.entropyRegions.size() && i < 512; ++i) {
		const rea::EntropyRegion &r = m_analysis.entropyRegions[i];
		const int bars = int(std::clamp(r.entropy / 8.0 * 24.0, 0.0, 24.0));
		const std::string bar(size_t(bars), '#');
		u.Label(std::format("{:<14} 0x{:06x} {:>8}  {:.2f} {}", r.name, r.offset, r.size, r.entropy, bar), r.entropy >= 7.2 ? th.warning : th.text, 12);
	}
}

void ReaApp::DrawTools(ui::Context &u) {
	const ui::Theme &th = u.Style();
	u.Heading(i18n::Tr("tools.title"));
	u.Label(i18n::Tr("tools.hint"), th.textDim, 12);
	if (!m_toolMessage.empty())
		u.Label(m_toolMessage, th.info, 12);
	u.Separator();
	size_t available = 0;
	for (const rea::ExternalTool &t : m_tools) {
		if (t.available)
			++available;
		u.Label(std::format("{} {:<14} {:<18} {}{}", t.available ? "✔" : "·", t.id, t.version.empty() ? t.category : t.version, t.path.empty() ? "" : t.path + " — ", t.role),
				t.available ? th.success : th.textDim, 12);
	}
	u.Separator();
	u.Label(i18n::Fmt("tools.availableCount", available, m_tools.size()), th.textDim, 12);
}

Result<size_t, String> RunHeadlessReport(const std::filesystem::path &input, const std::filesystem::path &output, std::string_view format) {
	auto binary = rea::Binary::Load(input);
	if (binary.IsError())
		return Err(binary.Error());
	const rea::BinaryAnalysis analysis = rea::AnalyzeBinary(binary.Value());
	return rea::ExportReport(binary.Value(), analysis, output, format);
}

} // namespace reaapp
