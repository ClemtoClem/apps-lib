// Voxelia Studio — console de la partie, terminal, problèmes.
#include <algorithm>
#include <cctype>
#include <span>

#include <core/string.hpp>
#include <ui/i18n.hpp>

#include "voxelia/commands/completion.hpp"
#include "voxelia/plugins/plugin_toolchain.hpp"
#include "voxelia/studio/parameters.hpp"
#include "voxelia/studio/workbench.hpp"
#include "voxelia/ui/style.hpp"

namespace voxelia::studio {

namespace {

using Rect = sdl3::FRect;
using sdl3::Rgba;

enum class LineKind : uint8_t { Info, Command, Warning, Error, Reload };

/// « chemin.cpp:ligne[:colonne] » (ou .hpp, .toml, .json) dans un message.
struct FileLink {
	std::string path;
	int line = 1, column = 1;
	size_t begin = 0, end = 0;
};

std::optional<FileLink> FindFileLink(std::string_view l) {
	const auto number = [&](size_t &p) {
		const size_t start = p;
		while (p < l.size() && std::isdigit(static_cast<unsigned char>(l[p])))
			++p;
		return p == start ? 0 : std::atoi(std::string(l.substr(start, p - start)).c_str());
	};
	for (const std::string_view ext : {".cpp:", ".hpp:", ".toml:", ".json:"}) {
		const size_t at = l.find(ext);
		if (at == std::string_view::npos)
			continue;
		const size_t before = l.find_last_of(" [('\"", at);
		FileLink link;
		link.begin = before == std::string_view::npos ? 0 : before + 1;
		size_t p = at + ext.size();
		link.path = std::string(l.substr(link.begin, p - 1 - link.begin));
		if ((link.line = number(p)) == 0)
			continue;
		if (p + 1 < l.size() && l[p] == ':' && std::isdigit(static_cast<unsigned char>(l[p + 1])))
			link.column = number(++p);
		link.end = p;
		return link;
	}
	return std::nullopt;
}

/// Liste de messages : couleurs par genre, liens vers les fichiers, défilement dans les deux sens.
class LogView {
public:
	bool follow = true; // reste en bas quand une ligne arrive

