#pragma once
/// @file text_break.hpp
/// @brief Points de coupure d'un texte UTF-8 : espaces, écritures sans espaces (chinois,
///        japonais) avec leurs interdits de début et de fin de ligne (kinsoku), troncature
///        qui ne casse jamais un caractère.
#include <cstddef>
#include <string>
#include <string_view>

namespace unicode {

/// Caractère d'une écriture coupée entre deux caractères quelconques (idéogrammes, kana,
/// ponctuation et formes pleine largeur). Le coréen, écrit avec des espaces, n'en fait pas partie.
[[nodiscard]] bool IsCjk(char32_t cp) noexcept;
/// Interdit en début de ligne : ponctuation fermante, petits kana, marque d'allongement…
[[nodiscard]] bool ForbiddenAtLineStart(char32_t cp) noexcept;
/// Interdit en fin de ligne : guillemets et parenthèses ouvrants.
[[nodiscard]] bool ForbiddenAtLineEnd(char32_t cp) noexcept;
/// Coupure permise entre `before` et `after` (hors espaces, traités par l'appelant).
[[nodiscard]] bool CanBreakBetween(char32_t before, char32_t after) noexcept;

/// Fin du segment insécable commençant à `from` : premier espace, saut de ligne ou point de
/// coupure CJK suivant (indice d'octet, `text.size()` au plus). `from` doit être une limite de
/// caractère ; le segment contient au moins un caractère sauf si `text[from]` est un espace.
[[nodiscard]] size_t SegmentEnd(std::string_view text, size_t from) noexcept;

/// Texte pour comparer sans casse ni accents : « Épée » → « epee », « Œuf » → « oeuf ». Les formes
/// pleine chasse deviennent de l'ASCII et les katakana des hiragana.
[[nodiscard]] std::string FoldForSearch(std::string_view text);

/// Nom de fichier ou de dossier sûr : minuscules sans accents, chiffres et tirets (« Île d'été » → « ile-d-ete ») ;
/// `fallback` si rien ne reste.
[[nodiscard]] std::string FileSlug(std::string_view name, std::string_view fallback);

/// Plus grande limite de caractère ≤ `at`.
[[nodiscard]] size_t CharBoundary(std::string_view text, size_t at) noexcept;

} // namespace unicode
