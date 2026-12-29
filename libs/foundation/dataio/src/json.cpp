// Définitions de dataio/json.hpp — fonctions JSON de commodité sur dataio::Node.
// Le parsage et l'écriture du texte JSON sont délégués au codec `JsonDocument`
// (arbre `Node` commun) ; l'édition en place de tableaux reste indépendante.
#include "dataio/json.hpp"

#include <algorithm>
#include <format>
#include <functional>

#include "dataio/documents/json.hpp"

namespace dataio {

namespace {

// ============================================================================
// Édition en place (ReplaceJsonArrayElement / AppendJsonArrayElement)
// ============================================================================

/// Saute espaces et commentaires à partir de `i` ; retourne la position suivante.
size_t SkipBlank(StringView t, size_t i) {
	while (i < t.size()) {
		const char c = t[i];
		if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
			++i;
		} else if (c == '#' || (c == '/' && i + 1 < t.size() && t[i + 1] == '/')) {
			while (i < t.size() && t[i] != '\n')
				++i;
		} else if (c == '/' && i + 1 < t.size() && t[i + 1] == '*') {
			const size_t e = t.find("*/", i + 2);
			i = e == StringView::npos ? t.size() : e + 2;
		} else {
			break;
		}
	}
	return i;
}

/// Fin (exclue) de la valeur qui commence en `i` (chaîne, conteneur ou littéral).
size_t ValueEnd(StringView t, size_t i) {
	if (i >= t.size())
		return i;
	if (t[i] == '"') {
		for (++i; i < t.size(); ++i) {
			if (t[i] == '\\')
				++i;
			else if (t[i] == '"')
				return i + 1;
		}
		return t.size();
	}
	if (t[i] == '[' || t[i] == '{') {
		int depth = 0;
		while (i < t.size()) {
			const size_t j = SkipBlank(t, i);
			if (j != i) {
				i = j;
				continue;
			}
			const char c = t[i];
			if (c == '"') {
				i = ValueEnd(t, i);
				continue;
			}
			if (c == '[' || c == '{')
				++depth;
			else if (c == ']' || c == '}') {
				if (--depth == 0)
					return i + 1;
			}
			++i;
		}
		return t.size();
	}
	while (i < t.size() && t[i] != ',' && t[i] != ']' && t[i] != '}' && t[i] != ' ' && t[i] != '\n' && t[i] != '\t' && t[i] != '\r')
		++i;
	return i;
}

/// Texte JSON de `value` indenté comme un élément commençant après `lineIndent`.
String IndentedJson(const NodePtr &value, StringView lineIndent, bool tabs, int width) {
	const String raw = WriteJson(value, tabs ? 1 : std::max(1, width));
	std::string out;
	out.reserve(raw.size() + raw.size() / 4);
	bool lineStart = false;
	for (char c : raw) {
		if (lineStart && c == ' ' && tabs) {
			out.push_back('\t');
			continue;
		}
		if (lineStart && c != ' ')
			lineStart = false;
		out.push_back(c);
		if (c == '\n') {
			out += std::string(lineIndent);
			lineStart = true;
		}
	}
	return String(std::move(out));
}

/// Indentation de la ligne où commence `pos` et style (tabulations ou largeur d'espaces).
StringView LineIndent(StringView t, size_t pos, bool &tabs, int &width) {
	size_t b = pos;
	while (b > 0 && t[b - 1] != '\n')
		--b;
	size_t e = b;
	while (e < pos && (t[e] == ' ' || t[e] == '\t'))
		++e;
	const StringView indent = t.Substr(b, e - b);
	tabs = indent.find('\t') != StringView::npos;
	width = indent.empty() ? 2 : int(indent.size());
	return indent;
}

// ============================================================================
// Mise à jour minimale (UpdateJson)
// ============================================================================

/// Élément d'un tableau ou membre d'un objet : [begin, end), sa valeur commençant en `value`.
struct Entry {
	size_t begin = 0, value = 0, end = 0;
};

/// Éléments du conteneur qui commence en `open`.
std::vector<Entry> EntriesOf(StringView t, size_t open) {
	std::vector<Entry> out;
	const bool object = t[open] == '{';
	for (size_t i = open + 1;;) {
		i = SkipBlank(t, i);
		if (i >= t.size() || t[i] == ']' || t[i] == '}')
			return out;
		if (t[i] == ',') {
			++i;
			continue;
		}
		Entry e{i, i, ValueEnd(t, i)};
		if (object) {
			e.value = SkipBlank(t, e.end);
			if (e.value >= t.size() || t[e.value] != ':')
				return out;
			e.value = SkipBlank(t, e.value + 1);
			e.end = ValueEnd(t, e.value);
		}
		if (e.end <= e.begin)
			return out;
		out.push_back(e);
		i = e.end;
	}
}

/// Une ligne, aérée : `{"a": 1, "b": [1, 2]}`.
std::string InlineJson(const NodePtr &n) {
	if (n && n->IsObject()) {
		std::string out = "{";
		for (const auto &[key, value] : n->AsObject())
			out += std::format("{}{}: {}", out.size() > 1 ? ", " : "", std::string(WriteJson(Node::MakeString(key), -1)), InlineJson(value));
		return out + "}";
	}
	if (n && n->IsArray()) {
		std::string out = "[";
		for (const NodePtr &value : n->AsArray())
			out += (out.size() > 1 ? ", " : "") + InlineJson(value);
		return out + "]";
	}
	return WriteJson(n, -1);
}

struct Edit {
	size_t begin = 0, end = 0;
	std::string text;
};

class JsonUpdater {
public:
	explicit JsonUpdater(StringView text) : m_text(text) {}