	void Draw(ui::Context &u, Workbench &bench, std::span<const std::string> lines, const std::function<std::optional<LineKind>(size_t)> &kindOf, std::string_view empty) {
		sdl3::Canvas &c = u.Canvas();
		const ui::Theme &th = u.Style();
		const Rect area = u.Remaining();
		c.FillRect(area, style::kCanvas);
		u.PushId("log");
		struct Shown {
			std::string_view text;
			LineKind kind;
		};
		std::vector<Shown> shown;
		for (size_t i = 0; i < lines.size(); ++i)
			if (const auto kind = kindOf(i))
				for (size_t at = 0; at <= lines[i].size();) {
					const size_t end = std::min(lines[i].find('\n', at), lines[i].size());
					shown.push_back({std::string_view(lines[i]).substr(at, end - at), *kind});
					at = end + 1;
				}
		if (shown.empty()) {
			c.Text(area.x + 12, area.y + 10, c.Ellipsize(empty, area.w - 24, 13), th.textDim, 13);
			u.PopId();
			return;
		}
		constexpr float kLine = parameters::layout::kConsoleLine;
		const ui::ScrollbarOptions bars{};
		const Rect view{area.x, area.y, std::max(0.f, area.w - bars.thickness), std::max(0.f, area.h - bars.thickness)};
		const float height = float(shown.size()) * kLine + 6.f, maxY = std::max(0.f, height - view.h), maxX = std::max(0.f, m_width + 20.f - view.w);
		if (follow)
			m_y = maxY;
		u.ScrollInput(view, m_x, m_y, maxX, maxY, kLine * 3.f);
		u.ScrollbarV("##log-v", {view.Right(), view.y, bars.thickness, view.h}, m_y, height, view.h, bars);
		u.ScrollbarH("##log-h", {view.x, view.Bottom(), view.w, bars.thickness}, m_x, m_width + 20.f, view.w, bars);
		follow = m_y >= maxY - 1.f;
		c.PushClip(view);
		for (size_t n = size_t(std::max(0.f, m_y / kLine)); n < shown.size(); ++n) {
			const float y = view.y + 3.f + float(n) * kLine - m_y;
			if (y > view.Bottom())
				break;
			const auto &[line, kind] = shown[n];
			const sdl3::Color color = kind == LineKind::Error ? th.danger : kind == LineKind::Warning ? th.warning : kind == LineKind::Command ? th.accentHover : kind == LineKind::Reload ? th.info : th.text;
			if (kind == LineKind::Error || kind == LineKind::Warning)
				c.FillRect({view.x, y, 2.f, kLine}, color);
			const float x = view.x + 12.f - m_x;
			m_width = std::max(m_width, c.Text(x, y, line, color, 13, sdl3::CanvasFont::Mono));
			const auto link = FindFileLink(line);
			if (!link)
				continue;
			const float lx = x + c.MeasureText(line.substr(0, link->begin), 13, sdl3::CanvasFont::Mono), lw = c.MeasureText(line.substr(link->begin, link->end - link->begin), 13, sdl3::CanvasFont::Mono);
			const auto it = u.Interact(u.MakeId(std::format("##link{}", n)), {lx, y, lw, kLine});
			c.FillRect({lx, y + kLine - 3.f, lw, 1.f}, it.hovered ? th.text : sdl3::WithAlpha(color, 140));
			if (it.hovered)
				u.Tooltip(ui::Tr("studio.console.open_link"));
			if (it.leftClicked)
				if (const auto file = bench.ResolveFile(link->path))
					m_open = {*file, link->line, link->column};
		}
		c.PopClip();
		u.PopId();
	}
	/// Lien cliqué, à ouvrir hors de l'affichage.
	void OpenLink(Workbench &bench) {
		if (const auto open = std::exchange(m_open, std::nullopt))
			bench.openFile(std::get<0>(*open), std::get<1>(*open), std::get<2>(*open));
	}

private:
	float m_x = 0, m_y = 0, m_width = 0;
	std::optional<std::tuple<fs::path, int, int>> m_open;
};

/// Saisie avec historique (flèches haut et bas), commune à la console et au terminal.
class CommandLine {
public:
	std::string text;
	void Remember() {
		if (m_history.empty() || m_history.back() != text)
			m_history.push_back(text);
		m_at = m_history.size();
	}
	bool Recall(const ui::KeyEvent &e) {
		if (e.kind == ui::KeyEvent::Kind::Up || (e.keycode != SDLK_UP && e.keycode != SDLK_DOWN) || m_history.empty())
			return false;
		m_at = std::min(m_at, m_history.size());
		if (e.keycode == SDLK_UP)
			m_at -= size_t(m_at > 0);
		else
			m_at += size_t(m_at < m_history.size());
		text = m_at == m_history.size() ? std::string() : m_history[m_at];
		return true;
	}

private:
	std::vector<std::string> m_history;
	size_t m_at = 0;
};

// ── Console de la partie ──

class ConsolePanel final : public FormPanel {
public:
	explicit ConsolePanel(Workbench &b) : FormPanel(b, {"console", "studio.console", MI::CHAT}) {}
	void Update(float) override { m_log.OpenLink(bench); }
	void GameReleased() override { m_key = 1; }

protected:
	void Describe(ui::Form &f) override {
		Game *game = bench.Playing();
		Read(game);
		static constexpr std::string_view kFilters[] = {"studio.console.filter.all", "studio.console.filter.errors", "studio.console.filter.warnings", "studio.console.filter.commands", "studio.console.filter.reloads"};
		f.BeginBar();
		for (int i = 0; i < 5; ++i)
			if (f.Button(std::format("{} {}##filter{}", ui::Tr(kFilters[i]), m_counts[i], i), true, m_filter == i)) {
				m_filter = i;
				m_log.follow = true;
			}
		f.Fill();
		if (f.ToolButton(Ico(MI::DELETE_SWEEP), ui::Tr("studio.console.clear"), game != nullptr))
			game->ClearConsole();
		f.EndBar();
		f.Canvas("log", 0, [this](ui::Context &u) {
			static constexpr LineKind kKinds[] = {LineKind::Info, LineKind::Error, LineKind::Warning, LineKind::Command, LineKind::Reload};
			m_log.Draw(u, bench, m_lines, [this](size_t i) { return m_filter == 0 || m_kinds[i] == kKinds[size_t(m_filter)] ? std::optional(m_kinds[i]) : std::nullopt; }, ui::Tr("studio.console.no_game_log"));
		});
		f.BeginBody();
		if (!m_hint.empty())
			f.Label(m_hint, f.Host().GetTheme().textDim, 12);
		f.Widget("input", ui::Signature{}.Add(game != nullptr).value, [this, playing = game != nullptr] {
			return ui::LineEdit().Bind(m_input.text).Height(28.f).Placeholder(ui::Tr(playing ? "studio.console.placeholder" : "studio.console.no_game"))
				.OnSubmit([this] { Run(); }).OnKeyEvent([this](const ui::KeyEvent &e) {
					if (!m_input.Recall(e) && e.kind == ui::KeyEvent::Kind::Down && e.keycode == SDLK_TAB)
						Complete();
				});
		});
		f.EndBody();
	}

private:
	/// Mots qui classent un message sans clé (plugins), dans la langue courante, séparés par « | ».
	static bool Has(std::string_view low, std::string_view words) {
		for (size_t at = 0; at < words.size();) {
			const size_t end = std::min(words.find('|', at), words.size());
			if (end > at && low.find(words.substr(at, end - at)) != std::string_view::npos)
				return true;
			at = end + 1;
		}
		return false;
	}
	static LineKind Classify(std::string_view raw, const std::string &shown) {
		if (raw.starts_with('>'))
			return LineKind::Command;
		if (MessageKey(raw).starts_with("app.reload."))
			return LineKind::Reload;
		const std::string low = String(shown).ToLower().CStr();
		if (IsErrorMessage(raw) || Has(low, "error|.cpp:") || Has(low, ui::Tr("studio.console.words.error"))) // i18n: mots cherchés, jamais affichés
			return LineKind::Error;
		return Has(low, "warning") || Has(low, ui::Tr("studio.console.words.warning")) ? LineKind::Warning : LineKind::Info;
	}
	/// Messages dans la langue courante, relus quand il en arrive ou qu'elle change.
	void Read(Game *game) {
		const uint64_t key = game ? ui::Signature{}.Add(reinterpret_cast<uintptr_t>(game)).Add(game->ConsoleRevision()).Add(i18n::I18n().Version()).value : 0;
		if (key == m_key)
			return;
		m_key = key;
		m_lines.clear();
		m_kinds.clear();
		std::ranges::fill(m_counts, size_t(0));
		if (!game)
			return;
		for (const std::string &raw : game->ConsoleLines()) {
			m_lines.push_back(i18n::Localize(raw));
			m_kinds.push_back(Classify(raw, m_lines.back()));
			const LineKind k = m_kinds.back();
			if (k != LineKind::Info)
				++m_counts[k == LineKind::Error ? 1 : k == LineKind::Warning ? 2 : k == LineKind::Command ? 3 : 4];
		}
		m_counts[0] = m_lines.size();
	}
	void Run() {
		Game *game = bench.Playing();
		if (!game || m_input.text.empty())
			return;
		m_input.Remember();
		m_hint.clear();
		game->ExecuteConsole(std::exchange(m_input.text, {}));
		m_log.follow = true;
	}
	void Complete() {
		Game *game = bench.Playing();
		if (!game)
			return;
		const ConsoleCompletion done = CompleteConsole(game, m_input.text);
		m_hint.clear();
		if (done.candidates.empty())
			return;
		m_input.text = m_input.text.substr(0, done.start) + done.common;
		if (done.candidates.size() > 1)
			for (size_t i = 0; i < done.candidates.size() && i < 12; ++i)
				m_hint += done.candidates[i] + "  ";
	}

