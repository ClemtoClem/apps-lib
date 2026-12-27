// Terminal de commandes du jeu (voir terminal.hpp).
#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>

#include <sdl3/sdl3.hpp>

#include <core/string.hpp>
#include <i18n/i18n.hpp>
#include <ui/i18n.hpp>
#include <ui/ui.hpp>

#include "voxelia/app/terminal.hpp"
#include "voxelia/commands/commands.hpp"
#include "voxelia/game/game.hpp"
#include "voxelia/scripting/completion.hpp"

namespace voxelia {

namespace {

using Rect = sdl3::FRect;
using ui::TextEdit;

constexpr float kFont = 14.f;
constexpr auto kMono = sdl3::CanvasFont::Mono;
constexpr int kTab = 4;

// Couleurs d'un terminal classique.
constexpr sdl3::Color kBack{13, 15, 20, 238}, kBar{30, 33, 42, 250}, kText{216, 220, 228, 255}, kDim{134, 142, 156, 255};
constexpr sdl3::Color kUser{126, 211, 92, 255}, kPath{98, 160, 255, 255}, kError{255, 120, 120, 255}, kWarn{240, 190, 96, 255};
constexpr sdl3::Color kUsage{110, 214, 214, 255}, kSelection{70, 110, 190, 150};

/// Colonnes occupées par `s` (un caractère : une colonne, une tabulation : `kTab`).
int Columns(std::string_view s) {
	int n = 0;
	for (size_t p = 0; p < s.size(); p = TextEdit::NextChar(s, p))
		n += s[p] == '\t' ? kTab : 1;
	return n;
}

/// Texte dessiné : les tabulations deviennent des espaces.
std::string Shown(std::string_view s) {
	std::string out;
	for (const char ch : s)
		if (ch == '\t')
			out.append(size_t(kTab), ' ');
		else
			out += ch;
	return out;
}

/// Octet de `row` le plus proche de la colonne `column`.
size_t ByteAtColumn(std::string_view row, float column) {
	float at = 0;
	for (size_t p = 0; p < row.size();) {
		const float w = row[p] == '\t' ? float(kTab) : 1.f;
		if (column < at + w * 0.5f)
			return p;
		at += w;
		p = TextEdit::NextChar(row, p);
	}
	return row.size();
}

bool WordChar(char c) { return c == '_' || c == ':' || c == '.' || c == '/' || c == '-' || (c & 0x80) || std::isalnum(static_cast<unsigned char>(c)); }

std::string Slug(std::string_view s) {
	std::string out;
	for (const char c : s)
		out += c == ' ' ? '-' : c;
	return std::string(String(out).ToLower());
}

} // namespace

std::vector<TerminalRow> WrapTerminalLine(std::string_view line, int columns, int hang) {
	columns = std::max(columns, 8);
	int indent = hang;
	if (indent < 0) {
		size_t lead = 0;
		while (lead < line.size() && (line[lead] == ' ' || line[lead] == '\t'))
			++lead;
		indent = lead == 0 ? 2 : Columns(line.substr(0, lead));
		// Deux colonnes (« nom   description ») : la suite s'aligne sous la seconde.
		if (const size_t gap = line.find("   ", lead); gap != std::string_view::npos) {
			const size_t second = line.find_first_not_of(' ', gap);
			if (second != std::string_view::npos && Columns(line.substr(0, second)) <= columns / 2)
				indent = Columns(line.substr(0, second));
		}
	}
	if (indent > columns * 3 / 5)
		indent = 0;
	std::vector<TerminalRow> rows;
	size_t start = 0;
	int used = 0, room = columns;
	size_t space = std::string_view::npos; // dernier espace où couper
	for (size_t p = 0; p < line.size();) {
		const int w = line[p] == '\t' ? kTab : 1;
		if (used + w > room) {
			size_t end = p, next = p;
			if (line[p] == ' ') { // la rangée finit juste sur un espace
				while (next < line.size() && line[next] == ' ')
					++next;
			} else if (space != std::string_view::npos && space > start) {
				end = space;
				next = space + 1;
			}
			rows.push_back({start, end - start, rows.empty() ? 0 : indent});
			start = next;
			p = next;
			used = 0;
			room = columns - indent;
			space = std::string_view::npos;
			continue;
		}
		if (line[p] == ' ' && line.substr(start, p - start).find_first_not_of(' ') != std::string_view::npos)
			space = p;
		used += w;
		p = TextEdit::NextChar(line, p);
	}
	if (start < line.size() || rows.empty())
		rows.push_back({start, line.size() - start, rows.empty() ? 0 : indent});
	return rows;
}

bool NeedsMoreInput(std::string_view source) {
	if (source.starts_with('/'))
		return false;
	int depth = 0;
	for (size_t i = 0; i < source.size(); ++i) {
		const char c = source[i];
		if (c == '#') { // commentaire
			while (i < source.size() && source[i] != '\n')
				++i;
		} else if (c == '"') {
			for (++i; i < source.size() && source[i] != '"'; ++i)
				if (source[i] == '\\')
					++i;
			if (i >= source.size())
				return true; // texte non fermé
		} else if (c == '(' || c == '[' || c == '{') {
			++depth;
		} else if (c == ')' || c == ']' || c == '}') {
			--depth;
		}
	}
	return depth > 0;
}

std::string_view MessageKey(std::string_view text) noexcept {
	const size_t at = text.find('\x1E');
	if (at == std::string_view::npos)
		return {};
	const size_t end = std::min(text.find_first_of("\x1D\x1E\x1F", at + 1), text.size());
	return text.substr(at + 1, end - at - 1);
}

bool IsErrorMessage(std::string_view text) noexcept {
	const std::string_view key = MessageKey(text);
	return std::ranges::any_of(std::initializer_list<std::string_view>{"error", "unknown", "not_found", "failed", "missing", "invalid"},
							   [key](std::string_view word) { return key.find(word) != std::string_view::npos; });
}

// ── Historique ──────────────────────────────────────────────────────────────
void Terminal::SetHistoryFile(std::filesystem::path file) {
	if (file == m_historyFile)
		return;
	m_historyFile = std::move(file);
	m_history.clear();
	std::ifstream in(m_historyFile);
	for (std::string line; std::getline(in, line);) { // « \n » : saut de ligne dans une commande
		std::string entry;
		for (size_t i = 0; i < line.size(); ++i)
			if (line[i] == '\\' && i + 1 < line.size())
				entry += line[++i] == 'n' ? '\n' : line[i];
			else
				entry += line[i];
		if (!entry.empty())
			m_history.push_back(std::move(entry));
	}
}

void Terminal::SaveHistory() const {
	if (m_historyFile.empty())
		return;
	std::error_code ec;
	std::filesystem::create_directories(m_historyFile.parent_path(), ec);
	std::ofstream out(m_historyFile, std::ios::trunc);
	for (const std::string &entry : m_history) {
		for (const char c : entry)
			out << (c == '\n' ? std::string("\\n") : c == '\\' ? std::string("\\\\") : std::string(1, c));
		out << '\n';
	}
}

void Terminal::Open(std::string_view text) {
	input = text;
	m_edit = TextEdit{};
	m_edit.multiline = true;
	m_edit.code = true;
	m_edit.indentUnit = "    ";
	m_edit.SetCursor(input.size(), false);
	m_historyIndex = -1;
	m_follow = m_firstFrame = true;
	m_dragging = m_close = false;
	m_lastTab.clear();
	ClearSelection();
}

void Terminal::Recall(int step) {
	if (m_history.empty())
		return;
	const int n = int(m_history.size());
	if (m_historyIndex < 0) {
		if (step > 0)
			return;
		m_draft = input;
		m_historyIndex = n;
	}
	m_historyIndex = std::max(0, m_historyIndex + step);
	if (m_historyIndex >= n) {
		m_historyIndex = -1;
		input = m_draft;
	} else {
		input = m_history[size_t(m_historyIndex)];
	}
	m_edit.SetCursor(input.size(), false);
}

// ── Presse-papiers et sélection ─────────────────────────────────────────────
void Terminal::Copy(bool primary) const {
	const size_t a = std::min(m_selA, m_selB), b = std::min(std::max(m_selA, m_selB), m_doc.size());
	if (a >= b)
		return;
	const String text(std::string(m_doc.substr(a, b - a)));
	if (primary)
		sdl3::clipboard::SetPrimarySelectionText(text);
	else
		sdl3::clipboard::SetText(text);
}

void Terminal::Paste(bool primary) {
	const String text = primary ? sdl3::clipboard::GetPrimarySelectionText() : sdl3::clipboard::GetText();
	std::string clean;
	for (const char c : std::string_view(text))
		if (c != '\r')
			clean += c;
	while (clean.ends_with('\n')) // rien ne part tout seul : Entrée reste à presser
		clean.pop_back();
	InsertText(clean);
}

void Terminal::SelectionToInput() {
	if (HasSelection() && std::min(m_selA, m_selB) >= m_inputStart) {
		m_edit.anchor = m_selA - m_inputStart;
		m_edit.cursor = m_selB - m_inputStart;
	} else {
		m_edit.Collapse();
	}
	m_edit.Clamp(input);
	ClearSelection();
}

void Terminal::InsertText(std::string_view text) {
	SelectionToInput();
	if (text == "}" || text == ")" || text == "]") { // fermeture en début de ligne : un cran de moins
		const size_t line = TextEdit::LineStart(input, m_edit.cursor);
		if (!m_edit.HasSelection() && m_edit.cursor >= line + m_edit.indentUnit.size() &&
			input.find_first_not_of(' ', line) >= m_edit.cursor) {
			input.erase(m_edit.cursor - m_edit.indentUnit.size(), m_edit.indentUnit.size());
			m_edit.SetCursor(m_edit.cursor - m_edit.indentUnit.size(), false);
		}
	}
	if (!text.empty())
		(void)m_edit.Insert(input, text);
	m_follow = true;
	m_caretTime = 0;
	m_lastTab.clear();
}

// ── Commandes ───────────────────────────────────────────────────────────────
void Terminal::Submit(Game *game) {
	const std::string line = std::exchange(input, {});
	m_edit.SetCursor(0, false);
	m_historyIndex = -1;
	m_follow = true;
	if (line.find_first_not_of(" \t\n") == std::string::npos) {
		if (game)
			game->Log("> "); // Entrée seule : une nouvelle invite, comme dans un terminal
		return;
	}
	if (PasswordAt(line) == std::string::npos && (m_history.empty() || m_history.back() != line)) { // un mot de passe ne va pas dans l'historique
		m_history.push_back(line);
		if (m_history.size() > 500)
			m_history.erase(m_history.begin());
		SaveHistory();
	}
	if (game)
		game->ExecuteConsole(line);
}

void Terminal::Complete(Game *game) {
	const size_t cursor = std::min(m_edit.cursor, input.size());
	const std::string before = input.substr(0, cursor);
	const size_t lineStart = input.starts_with('/') ? 0 : TextEdit::LineStart(before, before.size());
	const ConsoleCompletion done = CompleteConsole(game, std::string_view(before).substr(lineStart));
	const size_t word = lineStart + done.start;
	if (done.candidates.empty() || (!input.starts_with('/') && cursor == word)) {
		if (!input.starts_with('/'))
			(void)m_edit.Insert(input, m_edit.indentUnit); // début de ligne de code : indentation
		return;
	}
	std::string text = done.common;
	if (done.candidates.size() == 1 && input.starts_with('/'))
		text += ' ';
	const bool grew = text.size() > cursor - word;
	if (grew) {
		input = before.substr(0, word) + text + input.substr(cursor);
		m_edit.SetCursor(word + text.size(), false);
	} else if (m_lastTab == input && game) { // second Tab : la liste des choix
		size_t width = 0;
		for (const std::string &c : done.candidates)
			width = std::max(width, c.size() + 2);
		const size_t perRow = std::max<size_t>(1, size_t(std::max(m_columns - 4, 20)) / width);
		std::string out = "> " + input;
		for (size_t i = 0; i < std::min<size_t>(done.candidates.size(), 120); ++i) {
			out += i % perRow == 0 ? "\n  " : "";
			out += std::format("{:<{}}", done.candidates[i], width);
		}
		if (done.candidates.size() > 120)
			out += "\n  " + i18n::Msg("ui.terminal.more", done.candidates.size() - 120);
		game->Log(out);
	}
	m_lastTab = input;
	m_follow = true;
}

bool Terminal::HandleKey(uint32_t key, bool ctrl, bool shift, bool alt, Game *game) {
	using M = TextEdit::Motion;
	m_caretTime = 0;
	const auto move = [&](M motion) {
		if (shift) {
			if (!HasSelection())
				m_selA = m_inputStart + m_edit.cursor;
			m_edit.Move(input, motion, true);
			m_selB = m_inputStart + m_edit.cursor;
		} else {
			m_edit.Collapse();
			ClearSelection();
			m_edit.Move(input, motion, false);
		}
		m_follow = true;
	};
	const auto edit = [&](auto &&fn) {
		SelectionToInput();
		fn();
		m_follow = true;
		m_lastTab.clear();
	};
	if (ctrl) {
		switch (key) {
		case SDLK_C:
			if (HasSelection()) {
				Copy();
			} else if (!shift) { // annule la ligne en cours
				if (game)
					game->Log("> " + input + "^C");
				input.clear();
				m_edit.SetCursor(0, false);
				m_historyIndex = -1;
				m_follow = true;
			}
			return true;
		case SDLK_INSERT: Copy(); return true;
		case SDLK_V: Paste(); return true;
		case SDLK_X:
			if (HasSelection()) {
				Copy();
				edit([&] { (void)m_edit.DeleteSelection(input); });
			}
			return true;
		case SDLK_A:
			if (shift) { // tout le texte affiché
				m_selA = 0;
				m_selB = m_doc.size();
			} else {
				move(M::LineStart);
			}
			return true;
		case SDLK_E: move(M::LineEnd); return true;
		case SDLK_B: move(M::Left); return true;
		case SDLK_F: move(M::Right); return true;
		case SDLK_P: Recall(-1); return true;
		case SDLK_N: Recall(1); return true;
		case SDLK_L:
			if (game)
				game->ClearConsole();
			m_follow = true;
			return true;
		case SDLK_U: edit([&] {
			const size_t start = TextEdit::LineStart(input, m_edit.cursor);
			input.erase(start, m_edit.cursor - start);
			m_edit.SetCursor(start, false);
		}); return true;
		case SDLK_K: edit([&] { input.erase(m_edit.cursor, TextEdit::LineEnd(input, m_edit.cursor) - m_edit.cursor); }); return true;
		case SDLK_W: edit([&] { (void)m_edit.Backspace(input, true); }); return true;
		case SDLK_D:
			if (input.empty())
				m_close = true;
			else
				edit([&] { (void)m_edit.Delete(input, false); });
			return true;
		case SDLK_LEFT: move(M::WordLeft); return true;
		case SDLK_RIGHT: move(M::WordRight); return true;
		case SDLK_HOME: move(M::Start); return true;
		case SDLK_END: move(M::End); return true;
		case SDLK_BACKSPACE: edit([&] { (void)m_edit.Backspace(input, true); }); return true;
		case SDLK_DELETE: edit([&] { (void)m_edit.Delete(input, true); }); return true;
		default: return false;
		}
	}
	switch (key) {
	case SDLK_RETURN:
	case SDLK_KP_ENTER:
		SelectionToInput();
		m_edit.Collapse();
		if (shift || alt || NeedsMoreInput(input)) {
			(void)m_edit.NewLine(input); // garde l'indentation, un cran de plus après « { »
			m_follow = true;
		} else {
			Submit(game);
		}
		return true;
	case SDLK_TAB:
		SelectionToInput();
		m_edit.Collapse();
		if (shift) {
			(void)m_edit.IndentLines(input, true);
			m_edit.SetCursor(std::min(m_edit.Range().second, input.size()), false);
		} else {
			Complete(game);
		}
		return true;
	case SDLK_BACKSPACE: edit([&] {
		// Dans l'indentation : un cran d'un coup.
		const size_t line = TextEdit::LineStart(input, m_edit.cursor), unit = m_edit.indentUnit.size(), column = m_edit.cursor - line;
		const bool blank = line > 0 && column > 0 && !m_edit.HasSelection() && input.find_first_not_of(' ', line) >= m_edit.cursor;
		if (blank) {
			const size_t count = column % unit == 0 ? unit : column % unit;
			input.erase(m_edit.cursor - count, count);
			m_edit.SetCursor(m_edit.cursor - count, false);
		} else {
			(void)m_edit.Backspace(input, false);
		}
	}); return true;
	case SDLK_DELETE: edit([&] { (void)m_edit.Delete(input, false); }); return true;
	case SDLK_INSERT:
		if (shift)
			Paste();
		return true;
	case SDLK_LEFT: move(M::Left); return true;
	case SDLK_RIGHT: move(M::Right); return true;
	case SDLK_HOME: move(M::LineStart); return true;
	case SDLK_END: move(M::LineEnd); return true;
	case SDLK_UP:
		if (shift || TextEdit::LineStart(input, m_edit.cursor) > 0)
			move(M::Up);
		else
			Recall(-1);
		return true;
	case SDLK_DOWN:
		if (shift || TextEdit::LineEnd(input, m_edit.cursor) < input.size())
			move(M::Down);
		else
			Recall(1);
		return true;
	default: return false;
	}
}

// ── Mise en page ────────────────────────────────────────────────────────────
void Terminal::Rebuild(Game &game, int columns) {
	const uint64_t revision = game.ConsoleRevision() * 4096 + game.ConsoleLines().size();
	const std::string world = game.WorldInfo().name.empty() ? std::string(ui::Tr("ui.terminal.prompt.world")) : game.WorldInfo().name;
	const std::string dimension = game.CurrentDimension().id;
	const std::string prompt = std::format("{}@{}:{}$ ", game.Remote() ? game.Link()->PlayerName() : std::string(ui::Tr("ui.terminal.prompt.player")), Slug(world), dimension.substr(dimension.find(':') == std::string::npos ? 0 : dimension.find(':') + 1));
	const uint64_t language = ui::I18n().Version();
	if (revision == m_revision && language == m_language && columns == m_columns && prompt == m_prompt && input == m_builtInput)
		return;
	m_revision = revision;
	m_language = language;
	m_columns = columns;
	m_prompt = prompt;
	m_builtInput = input;
	m_doc.clear();
	m_lines.clear();
	m_rows.clear();
	const auto add = [&](std::string_view text, Line::Kind kind, int hang, int offset = 0) {
		const size_t start = m_doc.size();
		m_doc += text;
		m_lines.push_back({kind, start, text.size()});
		for (const TerminalRow &r : WrapTerminalLine(text, columns - offset, hang))
			m_rows.push_back({start + r.start, r.length, float(offset + r.indent), int(m_lines.size()) - 1});
		m_doc += '\n';
	};
	const int promptWidth = Columns(prompt);
	for (const std::string &raw : game.ConsoleLines()) {
		const std::string message = i18n::Localize(raw);
		// Nature du message : sa clé, sinon les mots des textes libres (scripts des mods).
		const std::string low = String(raw).ToLower();
		const bool error = IsErrorMessage(raw) || low.find("erreur") != std::string::npos || low.find("désactivé :") != std::string::npos || low.find("inconnu") != std::string::npos ||  // i18n: mots cherchés, jamais affichés
						   low.find("introuvable") != std::string::npos || low.find("console:") == 0;  // i18n: mots cherchés, jamais affichés
		const bool warning = (raw.starts_with('\x1E') && MessageKey(raw).find("usage") != std::string_view::npos) || low.starts_with("usage :") || low.find("attention") != std::string::npos;
		bool first = true, echo = false;
		for (size_t at = 0; at <= message.size();) {
			const size_t end = std::min(message.find('\n', at), message.size());
			std::string_view line = std::string_view(message).substr(at, end - at);
			while (line.ends_with(' ') && line.size() > 2)
				line.remove_suffix(1);
			if (first && line.starts_with("> ")) { // commande tapée : avec son invite
				echo = true;
				add(prompt + std::string(line.substr(2)), Line::Kind::Prompt, promptWidth);
			} else if (echo) { // suite d'une commande : code aligné sous la première ligne, réponse au bord
				const bool code = !message.starts_with("> /");
				add(line, Line::Kind::Info, -1, code && promptWidth <= columns / 2 ? promptWidth : 0);
			} else if (line.starts_with("  /")) {
				add(line, Line::Kind::Usage, -1);
			} else if (!line.empty() && line[0] != ' ' && std::string_view(message).substr(end).starts_with("\n  /")) { // titre d'une liste de commandes
				add(line, Line::Kind::Title, -1);
			} else {
				add(line, error && !echo ? Line::Kind::Error : warning ? Line::Kind::Warning : Line::Kind::Info, -1);
			}
			first = false;
			at = end + 1;
		}
	}
	// Invite et saisie ; les lignes suivantes s'alignent sous la première.
	const size_t start = m_doc.size();
	m_doc += prompt;
	m_inputStart = m_doc.size();
	m_doc += input;
	m_lines.push_back({Line::Kind::Prompt, start, prompt.size()});
	const int lineId = int(m_lines.size()) - 1;
	bool firstLine = true;
	for (size_t at = 0; at <= input.size();) {
		const size_t end = std::min(input.find('\n', at), input.size());
		const std::string text = (firstLine ? prompt : std::string()) + input.substr(at, end - at);
		const size_t base = firstLine ? start : m_inputStart + at;
		int hang = promptWidth;
		if (hang > columns * 3 / 5)
			hang = 0;
		for (const TerminalRow &r : WrapTerminalLine(text, firstLine ? columns : columns - hang, firstLine ? promptWidth : 0))
			m_rows.push_back({base + r.start, r.length, float(firstLine ? r.indent : hang + r.indent), lineId});
		firstLine = false;
		at = end + 1;
	}
}

bool Terminal::Draw(ui::Context &u, const Rect &area, Game &game, float dt) {
	sdl3::Canvas &c = u.Canvas();
	const float cw = std::max(1.f, c.MeasureText("MMMMMMMMMM", kFont, kMono) / 10.f), lh = std::round(c.LineHeight(kFont, kMono) + 2.f);
	m_caretTime += dt;
	m_clickTimer -= dt;
	// ── Clavier ──
	if (!m_firstFrame) { // la touche d'ouverture n'est pas une saisie
		const bool ctrl = u.Ctrl(), shift = u.Shift(), alt = u.Alt();
		for (const SDL_Keycode key : u.Events().PressedKeycodes()) {
			if (key == SDLK_PAGEUP || key == SDLK_PAGEDOWN) {
				m_scroll += (key == SDLK_PAGEUP ? -1.f : 1.f) * (area.h - 60.f);
				m_follow = false;
				continue;
			}
			(void)HandleKey(uint32_t(key), ctrl, shift, alt, &game);
		}
		if (const std::string_view typed = u.TextInput(); !typed.empty() && !ctrl)
			InsertText(typed);
	}
	m_firstFrame = false;

	// ── Cadre et barre de titre ──
	constexpr float kBarH = 28.f;
	c.FillRoundRect(area, 8.f, kBack);
	c.FillRoundRect({area.x, area.y, area.w, kBarH}, 8.f, kBar);
	c.FillRect({area.x, area.y + kBarH - 8.f, area.w, 8.f}, kBar);
	c.StrokeRoundRect(area, 8.f, sdl3::Rgba(70, 78, 98, 220), 1.f);
	c.Text(area.x + 12.f, area.y + (kBarH - c.LineHeight(13.f)) * 0.5f, ui::Tr("ui.terminal"), kText, 13.f, sdl3::CanvasFont::Bold);
	const std::string_view hint = ui::Tr("ui.terminal.shortcuts");
	const float hintW = c.MeasureText(hint, 12.f);
	if (hintW < area.w - 170.f)
		c.Text(area.Right() - hintW - 42.f, area.y + (kBarH - c.LineHeight(12.f)) * 0.5f, hint, kDim, 12.f);
	if (u.ButtonAt({area.Right() - 32.f, area.y + 3.f, 26.f, 22.f}, "×##terminalclose"))
		m_close = true;

	// ── Texte ──
	const ui::ScrollbarOptions bars{};
	const Rect body{area.x + 10.f, area.y + kBarH + 6.f, area.w - 20.f - bars.thickness, area.h - kBarH - 14.f};
	Rebuild(game, int(body.w / cw));
	const float content = float(m_rows.size()) * lh, maxY = std::max(0.f, content - body.h);
	float sx = 0;
	const float before = m_scroll;
	u.ScrollInput(body, sx, m_scroll, 0.f, maxY, lh * 3.f);
	(void)u.ScrollbarV("##terminalbar", {area.Right() - bars.thickness - 4.f, body.y, bars.thickness, body.h}, m_scroll, content, body.h, bars);
	if (m_scroll != before)
		m_follow = m_scroll >= maxY - 1.f;
	if (m_follow)
		m_scroll = maxY;
	m_scroll = std::clamp(m_scroll, 0.f, maxY);

	// ── Souris : sélection, copier, coller ──
	const auto hit = [&](float x, float y) -> size_t {
		if (m_rows.empty())
			return 0;
		const size_t n = size_t(std::clamp((y - body.y + m_scroll) / lh, 0.f, float(m_rows.size() - 1)));
		const Row &r = m_rows[n];
		return r.start + ByteAtColumn(std::string_view(m_doc).substr(r.start, r.length), (x - body.x) / cw - r.x);
	};
	const float mx = u.MouseX(), my = u.MouseY();
	const auto it = u.Interact(u.MakeId("##terminalbody"), body);
	if (it.hovered && u.MousePressed(sdl3::MouseButton::Left)) {
		const bool near = std::fabs(mx - m_clickX) + std::fabs(my - m_clickY) < 6.f && m_clickTimer > 0.f;
		m_clicks = near ? m_clicks % 3 + 1 : 1;
		m_clickTimer = 0.4f;
		m_clickX = mx;
		m_clickY = my;
		const size_t at = hit(mx, my);
		if (m_clicks == 1) {
			if (!u.Shift())
				m_selA = at;
			m_selB = at;
		} else if (m_clicks == 2) { // mot
			m_selA = m_selB = at;
			while (m_selA > 0 && WordChar(m_doc[m_selA - 1]))
				--m_selA;
			while (m_selB < m_doc.size() && WordChar(m_doc[m_selB]))
				++m_selB;
		} else { // ligne
			m_selA = TextEdit::LineStart(m_doc, at);
			m_selB = TextEdit::LineEnd(m_doc, at);
		}
		m_dragging = true;
	}
	if (m_dragging) {
		if (u.MouseDown(sdl3::MouseButton::Left)) {
			if (m_clicks == 1)
				m_selB = hit(mx, my);
			if (my < body.y || my > body.Bottom()) { // glissé hors du cadre : défilement
				m_scroll = std::clamp(m_scroll + (my < body.y ? -1.f : 1.f) * dt * 500.f, 0.f, maxY);
				m_follow = false;
			}
		} else {
			m_dragging = false;
			if (HasSelection()) {
				Copy(true); // sélection primaire : clic du milieu pour coller
			} else if (m_selB >= m_inputStart) { // clic dans la saisie : place le curseur
				m_edit.SetCursor(std::min(m_selB - m_inputStart, input.size()), false);
				m_caretTime = 0;
			}
		}
	}
	if (it.hovered && u.MousePressed(sdl3::MouseButton::Middle))
		Paste(true);
	if (it.hovered && u.MousePressed(sdl3::MouseButton::Right)) { // copie la sélection, sinon colle
		if (HasSelection()) {
			Copy();
			ClearSelection();
		} else {
			Paste();
		}
	}
	m_selA = std::min(m_selA, m_doc.size());
	m_selB = std::min(m_selB, m_doc.size());

	// ── Dessin ──
	c.PushClip(body);
	const size_t a = std::min(m_selA, m_selB), b = std::max(m_selA, m_selB);
	const std::string_view doc = m_doc;
	const size_t at = doc.rfind('@', m_inputStart), colon = doc.rfind(':', m_inputStart);
	const size_t userLen = colon != std::string_view::npos && at != std::string_view::npos ? colon - (m_inputStart - m_prompt.size()) : 0;
	for (size_t n = size_t(m_scroll / lh); n < m_rows.size(); ++n) {
		const Row &r = m_rows[n];
		const float y = body.y + float(n) * lh - m_scroll;
		if (y > body.Bottom())
			break;
		const std::string_view text = doc.substr(r.start, r.length);
		float x = body.x + r.x * cw;
		const size_t s0 = std::max(a, r.start), s1 = std::min(b, r.start + r.length);
		if (s0 < s1) {
			const float xa = x + float(Columns(doc.substr(r.start, s0 - r.start))) * cw, xb = x + float(Columns(doc.substr(r.start, s1 - r.start))) * cw;
			c.FillRect({xa, y, xb - xa, lh}, kSelection);
		}
		const Line &line = m_lines[size_t(r.line)];
		if (line.kind == Line::Kind::Prompt && r.start == line.start && r.length >= m_prompt.size()) {
			const std::string_view user = text.substr(0, userLen), path = text.substr(userLen + 1, m_prompt.size() - userLen - 3);
			c.Text(x, y, user, kUser, kFont, kMono);
			c.Text(x + float(Columns(user)) * cw, y, ":", kText, kFont, kMono);
			c.Text(x + float(Columns(user) + 1) * cw, y, path, kPath, kFont, kMono);
			c.Text(x + float(Columns(user) + 1 + Columns(path)) * cw, y, Shown(text.substr(m_prompt.size() - 2)), kText, kFont, kMono);
			continue;
		}
		const sdl3::Color color = line.kind == Line::Kind::Error	? kError
								  : line.kind == Line::Kind::Warning ? kWarn
								  : line.kind == Line::Kind::Usage	 ? kUsage
								  : line.kind == Line::Kind::Title	 ? kUser
																	 : kText;
		c.Text(x, y, Shown(text), color, kFont, kMono);
	}
	// Curseur plein, clignotant.
	if (std::fmod(m_caretTime, 1.1f) < 0.65f) {
		const size_t caret = m_inputStart + std::min(m_edit.cursor, input.size());
		for (size_t n = m_rows.size(); n-- > 0;) {
			const Row &r = m_rows[n];
			if (caret < r.start || caret > r.start + r.length)
				continue;
			const float x = body.x + (r.x + float(Columns(doc.substr(r.start, caret - r.start)))) * cw, y = body.y + float(n) * lh - m_scroll;
			c.FillRect({x, y + 1.f, cw, lh - 2.f}, sdl3::WithAlpha(kText, 210));
			if (caret < r.start + r.length)
				c.Text(x, y, Shown(doc.substr(caret, TextEdit::NextChar(doc, caret) - caret)), kBack, kFont, kMono);
			break;
		}
	}
	c.PopClip();
	return !std::exchange(m_close, false);
}

} // namespace voxelia
