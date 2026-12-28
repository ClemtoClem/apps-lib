// Schémas des données des plugins (voir schema.hpp et schemas/README.md).
#include "voxelia/studio/schema.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>

#include <i18n/i18n.hpp>
#include <voxel/plugins.hpp>

namespace voxelia::studio {

using dataio::Node;
using dataio::NodePtr;

namespace {

std::vector<std::string> Words(std::string_view text, char separator = ' ') {
	std::vector<std::string> out;
	for (size_t p = 0; p < text.size();) {
		const size_t e = std::min(text.find(separator, p), text.size());
		if (e > p)
			out.emplace_back(text.substr(p, e - p));
		p = e + 1;
	}
	return out;
}

std::optional<double> Number(std::string_view text) {
	double v = 0;
	const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), v);
	return ec == std::errc{} && end == text.data() + text.size() ? std::optional(v) : std::nullopt;
}

struct TypeName {
	std::string_view name;
	ValueType type;
	int size = 0;
	bool whole = false;
};
constexpr TypeName kTypes[] = {
	{"any", ValueType::Any},		   {"text", ValueType::Text},		{"longtext", ValueType::LongText}, {"bool", ValueType::Bool},
	{"int", ValueType::Int, 0, true},  {"float", ValueType::Float},		{"choice", ValueType::Choice},	   {"color", ValueType::Color, 3, true},
	{"color1", ValueType::Color, 3},   {"vec2", ValueType::Vector, 2},	{"vec3", ValueType::Vector, 3},	   {"vec4", ValueType::Vector, 4},
	{"ivec2", ValueType::Vector, 2, true}, {"ivec3", ValueType::Vector, 3, true}, {"ivec4", ValueType::Vector, 4, true}, {"range", ValueType::Range, 2},
	{"ref", ValueType::Reference},	   {"tag", ValueType::Tag},			{"texture", ValueType::Texture},   {"sound", ValueType::Sound},
	{"file", ValueType::File},		   {"function", ValueType::Function},
	{"message", ValueType::Message},   {"longmessage", ValueType::Message, 1}, // texte visible : une clé i18n
};

/// Premier segment d'un chemin et le reste.
std::pair<std::string_view, std::string_view> Head(std::string_view path) {
	const size_t cut = path.find('/');
	return cut == std::string_view::npos ? std::pair{path, std::string_view{}} : std::pair{path.substr(0, cut), path.substr(cut + 1)};
}
std::pair<std::string_view, std::string_view> Tail(std::string_view path) {
	const size_t cut = path.rfind('/');
	return cut == std::string_view::npos ? std::pair{std::string_view{}, path} : std::pair{path.substr(0, cut), path.substr(cut + 1)};
}
std::optional<size_t> Index(std::string_view text) {
	size_t v = 0;
	const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), v);
	return ec == std::errc{} && end == text.data() + text.size() ? std::optional(v) : std::nullopt;
}
NodePtr Child(const NodePtr &at, std::string_view key) {
	if (!at)
		return nullptr;
	if (at->IsArray()) {
		const auto i = Index(key);
		return i && *i < at->items.size() ? at->items[*i] : nullptr;
	}
	return at->IsObject() ? at->Get(String(std::string(key))) : nullptr;
}
/// Objet refait avec ses membres transformés (l'ordre des clés est celui de `members`).
void Refill(const NodePtr &object, const std::vector<std::pair<String, NodePtr>> &members) {
	for (const auto &[key, _] : object->AsObject())
		object->Remove(key);
	for (const auto &[key, value] : members)
		object->Set(key, value);
}

void MergeGroups(std::vector<GroupSchema> &into, const std::vector<GroupSchema> &from);

