// Voxelia Studio — éditeur de code (script_panel.hpp).
#include "voxelia/studio/script_panel.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>

#include <ui/i18n.hpp>

#include "voxelia/plugins/plugin_toolchain.hpp"
#include "voxelia/studio/model_workshop.hpp"

namespace voxelia::studio {

namespace {

std::string ReadFile(const fs::path &file) {
	std::ifstream in(file, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

/// Fonctions déclarées dans le SDK et tous les plugins : prototypes, complétion, définitions.
std::vector<Symbol> ReadSymbols(const std::vector<fs::path> &roots, const std::stop_token &stop) {
	std::vector<Symbol> out;
	std::error_code ec;
	for (const fs::path &root : roots)
		for (const auto &e : fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec)) {
			if (stop.stop_requested())
				return out;
			if (const Language language = LanguageOf(e.path()); language == Language::Cpp || language == Language::Glsl)
				std::ranges::move(ParseSymbols(language, ReadFile(e.path()), e.path()), std::back_inserter(out));
		}
	return out;
}

} // namespace

ScriptPanel::ScriptPanel(Workbench &b) : FormPanel(b, {"script", "studio.script", MI::CODE}) {
	b.insertText = [this](std::string_view text) {
		CodeDocument *d = Current();
		if (!d)
			return false;
		d->lines[d->cy].insert(std::min(d->cx, d->lines[d->cy].size()), text);
		d->cx += text.size();
		d->dirty = true;
		++d->version;
		return true;
	};
}

CodeDocument *ScriptPanel::Current() { return m_active >= 0 && size_t(m_active) < m_docs.size() ? &m_docs[size_t(m_active)] : nullptr; }

void ScriptPanel::Open(const fs::path &file, int line, int column, bool show) {
	if (file.extension() == ".png") { // image : dessin et réglages d'animation, pas du texte
		const bool ok = bench.models->OpenImage(file, {});
		bench.SetStatus(ok ? i18n::Msg("studio.status.image_opened", file.filename().string()) : i18n::Msg("studio.status.image_unreadable", file.string()));
		if (ok)
			bench.showPanel("paint");
		return;
	}
	auto it = std::ranges::find(m_docs, file, &CodeDocument::path);
	if (it == m_docs.end()) {
		CodeDocument d;
		d.path = file;
		d.plugin = bench.PluginOf(file);
		d.SetText(ReadFile(file));
		CodeEditor::Check(d);
		m_docs.push_back(std::move(d));
		it = m_docs.end() - 1;
	}
	m_active = int(it - m_docs.begin());
	if (line > 0)
		m_editor.Goto(*it, line, std::max(1, column));
	if (show) {
		m_focus = true;
		bench.showPanel(About().id);
	}
}

void ScriptPanel::Check() {
	if (CodeDocument *d = Current()) {
		CodeEditor::Check(*d);
		bench.SetStatus(d->errorMessage.empty() ? i18n::Msg("studio.status.no_errors", d->path.filename().string()) : d->errorMessage);
	}
}

bool ScriptPanel::Write(CodeDocument &d) {
	std::ofstream out(d.path, std::ios::binary | std::ios::trunc);
	out << d.Text() << '\n';
	out.close();
	if (!out) {
		bench.SetStatus(i18n::Msg("studio.status.save_failed", d.path.string()));
		return false;
	}
	d.dirty = false;
	CodeEditor::Check(d, true);
	m_symbolsFor = ~0ull;
	bench.SetStatus(i18n::Msg("studio.status.saved", d.path.string())); // le rechargement à chaud compile et applique
	return true;
}
void ScriptPanel::Save() {
	if (CodeDocument *d = Current())
		(void)Write(*d);
}
void ScriptPanel::SaveAll() {
	for (CodeDocument &d : m_docs)
		if (d.dirty)
			(void)Write(d);
}
std::vector<std::string> ScriptPanel::Unsaved() const {
	std::vector<std::string> out;
	for (const CodeDocument &d : m_docs)
		if (d.dirty)
			out.push_back(d.path.filename().string());
	return out;
}
void ScriptPanel::Undo() {
	if (CodeDocument *d = Current())
		m_editor.Undo(*d);
}
void ScriptPanel::Redo() {
	if (CodeDocument *d = Current())
		m_editor.Redo(*d);
}

std::string ScriptPanel::Where() const {
	const CodeDocument *d = Current();
	return d ? i18n::Fmt("studio.status.cursor", d->cy + 1, ByteToColumn(d->lines[std::min(d->cy, d->lines.size() - 1)], d->cx) + 1, LanguageName(d->Lang())) : std::string();
}

void ScriptPanel::Close(size_t index) {
	const auto close = [this, file = m_docs[index].path] {
		const auto it = std::ranges::find(m_docs, file, &CodeDocument::path);
		if (it == m_docs.end())
			return;
		const int at = int(it - m_docs.begin());
		m_docs.erase(it);
		if (m_active > at || m_active >= int(m_docs.size()))
			--m_active;
	};
	if (m_docs[index].dirty)
		bench.confirm(std::string(ui::Tr("studio.editor.close")), i18n::Fmt("studio.editor.close.confirm", m_docs[index].path.filename().string()), std::string(ui::Tr("studio.close.discard")), close);
	else
		close();
}

void ScriptPanel::Reload(CodeDocument &d) {
	const std::string text = ReadFile(d.path);
	if (text == d.Text() + "\n" || text == d.Text()) {
		d.dirty = false;
		return;
	}
	const size_t line = d.cy;
	d.SetText(text);
	d.cy = std::min(line, d.lines.size() - 1);
	d.dirty = false;
	CodeEditor::Check(d);
}

void ScriptPanel::FilesChanged(const FileChanges &changes) {
	m_symbolsFor = ~0ull;
	for (CodeDocument &d : m_docs) // modifiés hors du Studio, et pas ici
		if (!d.dirty)
			for (const auto *list : {&changes.sources, &changes.definitions, &changes.models})
				if (std::ranges::contains(*list, d.path))
					Reload(d);
}

void ScriptPanel::BuildFinished() {
	for (CodeDocument &d : m_docs)
		if (d.Lang() == Language::Cpp)
			CodeEditor::Check(d);
	std::vector<Problem> problems;
	std::error_code ec;
	for (const CompilerMessage &m : ParseCompilerOutput(bench.app.builder.LastOutput())) {
		const auto file = bench.ResolveFile(m.file);
		problems.push_back({"build", m.diagnostic.message, m.diagnostic.warning, file.value_or(fs::path()), m.diagnostic.line + 1, m.diagnostic.column + 1, {}, {}});
		if (!file)
			continue;
		const auto doc = std::ranges::find_if(m_docs, [&](const CodeDocument &d) { return fs::equivalent(d.path, *file, ec); });
		if (doc == m_docs.end())
			continue;
		doc->diagnostics.push_back(m.diagnostic);
		if (!m.diagnostic.warning && doc->errorMessage.empty()) {
			doc->errorMessage = m.diagnostic.message;
			doc->errorLine = m.diagnostic.line;
			doc->errorColumn = m.diagnostic.column + 1;
		}
	}
	const bool failed = std::ranges::any_of(problems, [](const Problem &p) { return !p.warning; });
	bench.SetProblems("build", std::move(problems));
	if (failed)
		bench.showPanel("problems");
}

void ScriptPanel::RequestSymbols() {
	std::vector<fs::path> roots;
	for (const voxel::PluginInfo &p : bench.app.content.plugins.Plugins())
		roots.push_back(p.directory);
	roots.push_back(bench.app.opt.plugins.parent_path() / "include" / "voxelia" / "plugins"); // SDK, à côté des plugins
	m_symbols.Request(jobs::ThreadPool::Global(), [roots = std::move(roots)](std::stop_token stop) { return ReadSymbols(roots, stop); });
}

void ScriptPanel::Update(float) {
	(void)m_symbols.Poll();
	if (m_symbolsFor != bench.FilesVersion() && bench.Files()) {
		m_symbolsFor = bench.FilesVersion();
		RequestSymbols();
	}
	if (const auto close = std::exchange(m_close, std::nullopt); close && *close < m_docs.size())
		Close(*close);
	if (const auto target = std::exchange(m_definition, std::nullopt))
		Open(target->first, target->second);
}

ui::WidgetBuilder ScriptPanel::Tabs() {
	ui::WidgetBuilder tabs = ui::Flow().Class("file-tabs").Gap(1.f).Shrink(0.f);
	for (size_t i = 0; i < m_docs.size(); ++i) {
		const CodeDocument &d = m_docs[i];
		ui::WidgetBuilder tab = ui::Row().Class("file-tab").Height(30.f).Gap(5.f).AlignItems(ui::Align::Center).Padding(math::Sides{10.f, 0.f, 4.f, 0.f}).Shrink(0.f);
		if (int(i) == m_active)
			tab.Class("selected");
		tab.Tooltip(d.path.string() + (d.errorMessage.empty() ? std::string() : "\n" + i18n::Localize(d.errorMessage)));
		tab.Cursor(sdl3::SystemCursor::POINTER).OnMouseEvent([this, i](const ui::PointerEvent &e) {
			if (e.kind != ui::PointerEvent::Kind::Click)
				return;
			if (e.button == sdl3::MouseButton::Middle)
				m_close = i;
			else
				m_active = int(i);
			m_focus = true;
		});
		tab.Child(ui::ImageView(Ico(d.Lang() == Language::Json ? MI::DATA_OBJECT : MI::CODE)).Width(15.f).Height(15.f).PassThrough());
		ui::WidgetBuilder name = ui::Text(d.path.filename().string()).FontSize(12.5f).PassThrough();
		if (!d.errorMessage.empty())
			name.Color(Host().GetTheme().danger);
		tab.Child(std::move(name));
		tab.Child(ui::ToolButton(Ico(d.dirty ? MI::CIRCLE : MI::CLOSE)).Width(20.f).Height(20.f).FontSize(d.dirty ? 9.f : 13.f).Tooltip(ui::Tr("studio.editor.close")).OnClick([this, i] { m_close = i; }));
		tabs.Child(std::move(tab));
	}
	return tabs;
}

void ScriptPanel::DrawCode(ui::Context &u) {
	CodeDocument *d = Current();
	if (!d)
		return;
	EditorEnv env;
	env.tabMode = m_realTabs;
	env.tabSize = m_tabSize;
	if (const auto *symbols = m_symbols.Get())
		env.symbols = *symbols;
	env.open = [this](const fs::path &file, int line) { m_definition = {file, line}; };
	m_editor.Draw(u, u.Remaining(), *d, env, m_focus);
}

void ScriptPanel::Describe(ui::Form &f) {
	CodeDocument *d = Current();
	if (!d) {
		f.Empty(Ico(MI::CODE), ui::Tr("studio.script"), ui::Tr("studio.editor.empty"));
		return;
	}
	ui::Signature key;
	key.Add(m_active);
	for (const CodeDocument &doc : m_docs)
		key.Add(doc.path.string()).Add(doc.dirty).Add(doc.errorMessage);
	f.Widget("tabs", key.value, [this] { return Tabs(); });
	f.BeginBar();
	const std::string shown = d->path.lexically_relative(bench.app.opt.plugins).string();
	f.Label(shown.empty() || shown.starts_with("..") ? d->path.string() : shown, f.Host().GetTheme().textDim, 12);
	f.Fill();
	if (f.ToolButton(Ico(MI::SEARCH), ui::Tr("studio.editor.find.open")))
		m_editor.OpenFind();
	if (f.ToolButton(Ico(MI::CHECK), ui::Tr("studio.toolbar.check")))
		Check();
	if (f.ToolButton(Ico(MI::REFRESH), ui::Tr("studio.toolbar.reload_file")))
		Reload(*d);
	const std::string spaces2 = i18n::Fmt("studio.editor.indent.spaces", 2), spaces4 = i18n::Fmt("studio.editor.indent.spaces", 4), spaces8 = i18n::Fmt("studio.editor.indent.spaces", 8);
	const ui::Form::MenuEntry indents[] = {{ui::Tr("studio.tabcfg.tab")}, {spaces2}, {spaces4}, {spaces8}};
	if (const int pick = f.Menu(Ico(MI::FORMAT_INDENT_INCREASE), ui::Tr("studio.tabcfg.title"), indents); pick >= 0) {
		m_realTabs = pick == 0;
		m_tabSize = pick == 0 ? 4 : 1 << pick;
	}
	f.EndBar();
	m_editor.Bar(f, *d, m_focus);
	f.Canvas("code", 0, [this](ui::Context &u) { DrawCode(u); });
}

void AddCodePanels(Workbench &bench, PanelList &out) { out.push_back(std::make_unique<ScriptPanel>(bench)); }

} // namespace voxelia::studio