	void Update(size_t begin, size_t end, const NodePtr &from, const NodePtr &to) {
		if (Same(from, to))
			return;
		const bool objects = from->IsObject() && to->IsObject(), arrays = from->IsArray() && to->IsArray();
		const std::vector<Entry> entries = objects || arrays ? EntriesOf(m_text, begin) : std::vector<Entry>{};
		if (entries.empty() || to->Size() == 0 || (arrays && entries.size() != from->Size()))
			return Replace(begin, end, to);
		if (objects)
			UpdateObject(entries, from, to, begin, end);
		else
			UpdateArray(entries, from, to, begin, end);
	}
	/// Texte final : les retouches sont faites de la fin vers le début.
	[[nodiscard]] std::string Apply() {
		std::ranges::stable_sort(m_edits, std::greater{}, &Edit::begin);
		std::string out(m_text);
		for (const Edit &e : m_edits)
			out.replace(e.begin, e.end - e.begin, e.text);
		return out;
	}

private:
	static bool Same(const NodePtr &a, const NodePtr &b) { return a == b || WriteJson(a, -1) == WriteJson(b, -1); }
	[[nodiscard]] bool OneLine(size_t begin, size_t end) const { return m_text.Substr(begin, end - begin).find('\n') == StringView::npos; }
	[[nodiscard]] std::string Text(const NodePtr &value, size_t at, bool inlined) const {
		if (std::string line = InlineJson(value); inlined && line.size() <= 160)
			return line;
		bool tabs = false;
		int width = 2;
		const StringView indent = LineIndent(m_text, at, tabs, width);
		return IndentedJson(value, indent, tabs, width);
	}
	void Replace(size_t begin, size_t end, const NodePtr &to) { m_edits.push_back({begin, end, Text(to, begin, OneLine(begin, end))}); }

	void UpdateObject(const std::vector<Entry> &entries, const NodePtr &from, const NodePtr &to, size_t begin, size_t end) {
		std::vector<bool> kept(entries.size());
		std::vector<std::pair<String, NodePtr>> added;
		for (size_t i = 0; i < entries.size(); ++i) {
			const auto key = ParseJson(m_text.Substr(entries[i].begin, ValueEnd(m_text, entries[i].begin) - entries[i].begin));
			const String name(std::string(key ? key.Value()->AsString() : std::string_view{}));
			const NodePtr next = to->Get(name), old = from->Get(name);
			kept[i] = next && old;
			if (kept[i])
				Update(entries[i].value, entries[i].end, old, next);
		}
		if (std::ranges::none_of(kept, std::identity{}))
			return Restart(begin, end, to);
		for (const auto &[key, value] : to->AsObject())
			if (!from->Get(key))
				added.emplace_back(key, value);
		RemoveUnkept(entries, kept);
		if (added.empty())
			return;
		size_t last = entries.size();
		while (!kept[--last]) {
		}
		const bool inlined = OneLine(begin, end);
		std::string text;
		for (const auto &[key, value] : added)
			text += std::format(",{}{}: {}", Separator(entries[last].begin, inlined), std::string(WriteJson(Node::MakeString(key), -1)),
								Text(value, entries[last].begin, inlined || !value->IsObject()));
		m_edits.push_back({entries[last].end, entries[last].end, std::move(text)});
	}