void MergeField(std::vector<FieldSchema> &into, const FieldSchema &field) {
	const auto it = std::ranges::find(into, field.key, &FieldSchema::key);
	if (it == into.end())
		into.push_back(field);
	else if (it->type == ValueType::Object && field.type == ValueType::Object)
		for (const FieldSchema &child : field.fields)
			MergeField(it->fields, child);
	else if (it->type == field.type && (field.type == ValueType::List || field.type == ValueType::Map) && !field.fields.empty())
		MergeField(it->fields, field.fields.front()); // un seul champ, sans clé : l'élément
	else if (it->type == ValueType::OneOf && field.type == ValueType::OneOf)
		for (const FieldSchema &variant : field.fields) { // la forme objet est complétée, une forme nouvelle s'ajoute
			const auto same = std::ranges::find(it->fields, variant.type, &FieldSchema::type);
			if (same == it->fields.end())
				it->fields.push_back(variant);
			else if (variant.type == ValueType::Object)
				for (const FieldSchema &child : variant.fields)
					MergeField(same->fields, child);
		}
	else
		*it = field;
}
/// Un champ déjà déclaré dans un autre groupe y est complété : chaque clé n'a qu'une place.
void MergeGroups(std::vector<GroupSchema> &into, const std::vector<GroupSchema> &from) {
	for (const GroupSchema &group : from)
		for (const FieldSchema &field : group.fields) {
			auto owner = std::ranges::find_if(into, [&](const GroupSchema &g) { return std::ranges::contains(g.fields, field.key, &FieldSchema::key); });
			if (owner == into.end())
				owner = std::ranges::find(into, group.id, &GroupSchema::id);
			if (owner == into.end())
				owner = into.insert(into.end(), GroupSchema{group.id, {}});
			MergeField(owner->fields, field);
		}
}

void Check(const FieldSchema &declared, const NodePtr &value, const std::string &path, std::vector<SchemaIssue> &out) {
	const FieldSchema &field = VariantFor(declared, value);
	if (!Accepts(field, value)) {
		out.push_back({path, i18n::Msg("studio.schema.wrong_type"), false});
		return;
	}
	switch (field.type) {
	case ValueType::Int:
	case ValueType::Float:
		if (const double v = value->AsNumber(); v < field.min || v > field.max)
			out.push_back({path, i18n::Msg("studio.schema.out_of_range", v, field.min, field.max), false});
		break;
	case ValueType::Choice:
		if (!std::ranges::contains(field.args, std::string(value->AsString())))
			out.push_back({path, i18n::Msg("studio.schema.unknown_choice", std::string(value->AsString())), false});
		break;
	case ValueType::List:
		for (size_t i = 0; i < value->items.size(); ++i)
			Check(field.fields[0], value->items[i], JoinPath(path, std::to_string(i)), out);
		break;
	case ValueType::Map:
		for (const auto &[key, child] : value->AsObject())
			Check(field.fields[0], child, JoinPath(path, key), out);
		break;
	case ValueType::Object:
		for (const auto &[key, child] : value->AsObject())
			if (const FieldSchema *known = field.Field(std::string_view(key)))
				Check(*known, child, JoinPath(path, key), out);
			else
				out.push_back({JoinPath(path, key), i18n::Msg("studio.schema.unknown_key", std::string(key)), true});
		break;
	default: break;
	}
}

} // namespace

const FieldSchema *FieldSchema::Field(std::string_view name) const noexcept {
	const auto it = std::ranges::find(fields, name, &FieldSchema::key);
	return it == fields.end() ? nullptr : &*it;
}

bool KindSchema::Matches(const NodePtr &definition) const {
	if (!definition || !definition->IsObject())
		return false;
	return types.empty() || std::ranges::contains(types, std::string((*definition)["type"]->AsString()));
}

const FieldSchema *KindSchema::Field(std::string_view name) const noexcept {
	for (const GroupSchema &g : groups)
		if (const auto it = std::ranges::find(g.fields, name, &FieldSchema::key); it != g.fields.end())
			return &*it;
	return nullptr;
}

