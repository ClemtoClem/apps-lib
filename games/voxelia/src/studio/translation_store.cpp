// Voxelia Studio — textes d'un plugin ou du jeu dans toutes les langues.
#include "voxelia/studio/translation_store.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <iterator>

#include <dataio/json.hpp>

namespace voxelia::studio {

namespace fs = std::filesystem;
using dataio::Node;

namespace {

std::string ReadFile(const fs::path &path) {
	std::ifstream in(path, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

bool WriteFile(const fs::path &path, std::string_view text) {
	std::error_code ec;
	fs::create_directories(path.parent_path(), ec);
	std::ofstream out(path, std::ios::binary | std::ios::trunc);
	out << text;
	return bool(out.flush());
}

std::string EmptyCatalog(std::string_view code, std::string_view name) {
	const dataio::NodePtr root = Node::MakeObject();
	root->Set("locale", Node::MakeString(std::string(code)));
	root->Set("language", Node::MakeString(std::string(name)));
	root->Set("strings", Node::MakeObject());
	return std::string(dataio::WriteJson(root, 1).CStr()) + "\n";
}

/// « plugin.edit.msg.done » : au moins deux parties, sans point final (préfixe complété à l'exécution).
bool IsKey(std::string_view s) {
	return !s.empty() && s.find('.') != std::string_view::npos && s.front() >= 'a' && s.front() <= 'z' && s.back() != '.' &&
		   std::ranges::all_of(s, [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'; });
}

bool IsWord(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

} // namespace

std::set<std::string> CodeTextKeys(const fs::path &root) {
	static constexpr std::string_view kCalls[] = {"Msg", "Tr", "TrF", "TrN", "TrArg", "Fmt", "FmtArg", "Has"};
	std::set<std::string> out;
	std::error_code ec;
	for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
		const std::string ext = it->path().extension().string();
		if (ext != ".cpp" && ext != ".hpp" && ext != ".inc")
			continue;
		const std::string text = ReadFile(it->path());
		for (size_t open = text.find("(\""); open != std::string::npos; open = text.find("(\"", open + 2)) {
			size_t word = open;
			while (word > 0 && IsWord(text[word - 1]))
				--word;
			const std::string_view call(text.data() + word, open - word);
			const size_t close = text.find('"', open + 2);
			if (close == std::string::npos)
				break;
			if (const std::string_view key(text.data() + open + 2, close - open - 2); std::ranges::contains(kCalls, call) && IsKey(key))
				out.emplace(key);
		}
	}
	return out;
}

Result<size_t, std::string> CreateLanguage(std::string_view code, std::string_view name, std::span<const fs::path> directories) {
	if (!i18n::ValidLanguageCode(code))
		return Err(i18n::Msg("studio.translations.error.code", code));
	size_t created = 0;
	const std::string text = EmptyCatalog(code, name.empty() ? i18n::LanguageName(code) : std::string(name));
	for (const fs::path &directory : directories) {
		const fs::path file = directory / (std::string(code) + ".json");
		std::error_code ec;
		if (fs::exists(file, ec))
			continue;
		if (!WriteFile(file, text))
			return Err(i18n::Msg("studio.content.error.write", file.string()));
		++created;
	}
	return Ok(created);
}

std::vector<std::string> TranslationStore::Open(const fs::path &directory, std::span<const i18n::LanguageInfo> languages,
												std::map<std::string, std::string, std::less<>> json, const std::set<std::string> &code) {
	Clear();
	std::vector<std::string> unreadable;
	for (const i18n::LanguageInfo &language : languages) {
		Catalog c;
		c.code = language.code;
		c.language = language.name;
		c.file = directory / (c.code + ".json");
		c.source = ReadFile(c.file);
		if (c.source.empty())
			c.source = EmptyCatalog(c.code, c.language);
		const auto parsed = dataio::ParseJson(StringView(c.source));
		if (!parsed || !parsed.Value() || !parsed.Value()->IsObject()) {
			unreadable.push_back(c.file.string());
			continue;
		}
		c.root = parsed.Value();
		for (const auto &[key, text] : (*c.root)["strings"]->AsObject()) {
			c.texts.emplace(std::string(key), std::string(text->AsString()));
			m_keys.emplace(key);
		}
		m_catalogs.push_back(std::move(c));
	}
	m_json = std::move(json);
	for (const auto &[key, text] : m_json)
		m_keys.insert(key);
	for (const std::string &key : code) // un texte accordé en nombre a une clé par forme
		if (!m_keys.contains(key + ".other"))
			m_keys.insert(key);
	return unreadable;
}

std::string TranslationStore::Save() {
	for (Catalog &c : m_catalogs) {
		if (!c.dirty)
			continue;
		const dataio::NodePtr strings = Node::MakeObject();
		for (const auto &[key, text] : c.texts)
			if (!text.empty()) // un texte vide effacerait celui de la langue de repli
				strings->Set(String(key), Node::MakeString(text));
		c.root->Set("strings", strings);
		const auto text = dataio::UpdateJson(StringView(c.source), c.root);
		if (!text || !WriteFile(c.file, std::string_view(*text)))
			return i18n::Msg("studio.content.error.write", c.file.string());
		c.source = std::string(*text);
		c.dirty = false;
	}
	return {};
}

const TranslationStore::Catalog *TranslationStore::Find(std::string_view code) const {
	const auto it = std::ranges::find(m_catalogs, code, &Catalog::code);
	return it == m_catalogs.end() ? nullptr : &*it;
}

std::string_view TranslationStore::JsonText(std::string_view key) const {
	const auto it = m_json.find(key);
	return it == m_json.end() ? std::string_view() : std::string_view(it->second);
}

std::string_view TranslationStore::Reference(std::string_view key, std::string_view code) const {
	if (const Catalog *c = Find(code))
		if (const std::string_view text = c->Text(key); !text.empty())
			return text;
	if (const std::string_view text = JsonText(key); !text.empty())
		return text;
	for (const Catalog &c : m_catalogs)
		if (const std::string_view text = c.Text(key); !text.empty())
			return text;
	return {};
}

size_t TranslationStore::Missing(std::string_view code) const {
	const Catalog *c = Find(code);
	return c ? size_t(std::ranges::count_if(m_keys, [&](const std::string &key) { return c->Text(key).empty(); })) : m_keys.size();
}

std::string TranslationStore::NextMissing(std::string_view code, std::string_view from) const {
	const Catalog *c = Find(code);
	if (!c)
		return {};
	const auto missing = [&](const std::string &key) { return c->Text(key).empty(); };
	const auto start = m_keys.upper_bound(from);
	if (const auto it = std::find_if(start, m_keys.end(), missing); it != m_keys.end())
		return *it;
	const auto it = std::find_if(m_keys.begin(), start, missing);
	return it == start ? std::string() : *it;
}

bool TranslationStore::WrongFields(std::string_view key, std::string_view code, std::string_view reference) const {
	const Catalog *c = Find(code);
	const std::string_view text = c ? c->Text(key) : std::string_view(), wanted = Reference(key, reference);
	return !text.empty() && !wanted.empty() && !i18n::SamePlaceholders(wanted, text);
}

void TranslationStore::Set(std::string_view key, std::string_view code, std::string text) {
	const auto it = std::ranges::find(m_catalogs, code, &Catalog::code);
	if (it == m_catalogs.end() || it->Text(key) == text)
		return;
	m_keys.emplace(key);
	it->texts.insert_or_assign(std::string(key), std::move(text));
	it->dirty = true;
}

void TranslationStore::Erase(std::string_view key) {
	const std::string name(key); // `key` peut désigner une clé effacée ici
	for (Catalog &c : m_catalogs)
		if (c.texts.erase(name))
			c.dirty = true;
	if (!m_json.contains(name)) // le texte d'une définition reste à traduire
		m_keys.erase(name);
}

bool TranslationStore::Dirty() const { return std::ranges::any_of(m_catalogs, &Catalog::dirty); }

void TranslationStore::Clear() {
	m_catalogs.clear();
	m_json.clear();
	m_keys.clear();
}

} // namespace voxelia::studio