	LogView m_log;
	CommandLine m_input;
	std::string m_hint; // propositions de complétion
	int m_filter = 0;
	std::vector<std::string> m_lines;
	std::vector<LineKind> m_kinds;
	size_t m_counts[5]{};
	uint64_t m_key = 1;
};

// ── Terminal : compilation, essais, commandes du shell ──

class TerminalPanel final : public FormPanel {
public:
	explicit TerminalPanel(Workbench &b) : FormPanel(b, {"terminal", "studio.terminal", MI::TERMINAL}) {}
	void Update(float) override {
		m_log.OpenLink(bench);
		if (std::exchange(m_running, bench.app.builder.Running()) != m_running && m_running)
			m_log.follow = true;
	}

protected:
	void Describe(ui::Form &f) override {
		CommandRunner &runner = bench.app.builder;
		const bool running = runner.Running();
		f.BeginBar();
		if (f.Button(ui::Tr("studio.build.compile"), !running, true, ui::Tr("studio.toolbar.build")))
			bench.build(false);
		if (f.Button(ui::Tr("studio.build.test"), !running, false, ui::Tr("studio.build.test.tooltip")))
			bench.build(true);
		if (f.Button(ui::Tr("studio.build.stop"), running))
			runner.Cancel();
		f.Fill();
		if (f.ToolButton(Ico(MI::DELETE_SWEEP), ui::Tr("studio.console.clear"), !running))
			runner.Clear();
		f.EndBar();
		f.Canvas("log", 0, [this](ui::Context &u) {
			const std::vector<std::string> &lines = bench.app.builder.Lines();
			m_log.Draw(u, bench, lines, [&lines](size_t i) -> std::optional<LineKind> {
				const std::string_view l = lines[i];
				if (l.starts_with("$ "))
					return LineKind::Command;
				if (l.contains("error:") || l.contains("undefined reference") || l.starts_with("[!]"))
					return LineKind::Error;
				return l.contains("warning:") ? LineKind::Warning : LineKind::Info;
			}, ui::Tr("studio.terminal.empty"));
		});
		f.BeginBody();
		f.Widget("input", 1, [this] {
			return ui::LineEdit().Bind(m_input.text).Height(28.f).Placeholder(ui::Tr("studio.terminal.placeholder")).OnSubmit([this] { Run(); })
				.OnKeyEvent([this](const ui::KeyEvent &e) { (void)m_input.Recall(e); });
		});
		f.EndBody();
	}

private:
	/// Commande lancée par le shell, à la racine du projet des plugins.
	void Run() {
		if (m_input.text.find_first_not_of(' ') == std::string::npos || bench.app.builder.Running())
			return;
		m_input.Remember();
		const std::string line = std::exchange(m_input.text, {});
		m_log.follow = true;
		if (line == "clear") {
			bench.app.builder.Clear();
			return;
		}
		const fs::path root = FindProjectRoot(bench.app.opt.plugins);
		sdl3::ProcessOptions o;
		o.args = {"/bin/sh", "-c", "cd \"$0\" && eval \"$1\"", (root.empty() ? bench.app.opt.plugins : root).string(), line};
		(void)bench.app.builder.Start({{line, std::move(o)}});
	}

