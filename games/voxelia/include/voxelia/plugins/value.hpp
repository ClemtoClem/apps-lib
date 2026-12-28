#pragma once
/**
 * @file value.hpp
 * @brief Valeur dynamique échangée entre le jeu et ses plugins (.so) : évènements, définitions JSON,
 * données sauvegardées, formulaires.
 *
 * Une valeur est nulle, un booléen, un nombre, un texte, une liste, une table ou une fonction. Listes et
 * tables sont partagées (copier une valeur ne copie pas son contenu). Lire une clé absente rend une valeur
 * nulle : `def["gameplay"]["explosion"].Num("radius", 3)` ne plante jamais.
 */
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace voxelia {

class Value;
using List = std::vector<Value>;
using Map = std::map<std::string, Value, std::less<>>;

enum class ValueType : uint8_t { Nil, Bool, Number, Text, Array, Table, Function };

struct Function {
	std::string name;
	std::function<Value(std::span<const Value>)> fn;
};

/// Erreur d'un appel à l'API du jeu ou d'un plugin ; rattrapée à la frontière du plugin.
struct PluginError : std::runtime_error {
	using std::runtime_error::runtime_error;
};

[[noreturn]] inline void Fail(const std::string &message) { throw PluginError(message); }

/// Texte d'un nombre : sans décimales s'il est entier.
[[nodiscard]] inline std::string NumberToString(double d) {
	if (std::isfinite(d) && d == std::floor(d) && std::fabs(d) < 1e15)
		return std::format("{}", static_cast<int64_t>(d));
	return std::format("{}", d);
}

/// Nombre écrit dans un texte (espaces permis autour) ; faux si le texte n'est pas un nombre.
[[nodiscard]] inline bool ParseNumber(std::string_view s, double &out) noexcept {
	while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
		s.remove_prefix(1);
	while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
		s.remove_suffix(1);
	double v = 0;
	const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
	if (s.empty() || ec != std::errc() || end != s.data() + s.size())
		return false;
	out = v;
	return true;
}

class Value {
public:
	Value() noexcept = default;
	Value(std::nullptr_t) noexcept {}
	Value(bool b) noexcept : m_data(b) {}
	Value(double d) noexcept : m_data(d) {}
	Value(float f) noexcept : m_data(static_cast<double>(f)) {}
	Value(int i) noexcept : m_data(static_cast<double>(i)) {}
	Value(unsigned i) noexcept : m_data(static_cast<double>(i)) {}
	Value(int64_t i) noexcept : m_data(static_cast<double>(i)) {}
	Value(uint64_t i) noexcept : m_data(static_cast<double>(i)) {}
	Value(const char *s) : Value(std::string(s ? s : "")) {}
	Value(std::string s) : m_data(std::make_shared<const std::string>(std::move(s))) {}
	Value(std::string_view s) : Value(std::string(s)) {}
	Value(List l) : m_data(std::make_shared<List>(std::move(l))) {}
	Value(Map m) : m_data(std::make_shared<Map>(std::move(m))) {}
	Value(Function f) : m_data(std::make_shared<const Function>(std::move(f))) {}
	template <typename T> Value(const T *) = delete; // un pointeur n'est pas un booléen

	[[nodiscard]] ValueType Type() const noexcept { return static_cast<ValueType>(m_data.index()); }
	[[nodiscard]] bool IsNil() const noexcept { return Type() == ValueType::Nil; }
	[[nodiscard]] bool IsBool() const noexcept { return Type() == ValueType::Bool; }
	[[nodiscard]] bool IsNumber() const noexcept { return Type() == ValueType::Number; }
	[[nodiscard]] bool IsString() const noexcept { return Type() == ValueType::Text; }
	[[nodiscard]] bool IsList() const noexcept { return Type() == ValueType::Array; }
	[[nodiscard]] bool IsMap() const noexcept { return Type() == ValueType::Table; }
	[[nodiscard]] bool IsCallable() const noexcept { return Type() == ValueType::Function; }
	/// Vrai si la valeur existe (tout sauf nul).
	[[nodiscard]] explicit operator bool() const noexcept { return !IsNil(); }

	/// Vrai pour tout sauf nul et faux.
	[[nodiscard]] bool Truthy() const noexcept {
		const bool *b = std::get_if<bool>(&m_data);
		return b ? *b : !IsNil();
	}
	[[nodiscard]] bool AsBool() const noexcept { return Truthy(); }
	[[nodiscard]] double AsNumber(double def = 0.0) const noexcept {
		if (const double *d = std::get_if<double>(&m_data))
			return *d;
		if (const bool *b = std::get_if<bool>(&m_data))
			return *b ? 1.0 : 0.0;
		if (IsString())
			(void)ParseNumber(AsString(), def);
		return def;
	}
	[[nodiscard]] int AsInt(int def = 0) const noexcept { return static_cast<int>(std::floor(AsNumber(def))); }
	[[nodiscard]] float AsFloat(float def = 0.f) const noexcept { return static_cast<float>(AsNumber(static_cast<double>(def))); }
	[[nodiscard]] std::string_view AsString() const noexcept {
		const auto *s = std::get_if<std::shared_ptr<const std::string>>(&m_data);
		return s ? std::string_view(**s) : std::string_view();
	}
	/// Contenu partagé d'une liste ou d'une table (modifiable en place) ; nul pour les autres types.
	[[nodiscard]] List *AsList() const noexcept {
		const auto *l = std::get_if<std::shared_ptr<List>>(&m_data);
		return l ? l->get() : nullptr;
	}
	[[nodiscard]] Map *AsMap() const noexcept {
		const auto *m = std::get_if<std::shared_ptr<Map>>(&m_data);
		return m ? m->get() : nullptr;
	}
	[[nodiscard]] std::shared_ptr<const Function> FnPtr() const noexcept {
		const auto *f = std::get_if<std::shared_ptr<const Function>>(&m_data);
		return f ? *f : nullptr;
	}
	[[nodiscard]] std::string_view TypeName() const noexcept {
		static constexpr std::string_view names[] = {"nil", "bool", "number", "string", "list", "map", "function"};
		return names[m_data.index()];
	}

	// ── Lecture par clé ou par indice : valeur nulle si l'élément manque ──
	[[nodiscard]] const Value &operator[](std::string_view key) const noexcept {
		if (const Map *m = AsMap())
			if (const auto it = m->find(key); it != m->end())
				return it->second;
		return Null();
	}
	[[nodiscard]] const Value &operator[](const char *key) const noexcept { return (*this)[std::string_view(key)]; }
	[[nodiscard]] const Value &operator[](size_t i) const noexcept {
		const List *l = AsList();
		return l && i < l->size() ? (*l)[i] : Null();
	}
	[[nodiscard]] const Value &operator[](int i) const noexcept { return i < 0 ? Null() : (*this)[static_cast<size_t>(i)]; }
	[[nodiscard]] Value Get(std::string_view key) const { return (*this)[key]; }
	[[nodiscard]] double Num(std::string_view key, double def = 0.0) const noexcept { return (*this)[key].AsNumber(def); }
	[[nodiscard]] int Int(std::string_view key, int def = 0) const noexcept { return (*this)[key].AsInt(def); }
	[[nodiscard]] std::string Str(std::string_view key, std::string_view def = {}) const {
		const Value &v = (*this)[key];
		return v.IsString() ? std::string(v.AsString()) : v.IsNil() ? std::string(def) : v.ToString();
	}
	[[nodiscard]] bool Flag(std::string_view key, bool def = false) const noexcept {
		const Value &v = (*this)[key];
		return v.IsNil() ? def : v.Truthy();
	}
	/// Nombre d'éléments (liste, table) ou d'octets (texte).
	[[nodiscard]] size_t Size() const noexcept {
		if (const List *l = AsList())
			return l->size();
		if (const Map *m = AsMap())
			return m->size();
		return AsString().size();
	}
	/// Éléments d'une liste (vide pour les autres types) : `for (const Value &d : def["drops"].Items())`.
	[[nodiscard]] std::span<const Value> Items() const noexcept {
		const List *l = AsList();
		return l ? std::span<const Value>(*l) : std::span<const Value>();
	}
	/// Couples d'une table (vide pour les autres types).
	[[nodiscard]] const Map &Entries() const noexcept {
		static const Map empty;
		const Map *m = AsMap();
		return m ? *m : empty;
	}
	/// Vrai si la liste contient ce texte (étiquettes).
	[[nodiscard]] bool Contains(std::string_view text) const noexcept {
		for (const Value &v : Items())
			if (v.IsString() && v.AsString() == text)
				return true;
		return false;
	}

	[[nodiscard]] std::string ToString() const {
		switch (Type()) {
		case ValueType::Nil: return "nil";
		case ValueType::Bool: return Truthy() ? "true" : "false";
		case ValueType::Number: return NumberToString(AsNumber());
		case ValueType::Text: return std::string(AsString());
		case ValueType::Array: {
			std::string s = "[";
			for (const Value &v : Items())
				s += (s.size() > 1 ? ", " : "") + v.Quoted();
			return s + "]";
		}
		case ValueType::Table: {
			std::string s = "{";
			for (const auto &[k, v] : Entries())
				s += (s.size() > 1 ? ", " : "") + k + ": " + v.Quoted();
			return s + "}";
		}
		case ValueType::Function: break;
		}
		return "<function " + FnPtr()->name + ">";
	}
	/// Égalité : contenu des scalaires, identité des listes, tables et fonctions.
	[[nodiscard]] bool Equals(const Value &o) const noexcept { return IsString() && o.IsString() ? AsString() == o.AsString() : m_data == o.m_data; }

private:
	[[nodiscard]] static const Value &Null() noexcept {
		static const Value nil;
		return nil;
	}
	[[nodiscard]] std::string Quoted() const { return IsString() ? "\"" + ToString() + "\"" : ToString(); }

	// L'ordre des types est celui de ValueType.
	std::variant<std::monostate, bool, double, std::shared_ptr<const std::string>, std::shared_ptr<List>, std::shared_ptr<Map>, std::shared_ptr<const Function>> m_data;
};

} // namespace voxelia
