#include "scribe/i18n.hpp"

#include <i18n/i18n.hpp>

namespace scribe {

void EnsureI18n() noexcept {
	if (!i18n::LanguageDirectory().empty())
		return;
	i18n::SetupOptions options;
	options.appName = "scribe";
	options.source = "fr";
	options.fallback = "en";
	options.language = "fr"; // langue des sources par défaut ; l'application choisit ensuite
	(void)i18n::Setup(options);
}

std::span<const LanguageInfo> Languages() noexcept {
	EnsureI18n();
	const auto &languages = i18n::Languages();
	return std::span<const LanguageInfo>(languages.data(), languages.size());
}

size_t LanguageIndex(std::string_view code) noexcept { return i18n::LanguageIndex(Languages(), code); }

std::string_view PickLanguage(std::span<const std::string> preferred) noexcept {
	return i18n::PickLanguage(preferred, Languages(), "en");
}

std::vector<std::string> SystemLanguages() { return ui::SystemLanguages(); }

bool LoadLanguage(std::string_view code, const std::filesystem::path &directory) {
	EnsureI18n();
	const std::filesystem::path dir = directory.empty() ? i18n::LanguageDirectory() : directory;
	return i18n::LoadLanguage(code, dir, "fr");
}

std::string_view CurrentLanguage() noexcept { return i18n::CurrentLanguage("fr"); }

std::string Tr(std::string_view key) {
	EnsureI18n();
	return std::string(i18n::Tr(key));
}

bool SamePlaceholders(std::string_view reference, std::string_view translated) { return i18n::SamePlaceholders(reference, translated); }

std::string TrArg(std::string_view key, std::string_view argument) {
	EnsureI18n();
	return i18n::FmtArg(key, argument);
}

TrList::TrList(std::span<const std::string_view> keys) {
	EnsureI18n();
	storage.reserve(keys.size());
	for (std::string_view key : keys)
		storage.emplace_back(i18n::Tr(key));
	views.assign(storage.begin(), storage.end());
}

} // namespace scribe
