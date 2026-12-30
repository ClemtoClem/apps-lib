// Console : messages des scripts pendant la visite, résultats de « Vérifier », avertissements ; une
// erreur de script cliquée ouvre son script à la ligne fautive.
#include <format>

#include "ui_kit.hpp"

namespace sandbox {

namespace {
constexpr size_t kMaxLog = 1000;
}

void SandboxApp::Log(game::GameMessage message) {
	if (message.error && m_game)
		++m_gameErrors;
	message.text = Shown(message.text); // clés et messages du noyau : écrits dans la langue du moment
	m_log.push_back(std::move(message));
	while (m_log.size() > kMaxLog)
		m_log.pop_front();
}

void SandboxApp::CheckModel() {
	const modeling::Model::Diagnosis d = m_editor.Doc().Root().Diagnose();
	const auto log = [this](std::string text, bool error = false) {
		game::GameMessage m;
		m.text = std::move(text);
		m.error = error;
		Log(std::move(m));
	};
	const bool over = d.triangles > size_t(std::max(0, m_display.triangleBudget));
	log(ui::TrF("sandbox.check.counts", d.faces, d.edges, d.triangles, modeling::FormatBytes(d.memory).c_str()));
	if (over)
		log(ui::TrF("sandbox.check.budget", d.triangles, m_display.triangleBudget), true);
	if (!d.Clean())
		log(ui::TrF("sandbox.topology.non.manifold.edge.s.border.edge.s", d.nonManifoldEdges, d.openEdges), true);
	const bool fine = d.Clean() && !over;
	if (fine)
		log(std::string(ui::Tr("sandbox.check.clean")));
	Say(fine ? "sandbox.check.clean" : "sandbox.check.problems", fine ? Tone::Success : Tone::Warning);
}

void SandboxApp::OpenScriptAt(EntityId source, int line, const std::string &message) {
	Editor &ed = m_editor;
	ed.CloseAllGroups();
	ed.ClearSelection();
	if (source != 0) {
		if (!ed.Doc().Find(source))
			return Say("sandbox.group.gone", Tone::Warning);
		ed.SelectEntity(source);
	}
	m_activeFile = -1; // le script du groupe, pas un fichier ouvert
	std::string label;
	(void)EditedScript(&label);
	m_scriptCheckFor = label;
	m_scriptCheck = message;
	m_scriptValid = false;
	m_scriptErrorLine = line;
	m_gotoLine = std::max(line, 1);
	ShowPanel("script");
}

ui::WidgetBuilder SandboxApp::BuildConsolePanel() {
	const ui::Theme &th = m_ui->GetTheme();
	const auto errors = std::ranges::count(m_log, true, &game::GameMessage::error);
	ui::WidgetBuilder list = ui::Column().Gap(0.f).Padding(6.f);
	bool any = false;
	for (size_t i = 0; i < m_log.size(); ++i) {
		const game::GameMessage &m = m_log[i];
		if (m_logErrorsOnly && !m.error)
			continue;
		any = true;
		const bool link = m.script && m.line > 0;
		ui::WidgetBuilder row = ui::Row().Class("list-row").MinHeight(24.f).Shrink(0.f).Gap(8.f).Padding(math::Sides{8.f, 2.f, 8.f, 2.f}).AlignItems(ui::Align::Center).Children({
			ui::ImageView(Ico(m.error ? MI::ERROR : m.script ? MI::CODE : MI::INFO)).Width(14.f).Height(14.f).Shrink(0.f).Color(m.error ? th.danger : th.textDim).PassThrough(),
			ui::Text(m.time > 0.0 ? std::format("{:.2f} s", m.time) : std::string()).Class("muted").FontSize(11.f).Width(52.f).Shrink(0.f).PassThrough(),
			ui::Label(m.text).FontSize(12.5f).WordWrap().Grow().MinWidth(0.f).Color(m.error ? th.danger : m.script ? th.text : th.textDim).PassThrough(),
		});
		if (link)
			row.Child(ui::Text(ui::TrF("sandbox.line.number", m.line)).Class("chip").FontSize(11.f).Padding(math::Sides{7.f, 2.f, 7.f, 2.f}).Shrink(0.f).PassThrough()).Cursor(sdl3::SystemCursor::POINTER).Tooltip(ui::Tr("sandbox.open.script")).OnClick([this, source = m.source, line = m.line, text = m.text] {
				m_later.push_back([this, source, line, text] { OpenScriptAt(source, line, text); });
			});
		list.Child(std::move(row));
	}
	if (!any)
		list.Child(ui::EmptyState(Ico(MI::TERMINAL), ui::Tr("sandbox.console"), ui::Tr("sandbox.console.empty")));
	ui::WidgetBuilder bar = PanelBar().Children({
		ui::Text(ui::TrF("sandbox.console.summary", m_log.size(), errors)).Class("muted").FontSize(12.f).Ellipsis().Grow().MinWidth(0.f),
		ui::Checkbox(ui::Tr("sandbox.errors.only")).Id("console.errors").Bind(m_logErrorsOnly),
		SmallButton(ui::Tr("sandbox.clear"), [this] { m_log.clear(); }).Id("console.clear").Disabled(m_log.empty()),
	});
	return Sheet(std::move(bar), std::move(list), "console.scroll");
}

} // namespace sandbox