FieldSchema ParseField(std::string_view key, const NodePtr &spec) {
	FieldSchema f;
	f.key = std::string(key);
	if (spec && spec->IsArray()) {
		f.type = ValueType::List;
		f.fields.push_back(ParseField({}, spec->Size() ? spec->items[0] : nullptr));
		return f;
	}
	if (spec && spec->IsObject()) {
		const auto members = spec->AsObject();
		if (members.size() == 1 && members[0].first == "*") {
			f.type = ValueType::Map;
			f.fields.push_back(ParseField({}, members[0].second));
		} else if (members.size() == 1 && members[0].first == "oneOf") {
			f.type = ValueType::OneOf;
			for (const NodePtr &variant : members[0].second->AsArray())
				f.fields.push_back(ParseField({}, variant));
		} else {
			f.type = ValueType::Object;
			for (const auto &[name, child] : members)
				f.fields.push_back(ParseField(std::string_view(name), child));
		}
		return f;
	}
	std::vector<std::string> words = Words(spec ? std::string_view(spec->AsString()) : std::string_view{});
	if (words.empty())
		return f;
	if (words.back().starts_with('=')) {
		f.fallback = words.back().substr(1);
		words.pop_back();
	}
	const auto type = std::ranges::find(kTypes, std::string_view(words.front()), &TypeName::name);
	if (type == std::end(kTypes))
		return f;
	f.type = type->type;
	f.size = type->size;
	f.whole = type->whole;
	words.erase(words.begin());
	if (f.type == ValueType::Int || f.type == ValueType::Float) {
		if (words.size() >= 2) {
			f.min = Number(words[0]).value_or(f.min);
			f.max = Number(words[1]).value_or(f.max);
		}
	} else if (f.type == ValueType::Reference) {
		f.args = Words(words.empty() ? std::string_view{} : std::string_view(words.front()), ',');
	} else if (f.type == ValueType::Color) {
		if (!f.whole)
			f.args = {"unit"};
	} else {
		f.args = std::move(words);
	}
	return f;
}

FieldSchema InferField(std::string_view key, const NodePtr &value) {
	FieldSchema f;
	f.key = std::string(key);
	if (!value || value->IsNone())
		return f;
	if (value->IsString())
		f.type = value->AsString().size() > 60 ? ValueType::LongText : ValueType::Text;
	else if (value->IsBool())
		f.type = ValueType::Bool;
	else if (value->IsNumber()) {
		f.type = value->IsInt() ? ValueType::Int : ValueType::Float;
		f.whole = value->IsInt();
	} else if (value->IsArray()) {
		const size_t n = value->Size();
		if (n >= 2 && n <= 4 && std::ranges::all_of(value->items, [](const NodePtr &v) { return v->IsNumber(); })) {
			f.type = ValueType::Vector;
			f.size = int(n);
			f.whole = std::ranges::all_of(value->items, [](const NodePtr &v) { return v->IsInt(); });
		} else {
			f.type = ValueType::List;
			f.fields.emplace_back(); // éléments libres : chacun est deviné à son tour
		}
	} else {
		f.type = ValueType::Object;
	}
	return f;
}

bool Accepts(const FieldSchema &field, const NodePtr &value) {
	if (!value)
		return false;
	const auto numbers = [&](size_t n, bool optional) {
		return value->IsArray() && value->items.size() == n &&
			   std::ranges::all_of(value->items, [&](const NodePtr &v) { return v->IsNumber() || (optional && v->IsNone()); });
	};
	switch (field.type) {
	case ValueType::Any: return true;
	case ValueType::Bool: return value->IsBool();
	case ValueType::Int: // « 3.0 » vaut 3
		return value->IsNumber() && value->AsNumber() == std::round(value->AsNumber());
	case ValueType::Float: return value->IsNumber();
	case ValueType::Color: return numbers(3, false) || numbers(4, false); // opacité facultative
	case ValueType::Vector: return numbers(size_t(field.size), false);
	case ValueType::Range: return numbers(2, true);
	case ValueType::List: return value->IsArray();
	case ValueType::Map:
	case ValueType::Object: return value->IsObject();
	case ValueType::OneOf: return std::ranges::any_of(field.fields, [&](const FieldSchema &v) { return Accepts(v, value); });
	default: return value->IsString();
	}
}

const FieldSchema &VariantFor(const FieldSchema &field, const NodePtr &value) {
	if (field.type != ValueType::OneOf || field.fields.empty())
		return field;
	const auto it = std::ranges::find_if(field.fields, [&](const FieldSchema &v) { return Accepts(v, value); });
	return it == field.fields.end() ? field.fields.front() : *it;
}

