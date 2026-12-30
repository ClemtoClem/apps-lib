// Scripts : éditeur de code (groupes, scène, fichiers ouverts), page « Script » de l'inspecteur,
// paramètres exportés, vérification.
#include <algorithm>
#include <array>
#include <format>
#include <utility>

#include <script/script.hpp>
#include <stdlib/stdlib.hpp>

#include "ui_kit.hpp"

namespace sandbox {

namespace {

/// Exemples de scripts proposés dans l'onglet Jeu.
struct Snippet {
	std::string_view name, code;
};
// Exemples insérables : une classe complète par comportement (à placer dans un script vide).
constexpr std::array<Snippet, 7> kSnippets = {{
	{"sandbox.snippet.spin", "class Toupie extends Behaviour {\n\tfn OnUpdate(dt) { this.rotate(45 * dt) }\n}\n"},
	{"sandbox.snippet.door",
	 "# Quart de tour autour de l'origine du groupe (la charnière).\nclass Porte extends Behaviour, AudioSource {\n\tlet ouverte = false\n\tlet angle = 0\n"
	 "\tfn OnUse() {\n\t\tthis.ouverte = not this.ouverte\n\t\tthis.play()\n\t}\n"
	 "\tfn OnUpdate(dt) {\n\t\tlet cible = 0\n\t\tif (this.ouverte) { cible = 90 }\n\t\tlet pas = math.min(math.max(cible - this.angle, -120 * dt), 120 * dt)\n"
	 "\t\tthis.angle += pas\n\t\tthis.turn(pas)\n\t}\n}\n"},
	{"sandbox.snippet.float", "class Flotteur extends Behaviour {\n\tlet t = 0\n\tfn OnUpdate(dt) {\n\t\tthis.t += dt\n\t\tthis.move(0, math.cos(this.t * 2) * dt * 0.4, 0)\n\t}\n}\n"},
	{"sandbox.snippet.switch", "class Lampe extends Behaviour, Light3D {\n\tlet allumee = true\n\tfn OnUse() {\n\t\tthis.allumee = not this.allumee\n\t\tthis.light(this.allumee)\n\t}\n}\n"},
	{"sandbox.snippet.push", "class Caisse extends Behaviour, PhysicsBody {\n\tfn OnUse() { this.push(0, 4, 0) }\n}\n"},
	{"sandbox.snippet.message", "class Accueil extends Behaviour {\n\tfn OnTouch(qui) {\n\t\tif (qui == \"joueur\") { game.say(\"Bienvenue !\") }\n\t}\n}\n"},
	{"sandbox.snippet.scene", "class MaScene extends Scene {\n\tfn OnStart() { this.say(\"C'est parti !\") }\n\tfn OnUpdate(dt) {}\n\tfn OnTrigger(zone, objet, evenement) { this.say(objet .. \" → \" .. evenement) }\n}\n"},
}};

/// Coloration du langage des scripts : mots réservés, fonctions globales et modules du jeu.
const ui::SyntaxRules &ScriptSyntax() {
	static const ui::SyntaxRules rules = [] {
		ui::SyntaxRules r;
		for (const std::string_view k : script::Keywords())
			r.keywords.emplace_back(k);
		const script::Interpreter probe;
		r.builtins = probe.GlobalNames();
		for (const char *module : {"self", "game", "input", "hud", "draw2d", "Behaviour", "PhysicsBody", "Light3D", "AudioSource", "Scene"})
			r.builtins.emplace_back(module);
		for (const std::string_view module : stdlib::SandboxedModules())
			r.builtins.emplace_back(module);
		r.builtins.emplace_back("storage");
		return r;
	}();
	return rules;
}

/// Tant qu'il existe, le script édité est celui de la sélection, pas le fichier ouvert au centre.
class Inspecting {
public:
	explicit Inspecting(bool &flag) : m_flag(flag), m_before(std::exchange(flag, true)) {}
	Inspecting(const Inspecting &) = delete;
	Inspecting &operator=(const Inspecting &) = delete;
	~Inspecting() { m_flag = m_before; }

private:
	bool &m_flag;
	bool m_before;
};

std::vector<ui::MenuItem> SnippetItems(const std::function<void(size_t)> &insert) {
	std::vector<ui::MenuItem> out;
	for (size_t i = 0; i < kSnippets.size(); ++i)
		out.push_back(Action(kSnippets[i].name, [insert, i] { insert(i); }));
	return out;
}

} // namespace

std::pair<String *, String *> SandboxApp::EditedScript(std::string *label) {
	Document &doc = m_editor.Doc();
	if (!m_inspecting && FileActive()) { // onglet Script : fichier ouvert depuis l'explorateur
		OpenFile &f = m_files[size_t(m_activeFile)];
		if (label)
			*label = std::filesystem::path(f.path).filename().string();
		m_noFile.clear();
		return {&f.text, &m_noFile};
	}
	if (Entity *e = OnlySelected()) {
		if (label)
			*label = std::string(e->name);
		return {&e->behavior.script, &e->behavior.scriptFile};
	}
	if (label)
		*label = std::string(ui::Tr("sandbox.scene"));
	return {&doc.Game().script, &doc.Game().scriptFile};
}

std::string SandboxApp::ScriptIdentity() const {
	if (FileActive())
		return "file:" + m_files[size_t(m_activeFile)].path;
	const std::vector<EntityId> &selected = m_editor.SelectedEntities();
	return selected.size() == 1 ? std::format("entity:{}", selected.front()) : std::string("scene");
}

void SandboxApp::CheckScript() {
	std::string label;
	const auto [source, file] = EditedScript(&label);
	script::Interpreter checker;
	const auto r = checker.Check(*source, file->IsEmpty() ? label : std::string(*file));
	m_scriptValid = r.IsOk();
	m_scriptCheck = m_scriptValid ? std::string(ui::Tr("sandbox.script.valid")) : r.Error().Format();
	m_scriptErrorLine = m_scriptValid ? 0 : r.Error().line;
	m_scriptCheckFor = label;
	game::GameMessage entry;
	entry.text = ui::TrF("sandbox.script.checked", label, m_scriptCheck);
	entry.error = !m_scriptValid;
	entry.source = m_editor.SelectedEntities().size() == 1 ? m_editor.SelectedEntities().front() : 0;
	entry.script = true;
	entry.line = m_scriptErrorLine;
	Log(std::move(entry));
}

void SandboxApp::SyncScriptText() {
	ui::Widget code = m_ui->Find("script.code");
	if (!code || ScriptIdentity() != m_codeIdentity)
		return; // l'éditeur montre encore le script précédent : il est refait à la prochaine image
	std::string label;
	const auto [source, file] = EditedScript(&label);
	m_scriptTitle = file->IsEmpty() ? label : label + " · " + std::string(*file);
	if (code->text != m_codeSource) { // tapé dans l'éditeur
		m_codeSource = code->text;
		if (!FileActive())
			m_editor.Change("sandbox.script", true);
		*EditedScript().first = String(m_codeSource);
		m_scriptErrorLine = 0;
	} else if (std::string_view(*source) != m_codeSource) { // changé ailleurs : annulation, exemple, requête
		m_codeSource = m_codeBuffer = std::string(*source);
		code->text = m_codeSource;
	}
	if (m_gotoLine <= 0)
		return;
	const std::string_view text = code->text;
	size_t at = 0;
	for (int line = 1; line < m_gotoLine && at < text.size(); ++line)
		at = std::min(text.find('\n', at), text.size() - 1) + 1;
	code->textEdit.SetCursor(std::min(at, text.size()), false);
	const float size = m_codeFontSize > 0.f ? m_codeFontSize : m_ui->GetTheme().fontSize - 1.f;
	code->textEdit.scrollY = std::max(0.f, float(m_gotoLine - 4) * Canvas().LineHeight(size, sdl3::CanvasFont::Mono));
	(void)m_ui->Focus("script.code");
	m_gotoLine = 0;
}

void SandboxApp::ApplyToScript(const std::function<bool(ui::TextEdit &, std::string &)> &op) {
	ui::Widget node = m_ui->Find("script.code");
	if (!node)
		return;
	std::string text = node->text;
	node->textEdit.multiline = node->textEdit.code = true;
	if (op(node->textEdit, text) && text != node->text) {
		if (!FileActive())
			m_editor.Change("sandbox.script", false);
		node->text = m_codeBuffer = m_codeSource = text;
		*EditedScript().first = String(std::move(text));
	}
	(void)m_ui->Focus("script.code");
}

void SandboxApp::InsertSnippet(size_t index) {
	if (index >= kSnippets.size())
		return;
	if (m_inspecting || !FileActive())
		m_editor.Change("sandbox.script", false);
	String &code = *EditedScript().first;
	if (!code.empty() && code.back() != '\n')
		code += '\n';
	code += kSnippets[index].code;
	m_editor.Doc().Touch();
}

void SandboxApp::CloseOpenFile(size_t index) {
	if (index >= m_files.size())
		return;
	const auto close = [this, path = m_files[index].path] {
		const auto it = std::ranges::find(m_files, path, &OpenFile::path);
		if (it == m_files.end())
			return;
		const int at = int(it - m_files.begin());
		m_files.erase(it);
		if (m_activeFile >= at)
			m_activeFile = m_files.empty() ? -1 : std::max(0, m_activeFile - 1);
	};
	if (!m_files[index].Dirty())
		return close();
	// Fichier modifié : le fermer demande une seconde confirmation, sans rien écrire.
	if (m_closing == m_files[index].path) {
		m_closing.clear();
		return close();
	}
	m_closing = m_files[index].path;
	Say("sandbox.file.modified.close.again", Tone::Warning);
}

// ── Inspecteur ──────────────────────────────────────────────────────────────

ui::WidgetBuilder SandboxApp::ScriptPage() {
	const Inspecting guard(m_inspecting);
	const ui::Theme &th = m_ui->GetTheme();
	std::string label;
	const auto [source, file] = EditedScript(&label);
	const Entity *entity = OnlySelected();
	const auto run = [this](void (SandboxApp::*action)()) {
		return [this, action] {
			const Inspecting inside(m_inspecting);
			(this->*action)();
			++m_uiRevision;
		};
	};
	ui::WidgetBuilder page = ui::Column().Gap(8.f);
	page.Child(Card("card.script", entity ? "sandbox.script" : "sandbox.scene.script", MI::CODE, [&] {
		ui::WidgetBuilder col = ui::Column().Gap(6.f);
		col.Child(Hint(ui::Tr(entity ? "sandbox.script.help" : "sandbox.scene.script.help")));
		col.Child(ui::PropertyRow(ui::Tr("sandbox.file"), TextField("script.file.inspector", entity ? entity->id : 0, [this] {
			const Inspecting inside(m_inspecting);
			return std::string(*EditedScript().second);
		}, [this](const std::string &text) {
			const Inspecting inside(m_inspecting);
			m_editor.Change("sandbox.script.file", true);
			*EditedScript().second = String(text);
		}).Width(kControlWidth).Placeholder(ui::Tr("sandbox.embedded.in.document"))));
		col.Child(ui::Row().Gap(6.f).Children({
			ui::Button(ui::Tr("sandbox.edit")).Id("script.edit").Icon(Ico(MI::EDIT)).Class("small").Class("primary").Grow().OnClick([this] {
				m_later.push_back([this] {
					m_activeFile = -1;
					ShowPanel("script");
				});
			}),
			SmallButton(ui::Tr("sandbox.check"), run(&SandboxApp::CheckScript)).Id("script.verify").Grow(),
			ui::Button(ui::Tr("sandbox.example")).Id("script.example").Class("small").Grow().DropMenu(SnippetItems([this](size_t i) {
				const Inspecting inside(m_inspecting);
				InsertSnippet(i);
			})),
		}));
		if (!m_scriptCheck.empty() && m_scriptCheckFor == label)
			col.Child(ui::Label(m_scriptCheck).WordWrap().Color(m_scriptValid ? th.success : th.danger).FontSize(12.f));
		return col;
	}, source->IsEmpty() ? std::string() : ui::TrF("sandbox.line.count", std::ranges::count(std::string_view(*source), '\n') + 1)));
	return page.Child(ScriptParameters());
}

ui::WidgetBuilder SandboxApp::ScriptParameters() {
	const ui::Theme &th = m_ui->GetTheme();
	std::string label;
	const auto [source, file] = EditedScript(&label);
	const Entity *entity = OnlySelected();
	const EntityId id = entity ? entity->id : 0;
	if (std::string key = std::format("{}|{}", id, std::hash<std::string_view>{}(std::string_view(*source))); key != m_paramsKey) {
		m_paramsKey = std::move(key);
		auto r = game::ScriptExports(*source, !entity, ModuleLoader());
		m_paramsError = r.IsError() ? r.Error() : std::string();
		m_params = r.IsOk() ? std::move(r.Value()) : std::vector<std::pair<std::string, script::Value>>{};
		m_paramComments = game::ExportComments(*source);
	}
	if (m_params.empty() && m_paramsError.empty())
		return ui::Box();
	return Card("card.params", "sandbox.script.parameters", MI::TUNE, [&] {
		ui::WidgetBuilder col = ui::Column().Gap(6.f);
		if (!m_paramsError.empty())
			return col.Child(ui::Label(m_paramsError).WordWrap().Color(th.danger).FontSize(11.5f));
		using Value = std::variant<double, bool, String>;
		const auto values = [this, id]() -> ScriptParams * {
			if (!id)
				return &m_editor.Doc().Game().params;
			Entity *e = m_editor.Doc().Find(id);
			return e ? &e->behavior.params : nullptr;
		};
		for (const auto &[name, def] : m_params) {
			const Value initial = def.IsNumber() ? Value(double(def.AsNumber())) : def.Type() == script::ValueType::Bool ? Value(def.Truthy()) : def.IsString() ? Value(String(def.AsString())) : Value(0.0);
			const auto get = [values, name, initial]() -> Value {
				if (const ScriptParams *all = values())
					if (const auto it = std::ranges::find(*all, String(name), &ScriptParam::name); it != all->end() && it->value.index() == initial.index())
						return it->value;
				return initial;
			};
			const auto set = [this, values, name](Value v, bool merge) {
				m_editor.Change("sandbox.script.parameters", merge);
				ScriptParams *all = values();
				if (!all)
					return;
				if (const auto it = std::ranges::find(*all, String(name), &ScriptParam::name); it != all->end())
					it->value = std::move(v);
				else
					all->push_back({String(name), std::move(v)});
				m_editor.Doc().Touch();
			};
			ui::WidgetBuilder control = ui::Box();
			if (def.IsNumber())
				control = ui::SpinBox(-1e6f, 1e6f, 0.05f).ShowValue(2).Height(26.f).Grow().BindValue([get] { return float(std::get<double>(get())); }, [set](float v) { set(double(v), true); });
			else if (def.Type() == script::ValueType::Bool)
				control = ui::Switch().BindChecked([get] { return std::get<bool>(get()); }, [set](bool v) { set(v, false); });
			else if (def.IsString())
				control = TextField("param." + name, id, [get] { return std::string(std::get<String>(get())); }, [set](const std::string &v) { set(String(v), true); }).Grow().MinWidth(0.f);
			else
				control = ui::Text(def.ToString()).Class("muted").FontSize(12.f).Ellipsis().Grow();
			const ScriptParams *all = values();
			const bool overridden = all && std::ranges::contains(*all, String(name), &ScriptParam::name);
			ui::WidgetBuilder row = ui::PropertyRow(name, ui::Row().Width(kControlWidth).Gap(4.f).AlignItems(ui::Align::Center).Children({
				std::move(control.Id("param." + name)),
				overridden ? MiniButton(MI::UNDO, ui::Tr("sandbox.reset.default"), [this, values, name] {
					m_editor.Change("sandbox.script.parameters", false);
					if (ScriptParams *target = values())
						std::erase_if(*target, [&](const ScriptParam &p) { return p.name == name; });
					m_editor.Doc().Touch();
				}) : ui::Box(),
			}));
			if (const auto comment = m_paramComments.find(name); comment != m_paramComments.end() && !comment->second.empty())
				row.Tooltip(comment->second);
			col.Child(std::move(row));
		}
		return col;
	});
}

// ── Onglet Script ───────────────────────────────────────────────────────────

ui::WidgetBuilder SandboxApp::BuildScriptPanel() {
	Editor &ed = m_editor;
	const ui::Theme &th = m_ui->GetTheme();
	std::string label;
	const auto [source, file] = EditedScript(&label);
	if (m_scriptCheckFor != label) {
		m_scriptCheck.clear();
		m_scriptErrorLine = 0;
		m_scriptCheckFor = label;
	}
	m_codeIdentity = ScriptIdentity();
	m_codeBuffer = m_codeSource = std::string(*source);
	m_scriptTitle = file->IsEmpty() ? label : label + " · " + std::string(*file);
	const std::string ext = FileActive() ? std::filesystem::path(m_files[size_t(m_activeFile)].path).extension().string() : std::string(".script");
	const bool isScript = ext == ".script";

	// ── Barre ──
	const auto button = [](std::string id, MI icon, std::string_view tip, std::function<void()> run) {
		return ui::ToolButton(Ico(icon)).Id("script." + std::move(id)).Width(30.f).Height(30.f).Shrink(0.f).Tooltip(ui::Tr(tip)).OnClick(std::move(run));
	};
	const auto resize = [this](float step) {
		return [this, step] { m_codeFontSize = std::clamp((m_codeFontSize > 0.f ? m_codeFontSize : m_ui->GetTheme().fontSize - 1.f) + step, 9.f, 28.f); };
	};
	ui::WidgetBuilder bar = PanelBar().Children({
		button("check", MI::CHECK_CIRCLE, "sandbox.check.script", [this] {
			CheckScript();
			++m_uiRevision;
		}).Disabled(!isScript),
		BarLine(),
		button("comment", MI::COMMENT, "sandbox.comment.toggle", [this] { ApplyToScript([](ui::TextEdit &e, std::string &t) { return e.ToggleComment(t, "#"); }); }),
		button("outdent", MI::FORMAT_INDENT_DECREASE, "sandbox.outdent", [this] { ApplyToScript([](ui::TextEdit &e, std::string &t) { return e.IndentLines(t, true); }); }),
		button("indent", MI::FORMAT_INDENT_INCREASE, "sandbox.indent", [this] { ApplyToScript([](ui::TextEdit &e, std::string &t) { return e.IndentLines(t, false); }); }),
		button("select_all", MI::SELECT_ALL, "sandbox.select.all.ctrl.a", [this] {
			ApplyToScript([](ui::TextEdit &e, std::string &t) {
				e.SelectAll(t);
				return false;
			});
		}),
		BarLine(),
		button("smaller", MI::TEXT_DECREASE, "sandbox.text.smaller", resize(-1.f)),
		button("bigger", MI::TEXT_INCREASE, "sandbox.text.bigger", resize(1.f)),
		BarLine(),
	});
	if (isScript)
		bar.Child(DropButton("script.snippets", MI::AUTO_AWESOME, "sandbox.insert.example", SnippetItems([this](size_t i) { InsertSnippet(i); })));
	bar.Child(ui::Text("").BindText([this] { return m_scriptTitle; }).Class("muted").FontSize(12.5f).Ellipsis().Grow().MinWidth(0.f).Margin(math::Sides{6.f, 0.f, 6.f, 0.f}));
	if (FileActive())
		bar.Child(SmallButton(ui::Tr("sandbox.save"), [this] { (void)SaveOpenFile(); }).Id("script.save").Icon(Ico(MI::SAVE)).Class("primary").BindActive([this] { return FileActive() && m_files[size_t(m_activeFile)].Dirty(); }));

	// ── Colonne : fichiers ouverts, scripts du document, structure du script ──
	ui::WidgetBuilder side = ui::Column().Gap(1.f).Padding(6.f);
	const auto caption = [](std::string_view key) { return ui::Text(ui::Tr(key)).Class("muted").FontSize(11.f).Bold().Margin(math::Sides{6.f, 6.f, 0.f, 3.f}); };
	const EntityId selected = ed.SelectedEntities().size() == 1 ? ed.SelectedEntities().front() : 0;
	if (!m_files.empty())
		side.Child(caption("sandbox.open.files"));
	for (size_t i = 0; i < m_files.size(); ++i) {
		ui::WidgetBuilder row = ListRow(Ico(MI::DESCRIPTION), std::filesystem::path(m_files[i].path).filename().string());
		if (int(i) == m_activeFile)
			row.Class("selected");
		row.Id(std::format("script.open.{}", i)).Tooltip(m_files[i].path).OnClick([this, i] { m_activeFile = int(i); });
		row.Child(ui::Box().Class("dirty-dot").Width(7.f).Height(7.f).Shrink(0.f).PassThrough().BindShown([this, i] { return i < m_files.size() && m_files[i].Dirty(); }));
		row.Child(MiniButton(MI::CLOSE, ui::Tr("sandbox.close"), [this, i] { m_later.push_back([this, i] { CloseOpenFile(i); }); }));
		side.Child(std::move(row));
	}
	side.Child(caption("sandbox.project.scripts"));
	const auto script = [&](MI icon, std::string_view name, EntityId id, const String &from) {
		ui::WidgetBuilder row = ListRow(Ico(icon), name);
		if (!FileActive() && id == selected)
			row.Class("selected");
		row.Tooltip(from.IsEmpty() ? std::string(ui::Tr("sandbox.embedded.in.document")) : std::string(from)).OnClick([this, id] {
			m_activeFile = -1;
			m_editor.CloseAllGroups();
			m_editor.ClearSelection();
			if (id)
				m_editor.SelectEntity(id);
		});
		side.Child(std::move(row));
	};
	script(MI::DASHBOARD, ui::Tr("sandbox.scene"), 0, ed.Doc().Game().scriptFile);
	for (const Entity &e : ed.Doc().Entities())
		if (!e.behavior.script.IsEmpty() || !e.behavior.scriptFile.IsEmpty() || e.id == selected)
			script(MI::VIEW_IN_AR, e.name, e.id, e.behavior.scriptFile);
	ui::WidgetBuilder outline = ui::Column().Gap(0.f);
	const std::string_view listing = *source;
	int lineNo = 0;
	for (size_t at = 0; isScript && at <= listing.size();) {
		const size_t end = std::min(listing.find('\n', at), listing.size());
		std::string_view line = listing.substr(at, end - at);
		++lineNo;
		at = end + 1;
		line.remove_prefix(std::min(line.find_first_not_of(" \t"), line.size()));
		const bool isClass = line.starts_with("class ");
		if (!isClass && !line.starts_with("fn "))
			continue;
		const std::string_view signature = line.substr(isClass ? 6 : 3, line.find('{') == std::string_view::npos ? std::string_view::npos : line.find('{') - (isClass ? 6 : 3));
		const bool hook = signature.starts_with("On");
		outline.Child(ui::Row().Class("list-row").Height(23.f).Shrink(0.f).Gap(6.f).Padding(math::Sides{isClass ? 8.f : 20.f, 0.f, 8.f, 0.f}).AlignItems(ui::Align::Center).Cursor(sdl3::SystemCursor::POINTER).OnClick([this, lineNo] { m_gotoLine = lineNo; }).Children({
			ui::Text(signature).FontSize(12.f).Color(isClass ? th.text : hook ? th.accent : th.textDim).Ellipsis().Grow().MinWidth(0.f).PassThrough(),
			ui::Text(std::to_string(lineNo)).Class("muted").FontSize(10.5f).Shrink(0.f).PassThrough(),
		}));
	}
	if (isScript && lineNo > 0)
		side.Child(caption("sandbox.structure.lower")).Child(std::move(outline));

	static const std::shared_ptr<const ui::SyntaxRules> kScriptRules = std::make_shared<ui::SyntaxRules>(ScriptSyntax());
	ui::WidgetBuilder code = ui::Column().Grow().MinWidth(0.f).MinHeight(0.f).Child(ui::CodeEditor().Id("script.code").Grow().MinHeight(0.f).Bind(m_codeBuffer).Syntax(isScript ? kScriptRules : ui::JsonSyntax()).ErrorLine(m_scriptErrorLine).Placeholder(ui::Tr("sandbox.script.placeholder")).FontSize(m_codeFontSize > 0.f ? m_codeFontSize : th.fontSize - 1.f));
	if (!m_scriptCheck.empty())
		code.Child(ui::Row().Id("script.result").Class("notice").Class(m_scriptValid ? "success" : "warning").Shrink(0.f).Margin(6.f).Padding(math::Sides{10.f, 6.f, 6.f, 6.f}).Gap(8.f).AlignItems(ui::Align::Center).Children({
			ui::ImageView(Ico(m_scriptValid ? MI::CHECK_CIRCLE : MI::ERROR)).Width(17.f).Height(17.f).Shrink(0.f).Color(m_scriptValid ? th.success : th.danger),
			ui::Label(m_scriptCheck).FontSize(12.f).WordWrap().Grow().MinWidth(0.f),
			MiniButton(MI::CLOSE, ui::Tr("sandbox.close"), [this] {
				m_scriptCheck.clear();
				m_scriptErrorLine = 0;
			}),
		}));
	return ui::Column().Grow().MinHeight(0.f).Children({
		std::move(bar),
		ui::Row().Grow().MinHeight(0.f).AlignItems(ui::Align::Stretch).Children({
			ui::Scroll().Id("script.side").Class("activities").Width(218.f).Shrink(0.f).Child(std::move(side)),
			std::move(code),
		}),
	});
}

} // namespace sandbox