	LogView m_log;
	CommandLine m_input;
	bool m_running = false;
};

// ── Problèmes : compilation, données, contenu chargé ──

class ProblemsPanel final : public FormPanel {
public:
	explicit ProblemsPanel(Workbench &b) : FormPanel(b, {"problems", "studio.problems", MI::FACT_CHECK}) {}

	void Update(float) override {
		App &app = bench.app;
		const std::string choice = std::format("{}/{}", app.settings.disabledPlugins.size(), app.settings.game);
		if (app.content.revision == m_checked && app.content.plugins.Plugins().size() == m_plugins && choice == m_choice)
			return;
		m_choice = choice;
		m_checked = app.content.revision;
		m_plugins = app.content.plugins.Plugins().size();
		std::vector<Problem> found;
		for (std::string &message : app.content.Check([&app](std::string_view id) { return app.audio.ResolveSound(id).has_value(); }))
			found.push_back({"content", std::move(message), true, {}, 0, 1, {}, {}});
		for (Content::PluginProblem &p : Content::CheckPlugins(app.PluginPlan()))
			if (const voxel::PluginInfo *owner = app.content.plugins.Find(p.plugin))
				found.push_back({"content", std::move(p.message), false, owner->directory / "plugin.json", 0, 1, {}, {}});
		bench.SetProblems("content", std::move(found));
	}

protected:
	void Describe(ui::Form &f) override {
		const ui::Theme &th = f.Host().GetTheme();
		const auto &all = bench.Problems();
		size_t errors = 0;
		for (const Problem &p : all)
			errors += p.warning ? 0 : 1;
		f.BeginBar();
		const std::string labels[] = {i18n::Fmt("studio.problems.all", all.size()), i18n::Fmt("studio.problems.errors", errors), i18n::Fmt("studio.problems.warnings", all.size() - errors)};
		for (int i = 0; i < 3; ++i)
			if (f.Button(std::format("{}##level{}", labels[i], i), true, m_level == i))
				m_level = i;
		f.TextInput("##filter", m_filter, nullptr, ui::Tr("studio.problems.filter"), ui::icons::Codepoint(ui::icons::MaterialIcons::SEARCH));
		f.Fill();
		if (f.ToolButton(Ico(MI::REFRESH), ui::Tr("studio.analysis.refresh")))
			m_checked = ~0ull;
		f.EndBar();
		f.BeginScroll("list");
		size_t shown = 0;
		const std::string needle = String(m_filter).ToLower().CStr();
		const Problem *open = nullptr;
		for (size_t i = 0; i < all.size() && shown < 400; ++i) {
			const Problem &p = all[i];
			if ((m_level == 1 && p.warning) || (m_level == 2 && !p.warning))
				continue;
			std::string text = i18n::Localize(p.message);
			if (!p.definition.empty())
				text = std::format("{} · {}: {}", p.definition.substr(p.definition.find(' ') + 1), p.path, text);
			else if (!p.file.empty())
				text = std::format("{}{} — {}", p.file.filename().string(), p.line ? std::format(":{}", p.line) : std::string(), text);
			if (!needle.empty() && String(text).ToLower().find(needle) == std::string::npos)
				continue;
			++shown;
			if (f.Item(std::format("{}##problem{}", text, i), {.icon = Ico(p.warning ? MI::WARNING : MI::ERROR), .iconColor = p.warning ? th.warning : th.danger, .tooltip = text}).clicked)
				open = &p;
		}
		if (shown == 0)
			f.Label(ui::Tr("studio.analysis.ok"), th.success);
		f.EndScroll();
		if (open) {
			const Problem target = *open;
			if (!target.definition.empty())
				bench.openDefinition(target.definition, target.path);
			else if (!target.file.empty())
				bench.openFile(target.file, target.line, target.column);
		}
	}

private:
	uint64_t m_checked = ~0ull;
	size_t m_plugins = 0;
	std::string m_choice;
	int m_level = 0;
	std::string m_filter;
};

} // namespace

void AddOutputPanels(Workbench &bench, PanelList &out) {
	out.push_back(std::make_unique<ProblemsPanel>(bench));
	out.push_back(std::make_unique<ConsolePanel>(bench));
	out.push_back(std::make_unique<TerminalPanel>(bench));
}

} // namespace voxelia::studio