NodePtr DefaultValue(const FieldSchema &field) {
	const auto number = [&](double v) { return field.whole ? Node::MakeInt(std::llround(v)) : Node::MakeFloat(v); };
	switch (field.type) {
	case ValueType::Bool: return Node::MakeBool(field.fallback.empty() || field.fallback != "true"); // ajouter une option, c'est la changer
	case ValueType::Int:
	case ValueType::Float: return number(Number(field.fallback).value_or(std::clamp(0.0, field.min, field.max)));
	case ValueType::Choice: return Node::MakeString(!field.fallback.empty() ? field.fallback : field.args.empty() ? std::string() : field.args.front());
	case ValueType::Color:
	case ValueType::Vector:
	case ValueType::Range: {
		NodePtr list = Node::MakeArray();
		for (int i = 0; i < field.size; ++i)
			list->Push(number(field.type != ValueType::Color ? 0.0 : field.whole ? 160.0 : 0.8));
		return list;
	}
	case ValueType::List: return Node::MakeArray();
	case ValueType::Map:
	case ValueType::Object: return Node::MakeObject();
	case ValueType::OneOf: return field.fields.empty() ? Node::MakeString({}) : DefaultValue(field.fields.front());
	default: return Node::MakeString(field.fallback);
	}
}

std::vector<SchemaIssue> Validate(const KindSchema &kind, const NodePtr &definition) {
	std::vector<SchemaIssue> out;
	for (const auto &[key, value] : definition->AsObject())
		if (const FieldSchema *field = kind.Field(std::string_view(key)))
			Check(*field, value, std::string(key), out);
		else
			out.push_back({std::string(key), i18n::Msg("studio.schema.unknown_key", std::string(key)), true});
	return out;
}

std::optional<std::string> SchemaRegistry::Add(const NodePtr &schema) {
	const std::string id(schema && schema->IsObject() ? (*schema)["kind"]->AsString() : std::string_view{});
	if (id.empty())
		return i18n::Msg("studio.schema.no_kind");
	KindSchema k;
	k.id = id;
	const auto text = [&](std::string_view key) { return std::string((*schema)[key]->AsString()); };
	k.icon = text("icon");
	k.folder = text("folder");
	k.single = text("single");
	k.newFile = text("newFile");
	k.editor = text("editor");
	k.extends = text("extends");
	k.order = int((*schema)["order"]->AsInt(1000));
	k.recursive = (*schema)["recursive"]->AsBool(true);
	k.first = (*schema)["first"]->AsBool(false);
	for (const NodePtr &t : (*schema)["types"]->AsArray())
		k.types.emplace_back(t->AsString());
	k.sample = schema->Get("sample");
	for (const auto &[group, fields] : (*schema)["groups"]->AsObject()) {
		GroupSchema g{std::string(group), {}};
		for (const auto &[key, spec] : fields->AsObject())
			g.fields.push_back(ParseField(std::string_view(key), spec));
		k.groups.push_back(std::move(g));
	}
	if (const auto known = std::ranges::find(m_kinds, id, &KindSchema::id); known != m_kinds.end()) {
		MergeGroups(known->groups, k.groups);
		return std::nullopt;
	}
	if (k.folder.empty() == k.single.empty())
		return i18n::Msg("studio.schema.no_folder", id);
	m_kinds.push_back(std::move(k));
	return std::nullopt;
}

void SchemaRegistry::Load(const std::filesystem::path &dir) {
	for (const std::filesystem::path &file : voxel::DefinitionFiles(dir.parent_path(), dir.filename().string())) {
		const auto parsed = dataio::LoadJsonFile(file.string());
		if (!parsed)
			m_errors.push_back(std::string(parsed.Error().Format()));
		else if (auto error = Add(parsed.Value()))
			m_errors.push_back(std::format("{} : {}", file.string(), i18n::Localize(*error)));
	}
}

void SchemaRegistry::Finish() {
	for (KindSchema &k : m_kinds)
		if (const KindSchema *base = k.extends.empty() || k.extends == k.id ? nullptr : Find(k.extends)) {
			std::vector<GroupSchema> groups = base->groups;
			MergeGroups(groups, k.groups);
			k.groups = std::move(groups);
			k.extends.clear();
		}
	std::ranges::stable_sort(m_kinds, {}, &KindSchema::order);
}