	void UpdateArray(const std::vector<Entry> &entries, const NodePtr &from, const NodePtr &to, size_t begin, size_t end) {
		const auto &a = from->AsArray();
		const auto &b = to->AsArray();
		size_t head = 0, tail = 0;
		while (head < a.size() && head < b.size() && Same(a[head], b[head]))
			++head;
		while (tail + head < a.size() && tail + head < b.size() && Same(a[a.size() - 1 - tail], b[b.size() - 1 - tail]))
			++tail;
		const size_t common = std::min(a.size(), b.size()) - head - tail; // remplacés sur place
		for (size_t i = head; i < head + common; ++i)
			Update(entries[i].value, entries[i].end, a[i], b[i]);
		if (a.size() > b.size()) {
			std::vector<bool> kept(entries.size(), true);
			for (size_t i = head + common; i < a.size() - tail; ++i)
				kept[i] = false;
			return RemoveUnkept(entries, kept);
		}
		if (a.size() == b.size())
			return;
		const bool inlined = OneLine(begin, end);
		const size_t at = head + common; // insertion après l'élément `at - 1`, sinon en tête
		const Entry &near = entries[at ? at - 1 : 0];
		std::string text;
		for (size_t i = at; i < b.size() - tail; ++i) {
			const std::string value = Text(b[i], near.begin, inlined || !b[i]->IsObject() || OneLine(near.value, near.end));
			const std::string gap = Separator(near.begin, inlined);
			text += at ? "," + gap + value : value + "," + gap;
		}
		const size_t where = at ? near.end : near.begin;
		m_edits.push_back({where, where, std::move(text)});
	}

	/// Plus aucun membre commun : le contenu est réécrit.
	void Restart(size_t begin, size_t end, const NodePtr &to) {
		std::erase_if(m_edits, [&](const Edit &e) { return e.begin >= begin && e.end <= end; });
		Replace(begin, end, to);
	}
	/// Entre deux éléments : une espace, ou un retour à la ligne et son retrait.
	[[nodiscard]] std::string Separator(size_t at, bool inlined) const {
		if (inlined)
			return " ";
		bool tabs = false;
		int width = 2;
		return "\n" + std::string(LineIndent(m_text, at, tabs, width));
	}
	void RemoveUnkept(const std::vector<Entry> &entries, const std::vector<bool> &kept) {
		for (size_t i = 0; i < entries.size();) {
			if (kept[i]) {
				++i;
				continue;
			}
			size_t j = i;
			while (j + 1 < entries.size() && !kept[j + 1])
				++j;
			if (j + 1 == entries.size()) { // les derniers : la virgule qui précède part aussi
				m_edits.push_back({i ? entries[i - 1].end : entries[i].begin, entries[j].end, {}});
			} else {
				size_t b = entries[i].begin, e = SkipBlank(m_text, entries[j].end) + 1; // après la virgule
				size_t line = b;
				while (line > 0 && (m_text[line - 1] == ' ' || m_text[line - 1] == '\t'))
					--line;
				size_t rest = e;
				while (rest < m_text.size() && (m_text[rest] == ' ' || m_text[rest] == '\t'))
					++rest;
				if (line > 0 && m_text[line - 1] == '\n' && rest < m_text.size() && m_text[rest] == '\n') { // lignes entières
					b = line;
					e = rest + 1;
				} else {
					e = rest;
				}
				m_edits.push_back({b, e, {}});
			}
			i = j + 1;
		}
	}

	StringView m_text;
	std::vector<Edit> m_edits;
};

} // namespace

// ── Parse / écriture (délégués au format commun) ─────────────────────────────

