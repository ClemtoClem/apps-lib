// plugins_view.cpp — Plugins audio : suivi de l'hôte, et panneau de développement (fiche, code, journal).
#include "daw/app.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <fstream>
#include <iterator>

#include <i18n/i18n.hpp>
#include <sdl3/core/misc.hpp>
#include <ui/code_editor.hpp>

namespace daw {

namespace {

namespace fs = std::filesystem;

std::string ReadText(const fs::path &file) {
	std::ifstream in(file, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), {}};
}

/// Fichiers modifiables d'un plugin, chemins relatifs, le code d'abord.
std::vector<std::string> FilesOf(const Plugin &p) {
	std::vector<std::string> code, rest;
	std::error_code ec;
	for (fs::recursive_directory_iterator it(p.directory, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
		std::error_code kind;
		if (!it->is_regular_file(kind))
			continue;
		const std::string extension = it->path().extension().string(), name = it->path().lexically_relative(p.directory).generic_string();
		if (extension == ".cpp" || extension == ".hpp" || extension == ".h")
			code.push_back(name);
		else if (extension == ".json" || extension == ".toml" || extension == ".md")
			rest.push_back(name);
	}
	std::ranges::sort(code);
	std::ranges::sort(rest);
	code.insert(code.end(), rest.begin(), rest.end());
	return code;
}

std::shared_ptr<const ui::SyntaxRules> CppSyntax() {
	static const auto rules = [] {
		auto r = std::make_shared<ui::SyntaxRules>();
		r->lineComments = {"//", "#pragma"};
		r->keywords = {"alignas", "auto", "bool", "break", "case", "char", "class", "const", "constexpr", "continue", "default", "do", "double", "else", "enum", "explicit", "false", "final", "float", "for", "if", "inline",
					   "int", "int64_t", "namespace", "noexcept", "nullptr", "operator", "override", "private", "protected", "public", "return", "size_t", "static", "static_cast", "struct", "switch", "template", "this", "true",
					   "typename", "uint32_t", "uint8_t", "unsigned", "using", "virtual", "void", "while"};
		r->builtins = {"Effect", "Instrument", "Param", "Output", "Scale", "Unit", "View", "Note", "Transport", "Sound", "Ramp", "Follower", "Random", "P", "Int", "On", "Step", "Rate", "Time", "Show", "Curve", "Sample",
					   "Process", "Prepare", "Reset", "Latency", "Update", "NoteOn", "NoteOff", "AllOff", "Render", "Voices", "BeatFrames", "DAW_PLUGIN", "std", "audio"};
		return std::shared_ptr<const ui::SyntaxRules>(std::move(r));
	}();
	return rules;
}

/// Première erreur du compilateur dans un fichier du plugin : « …/<id>/<fichier>:<ligne>:<colonne>: error: ».
std::pair<std::string, int> FirstError(std::string_view log, std::string_view id) {
	const std::string mark = std::format("plugins/{}/", id);
	for (size_t at = 0; at < log.size();) {
		const size_t end = std::min(log.find('\n', at), log.size());
		const std::string_view line = log.substr(at, end - at);
		at = end + 1;
		const size_t start = line.find(mark), error = line.find("error:");
		if (start == std::string_view::npos || error == std::string_view::npos || start > error)
			continue;
		const std::string_view place = line.substr(start + mark.size());
		const size_t colon = place.find(':');
		int number = 0;
		if (colon != std::string_view::npos && std::from_chars(place.data() + colon + 1, place.data() + place.size(), number).ec == std::errc())
			return {std::string(place.substr(0, colon)), number};
	}
	return {};
}

} // namespace

// ── Suivi ───────────────────────────────────────────────────────────────────

void DawApp::StartPlugins() {
	m_plugins = std::make_unique<PluginHost>(m_options.plugins.empty() ? PluginDirectory() : m_options.plugins);
	m_plugins->Scan(m_settings.disabledPlugins);
	i18n::SetOverlayDirectories(m_plugins->Catalogs());
	(void)i18n::LoadLanguage(i18n::CurrentLanguage("fr"), i18n::LanguageDirectory(), "fr");
	(void)m_plugins->LoadReady();
	if (!m_plugins->Plugins().empty())
		m_plugin = m_plugins->Plugins().front().id;
	ApplyPlugins();
}

/// Reporte les types en service dans les projets, les préréglages et les menus.
void DawApp::ApplyPlugins() {
	ui::Signature types;
	for (const Plugin &p : m_plugins->Plugins())
		types.Add(p.id).Add(p.status == Plugin::Status::Loaded).Add(p.types.size()).Add(uint64_t(p.loaded.time_since_epoch().count()));
	if (std::exchange(m_pluginTypes, types.value) == types.value)
		return;
	i18n::SetOverlayDirectories(m_plugins->Catalogs());
	(void)i18n::LoadLanguage(i18n::CurrentLanguage("fr"), i18n::LanguageDirectory(), "fr");
	m_pluginPresets = PluginPresets(*m_plugins);
	if (!m_options.isolated)
		m_userPresets = LoadUserPresets(PresetDirectory());
	for (const auto &e : m_editors) {
		e->doc.Upgrade();
		e->synced = 0; // libellés d'automation
		Sync(*e);
	}
	++m_libraryVersion;
	++m_structure;
}

void DawApp::UpdatePlugins(double seconds) {
	// Un essai automatique ne compile que ce qu'il demande.
	if (m_plugins->Update(seconds, m_settings.watchPlugins && !m_options.isolated))
		ApplyPlugins();
	if (m_plugins->Log().Revision() != m_pluginLogRevision) {
		m_pluginLogRevision = m_plugins->Log().Revision();
		m_pluginLog.clear();
		for (const std::string &line : m_plugins->Log().Lines())
			(m_pluginLog += line) += '\n';
	}
	const bool building = m_plugins->Building();
	if (std::exchange(m_pluginBuilding, building) && !building) {
		const auto [file, line] = FirstError(m_plugins->Log().LastOutput(), m_plugin);
		m_pluginErrorLine = 0;
		if (!file.empty() && m_pluginCode == m_pluginSaved) // une saisie en cours reste à l'écran
			OpenPluginFile(file);
		m_pluginErrorLine = file == m_pluginFile ? line : 0;
		Say(T(m_plugins->Succeeded() ? "daw.message.plugin.built" : "daw.message.plugin.failed"), !m_plugins->Succeeded());
	}
}

void DawApp::SelectPlugin(const std::string &id) {
	if (id == m_plugin)
		return;
	if (m_pluginCode != m_pluginSaved && !SavePluginFile()) // rien de saisi ne se perd en changeant de plugin
		return;
	m_plugin = id;
	m_pluginFile.clear();
	m_pluginCode.clear();
	m_pluginSaved.clear();
	m_pluginErrorLine = 0;
}

void DawApp::OpenPluginFile(const std::string &file) {
	const Plugin *p = m_plugins->Find(m_plugin);
	if (!p || (m_pluginCode != m_pluginSaved && !SavePluginFile()))
		return;
	m_pluginFile = file;
	m_pluginErrorLine = 0;
	m_pluginCode = m_pluginSaved = ReadText(p->directory / file);
}

bool DawApp::SavePluginFile() {
	const Plugin *p = m_plugins->Find(m_plugin);
	if (!p || m_pluginFile.empty() || m_pluginCode == m_pluginSaved)
		return true;
	const fs::path file = p->directory / m_pluginFile;
	std::ofstream out(file, std::ios::binary | std::ios::trunc);
	out << m_pluginCode;
	if (!out.flush()) {
		Say(i18n::Fmt("daw.plugin.error.write", file.string()), true);
		return false;
	}
	m_pluginSaved = m_pluginCode;
	m_pluginErrorLine = 0;
	return true;
}

void DawApp::BuildPlugins(std::vector<std::string> ids, bool test) {
	if (!SavePluginFile())
		return;
	if (!m_plugins->CanBuild()) {
		Say(T("daw.message.plugin.no.sources"), true);
		return;
	}
	if (m_plugins->Build(std::move(ids), test)) {
		m_pluginErrorLine = 0;
		m_pluginTab = 2;
	} else if (!m_plugins->Building()) {
		Say(T("daw.message.plugin.current"));
	}
}

void DawApp::CreatePlugin(bool instrument) {
	AskName(instrument ? "daw.plugin.new.instrument" : "daw.plugin.new.effect", {}, [this, instrument](const std::string &name) {
		std::string id;
		for (const char c : name)
			id += c == ' ' || c == '-' ? '_' : char(std::tolower(static_cast<unsigned char>(c)));
		auto made = m_plugins->Create(id, instrument);
		if (!made) {
			Say(made.Error(), true);
			return;
		}
		SelectPlugin(*made);
		m_pluginTab = 1;
		OpenPluginFile("src/main.cpp");
		ApplyPlugins();
		if (m_plugins->CanBuild())
			(void)m_plugins->Build({*made});
	});
}

// ── Panneau ─────────────────────────────────────────────────────────────────

ui::WidgetBuilder DawApp::MakePlugins() {
	const Plugin *chosen = m_plugins->Find(m_plugin);
	const bool building = m_plugins->Building();
	const auto post = [this](std::function<void()> run) { return [this, run = std::move(run)] { m_inbox->Post(run); }; };
	const auto tab = [&](const char *key, int index) {
		return ui::ToggleButton(T(key)).Class("seg").Height(26.f).BindChecked([this, index] { return m_pluginTab == index; }).OnClick(post([this, index] {
			m_pluginTab = index;
			if (index == 1 && m_pluginFile.empty())
				OpenPluginFile("src/main.cpp");
		}));
	};
	const auto create = [&](const char *key, bool instrument) {
		ui::MenuItem item;
		item.label = T(key);
		item.action = post([this, instrument] { CreatePlugin(instrument); });
		return item;
	};
	ui::WidgetBuilder bar = ui::Row().Class("bar").Height(36.f).Shrink(0.f).Padding(math::Sides{6.f, 4.f, 6.f, 4.f}).Gap(4.f).AlignItems(ui::Align::Center).Children({
		ui::ToolButton(Glyph(Icon::ADD)).Id("plugins.new").Width(28.f).Height(28.f).Tooltip(T("daw.plugin.new")).DropMenu({create("daw.plugin.new.effect", false), create("daw.plugin.new.instrument", true)}),
		Tool(Icon::BUILD, "daw.plugin.build", post([this] { BuildPlugins({m_plugin}, false); })).Id("plugins.build").Disabled(!chosen || building),
		Tool(Icon::SCIENCE, "daw.plugin.test", post([this] { BuildPlugins({m_plugin}, true); })).Id("plugins.test").Disabled(!chosen || building),
		Tool(Icon::SYNC, "daw.plugin.build.all", post([this] { BuildPlugins({}, false); })).Id("plugins.build.all").Disabled(building),
		Tool(Icon::STOP, "daw.plugin.cancel", post([this] { m_plugins->CancelBuild(); })).Disabled(!building),
		Tool(Icon::REFRESH, "daw.plugin.reload", post([this] {
				 (void)m_plugins->Reload(m_plugin);
				 ApplyPlugins();
			 })).Disabled(!chosen || !chosen->enabled || building),
		Tool(Icon::FOLDER_OPEN, "daw.plugin.folder", post([this] {
				 const Plugin *p = m_plugins->Find(m_plugin);
				 if (!p || !sdl3::OpenUrl(String("file://" + p->directory.string())))
					 Say(T("daw.message.folder.open.failed"), true);
			 })).Disabled(!chosen),
		ui::Switch(T("daw.plugin.watch")).Tooltip(T("daw.plugin.watch.tip")).BindChecked([this] { return m_settings.watchPlugins; }, [this](bool on) {
			m_settings.watchPlugins = on;
			SaveSettings();
		}),
		ui::Spacer(),
		tab("daw.plugin.tab.details", 0).Id("plugins.tab.details"),
		tab("daw.plugin.tab.code", 1).Id("plugins.tab.code"),
		tab("daw.plugin.tab.log", 2).Id("plugins.tab.log"),
	});

	ui::WidgetBuilder list = ui::Column().Gap(2.f).Padding(4.f);
	for (const Plugin &p : m_plugins->Plugins()) {
		const bool failed = p.status == Plugin::Status::Failed;
		const Icon icon = failed ? Icon::ERROR : p.status == Plugin::Status::Loaded ? Icon::CHECK_CIRCLE : p.status == Plugin::Status::Building ? Icon::HOURGLASS_EMPTY : p.status == Plugin::Status::Disabled ? Icon::POWER_SETTINGS_NEW : Icon::WARNING;
		const std::string status = T(std::format("daw.plugin.status.{}", PluginStatusId(p.status)));
		list.Child(ui::Row().Id("plugin." + p.id).Class(p.id == m_plugin ? "header-active" : "header").Height(30.f).Shrink(0.f).Padding(math::Sides{8.f, 0.f, 4.f, 0.f}).Gap(6.f).AlignItems(ui::Align::Center)
					   .Tooltip(status)
					   .OnButtonLeft(post([this, id = p.id] { SelectPlugin(id); }))
					   .Children({
						   ui::ImageView(Glyph(icon)).Width(16.f).Height(16.f).Color(failed ? Theme().danger : p.status == Plugin::Status::Loaded ? Theme().success : Theme().textDim).PassThrough(),
						   ui::Text(T(p.name)).Grow().Ellipsis().PassThrough(),
						   ui::Switch().BindChecked([this, id = p.id] {
											const Plugin *x = m_plugins->Find(id);
											return x && x->enabled;
										},
										[this, id = p.id](bool on) {
											m_inbox->Post([this, id, on] {
												m_plugins->SetEnabled(id, on);
												if (on)
													m_settings.disabledPlugins.erase(id);
												else
													m_settings.disabledPlugins.insert(id);
												SaveSettings();
												ApplyPlugins();
											});
										}),
					   }));
	}
	ui::WidgetBuilder body = chosen || m_pluginTab == 2 ? (m_pluginTab == 1 ? PluginCode(*chosen) : m_pluginTab == 2 ? PluginLog() : PluginDetails(*chosen))
														: ui::EmptyState(Glyph(Icon::EXTENSION), T("daw.plugin.none"), i18n::Fmt("daw.plugin.none.text", m_plugins->Root().string()));
	return ui::Column().Children({
		std::move(bar),
		ui::Row().Grow().Children({ui::Scroll().Id("plugins.list").Width(250.f).Shrink(0.f).Child(std::move(list)), std::move(body).Grow()}),
	});
}

ui::WidgetBuilder DawApp::PluginDetails(const Plugin &p) {
	const auto line = [](std::string_view label, ui::WidgetBuilder value) {
		return ui::Row().Height(24.f).Shrink(0.f).Gap(8.f).AlignItems(ui::Align::Center).Children({ui::Text(label).Class("hint").Width(110.f).Shrink(0.f), std::move(value).Grow()});
	};
	ui::WidgetBuilder box = ui::Column().Gap(6.f).Padding(12.f).Children({
		ui::Text(T(p.name)).Class("title"),
		ui::Label(p.description.empty() ? std::string() : T(p.description)).Class("hint").WordWrap(),
		line(T("daw.plugin.field.status"), ui::Text(T(std::format("daw.plugin.status.{}", PluginStatusId(p.status))))),
		line(T("daw.plugin.field.version"), ui::Text(p.author.empty() ? p.version : std::format("{} · {}", p.version, p.author)).Ellipsis()),
		line(T("daw.plugin.field.folder"), ui::Text(p.directory.string()).Ellipsis().Tooltip(p.directory.string())),
		// Blocs remplacés par du silence : le plugin a produit un signal invalide.
		line(T("daw.plugin.field.faults"), ui::Text("").BindText([faults = p.faults] { return std::to_string(faults->load()); })),
	});
	if (!p.error.empty())
		box.Child(ui::Label(p.error).Class("warn").WordWrap());
	ui::WidgetBuilder types = ui::Column().Gap(3.f).Shrink(0.f);
	for (const std::string &type : p.types) {
		audio::EffectKind effect{};
		audio::InstrumentKind instrument{};
		const bool isEffect = audio::EffectFromId(type, effect);
		if (!isEffect && !audio::InstrumentFromId(type, instrument))
			continue;
		const audio::NodeInfo info = isEffect ? audio::EffectInfo(effect) : audio::InstrumentInfo(instrument);
		const std::string name = isEffect ? EffectText(type) : InstrumentText(type);
		const std::string payload = isEffect ? "effect:" + type : "preset:plugin/" + type;
		types.Child(ui::Row().Class("slot").Height(26.f).Shrink(0.f).Padding(math::Sides{8.f, 0.f, 4.f, 0.f}).Gap(8.f).AlignItems(ui::Align::Center).Draggable(payload).DragLabel(name).Children({
			ui::Text(name).Width(150.f).Shrink(0.f).Ellipsis().PassThrough(),
			ui::Text(std::format("{} · {}", T(isEffect ? "daw.plugin.kind.effect" : "daw.plugin.kind.instrument"), CategoryText(type, info.category))).Class("hint").Grow().Ellipsis().PassThrough(),
			ui::ToolButton(Glyph(Icon::ADD)).Width(22.f).Height(22.f).Tooltip(T("daw.browser.add")).OnClick([this, isEffect, payload] {
				m_inbox->Post([this, isEffect, payload] {
					if (isEffect)
						DropOnChannel(payload, E().channel);
					else
						DropOnTrack(payload, 0);
				});
			}),
		}));
	}
	if (!p.types.empty()) {
		box.Child(ui::Section(T("daw.plugin.field.types")));
		box.Child(std::move(types));
	}
	return ui::Scroll().Id("plugins.details").Child(std::move(box));
}

ui::WidgetBuilder DawApp::PluginCode(const Plugin &p) {
	const std::vector<std::string> files = FilesOf(p);
	const std::string extension = fs::path(m_pluginFile).extension().string();
	ui::WidgetBuilder editor = ui::CodeEditor().Id("plugins.editor." + p.id + "." + m_pluginFile).Grow().Bind(m_pluginCode).ErrorLine(m_pluginErrorLine);
	if (extension == ".json")
		editor.Syntax(ui::JsonSyntax());
	else if (extension != ".md")
		editor.Syntax(CppSyntax());
	return ui::Column().Children({
		ui::Row().Height(34.f).Shrink(0.f).Padding(math::Sides{6.f, 4.f, 6.f, 4.f}).Gap(6.f).AlignItems(ui::Align::Center).Children({
			ui::ComboBox().Id("plugins.file").Width(230.f).Height(26.f).Options(files).BindIndex([this, files] { return int(std::ranges::find(files, m_pluginFile) - files.begin()); },
																								 [this, files](int i) { m_inbox->Post([this, file = files[size_t(i)]] { OpenPluginFile(file); }); }),
			Tool(Icon::SAVE, "daw.plugin.save", [this] { m_inbox->Post([this] { (void)SavePluginFile(); }); }).Id("plugins.save"),
			ui::Text("").Class("warn").BindText([this] { return m_pluginCode == m_pluginSaved ? std::string() : T("daw.plugin.modified"); }),
		}),
		std::move(editor),
	});
}

ui::WidgetBuilder DawApp::PluginLog() {
	return ui::Column().Child(ui::CodeEditor().Id("plugins.log").Grow().Editable(false).Placeholder(T("daw.plugin.log.empty")).Bind(m_pluginLog));
}

} // namespace daw
