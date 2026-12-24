// Définitions de i18n/i18n.hpp — traducteur global, catalogues JSON, découverte du dossier i18n/lang.
#include "i18n/i18n.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <optional>
#include <sstream>
#include <system_error>

#include <dataio/json.hpp>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace i18n {

namespace {

std::string Trim(std::string_view text) {
	size_t begin = 0, end = text.size();
	while (begin < end && std::isspace(static_cast<unsigned char>(text[begin])))
		++begin;
	while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])))
		--end;
	return std::string(text.substr(begin, end - begin));
}

/// Normalise une locale (« fr_FR.UTF-8 », « en-US ») en code principal (« fr », « en-US »).
std::string NormalizeLocale(std::string_view text) {
	const size_t end = text.find_first_of("@.");
	std::string code = Trim(text.substr(0, end == std::string_view::npos ? text.size() : end));
	std::ranges::replace(code, '_', '-');
	while (!code.empty() && code.back() == '-')
		code.pop_back();
	return code;
}

Result<size_t, std::string> ReadJsonFile(const std::filesystem::path &path, std::string &out) {
	std::ifstream in(path, std::ios::binary);
	if (!in)
		return Err("traduction introuvable : " + path.string());
	std::ostringstream text;
	text << in.rdbuf();
	out = text.str();
	return Ok(size_t(1));
}

struct ParsedCatalog {
	std::unordered_map<std::string, std::string> entries;
	std::string locale, language;
};

Result<ParsedCatalog, std::string> ParseCatalog(std::string_view json) {
	auto parsed = dataio::ParseJson(json);
	if (parsed.IsError())
		return Err(parsed.Error().Format());
	const dataio::NodePtr root = parsed.Value();
	if (!root || !root->IsObject())
		return Err(std::string("traduction : un objet JSON est attendu"));
	const dataio::NodePtr strings = root->Get("strings");
	const dataio::NodePtr table = strings ? strings : root;
	if (!table->IsObject())
		return Err(std::string("traduction : « strings » doit être un objet"));
	ParsedCatalog out;
	for (const auto &[key, value] : table->AsObject()) {
		if (!strings && (key == "locale" || key == "language"))
			continue; // métadonnées d'un document plat
		if (value && value->IsString())
			out.entries[key] = std::string(value->AsString());
	}
	const dataio::NodePtr locale = root->Get("locale");
	const dataio::NodePtr language = root->Get("language");
	if (locale && locale->IsString())
		out.locale = std::string(locale->AsString());
	if (language && language->IsString())
		out.language = std::string(language->AsString());
	return Ok(std::move(out));
}

/// Accolades du motif, dans l'ordre (« {} », « {:g} »…) ; « <invalide> » si mal formé.
std::vector<std::string_view> Fields(std::string_view s) {
	std::vector<std::string_view> out;
	for (size_t i = 0; i < s.size(); ++i)
		if (s[i] == '{') {
			const size_t end = s.find('}', i);
			if (end == std::string_view::npos)
				return {"<invalide>"};
			out.push_back(s.substr(i, end - i + 1));
			i = end;
		} else if (s[i] == '}') {
			return {"<invalide>"};
		}
	return out;
}

struct GlobalState {
	std::filesystem::path directory;
	std::vector<LanguageInfo> languages;
	std::string current;
	std::string source = "fr";
	std::string fallback = "en";
};

GlobalState &State() {
	static GlobalState state;
	return state;
}

bool IsLanguageCode(std::string_view code) {
	if (code.empty() || code.size() > 32)
		return false;
	for (char c : code)
		if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_'))
			return false;
	return true;
}

bool HasJsonFiles(const std::filesystem::path &dir) {
	if (dir.empty())
		return false;
	std::error_code ec;
	if (!std::filesystem::is_directory(dir, ec))
		return false;
	for (const auto &entry : std::filesystem::directory_iterator(dir, ec)) {
		if (ec)
			break;
		std::error_code typeError;
		if (entry.is_regular_file(typeError) && entry.path().extension() == ".json")
			return true;
	}
	return false;
}

std::optional<std::filesystem::path> PickInDirectory(const std::filesystem::path &dir) {
	for (const char *name : {"i18n", "lang"}) {
		const std::filesystem::path candidate = dir / name;
		std::error_code ec;
		if (std::filesystem::is_directory(candidate, ec) && HasJsonFiles(candidate))
			return candidate.lexically_normal();
	}
	return std::nullopt;
}

