// Progression d'un jeu à niveaux et langue au lancement.
#include "gamekit/progress.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <fstream>
#include <iterator>
#include <system_error>

#include <core/log.hpp>
#include <i18n/i18n.hpp>
#include <sdl3/io/filesystem.hpp>
#include <ui/i18n.hpp>

namespace gamekit {

int IntOr(std::string_view text, int fallback) noexcept {
	int result = fallback;
	const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result);
	return parsed.ec == std::errc{} ? result : fallback;
}

std::string FormatTime(float seconds) {
	const int total = std::max(0, int(seconds));
	return std::format("{:02d}:{:02d}", total / 60, total % 60);
}

// ── Progression ─────────────────────────────────────────────────────────────

std::filesystem::path Progress::DefaultPath(std::string_view appName) {
	const std::string dir(sdl3::filesystem::AppDataDir(std::string(appName).c_str()).CStr());
	return std::filesystem::path(dir) / "save.txt";
}

Progress Progress::Load(const std::filesystem::path &path, int levelCount) {
	Progress p;
	std::ifstream file(path);
	if (!file)
		return p;
	p.exists = true;
	std::string line;
	while (std::getline(file, line)) {
		const size_t eq = line.find('=');
		if (eq == std::string::npos)
			continue;
		const std::string key = line.substr(0, eq);
		const int value = IntOr(std::string_view(line).substr(eq + 1), 0);
		if (key == "progress")
			p.started = value != 0;
		else if (key == "level")
			p.level = std::clamp(value, 0, std::max(0, levelCount - 1));
		else if (key == "score")
			p.score = std::max(0, value);
		else if (key == "quality")
			p.quality = std::clamp(value, 0, 2);
		else if (key == "language") {
			// Ancien format : rang dans l'ordre historique ; aujourd'hui, un code.
			static constexpr std::string_view kLegacy[] = {"fr", "en", "de", "es", "it", "nl"};
			std::string code = line.substr(eq + 1);
			code.erase(0, code.find_first_not_of(' '));
			if (const int rank = IntOr(code, -1); rank >= 0 && rank < int(std::size(kLegacy)))
				code = kLegacy[size_t(rank)];
			p.language = std::move(code);
		}
	}
	return p;
}

bool Progress::Save(const std::filesystem::path &path) {
	std::error_code ec;
	std::filesystem::create_directories(path.parent_path(), ec);
	std::ofstream file(path, std::ios::trunc);
	file << "level=" << level << "\nscore=" << score << "\nprogress=" << (started ? 1 : 0) << "\nlanguage=" << language << "\nquality=" << quality << '\n';
	if (!file.flush()) {
		core::log::Warn("sauvegarde impossible : {}", path.string());
		return false;
	}
	return exists = true;
}

// ── Langue ──────────────────────────────────────────────────────────────────

LanguageChoice LanguageChoice::Parse(std::string_view value) {
	LanguageChoice choice;
	int number = 0;
	const auto parsed = std::from_chars(value.data(), value.data() + value.size(), number);
	if (parsed.ec == std::errc() && parsed.ptr == value.data() + value.size())
		choice.index = number;
	else
		choice.code = std::string(value);
	return choice;
}

size_t SetupLanguage(std::string_view appName, const std::string &saved, const LanguageChoice &asked) {
	i18n::SetupOptions setup;
	setup.appName = std::string(appName);
	setup.source = "fr";
	setup.fallback = "en";
	setup.preferred = ui::SystemLanguages();
	(void)i18n::Setup(setup);
	std::string wanted = saved;
	if (!asked.code.empty())
		wanted = asked.code;
	else if (asked.index >= 0)
		wanted = asked.index < int(i18n::Languages().size()) ? i18n::Languages()[size_t(asked.index)].code : std::string();
	if (!wanted.empty() && wanted != i18n::CurrentLanguage())
		(void)i18n::LoadLanguage(wanted, i18n::LanguageDirectory(), "fr");
	return i18n::LanguageIndex(i18n::Languages(), i18n::CurrentLanguage());
}

size_t CycleLanguage(size_t current, int delta) {
	const auto &languages = i18n::Languages();
	if (languages.empty())
		return current;
	const int count = int(languages.size());
	const size_t next = size_t(((int(current) + delta) % count + count) % count);
	return i18n::LoadLanguage(languages[next].code, i18n::LanguageDirectory(), "fr") ? next : current;
}

} // namespace gamekit
