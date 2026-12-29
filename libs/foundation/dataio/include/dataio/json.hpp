#pragma once
/**
 * @file json.hpp
 * @brief Fonctions JSON de commodité sur l'arbre `dataio::Node` : parsage tolérant
 *        (commentaires `//`, `#`, commentaires bloc du C et virgules finales), écriture compacte ou
 *        indentée, lecture/écriture de fichiers, et édition en place de tableaux.
 *
 * Le parsage et l'écriture du texte JSON sont délégués au codec commun
 * `dataio::JsonDocument` (sur l'arbre `dataio::Node` partagé avec les autres formats).
 */
#include <cstdint>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <core/result.hpp>

#include "dataio/documents/json.hpp" // JsonDocument, WriteJsonNode (apporte ParseError)

namespace dataio {

/// Parse `text` en arbre `Node` (tolérant : commentaires, virgules finales).
[[nodiscard]] Result<NodePtr, ParseError> ParseJson(StringView text);
/// Lit un fichier JSON (tolérant).
[[nodiscard]] Result<NodePtr, ParseError> LoadJsonFile(const std::string &path);
/// `indent < 0` : sortie compacte (une ligne).
[[nodiscard]] String WriteJson(const NodePtr &value, int indent = 2);
bool SaveJsonFile(const std::string &path, const NodePtr &value, int indent = 2);

/// Texte `text` amené à valoir `value` en ne réécrivant que ce qui change : commentaires, ordre
/// des clés et mise en forme du reste sont gardés. `nullopt` si `text` n'est pas du JSON.
[[nodiscard]] std::optional<String> UpdateJson(StringView text, const NodePtr &value);

/// Positions [début, fin) des éléments du tableau racine d'un texte JSON
/// (commentaires `//`, `#` et `/* *\/` tolérés) ; vide si la racine n'est pas un tableau.
[[nodiscard]] std::vector<std::pair<size_t, size_t>> JsonArrayElementSpans(StringView text);
/// Remplace l'élément `index` du tableau racine par `value` (JSON), sans toucher au
/// reste du texte (commentaires, mise en forme des autres éléments) ; indentation
/// reprise de l'élément remplacé. `nullopt` si l'élément n'existe pas.
[[nodiscard]] std::optional<String> ReplaceJsonArrayElement(StringView text, size_t index, const NodePtr &value);
/// Ajoute `value` à la fin du tableau racine (même indentation que le dernier élément).
[[nodiscard]] std::optional<String> AppendJsonArrayElement(StringView text, const NodePtr &value);
/// Tableau modifié et position de l'élément écrit.
struct JsonUpsert {
	String text;
	size_t index = 0;
};
/// Remplace l'élément du tableau racine de même champ `id` que `value`, sinon l'ajoute à la fin.
[[nodiscard]] std::optional<JsonUpsert> UpsertJsonArrayElement(StringView text, const NodePtr &value);

/// Lit le champ `key` de `node` dans `value` (booléen, nombre ou texte) ; absent ou d'un autre type : inchangé.
template <typename T> void ReadField(const NodePtr &node, const char *key, T &value) {
	const NodePtr field = node->Get(key);
	if (!field)
		return;
	if constexpr (std::is_same_v<T, bool>)
		value = field->AsBool(value);
	else if constexpr (std::is_integral_v<T>)
		value = static_cast<T>(field->AsInt(static_cast<int64_t>(value)));
	else if constexpr (std::is_floating_point_v<T>)
		value = static_cast<T>(field->AsNumber(static_cast<double>(value)));
	else
		value = std::string(field->AsString(value));
}

} // namespace dataio
