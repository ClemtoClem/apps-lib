#pragma once
/**
 * @file json.hpp
 * @brief Écriture concise d'arbres JSON (`dataio::Node`) pour les réponses d'une API.
 *
 * @code{.cpp}
 * remote::Json reply = remote::Object({{"title", project.title}, {"tempo", 120.5}, {"playing", true}});
 * reply->Set("tracks", remote::List(project.tracks, [](const Track &t) { return remote::Object({{"id", t.id}}); }));
 * @endcode
 */
#include <concepts>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <dataio/json.hpp>

namespace remote {

using Json = dataio::NodePtr;

/// Valeur JSON construite depuis un type courant du C++.
class Value {
public:
	Value(std::nullptr_t) : m_node(dataio::Node::MakeNone()) {}
	Value(Json node) : m_node(node ? std::move(node) : dataio::Node::MakeNone()) {}
	Value(bool v) : m_node(dataio::Node::MakeBool(v)) {}
	template <std::integral T>
		requires(!std::same_as<T, bool>)
	Value(T v) : m_node(dataio::Node::MakeInt(int64_t(v))) {}
	/// Un nombre non fini n'existe pas en JSON : `null`.
	Value(double v);
	/// Arrondi à la précision d'un `float` : « 0.1 », pas « 0.10000000149011612 ».
	Value(float v);
	/// Des octets qui ne sont pas de l'UTF-8 (nom de fichier) sont remplacés : la réponse reste lisible.
	Value(std::string_view v);
	Value(const std::string &v) : Value(std::string_view(v)) {}
	Value(const char *v) : Value(std::string_view(v ? v : "")) {}
	Value(const String &v) : m_node(dataio::Node::MakeString(v)) {}

	[[nodiscard]] const Json &Node() const noexcept { return m_node; }

private:
	Json m_node;
};

using Member = std::pair<std::string_view, Value>;

[[nodiscard]] Json Object(std::initializer_list<Member> members = {});
[[nodiscard]] Json Array(std::initializer_list<Value> items = {});

/// Tableau JSON des éléments de `items`, transformés par `make`.
template <typename Range, typename Make> [[nodiscard]] Json List(const Range &items, Make &&make) {
	Json out = dataio::Node::MakeArray();
	for (const auto &item : items)
		out->Push(Value(make(item)).Node());
	return out;
}

[[nodiscard]] Json Strings(const std::vector<std::string> &items);

/// Ajoute un membre à un objet.
inline void Put(const Json &object, std::string_view key, const Value &value) { object->Set(String(std::string(key)), value.Node()); }

/// Texte compact, sur une ligne.
[[nodiscard]] std::string Compact(const Json &value);

} // namespace remote