Result<NodePtr, ParseError> ParseJson(StringView text) {
	JsonDocument doc;
	if (auto err = doc.DecodeStr(String(text)); err.IsSome())
		return Err(err.Value());
	return Ok(doc.GetRoot());
}

Result<NodePtr, ParseError> LoadJsonFile(const std::string &path) {
	auto content = String::ReadFile(path.c_str());
	if (!content)
		return Err(ParseError(String::Format("impossible de lire {}", path), 0, 0));
	auto r = ParseJson(*content);
	if (!r)
		return Err(ParseError(String::Format("{}: {}", path, r.Error().Format()), r.Error().line, r.Error().column));
	return r;
}

String WriteJson(const NodePtr &value, int indent) {
	return WriteJsonNode(value, indent);
}

bool SaveJsonFile(const std::string &path, const NodePtr &value, int indent) {
	return WriteJson(value, indent).WriteFile(path.c_str());
}

std::vector<std::pair<size_t, size_t>> JsonArrayElementSpans(StringView text) {
	std::vector<std::pair<size_t, size_t>> spans;
	size_t i = SkipBlank(text, 0);
	if (i >= text.size() || text[i] != '[')
		return spans;
	++i;
	while (true) {
		i = SkipBlank(text, i);
		if (i >= text.size() || text[i] == ']')
			break;
		if (text[i] == ',') {
			++i;
			continue;
		}
		const size_t end = ValueEnd(text, i);
		if (end <= i)
			break;
		spans.emplace_back(i, end);
		i = end;
	}
	return spans;
}

std::optional<String> UpdateJson(StringView text, const NodePtr &value) {
	const auto old = ParseJson(text);
	if (!old || !value)
		return std::nullopt;
	const size_t begin = SkipBlank(text, 0);
	JsonUpdater updater(text);
	updater.Update(begin, ValueEnd(text, begin), old.Value(), value);
	return String(updater.Apply());
}

std::optional<String> ReplaceJsonArrayElement(StringView text, size_t index, const NodePtr &value) {
	const auto spans = JsonArrayElementSpans(text);
	if (index >= spans.size())
		return std::nullopt;
	const auto [b, e] = spans[index];
	bool tabs = false;
	int width = 2;
	const StringView indent = LineIndent(text, b, tabs, width);
	String out = String(text.Substr(0, b));
	out += IndentedJson(value, indent, tabs, width);
	out += String(text.Substr(e));
	return out;
}

std::optional<String> AppendJsonArrayElement(StringView text, const NodePtr &value) {
	const auto spans = JsonArrayElementSpans(text);
	size_t close = StringView::npos;
	if (!spans.empty()) {
		close = SkipBlank(text, spans.back().second);
	} else {
		const size_t open = SkipBlank(text, 0);
		if (open >= text.size() || text[open] != '[')
			return std::nullopt;
		close = SkipBlank(text, open + 1);
	}
	if (close >= text.size() || text[close] != ']')
		return std::nullopt;
	bool tabs = true;
	int width = 1;
	StringView indent = StringView("\t");
	if (!spans.empty())
		indent = LineIndent(text, spans.back().first, tabs, width);
	String out = String(text.Substr(0, spans.empty() ? close : spans.back().second));
	out += spans.empty() ? "\n" : ",\n";
	out += String(indent);
	out += IndentedJson(value, indent, tabs, width);
	out += "\n";
	out += String(text.Substr(close));
	return out;
}

std::optional<JsonUpsert> UpsertJsonArrayElement(StringView text, const NodePtr &value) {
	const auto parsed = ParseJson(text);
	if (!parsed || !parsed.Value()->IsArray() || !value)
		return std::nullopt;
	const auto &array = *parsed.Value();
	const auto id = (*value)["id"]->AsString();
	size_t index = array.Size();
	for (size_t i = 0; i < array.Size(); ++i)
		if ((*array[i])["id"]->AsString() == id)
			index = i;
	auto out = index < array.Size() ? ReplaceJsonArrayElement(text, index, value) : AppendJsonArrayElement(text, value);
	if (!out)
		return std::nullopt;
	return JsonUpsert{std::move(*out), index};
}

} // namespace dataio
