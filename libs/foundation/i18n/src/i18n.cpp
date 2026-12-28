// Définitions de i18n/i18n.hpp — traducteur global, catalogues JSON, découverte du dossier i18n/lang.
#include "i18n/i18n.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <system_error>

#include <core/log.hpp>
#include <core/string.hpp>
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
	Table entries;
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

/// Champs d'un motif, « numéro:format », triés ; nullopt si le motif est mal formé (accolade
/// seule, numéros mêlés à des champs automatiques). « {{ » et « }} » sont du texte.
std::optional<std::vector<std::string>> Fields(std::string_view s) {
	std::vector<std::string> out;
	size_t automatic = 0, numbered = 0;
	for (size_t i = 0; i < s.size(); ++i) {
		if (s[i] != '{' && s[i] != '}')
			continue;
		if (i + 1 < s.size() && s[i + 1] == s[i]) {
			++i;
			continue;
		}
		const size_t end = s[i] == '{' ? s.find('}', i) : std::string_view::npos;
		if (end == std::string_view::npos)
			return std::nullopt;
		const std::string_view field = s.substr(i + 1, end - i - 1);
		const std::string_view index = field.substr(0, field.find(':'));
		if (field.find('{') != std::string_view::npos || !std::ranges::all_of(index, [](char c) { return c >= '0' && c <= '9'; }))
			return std::nullopt;
		std::string normalized = index.empty() ? std::to_string(automatic) : std::string(index);
		++(index.empty() ? automatic : numbered);
		normalized += field.substr(index.size());
		out.push_back(std::move(normalized));
		i = end;
	}
	if (automatic && numbered)
		return std::nullopt;
	std::ranges::sort(out);
	return out;
}

std::string_view Primary(std::string_view code) noexcept { return code.substr(0, code.find_first_of("-_")); }

/// Conventions d'écriture d'une langue (extrait du CLDR).
struct LocaleFormat {
	std::string_view language, decimal, group, percent;
	enum class Date : uint8_t { DayFirst, MonthFirst, YearFirst } date;
	char dateSeparator;
	bool twelveHours;
};
constexpr LocaleFormat kFormats[] = {
	{"en", ".", ",", "%", LocaleFormat::Date::MonthFirst, '/', true},
	{"fr", ",", "\u202F", "\u00A0%", LocaleFormat::Date::DayFirst, '/', false},
	{"ja", ".", ",", "%", LocaleFormat::Date::YearFirst, '/', false},
	{"zh", ".", ",", "%", LocaleFormat::Date::YearFirst, '/', false},
	{"de", ",", ".", "\u00A0%", LocaleFormat::Date::DayFirst, '.', false},
	{"es", ",", ".", "\u00A0%", LocaleFormat::Date::DayFirst, '/', false},
	{"it", ",", ".", "%", LocaleFormat::Date::DayFirst, '/', false},
	{"nl", ",", ".", "%", LocaleFormat::Date::DayFirst, '-', false},
	{"pt", ",", ".", "%", LocaleFormat::Date::DayFirst, '/', false},
};

struct GlobalState {
	std::filesystem::path directory;
	std::vector<LanguageInfo> languages;
	std::string current;
	std::string source = "fr";
	std::string fallback = "en";
	std::vector<std::filesystem::path> overlays;
};

struct MissingState {
	std::mutex mutex;
	std::set<std::string, std::less<>> keys;
};
MissingState &Missing() {
	static MissingState state;
	return state;
}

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

bool ValidLanguageCode(std::string_view code) noexcept { return IsLanguageCode(code); }

