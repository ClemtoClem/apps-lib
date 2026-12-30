#pragma once
/**
 * @file phrase.hpp
 * @brief Textes produits par le modeleur et l'éditeur, traduits par celui qui les affiche.
 *
 * Le noyau ne connaît pas la langue de l'interface : il rend des clés `sandbox.…` ou des messages
 * `Phrase(clé, arguments…)`, que `i18n::Localize` remplace par le texte au moment de l'affichage. Un
 * message peut en contenir un autre (« Congé : rayon trop grand »).
 */
#include <concepts>
#include <iterator>
#include <string>
#include <string_view>

#include <core/core.hpp>
#include <i18n/i18n.hpp>

namespace sandbox {

/// `text` est-il une clé de ce programme (et non un texte ou un nom donné par l'utilisateur) ?
[[nodiscard]] constexpr bool IsKey(std::string_view text) noexcept {
	return text.starts_with("sandbox.") && text.find_first_of(" /\\:") == std::string_view::npos;
}

namespace detail {
template <typename T> [[nodiscard]] std::string PhraseArg(const T &value) {
	if constexpr (std::convertible_to<const T &, std::string_view>) {
		const std::string_view text(value);
		return IsKey(text) ? i18n::Msg(text) : std::string(text);
	} else {
		return std::format("{}", value);
	}
}
} // namespace detail

/// Message `key` (champs `{}` remplis par `args`) ; un argument qui est une clé est traduit aussi.
template <typename... Args> [[nodiscard]] String Phrase(std::string_view key, const Args &...args) {
	return String(i18n::Msg(key, detail::PhraseArg(args)...));
}

/// Nom donné par défaut à un objet créé, dans la langue en cours. C'est un contenu du document :
/// il ne change plus avec la langue. `fallback` sert sans traductions chargées (outils, tests).
template <typename... Args> [[nodiscard]] String DefaultName(std::string_view key, std::string_view fallback, const Args &...args) {
	const std::string_view known = i18n::Tr(key);
	std::string out;
	std::vformat_to(std::back_inserter(out), known == key ? fallback : known, std::make_format_args(args...));
	return String(out);
}

} // namespace sandbox
