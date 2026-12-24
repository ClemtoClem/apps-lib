#pragma once
/**
 * @file i18n.hpp
 * @brief Traductions de Scribe : enveloppe de `foundation.i18n` (découverte automatique de
 *        `apps/scribe/i18n/<code>.json`, catalogue des langues chargé depuis les fichiers,
 *        clés sémantiques `ui.…`). La langue des sources (`fr`) sert de repli.
 */
#include <cstddef>
#include <filesystem>
#include <format>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <ui/i18n.hpp>

namespace scribe {

using LanguageInfo = i18n::LanguageInfo;

/// Découvre le dossier i18n/ de l'application et charge la langue par défaut (fr) si besoin.
void EnsureI18n() noexcept;
/// Langues découvertes dans apps/scribe/i18n (langue source en tête).
[[nodiscard]] std::span<const LanguageInfo> Languages() noexcept;
/// Indice de la langue `code` (0, la source, si inconnue).
[[nodiscard]] size_t LanguageIndex(std::string_view code) noexcept;
/// Langue proposée la plus proche des préférences ; anglais si aucune ne correspond.
[[nodiscard]] std::string_view PickLanguage(std::span<const std::string> preferred) noexcept;
/// Langues préférées du système (wrapper sdl3).
[[nodiscard]] std::vector<std::string> SystemLanguages();
/// Charge la langue `code` depuis le dossier découvert (ou `directory`) ; faux si absente.
bool LoadLanguage(std::string_view code, const std::filesystem::path &directory = {});
/// Langue chargée (« fr » par défaut).
[[nodiscard]] std::string_view CurrentLanguage() noexcept;

/// Texte traduit d'une clé (repli : la clé).
[[nodiscard]] std::string Tr(std::string_view key);
/// Mêmes accolades que le motif traduit (vérification des catalogues).
[[nodiscard]] bool SamePlaceholders(std::string_view reference, std::string_view translated);
/// Traduit puis formate le motif de la clé.
template <typename... Args> [[nodiscard]] std::string TrF(std::string_view key, Args &&...args) {
	EnsureI18n();
	return i18n::Fmt(key, std::forward<Args>(args)...);
}
/// Traduit puis complète le premier « {} » par `argument`.
[[nodiscard]] std::string TrArg(std::string_view key, std::string_view argument);
/// Traductions d'une liste de clés (vues valides tant que l'objet vit).
struct TrList {
	explicit TrList(std::span<const std::string_view> keys);
	std::vector<std::string> storage;
	std::vector<std::string_view> views;
};

} // namespace scribe