/// Recherche bornée d'un dossier nommé `appName` contenant `i18n/` ou `lang/`.
std::optional<std::filesystem::path> SearchTree(const std::filesystem::path &root, std::string_view appName, int maxDepth) {
	std::error_code ec;
	if (appName.empty() || !std::filesystem::is_directory(root, ec))
		return std::nullopt;
	struct Entry {
		std::filesystem::path path;
		int depth;
	};
	std::vector<Entry> queue{{root, 0}};
	size_t visited = 0;
	while (!queue.empty() && visited < 4096) {
		const Entry entry = std::move(queue.front());
		queue.erase(queue.begin());
		++visited;
		if (entry.path.filename() == appName)
			if (auto found = PickInDirectory(entry.path))
				return found;
		if (entry.depth >= maxDepth)
			continue;
		std::filesystem::directory_iterator it(entry.path, std::filesystem::directory_options::skip_permission_denied, ec);
		for (; !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
			std::error_code typeError;
			if (!it->is_directory(typeError))
				continue;
			const std::string name = it->path().filename().string();
			if (name == ".git" || name == "build" || name == "node_modules" || name.starts_with('.'))
				continue;
			queue.push_back({it->path(), entry.depth + 1});
		}
	}
	return std::nullopt;
}

std::vector<std::filesystem::path> BaseDirectories(std::span<const std::filesystem::path> searchRoots) {
	std::vector<std::filesystem::path> bases;
	auto addChain = [&](std::filesystem::path dir) {
		if (dir.empty())
			return;
		std::error_code ec;
		dir = std::filesystem::weakly_canonical(dir, ec);
		if (ec)
			dir = dir.lexically_normal();
		for (int depth = 0; depth < 10 && !dir.empty(); ++depth) {
			if (std::find(bases.begin(), bases.end(), dir) == bases.end())
				bases.push_back(dir);
			const std::filesystem::path parent = dir.parent_path();
			if (parent == dir)
				break;
			dir = parent;
		}
	};
	for (const auto &root : searchRoots)
		addChain(root);
	std::error_code ec;
	addChain(std::filesystem::current_path(ec));
	addChain(ExecutableDirectory());
	return bases;
}

std::optional<std::filesystem::path> FindInBase(const std::filesystem::path &base, std::string_view appName) {
	if (appName.empty()) {
		if (auto found = PickInDirectory(base))
			return found;
		return std::nullopt;
	}
	const std::filesystem::path app(appName);
	if (!base.filename().empty() && base.filename() == app.filename())
		if (auto found = PickInDirectory(base))
			return found;
	for (const std::filesystem::path &candidate :
		 {base / app, base / "apps" / app, base / "games" / app, base / "examples" / app, base / "share" / "apps-lib" / app,
		  base / "share" / app}) {
		if (auto found = PickInDirectory(candidate))
			return found;
	}
	if (!base.filename().empty() && base.filename() == "bin")
		if (auto found = PickInDirectory(base.parent_path() / "share" / "apps-lib" / app))
			return found;
	return std::nullopt;
}

bool FileExists(const std::filesystem::path &path) {
	std::error_code ec;
	return std::filesystem::is_regular_file(path, ec);
}

} // namespace

std::string LanguageName(std::string_view code) {
	const std::string_view primary = code.substr(0, code.find_first_of("-_"));
	static constexpr std::pair<std::string_view, std::string_view> kNames[] = {
		{"fr", "Français"}, {"en", "English"}, {"de", "Deutsch"}, {"es", "Español"},
		{"it", "Italiano"}, {"pt", "Português"}, {"nl", "Nederlands"}, {"ja", "日本語"},
		{"zh", "简体中文"}, {"ko", "한국어"}, {"ru", "Русский"}, {"pl", "Polski"},
		{"ar", "العربية"}, {"tr", "Türkçe"}, {"sv", "Svenska"}, {"uk", "Українська"},
	};
	for (const auto &[key, name] : kNames)
		if (primary == key)
			return std::string(name);
	return std::string(code);
}

Result<size_t, std::string> Translator::LoadJson(std::string_view json) {
	auto parsed = ParseCatalog(json);
	if (parsed.IsError())
		return Err(parsed.Error());
	ParsedCatalog &catalog = parsed.Value();
	m_table = std::move(catalog.entries);
	m_locale = catalog.locale;
	m_language = catalog.language.empty() ? m_locale : catalog.language;
	++m_version;
	return Ok(m_table.size());
}

Result<size_t, std::string> Translator::LoadFile(const std::filesystem::path &path) {
	std::string text;
	if (auto read = ReadJsonFile(path, text); read.IsError())
		return Err(read.Error());
	auto result = LoadJson(text);
	if (result.IsError())
		return Err(path.string() + " : " + result.Error());
	return result;
}

Result<size_t, std::string> Translator::MergeJson(std::string_view json) {
	auto parsed = ParseCatalog(json);
	if (parsed.IsError())
		return Err(parsed.Error());
	ParsedCatalog &catalog = parsed.Value();
	for (auto &[key, value] : catalog.entries)
		m_table[key] = std::move(value);
	if (!catalog.language.empty())
		m_language = catalog.language;
	if (!catalog.locale.empty())
		m_locale = catalog.locale;
	++m_version;
	return Ok(catalog.entries.size());
}