const KindSchema *SchemaRegistry::Find(std::string_view kind) const noexcept {
	const auto it = std::ranges::find(m_kinds, kind, &KindSchema::id);
	return it == m_kinds.end() ? nullptr : &*it;
}

// ── Chemins ──

std::string JoinPath(std::string_view base, std::string_view key) { return base.empty() ? std::string(key) : std::format("{}/{}", base, key); }

NodePtr ValueAt(const NodePtr &root, std::string_view path) {
	NodePtr at = root;
	while (at && !path.empty()) {
		const auto [key, rest] = Head(path);
		at = Child(at, key);
		path = rest;
	}
	return at;
}

void SetValueAt(const NodePtr &root, std::string_view path, NodePtr value) {
	NodePtr at = root;
	for (auto [key, rest] = Head(path);; std::tie(key, rest) = Head(rest)) {
		const auto index = at->IsArray() ? Index(key) : std::nullopt;
		if (at->IsArray() && (!index || *index > at->items.size()))
			return;
		if (rest.empty()) {
			if (!index)
				at->Set(String(std::string(key)), std::move(value));
			else if (*index == at->items.size())
				at->Push(std::move(value));
			else
				at->items[*index] = std::move(value);
			return;
		}
		NodePtr next = Child(at, key);
		if (!next || (!next->IsObject() && !next->IsArray())) {
			next = Node::MakeObject();
			if (!index)
				at->Set(String(std::string(key)), next);
			else if (*index == at->items.size())
				at->Push(next);
			else
				at->items[*index] = next;
		}
		at = next;
	}
}

void RemoveAt(const NodePtr &root, std::string_view path) {
	const auto [parentPath, key] = Tail(path);
	const NodePtr parent = ValueAt(root, parentPath);
	if (!parent)
		return;
	if (parent->IsArray()) {
		if (const auto i = Index(key); i && *i < parent->items.size())
			parent->items.erase(parent->items.begin() + std::ptrdiff_t(*i));
		return;
	}
	parent->Remove(String(std::string(key)));
	if (parent->Size() == 0 && !parentPath.empty()) {
		const NodePtr owner = ValueAt(root, Tail(parentPath).first);
		if (owner && owner->IsObject())
			RemoveAt(root, parentPath);
	}
}

void DuplicateAt(const NodePtr &root, std::string_view path) {
	const auto [parentPath, key] = Tail(path);
	const NodePtr parent = ValueAt(root, parentPath);
	const NodePtr value = Child(parent, key);
	if (!value)
		return;
	if (parent->IsArray()) {
		parent->items.insert(parent->items.begin() + std::ptrdiff_t(*Index(key)) + 1, value->Clone());
		return;
	}
	std::string name;
	for (int n = 2; name.empty() || parent->Has(String(name)); ++n)
		name = std::format("{}_{}", key, n);
	auto members = parent->AsObject();
	const auto it = std::ranges::find_if(members, [&](const auto &m) { return std::string_view(m.first) == key; });
	members.insert(it + 1, {String(name), value->Clone()});
	Refill(parent, members);
}

void MoveAt(const NodePtr &root, std::string_view path, int offset) {
	const auto [parentPath, key] = Tail(path);
	const NodePtr parent = ValueAt(root, parentPath);
	const auto i = Index(key);
	if (!parent || !parent->IsArray() || !i)
		return;
	const auto to = std::ptrdiff_t(*i) + offset;
	if (*i < parent->items.size() && to >= 0 && to < std::ptrdiff_t(parent->items.size()))
		std::swap(parent->items[*i], parent->items[size_t(to)]);
}

bool RenameAt(const NodePtr &root, std::string_view path, std::string_view name) {
	const auto [parentPath, key] = Tail(path);
	const NodePtr parent = ValueAt(root, parentPath);
	if (!parent || !parent->IsObject() || name.empty() || name.contains('/') || parent->Has(String(std::string(name))))
		return false;
	auto members = parent->AsObject();
	for (auto &[member, _] : members)
		if (std::string_view(member) == key)
			member = String(std::string(name));
	Refill(parent, members);
	return true;
}

} // namespace voxelia::studio
