#pragma once
/**
 * @file i18n.hpp
 * @brief Façade historique de `graphics.ui` sur le module `foundation.i18n` : traducteur
 *        global `ui::I18n()`, application automatique aux widgets retenus par leur `Id`,
 *        langues préférées du système via SDL3.
 *
 * Les applications modernes utilisent directement `<i18n/i18n.hpp>` pour découvrir leur
 * dossier `i18n/` ou `lang/` et charger leurs catalogues JSON. Les clés sont des
 * identifiants stables (`"worldsettings.daylen"`) et la langue des sources (`fr.json`)
 * est chargée comme les autres.
 */
#include <cstdint>
#include <filesystem>
#include <format>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <i18n/i18n.hpp>

namespace ui {

using Translator = i18n::Translator;
using LanguageInfo = i18n::LanguageInfo;
using TrList = i18n::TrList;

/// Traducteur global (partagé par les applications).
[[nodiscard]] inline Translator &I18n() noexcept { return i18n::I18n(); }

/// Traduction globale de `key` (repli sur la clé).
[[nodiscard]] inline std::string_view Tr(std::string_view key) { return i18n::Tr(key); }

/// Traduction de `key`, sinon `fallback` (texte des widgets de la bibliothèque, utilisable par une
/// application sans catalogue).
[[nodiscard]] inline std::string TrOr(std::string_view key, std::string_view fallback) {
	const std::string *found = i18n::I18n().Find(key);
	return found ? *found : std::string(fallback);
}

/// Langues préférées du système, dans l'ordre (codes « fr », « en-US »…), via SDL3.
[[nodiscard]] std::vector<std::string> SystemLanguages();
/// Langue de `available` la plus proche des langues `preferred` (pays ignoré) ; `fallback` sinon.
[[nodiscard]] inline std::string_view PickLanguage(std::span<const std::string> preferred, std::span<const LanguageInfo> available,
												   std::string_view fallback = "en") noexcept {
	return i18n::PickLanguage(preferred, available, fallback);
}
/// Indice de `code` dans `available` (0, langue des sources par convention, si inconnu).
[[nodiscard]] inline size_t LanguageIndex(std::span<const LanguageInfo> available, std::string_view code) noexcept {
	return i18n::LanguageIndex(available, code);
}
/// Charge `code` depuis `directory` (voir `i18n::LoadLanguage`).
inline bool LoadLanguage(std::string_view code, const std::filesystem::path &directory, std::string_view source = "fr") {
	return i18n::LoadLanguage(code, directory, source);
}
/// Langue chargée dans le traducteur global (`source` si aucune).
[[nodiscard]] inline std::string_view CurrentLanguage(std::string_view source = "fr") noexcept {
	return i18n::CurrentLanguage(source);
}

/// Configuration automatique : découvre `i18n/` ou `lang/` dans l'arborescence de
/// l'application `appName`, découvre les langues disponibles et charge la mieux adaptée.
[[nodiscard]] inline i18n::SetupResult SetupTranslations(std::string_view appName, std::span<const std::string> preferred = {},
														 std::string_view source = "fr", std::string_view fallback = "en") {
	i18n::SetupOptions options;
	options.appName = std::string(appName);
	options.source = std::string(source);
	options.fallback = std::string(fallback);
	options.preferred.assign(preferred.begin(), preferred.end());
	return i18n::Setup(options);
}

/// Mêmes accolades (« {} », « {:g} »…, dans le même ordre) : une traduction est formatable
/// comme son texte source (le projet est compilé sans exceptions : un motif faux arrêterait tout).
[[nodiscard]] inline bool SamePlaceholders(std::string_view source, std::string_view translated) {
	return i18n::SamePlaceholders(source, translated);
}

/// Texte traduit puis formaté ; une traduction aux accolades différentes retombe sur la source.
template <typename... Args> [[nodiscard]] std::string TrF(std::format_string<Args...> source, Args &&...args) {
	return i18n::TrF(source, std::forward<Args>(args)...);
}

/// Motif choisi à l'exécution avec un seul « {} » : traduit puis complété par `argument`.
[[nodiscard]] inline std::string TrArg(std::string_view source, std::string_view argument) {
	return i18n::TrArg(source, argument);
}

} // namespace ui
