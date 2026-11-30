#include "scribe/i18n.hpp"

#include <ui/i18n.hpp>

namespace scribe {

// Langues de Scribe ; le reste (choix, chargement, motifs) est commun : graphics.ui (ui/i18n.hpp).
namespace {

constexpr ui::LanguageInfo kLanguages[] = {{"fr", "Français"}, {"en", "English"},	{"de", "Deutsch"},
										   {"it", "Italiano"}, {"zh", "简体中文"}, {"ja", "日本語"}};

} // namespace

std::span<const LanguageInfo> Languages() noexcept { return kLanguages; }

size_t LanguageIndex(std::string_view code) noexcept { return ui::LanguageIndex(kLanguages, code); }

std::string_view PickLanguage(std::span<const std::string> preferred) noexcept { return ui::PickLanguage(preferred, kLanguages); }

std::vector<std::string> SystemLanguages() { return ui::SystemLanguages(); }

bool LoadLanguage(std::string_view code, const std::filesystem::path &directory) {
	if (code != "fr" && LanguageIndex(code) == 0)
		return false; // langue non proposée par Scribe
	return ui::LoadLanguage(code, directory, "fr");
}

std::string_view CurrentLanguage() noexcept { return ui::CurrentLanguage("fr"); }

std::string Tr(std::string_view french) { return std::string(ui::Tr(french)); }

bool SamePlaceholders(std::string_view french, std::string_view translated) { return ui::SamePlaceholders(french, translated); }

std::string TrArg(std::string_view french, std::string_view argument) { return ui::TrArg(french, argument); }

TrList::TrList(std::span<const std::string_view> french) {
	const ui::TrList list(french);
	storage = list.storage;
	views.assign(storage.begin(), storage.end());
}

} // namespace scribe