Result<size_t, std::string> Translator::MergeFile(const std::filesystem::path &path) {
	std::string text;
	if (auto read = ReadJsonFile(path, text); read.IsError())
		return Err(read.Error());
	auto result = MergeJson(text);
	if (result.IsError())
		return Err(path.string() + " : " + result.Error());
	return result;
}

void Translator::SetLocale(std::string locale, std::string language) {
	m_locale = std::move(locale);
	m_language = language.empty() ? LanguageName(m_locale) : std::move(language);
	++m_version;
}

Translator &I18n() noexcept {
	static Translator translator;
	return translator;
}

std::string_view Tr(std::string_view key) { return I18n().Tr(key); }

std::vector<std::string> SystemLanguages() {
	std::vector<std::string> out;
	auto add = [&](const char *raw) {
		if (!raw || !*raw)
			return;
		const std::string code = NormalizeLocale(raw);
		if (!code.empty() && code != "C" && code != "POSIX" &&
			std::find(out.begin(), out.end(), code) == out.end())
			out.push_back(code);
	};
	if (const char *list = std::getenv("LANGUAGE")) {
		std::string_view view(list);
		while (!view.empty()) {
			const size_t colon = view.find(':');
			const std::string item(view.substr(0, colon));
			add(item.c_str());
			view = colon == std::string_view::npos ? std::string_view() : view.substr(colon + 1);
		}
	}
	add(std::getenv("LC_ALL"));
	add(std::getenv("LC_MESSAGES"));
	add(std::getenv("LANG"));
	return out;
}

std::string_view PickLanguage(std::span<const std::string> preferred, std::span<const LanguageInfo> available, std::string_view fallback) noexcept {
	for (const std::string &p : preferred) {
		const std::string_view code(p);
		const std::string_view language = code.substr(0, std::min(code.find_first_of("-_"), code.size()));
		for (const LanguageInfo &l : available)
			if (code == l.code)
				return l.code;
		for (const LanguageInfo &l : available)
			if (language == l.code || language == std::string_view(l.code).substr(0, l.code.find('-')))
				return l.code;
	}
	for (const LanguageInfo &l : available)
		if (l.code == fallback)
			return l.code;
	return available.empty() ? fallback : std::string_view(available.front().code);
}

size_t LanguageIndex(std::span<const LanguageInfo> available, std::string_view code) noexcept {
	for (size_t i = 0; i < available.size(); ++i)
		if (available[i].code == code)
			return i;
	return 0;
}

std::filesystem::path ExecutableDirectory() {
#if defined(_WIN32)
	char buffer[MAX_PATH] = {};
	if (GetModuleFileNameA(nullptr, buffer, MAX_PATH) > 0) {
		std::error_code ec;
		return std::filesystem::weakly_canonical(std::filesystem::path(buffer), ec).parent_path();
	}
#elif defined(__APPLE__)
	uint32_t size = 0;
	_NSGetExecutablePath(nullptr, &size);
	if (size > 0) {
		std::string path(size, '\0');
		if (_NSGetExecutablePath(path.data(), &size) == 0) {
			path.resize(std::strlen(path.c_str()));
			std::error_code ec;
			return std::filesystem::weakly_canonical(std::filesystem::path(path), ec).parent_path();
		}
	}
#else
	std::error_code ec;
	const std::filesystem::path exe = std::filesystem::read_symlink("/proc/self/exe", ec);
	if (!ec && !exe.empty())
		return exe.parent_path();
#endif
	return {};
}

std::vector<std::filesystem::path> LanguageFiles(const std::filesystem::path &directory) {
	std::vector<std::filesystem::path> files;
	std::error_code ec;
	if (directory.empty() || !std::filesystem::is_directory(directory, ec))
		return files;
	for (const auto &entry : std::filesystem::directory_iterator(directory, ec)) {
		if (ec)
			break;
		std::error_code typeError;
		if (!entry.is_regular_file(typeError) || entry.path().extension() != ".json")
			continue;
		const std::string code = entry.path().stem().string();
		if (code.empty() || code == "index" || code == "languages" || code == "meta")
			continue;
		if (!IsLanguageCode(code))
			continue;
		files.push_back(entry.path());
	}
	std::ranges::sort(files, [](const auto &a, const auto &b) { return a.stem().string() < b.stem().string(); });
	return files;
}