std::span<const KnownLanguage> KnownLanguages() noexcept {
	static constexpr KnownLanguage kNames[] = {
		{"fr", "Français"}, {"en", "English"}, {"es", "Español"}, {"de", "Deutsch"}, {"it", "Italiano"},
		{"pt", "Português"}, {"pt-BR", "Português (Brasil)"}, {"nl", "Nederlands"}, {"pl", "Polski"}, {"cs", "Čeština"},
		{"sk", "Slovenčina"}, {"hu", "Magyar"}, {"ro", "Română"}, {"hr", "Hrvatski"}, {"sl", "Slovenščina"},
		{"lt", "Lietuvių"}, {"lv", "Latviešu"}, {"et", "Eesti"}, {"sv", "Svenska"}, {"da", "Dansk"},
		{"nb", "Norsk bokmål"}, {"fi", "Suomi"}, {"is", "Íslenska"}, {"ga", "Gaeilge"}, {"br", "Brezhoneg"},
		{"oc", "Occitan"}, {"ca", "Català"}, {"gl", "Galego"}, {"eu", "Euskara"}, {"eo", "Esperanto"},
		{"tr", "Türkçe"}, {"vi", "Tiếng Việt"}, {"id", "Bahasa Indonesia"}, {"sw", "Kiswahili"}, {"el", "Ελληνικά"},
		{"ru", "Русский"}, {"uk", "Українська"}, {"bg", "Български"}, {"sr", "Српски"}, {"ja", "日本語"},
		{"zh-CN", "简体中文"}, {"zh-TW", "繁體中文"}, {"zh", "简体中文"}, {"ko", "한국어"}, {"ar", "العربية"},
	};
	return kNames;
}

