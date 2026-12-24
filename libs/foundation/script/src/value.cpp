// Définitions des valeurs du langage de script (Value, ClassDef, Instance, ScriptError).
#include "script/script.hpp"
#include "internal.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>

#include <core/string.hpp>

namespace script {

std::string NumberToString(double d) {
	if (std::isfinite(d) && d == std::floor(d) && std::fabs(d) < 1e15)
		return std::format("{}", static_cast<int64_t>(d));
	return std::format("{}", d);
}

double Value::SlowNumber(double def) const noexcept {
	if (m_type == ValueType::Bool)
		return m_scalar.b ? 1.0 : 0.0;
	if (m_type == ValueType::Text) {
		double v = def;
		const auto t = StringView(AsString()).Trim();
		std::from_chars(t.data(), t.data() + t.size(), v);
		return v;
	}
	return def;
}
Value Value::Get(std::string_view key) const {
	if (Map *m = AsMap())
		if (auto it = m->find(key); it != m->end())
			return it->second;
	return {};
}
std::string_view Value::TypeName() const noexcept {
	static constexpr std::string_view names[] = {"nil", "bool", "number", "string", "list", "map", "function", "function", "class", "object", "future"};
	return names[static_cast<size_t>(m_type)];
}
std::string FormatAddress(const void *address) {
	return std::format("0x{:0{}X}", reinterpret_cast<std::uintptr_t>(address), sizeof(void *) * 2);
}

const void *Value::Identity() const noexcept {
	switch (m_type) {
	case ValueType::Nil:
	case ValueType::Bool:
	case ValueType::Number:
	case ValueType::Text: return nullptr;
	case ValueType::Builtin:
		if (const Native *n = AsNative(); n->identity)
			return n->identity;
		return m_object.get();
	default: return m_object.get();
	}
}

std::string Value::ToString() const {
	switch (m_type) {
	case ValueType::Nil: return "nil";
	case ValueType::Bool: return m_scalar.b ? "true" : "false";
	case ValueType::Number: return NumberToString(m_scalar.d);
	case ValueType::Text: return std::string(AsString());
	case ValueType::Array: {
		std::string s = "[";
		const List &l = *AsList();
		for (size_t i = 0; i < l.size(); ++i) {
			if (i)
				s += ", ";
			s += l[i].IsString() ? "\"" + l[i].ToString() + "\"" : l[i].ToString();
		}
		return s + "]";
	}
	case ValueType::Table: {
		std::string s = "{";
		bool first = true;
		for (const auto &[k, v] : *AsMap()) {
			s += std::format("{}{}: {}", first ? "" : ", ", k, v.IsString() ? "\"" + v.ToString() + "\"" : v.ToString());
			first = false;
		}
		return s + "}";
	}
	case ValueType::Function: return std::format("<{} {}>", AsClosure()->owner.expired() ? "function" : "method", FormatAddress(Identity()));
	case ValueType::Builtin: return std::format("<{} {}>", AsNative()->identity ? "method" : "builtin", FormatAddress(Identity()));
	case ValueType::Class: return std::format("<class {}>", FormatAddress(Identity()));
	case ValueType::Object: return std::format("<{} {}>", AsInstance()->cls ? AsInstance()->cls->name : std::string("object"), FormatAddress(Identity()));
	case ValueType::Future: {
		const Future &f = *AsFuture();
		switch (f.GetState()) {
		case Future::State::Pending: return "<future en cours>";
		case Future::State::Done: return std::format("<future : {}>", f.value.ToString());
		default: return std::format("<future en échec : {}>", f.error);
		}
	}
	default: return "<function>";
	}
}
bool Value::Equals(const Value &o) const noexcept {
	if (m_type != o.m_type)
		return false;
	switch (m_type) {
	case ValueType::Nil: return true;
	case ValueType::Bool: return m_scalar.b == o.m_scalar.b;
	case ValueType::Number: return m_scalar.d == o.m_scalar.d;
	case ValueType::Text: return AsString() == o.AsString();
	default: return m_object == o.m_object; // listes, tables, fonctions, classes, instances, futures : identité
	}
}

bool ClassDef::Derives(std::string_view other) const {
	if (name == other)
		return true;
	if (parent && parent->Derives(other))
		return true;
	if (std::ranges::any_of(natives, [&](const std::shared_ptr<ClassDef> &n) { return n->Derives(other); }))
		return true;
	return std::ranges::any_of(interfaces, [&](const std::shared_ptr<ClassDef> &i) { return i->Derives(other); });
}

std::vector<const ClassDef *> ClassDef::AllNatives() const {
	std::vector<const ClassDef *> out;
	if (native)
		out.push_back(this);
	for (const ClassDef *c = this; c; c = c->parent.get())
		for (const auto &n : c->natives)
			if (std::ranges::find(out, n.get()) == out.end())
				out.push_back(n.get());
	return out;
}

std::vector<const ClassDef *> ClassDef::AllInterfaces() const {
	std::vector<const ClassDef *> out;
	auto add = [&](const auto &self, const ClassDef &c) -> void {
		for (const auto &i : c.interfaces)
			if (std::ranges::find(out, i.get()) == out.end()) {
				out.push_back(i.get());
				self(self, *i);
			}
	};
	for (const ClassDef *c = this; c; c = c->parent.get())
		for (const auto &i : c->interfaces)
			if (std::ranges::find(out, i.get()) == out.end()) {
				out.push_back(i.get());
				add(add, *i);
			}
	return out;
}

void Instance::SetState(const ClassDef *native, std::shared_ptr<void> state) {
	for (auto &[c, s] : states)
		if (c == native) {
			s = std::move(state);
			return;
		}
	states.emplace_back(native, std::move(state));
}

std::string ScriptError::Format() const {
	if (!file.empty())
		return std::format("{}:{}:{}: {}", file, line, column, message);
	return file.empty() ? message : std::format("{}: {}", file, message);
}

std::string FormatValues(std::string_view fmt, std::span<const Value> args) {
	std::string out;
	size_t next = 0;
	for (size_t i = 0; i < fmt.size(); ++i) {
		if (fmt[i] == '{' && i + 1 < fmt.size() && fmt[i + 1] == '}') {
			out += next < args.size() ? args[next].ToString() : "{}";
			++next;
			++i;
		} else if (fmt[i] == '{' && i + 1 < fmt.size() && fmt[i + 1] == '{') {
			out.push_back('{');
			++i;
		} else if (fmt[i] == '}' && i + 1 < fmt.size() && fmt[i + 1] == '}') {
			out.push_back('}');
			++i;
		} else {
			out.push_back(fmt[i]);
		}
	}
	return out;
}

} // namespace script