std::vector<LanguageInfo> DiscoverLanguages(const std::filesystem::path &directory, std::string_view source) {
	std::vector<LanguageInfo> out;
	for (const std::filesystem::path &file : LanguageFiles(directory)) {
		LanguageInfo info;
		info.code = file.stem().string();
		std::string text;
		std::string name;
		if (auto read = ReadJsonFile(file, text); read.IsOk()) {
			if (auto parsed = ParseCatalog(text); parsed.IsOk())
				name = parsed.Value().language;
		}
		info.name = name.empty() ? LanguageName(info.code) : std::move(name);
		out.push_back(std::move(info));
	}
	std::ranges::sort(out, [&](const LanguageInfo &a, const LanguageInfo &b) {
		const bool as = a.code == source, bs = b.code == source;
		if (as != bs)
			return as;
		return a.code < b.code;
	});
	return out;
}

std::filesystem::path FindDirectory(std::string_view appName, std::span<const std::filesystem::path> searchRoots) {
	for (const std::filesystem::path &base : BaseDirectories(searchRoots)) {
		if (auto found = FindInBase(base, appName))
			return *found;
		if (auto found = SearchTree(base, appName, 3))
			return *found;
	}
	return {};
}

bool LoadLanguage(std::string_view code, const std::filesystem::path &directory, std::string_view source) {
	if (!IsLanguageCode(code))
		return false; // code de langue, jamais un chemin
	const std::filesystem::path target = directory / (std::string(code) + ".json");
	if (!FileExists(target)) {
		// Ancien comportement : langue des sources sans fichier = textes du code (table vide).
		if (!source.empty() && code == source) {
			I18n().Clear();
			State().current.clear();
			return true;
		}
		return false;
	}
	Translator loaded;
	if (!source.empty() && source != code) {
		const std::filesystem::path sourcePath = directory / (std::string(source) + ".json");
		if (FileExists(sourcePath))
			(void)loaded.LoadFile(sourcePath); // repli : les clés absentes restent dans la langue des sources
	}
	if (auto result = loaded.MergeFile(target); result.IsError())
		return false;
	const std::string language = loaded.Language().empty() ? LanguageName(code) : loaded.Language();
	loaded.SetLocale(std::string(code), language);
	I18n() = std::move(loaded);
	State().current = std::string(code);
	State().directory = directory;
	State().languages = DiscoverLanguages(directory, source.empty() ? "fr" : std::string(source));
	State().source = std::string(source);
	return true;
}

std::string_view CurrentLanguage(std::string_view source) noexcept {
	return State().current.empty() ? source : std::string_view(State().current);
}

SetupResult Setup(const SetupOptions &options) {
	SetupResult result;
	std::filesystem::path directory = options.directory;
	if (directory.empty())
		directory = FindDirectory(options.appName, options.searchRoots);
	if (directory.empty())
		return result;
	result.languages = DiscoverLanguages(directory, options.source);
	if (result.languages.empty())
		return result;
	std::vector<std::string> preferred = options.preferred;
	if (preferred.empty() && options.language.empty())
		preferred = SystemLanguages();
	std::string requested = options.language;
	if (requested.empty()) {
		const std::string fallback = !options.fallback.empty() ? options.fallback : options.source;
		requested = std::string(PickLanguage(preferred, result.languages, fallback));
	}
	std::vector<std::string> candidates = {requested, options.fallback, options.source};
	for (const LanguageInfo &l : result.languages)
		candidates.push_back(l.code);
	std::string chosen;
	for (const std::string &code : candidates) {
		if (code.empty())
			continue;
		if (!FileExists(directory / (code + ".json")))
			continue;
		if (LoadLanguage(code, directory, options.source)) {
			chosen = code;
			break;
		}
	}
	if (chosen.empty())
		return result;
	State().directory = directory;
	State().languages = result.languages;
	State().source = options.source;
	State().fallback = options.fallback;
	State().current = chosen;
	result.ok = true;
	result.directory = std::move(directory);
	result.language = chosen;
	return result;
}

const std::filesystem::path &LanguageDirectory() noexcept { return State().directory; }
const std::vector<LanguageInfo> &Languages() noexcept { return State().languages; }

bool SamePlaceholders(std::string_view source, std::string_view translated) { return Fields(source) == Fields(translated); }

std::string FmtArg(std::string_view key, std::string_view argument) {
	std::string pattern(Tr(key));
	if (const size_t at = pattern.find("{}"); at != std::string::npos)
		pattern.replace(at, 2, argument);
	return pattern;
}

std::string TrArg(std::string_view source, std::string_view argument) {
	std::string pattern(Tr(source));
	if (source.find('{') != std::string_view::npos && !SamePlaceholders(source, pattern))
		pattern = std::string(source);
	if (const size_t at = pattern.find("{}"); at != std::string::npos)
		pattern.replace(at, 2, argument);
	return pattern;
}

TrList::TrList(std::span<const std::string_view> source) {
	storage.reserve(source.size());
	for (std::string_view f : source)
		storage.emplace_back(Tr(f));
	views.assign(storage.begin(), storage.end());
}

} // namespace i18n
