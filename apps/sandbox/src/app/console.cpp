// Console du sandbox (comme la Sortie de Godot ou l'Output Log d'Unreal) : messages des scripts
// pendant la visite, résultats de « Vérifier » ; une erreur de script cliquée ouvre son script
// à la ligne fautive. Panneau construit via le factory builder (retenu), mis à jour par Patch.
#include <format>

#include "sandbox/app/sandbox_app.hpp"

namespace sandbox {

namespace {
constexpr size_t kMaxLog = 1000;
}

void SandboxApp::Log(game::GameMessage message) {
	if (message.error && m_game)
		++m_gameErrors;
	m_log.push_back(std::move(message));
	while (m_log.size() > kMaxLog)
		m_log.pop_front();
}

void SandboxApp::CheckModel() {
	const modeling::Model::Diagnosis d = m_editor.Doc().Root().Diagnose();
	game::GameMessage msg;
	msg.text = std::format("Vérifier : {} face(s) · {} arête(s) · {} triangle(s) · {} mémoire", d.faces, d.edges, d.triangles,
						   modeling::FormatBytes(d.memory).c_str());
	Log(msg);
	msg = {};
	if (d.triangles > size_t(std::max(0, m_display.triangleBudget))) {
		msg.text = std::format("Budget de triangles dépassé : {} / {}", d.triangles, m_display.triangleBudget);
		msg.error = true;
		Log(msg);
	}
	if (!d.Clean()) {
		msg = {};
		msg.text = std::format("Topologie : {} arête(s) non variété · {} arête(s) de bordure", d.nonManifoldEdges, d.openEdges);
		msg.error = true;
		Log(msg);
	}
	if (d.Clean() && d.triangles <= size_t(std::max(0, m_display.triangleBudget)))
		Log(game::GameMessage{"Modèle sain", 0.0, false, 0, false, 0});
	Ui().Notify(d.Clean() ? "Modèle sain" : "Modèle à corriger (voir la console)", d.Clean() ? Theme().success : Theme().warning, 4.f);
}

void SandboxApp::OpenScriptAt(EntityId source, int line, const std::string &message) {
	Editor &ed = m_editor;
	ed.CloseAllGroups();
	ed.ClearSelection();
	if (source != 0) {
		if (!ed.Doc().Find(source)) {
			Ui().Notify("Ce groupe n'existe plus", Theme().warning, 3.f);
			return;
		}
		ed.SelectEntity(source);
	}
	std::string label;
	(void)EditedScript(&label);
	m_scriptCheckFor = label;
	m_scriptCheck = message;
	m_scriptErrorLine = line;
	m_gotoLine = std::max(line, 1);
	ShowPanel("script");
}

ui::WidgetBuilder SandboxApp::BuildConsolePanelWidget() {
	const ui::Theme &th = Theme();
	size_t errors = 0;
	for (const game::GameMessage &m : m_log)
		errors += m.error ? 1u : 0u;
	ui::WidgetBuilder col = ui::Column().Gap(3);
	col.Child(ui::Section(ui::Tr("sandbox.console"), ui::icons::Codepoint(ui::icons::MaterialIcons::TERMINAL)));
	col.Child(ui::Row().Gap(8).AlignItems(ui::Align::Center).Children({
		ui::Label(ui::TrF("sandbox.console.summary", m_log.size(), m_log.size() > 1 ? "s" : "", errors, errors > 1 ? "s" : "")).Color(th.textDim).FontSize(12.f).Grow().Ellipsis(),
		ui::Checkbox(ui::Tr("sandbox.errors.only")).Bind(m_logErrorsOnly),
		ui::Button(ui::Tr("sandbox.clear")).Disabled(m_log.empty()).Height(26.f).OnClick([this] { m_log.clear(); }),
	}));
	bool any = false;
	ui::WidgetBuilder list = ui::Column().Gap(1);
	for (size_t i = 0; i < m_log.size(); ++i) {
		const game::GameMessage &m = m_log[i];
		if (m_logErrorsOnly && !m.error)
			continue;
		any = true;
		const sdl3::Color ink = m.error ? th.danger : m.script ? th.text : th.textDim;
		const std::string line = m.time > 0.0 ? std::format("{:6.2f} s  {}", m.time, m.text) : std::string(m.text.c_str());
		if (m.script && m.line > 0) {
			list.Child(ui::Selectable(line + std::format("   · ligne {} ›", m.line)).Color(ink).OnClick([this, i] {
				if (i < m_log.size())
					OpenScriptAt(m_log[i].source, m_log[i].line, m_log[i].text);
			}));
		} else {
			list.Child(ui::Text(line).Color(ink).Ellipsis().FontSize(12.5f));
		}
	}
	if (!any)
		col.Child(ui::Label(ui::Tr("sandbox.console.empty")).WordWrap().Color(th.textDim).FontSize(12.f));
	else
		col.Child(std::move(list));
	return col;
}

} // namespace sandbox