std::string LanguageName(std::string_view code) {
	const std::string_view primary = code.substr(0, code.find_first_of("-_"));
	for (const std::string_view wanted : {code, primary})
		if (const auto it = std::ranges::find(KnownLanguages(), wanted, &KnownLanguage::code); it != KnownLanguages().end())
			return std::string(it->name);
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

std::string_view Tr(std::string_view key) {
	if (const std::string *found = I18n().Find(key))
		return *found;
	if (I18n().Size() > 0 && LooksLikeKey(key)) {
		MissingState &missing = Missing();
		std::scoped_lock lock(missing.mutex);
		if (!missing.keys.contains(key)) {
			missing.keys.emplace(key);
			core::log::Warn("traduction absente : « {} »", key);
		}
	}
	return key;
}

std::vector<std::string> MissingKeys() {
	MissingState &missing = Missing();
	std::scoped_lock lock(missing.mutex);
	return {missing.keys.begin(), missing.keys.end()};
}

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

/// Fichiers de langue des dossiers, un par code : le premier dossier qui l'a l'emporte.
static std::vector<std::filesystem::path> LanguageFilesOf(const std::filesystem::path &directory, std::span<const std::filesystem::path> overlays) {
	std::vector<std::filesystem::path> files = LanguageFiles(directory);
	for (const std::filesystem::path &overlay : overlays)
		for (std::filesystem::path &file : LanguageFiles(overlay))
			if (std::ranges::none_of(files, [&](const auto &f) { return f.stem() == file.stem(); }))
				files.push_back(std::move(file));
	return files;
}

std::vector<LanguageInfo> DiscoverLanguages(const std::filesystem::path &directory, std::string_view source, std::span<const std::filesystem::path> overlays) {
	std::vector<LanguageInfo> out;
	for (const std::filesystem::path &file : LanguageFilesOf(directory, overlays)) {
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

std::string PseudoLocalize(std::string_view text) {
	static constexpr std::pair<char, std::string_view> kAccents[] = {
		{'a', "á"}, {'e', "ê"}, {'i', "ï"}, {'o', "ö"}, {'u', "ù"}, {'c', "ç"}, {'n', "ñ"}, {'y', "ÿ"}, {'A', "Å"}, {'E', "É"}, {'I', "Î"}, {'O', "Ø"}, {'U', "Û"},
	};
	static constexpr std::string_view kFiller[] = {"世", "界", "あ", "漢"};
	std::string out = "[";
	size_t letters = 0;
	for (size_t i = 0; i < text.size(); ++i) {
		if (text[i] == '{') { // champ : copié tel quel
			const size_t end = std::min(text.find('}', i), text.size() - 1);
			out += text.substr(i, end - i + 1);
			i = end;
			continue;
		}
		const auto accent = std::ranges::find(kAccents, text[i], &std::pair<char, std::string_view>::first);
		if (accent != std::end(kAccents))
			out += accent->second;
		else
			out += text[i];
		letters += (static_cast<unsigned char>(text[i]) & 0xC0) != 0x80;
	}
	for (size_t i = 0; i < (letters * 2 + 4) / 5; ++i) // environ 40 % de plus, un idéogramme sur quatre
		out += i % 4 == 3 ? kFiller[(i / 4) % std::size(kFiller)] : std::string_view("~");
	return out + "]";
}

Catalog BuildCatalog(CatalogRequest request) {
	Catalog catalog;
	const bool pseudo = request.code == kPseudoLanguage;
	if (!IsLanguageCode(request.code)) // code de langue, jamais un chemin
		return catalog;
	Table table;
	std::string language, languageCode;
	const auto merge = [&](const std::filesystem::path &directory, std::string_view code) {
		const std::filesystem::path path = directory / (std::string(code) + ".json");
		if (!FileExists(path))
			return false;
		std::string text;
		if (auto read = ReadJsonFile(path, text); read.IsError()) {
			catalog.problems.push_back(read.Error());
			return false;
		}
		auto parsed = ParseCatalog(text);
		if (parsed.IsError()) {
			catalog.problems.push_back(path.string() + " : " + parsed.Error());
			return false;
		}
		for (auto &[key, value] : parsed.Value().entries) {
			const auto [slot, inserted] = table.try_emplace(key, std::move(value));
			if (inserted)
				continue;
			if (SamePlaceholders(slot->second, value))
				slot->second = std::move(value);
			else
				catalog.problems.push_back(std::format("{} : champs différents pour « {} »", path.string(), key));
		}
		if (directory == request.directory || language.empty() || code != languageCode) {
			language = parsed.Value().language;
			languageCode = code;
		}
		return true;
	};
	std::vector<std::string> layers;
	for (const std::string &code : {request.source, request.fallback, pseudo ? std::string() : request.code})
		if (!code.empty() && std::ranges::find(layers, code) == layers.end())
			layers.push_back(code);
	if (!pseudo) { // la langue demandée passe en dernier, même si c'est la source ou le repli
		std::erase(layers, request.code);
		layers.push_back(request.code);
	}
	bool found = false;
	for (const std::string &code : layers) {
		found = false; // seule compte la langue demandée, lue en dernier
		for (const std::filesystem::path &overlay : request.overlays)
			found = merge(overlay, code) || found; // une langue peut venir d'un plugin seul
		found = merge(request.directory, code) || found;
	}
	catalog.ok = found;
	if (pseudo) {
		catalog.ok = !table.empty();
		for (auto &[key, value] : table)
			value = PseudoLocalize(value);
	}
	for (auto &[key, value] : table)
		catalog.translator.Add(key, std::move(value));
	catalog.translator.SetLocale(request.code, pseudo ? "[Pséudö]" : language);
	catalog.request = std::move(request);
	return catalog;
}

bool InstallCatalog(Catalog &&catalog) {
	for (const std::string &problem : catalog.problems)
		core::log::Warn("traductions : {}", problem);
	if (!catalog.ok)
		return false;
	const uint64_t previous = I18n().Version();
	I18n() = std::move(catalog.translator);
	I18n().AdvanceVersion(previous);
	{
		MissingState &missing = Missing();
		std::scoped_lock lock(missing.mutex);
		missing.keys.clear();
	}
	GlobalState &state = State();
	const CatalogRequest &request = catalog.request;
	const std::string_view source = request.source.empty() ? std::string_view("fr") : std::string_view(request.source);
	const auto files = LanguageFilesOf(request.directory, request.overlays);
	if (state.directory != request.directory || state.languages.size() != files.size() ||
		!std::ranges::all_of(files, [&](const auto &f) { return std::ranges::contains(state.languages, f.stem().string(), &LanguageInfo::code); }))
		state.languages = DiscoverLanguages(request.directory, source, request.overlays);
	state.current = request.code;
	state.directory = request.directory;
	state.source = request.source;
	state.fallback = request.fallback;
	return true;
}

CatalogRequest RequestFor(std::string_view code) {
	const GlobalState &state = State();
	return {std::string(code), state.source, state.fallback, state.directory, state.overlays};
}

void SetOverlayDirectories(std::vector<std::filesystem::path> directories) { State().overlays = std::move(directories); }

bool LoadLanguage(std::string_view code, const std::filesystem::path &directory, std::string_view source) {
	// Langue des sources sans fichier = textes du code (table vide).
	if (!source.empty() && code == source && !FileExists(directory / (std::string(code) + ".json"))) {
		I18n().Clear();
		State().current.clear();
		return true;
	}
	CatalogRequest request = RequestFor(code);
	request.directory = directory;
	request.source = std::string(source);
	return InstallCatalog(BuildCatalog(std::move(request)));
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
	State().fallback = options.fallback;
	std::string chosen;
	for (const std::string &code : candidates) {
		if (code.empty())
			continue;
		if (code != kPseudoLanguage && !FileExists(directory / (code + ".json")))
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
	State().current = chosen;
	result.ok = true;
	result.directory = std::move(directory);
	result.language = chosen;
	return result;
}

const std::filesystem::path &LanguageDirectory() noexcept { return State().directory; }
const std::vector<LanguageInfo> &Languages() noexcept { return State().languages; }

bool SamePlaceholders(std::string_view source, std::string_view translated) {
	if (source.find_first_of("{}") == std::string_view::npos && translated.find_first_of("{}") == std::string_view::npos)
		return true;
	const auto a = Fields(source), b = Fields(translated);
	return a && b && *a == *b;
}

// ── Pluriels et formats ───────────────────────────────────────────────────────

std::string_view PluralCategory(std::string_view language, int64_t n) noexcept {
	const std::string_view l = Primary(language);
	const uint64_t v = n < 0 ? uint64_t(0) - uint64_t(n) : uint64_t(n);
	if (l == "ja" || l == "zh" || l == "ko")
		return "other";
	if (l == "ru" || l == "uk") {
		if (v % 10 == 1 && v % 100 != 11)
			return "one";
		return v % 10 >= 2 && v % 10 <= 4 && (v % 100 < 12 || v % 100 > 14) ? "few" : "many";
	}
	if (l == "pl") {
		if (v == 1)
			return "one";
		return v % 10 >= 2 && v % 10 <= 4 && (v % 100 < 12 || v % 100 > 14) ? "few" : "many";
	}
	const bool zeroIsSingular = l == "fr" || l == "pt";
	if (v == 1 || (v == 0 && zeroIsSingular))
		return "one";
	if (v != 0 && v % 1'000'000 == 0 && (l == "fr" || l == "es" || l == "it" || l == "pt"))
		return "many"; // « un million de mondes »
	return "other";
}

std::string_view PluralPattern(std::string_view key, int64_t n) {
	std::string full = std::format("{}.{}", key, PluralCategory(CurrentLanguage(), n));
	if (const std::string *found = I18n().Find(full))
		return *found;
	full = std::format("{}.other", key);
	if (const std::string *found = I18n().Find(full))
		return *found;
	return Tr(key);
}

namespace {
const LocaleFormat &CurrentFormat() noexcept {
	const auto it = std::ranges::find(kFormats, Primary(CurrentLanguage()), &LocaleFormat::language);
	return it != std::end(kFormats) ? *it : kFormats[0];
}
} // namespace

std::string FormatNumber(double value, int decimals) {
	const LocaleFormat &format = CurrentFormat();
	const std::string digits = std::format("{:.{}f}", value, std::clamp(decimals, 0, 12));
	const size_t start = digits.starts_with('-') ? 1 : 0;
	const size_t end = std::min(digits.find('.'), digits.size());
	if (end - start > 0 && !std::isdigit(static_cast<unsigned char>(digits[start])))
		return digits; // inf, nan
	std::string out(digits, 0, start);
	for (size_t i = start; i < end; ++i) {
		if (i > start && (end - i) % 3 == 0)
			out += format.group;
		out += digits[i];
	}
	if (end < digits.size()) {
		out += format.decimal;
		out += std::string_view(digits).substr(end + 1);
	}
	return out;
}

std::string FormatPercent(double ratio, int decimals) { return FormatNumber(ratio * 100.0, decimals) + std::string(CurrentFormat().percent); }

std::string FormatBytes(uint64_t bytes) {
	static constexpr std::string_view kUnits[] = {"B", "KB", "MB", "GB", "TB"}, kFrench[] = {"o", "Ko", "Mo", "Go", "To"};
	double value = double(bytes);
	size_t unit = 0;
	for (; value >= 1024.0 && unit + 1 < std::size(kUnits); ++unit)
		value /= 1024.0;
	return FormatNumber(value, unit == 0 || value >= 100.0 ? 0 : 1) + " " + std::string(Primary(CurrentLanguage()) == "fr" ? kFrench[unit] : kUnits[unit]);
}

std::string FormatDate(int year, int month, int day) {
	const LocaleFormat &format = CurrentFormat();
	const char s = format.dateSeparator;
	switch (format.date) {
	case LocaleFormat::Date::MonthFirst: return std::format("{:02}{}{:02}{}{}", month, s, day, s, year);
	case LocaleFormat::Date::YearFirst: return std::format("{}{}{:02}{}{:02}", year, s, month, s, day);
	case LocaleFormat::Date::DayFirst: break;
	}
	return std::format("{:02}{}{:02}{}{}", day, s, month, s, year);
}

std::string FormatTime(int hour, int minute) {
	if (CurrentFormat().twelveHours)
		return std::format("{}:{:02} {}", hour % 12 == 0 ? 12 : hour % 12, minute, hour < 12 ? "AM" : "PM");
	return std::format("{:02}:{:02}", hour, minute);
}

namespace {

/// Un argument selon la précision du champ (« :.1f », « :02 »…) ; tel quel si ce n'est pas un nombre.
std::string FormatField(std::string_view argument, std::string_view spec) {
	if (spec.empty() || argument.empty())
		return std::string(argument);
	const std::string text(argument);
	char *end = nullptr;
	const double value = std::strtod(text.c_str(), &end);
	if (*end != '\0')
		return text;
	const bool zero = spec.starts_with('0');
	int width = 0, precision = -1;
	size_t i = 0;
	for (; i < spec.size() && std::isdigit(static_cast<unsigned char>(spec[i])); ++i)
		width = std::min(width * 10 + (spec[i] - '0'), 32);
	if (i < spec.size() && spec[i] == '.')
		for (precision = 0, ++i; i < spec.size() && std::isdigit(static_cast<unsigned char>(spec[i])); ++i)
			precision = std::min(precision * 10 + (spec[i] - '0'), 12);
	std::string out = precision >= 0 ? std::format("{:.{}f}", value, precision) : text;
	if (out.size() < size_t(width))
		out.insert(zero && out.starts_with('-') ? 1 : 0, size_t(width) - out.size(), zero ? '0' : ' ');
	return out;
}

std::string FillPattern(std::string_view pattern, std::span<const std::string> arguments) {
	std::string out;
	size_t next = 0;
	for (size_t i = 0; i < pattern.size(); ++i) {
		const char c = pattern[i];
		if ((c == '{' || c == '}') && i + 1 < pattern.size() && pattern[i + 1] == c) {
			out += c;
			++i;
			continue;
		}
		const size_t end = c == '{' ? pattern.find('}', i) : std::string_view::npos;
		if (end == std::string_view::npos) {
			out += c;
			continue;
		}
		const std::string_view field = pattern.substr(i + 1, end - i - 1);
		const size_t colon = std::min(field.find(':'), field.size());
		const size_t index = colon > 0 ? size_t(std::strtoul(std::string(field.substr(0, colon)).c_str(), nullptr, 10)) : next++;
		if (index < arguments.size())
			out += FormatField(arguments[index], colon < field.size() ? field.substr(colon + 1) : std::string_view());
		i = end;
	}
	return out;
}

/// Lit jusqu'à la fin du texte, ou jusqu'au séparateur du message englobant.
std::string LocalizeUntil(std::string_view text, size_t &at, int depth) {
	std::string out;
	while (at < text.size()) {
		const char c = text[at];
		if (c == '\x1F' || c == '\x1D') {
			if (depth > 0)
				return out;
			++at; // marque orpheline
			continue;
		}
		++at;
		if (c != '\x1E') {
			out += c;
			continue;
		}
		if (depth >= 16)
			continue;
		const size_t start = at;
		at = std::min(text.find_first_of("\x1D\x1E\x1F", at), text.size());
		const std::string_view key = text.substr(start, at - start);
		std::vector<std::string> arguments;
		while (at < text.size() && text[at] == '\x1F' && arguments.size() < 32) {
			++at;
			arguments.push_back(LocalizeUntil(text, at, depth + 1));
		}
		if (at < text.size() && text[at] == '\x1D')
			++at;
		const bool plural = !arguments.empty() && I18n().Contains(std::string(key) + ".other");
		out += FillPattern(plural ? PluralPattern(key, std::strtoll(arguments[0].c_str(), nullptr, 10)) : Tr(key), arguments);
	}
	return out;
}

} // namespace

std::string Localize(std::string_view text) {
	if (text.find('\x1E') == std::string_view::npos)
		return std::string(text);
	size_t at = 0;
	return LocalizeUntil(text, at, 0);
}

bool LooksLikeKey(std::string_view text) noexcept {
	if (text.empty() || text.front() < 'a' || text.front() > 'z' || text.back() == '.')
		return false;
	bool dot = false;
	for (size_t i = 0; i < text.size(); ++i) {
		const char c = text[i];
		if (c == '.') {
			if (text[i + 1] == '.')
				return false;
			dot = true;
		} else if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '/')) {
			return false;
		}
	}
	return dot;
}

std::string StripControls(std::string_view text) {
	std::string out;
	out.reserve(text.size());
	for (const char c : text)
		if (static_cast<unsigned char>(c) >= 32 || c == '\n' || c == '\t')
			out += c;
	return out;
}

std::string FillFirst(std::string pattern, std::string_view argument) {
	for (const std::string_view field : {std::string_view("{}"), std::string_view("{0}")})
		if (const size_t at = pattern.find(field); at != std::string::npos)
			return pattern.replace(at, field.size(), argument);
	return pattern;
}

std::string FmtArg(std::string_view key, std::string_view argument) { return FillFirst(std::string(Tr(key)), argument); }

std::string TrArg(std::string_view source, std::string_view argument) {
	const std::string_view pattern = Tr(source);
	const bool usable = source.find('{') == std::string_view::npos || SamePlaceholders(source, pattern);
	return FillFirst(std::string(usable ? pattern : source), argument);
}

TrList::TrList(std::span<const std::string_view> source) {
	storage.reserve(source.size());
	for (std::string_view f : source)
		storage.emplace_back(Tr(f));
	views.assign(storage.begin(), storage.end());
}

} // namespace i18n
