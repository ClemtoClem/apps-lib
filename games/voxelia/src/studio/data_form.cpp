// Formulaire tiré d'un schéma (voir data_form.hpp).
#include "voxelia/studio/data_form.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <format>

#include <core/string.hpp>
#include <ui/i18n.hpp>

#include "voxelia/studio/parameters.hpp"
#include "voxelia/studio/workbench.hpp"

namespace voxelia::studio {

using dataio::Node;
using dataio::NodePtr;

namespace {

std::string Lower(std::string_view text) { return std::string(String(std::string(text)).ToLower()); }

/// « behaviors/2/speed » → « behaviors.speed ».
std::string Dotted(std::string_view path) {
	std::string out;
	for (size_t p = 0; p < path.size();) {
		const size_t e = std::min(path.find('/', p), path.size());
		const std::string_view part = path.substr(p, e - p);
		if (!part.empty() && !std::ranges::all_of(part, [](unsigned char c) { return std::isdigit(c) != 0; }))
			out += (out.empty() ? "" : ".") + std::string(part);
		p = e + 1;
	}
	return out;
}
std::string_view LastPart(std::string_view path) { return path.substr(path.rfind('/') == std::string_view::npos ? 0 : path.rfind('/') + 1); }

/// « maxSpeed », « max_speed » → « Max speed ».
std::string Humanize(std::string_view key) {
	std::string out;
	for (const char c : key) {
		const auto u = static_cast<unsigned char>(c);
		if (c == '_' || c == '-')
			out += ' ';
		else if (std::isupper(u) && !out.empty())
			(out += ' ') += char(std::tolower(u));
		else
			out += c;
	}
	if (!out.empty())
		out[0] = char(std::toupper(static_cast<unsigned char>(out[0])));
	return out;
}

std::string Compact(const NodePtr &value) { return value ? std::string(dataio::WriteJson(value, -1)) : std::string(); }

/// Une ligne qui résume un objet : son nom, ou ses premières valeurs.
std::string Summary(const NodePtr &value) {
	if (!value)
		return {};
	if (value->IsObject()) {
		for (const char *key : {"id", "name", "label", "block", "item", "structure", "part", "type", "biome", "feature"})
			if (const NodePtr v = value->Get(key); v && v->IsString() && !v->AsString().empty())
				return std::string(v->AsString());
	}
	if (value->IsString())
		return std::string(value->AsString());
	std::string text = Compact(value);
	if (text.size() > 48) {
		size_t cut = 48;
		while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80)
			--cut;
		text = text.substr(0, cut) + "…";
	}
	return text;
}

double Fallback(const FieldSchema &field) {
	const NodePtr v = DefaultValue(field);
	return v && v->IsNumber() ? v->AsNumber() : 0.0;
}

bool IsText(ValueType t) {
	switch (t) {
	case ValueType::Text:
	case ValueType::Reference:
	case ValueType::Tag:
	case ValueType::Texture:
	case ValueType::Sound:
	case ValueType::File:
	case ValueType::Function: return true;
	default: return false;
	}
}

std::string_view TypeLabel(const FieldSchema &field) {
	switch (field.type) {
	case ValueType::Object: return ui::Tr("studio.data.type.object");
	case ValueType::List: return ui::Tr("studio.data.type.list");
	case ValueType::Map: return ui::Tr("studio.data.type.map");
	case ValueType::Choice: return ui::Tr("studio.data.type.choice");
	default: return ui::Tr("studio.data.type.simple");
	}
}

constexpr float kLabelWidth = parameters::layout::kDataLabel; ///< intitulés alignés sur une colonne

/// Ligne : des champs, puis des boutons à leur largeur.
void ButtonRow(ui::Form &f, std::initializer_list<float> fields, int buttons) {
	std::vector<float> weights(fields);
	weights.resize(fields.size() + size_t(buttons), 0.f);
	f.Row(weights);
}

MI IconOf(ValueType t) {
	switch (t) {
	case ValueType::Texture: return MI::PALETTE;
	case ValueType::Sound: return MI::VOLUME_UP;
	case ValueType::File: return MI::FOLDER;
	case ValueType::Function: return MI::CODE;
	default: return MI::SEARCH;
	}
}

} // namespace

std::string DataForm::Label(std::string_view kind, std::string_view path) {
	const std::string own = std::format("schema.{}.{}", kind, Dotted(path));
	if (ui::I18n().Contains(own))
		return std::string(ui::Tr(own));
	const std::string shared = std::format("schema.field.{}", LastPart(path));
	return ui::I18n().Contains(shared) ? std::string(ui::Tr(shared)) : Humanize(LastPart(path));
}
std::string DataForm::Help(std::string_view kind, std::string_view path) {
	for (const std::string &key : {std::format("schema.{}.{}.help", kind, Dotted(path)), std::format("schema.field.{}.help", LastPart(path))})
		if (ui::I18n().Contains(key))
			return std::string(ui::Tr(key));
	return {};
}

void DataForm::Reset() {
	m_open.clear();
	m_raw.clear();
	m_picker.clear();
	m_doc = nullptr;
}
void DataForm::Reveal(std::string_view path) {
	for (size_t cut = path.find('/'); cut != std::string_view::npos; cut = path.find('/', cut + 1))
		m_open.insert_or_assign(std::string(path.substr(0, cut)), true);
	m_open.insert_or_assign(std::string(path), true);
}
bool DataForm::Open(const std::string &path, bool initially) const {
	const auto it = m_open.find(path);
	return it == m_open.end() ? initially : it->second;
}
void DataForm::Toggle(const std::string &path, bool open) { m_open.insert_or_assign(path, open); }

void DataForm::Set(const std::string &path, NodePtr value) {
	m_store.Edit(*m_doc, path, [&](const NodePtr &root) { SetValueAt(root, path, std::move(value)); });
}
void DataForm::Remove(const std::string &path) {
	m_store.Edit(*m_doc, "-" + path, [&](const NodePtr &root) { RemoveAt(root, path); });
}

bool DataForm::Matches(std::string_view path, const FieldSchema &field) const {
	if (m_filter.empty() || Lower(Label(m_kind, path)).contains(m_filter) || Lower(LastPart(path)).contains(m_filter))
		return true;
	return std::ranges::any_of(field.fields, [&](const FieldSchema &child) { return Matches(child.key.empty() ? std::string(path) : JoinPath(path, child.key), child); });
}

void DataForm::Describe(ui::Form &f, DataDocument &doc, const KindSchema &kind, std::string_view filter) {
	m_doc = &doc;
	m_kind = kind.id;
	m_filter = Lower(filter);
	for (const GroupSchema &group : kind.groups) {
		if (std::ranges::none_of(group.fields, [&](const FieldSchema &field) { return Matches(field.key, field); }))
			continue;
		const bool used = std::ranges::any_of(group.fields, [&](const FieldSchema &field) { return doc.value->Has(String(field.key)); });
		f.PushId(group.id);
		const std::string title = std::format("schema.group.{}", group.id);
		f.Section(used ? Ico(MI::FOLDER_OPEN) : Ico(MI::FOLDER), (ui::I18n().Contains(title) ? std::string(ui::Tr(title)) : Humanize(group.id)) + "##" + group.id, used || !m_filter.empty());
		Fields(f, {}, group.fields, nullptr);
		f.PopId();
	}
	// Clés que le schéma ne connaît pas.
	std::vector<std::string> others;
	for (const auto &[key, _] : doc.value->AsObject())
		if (!kind.Field(std::string_view(key)) && (m_filter.empty() || Lower(std::string_view(key)).contains(m_filter)))
			others.emplace_back(key);
	if (others.empty())
		return;
	f.Section(Ico(MI::DATA_OBJECT), ui::Tr("studio.data.others"));
	for (const std::string &key : others)
		Field(f, key, InferField(key, doc.value->Get(String(key))), Humanize(key));
}

/// `at` : objet dont montrer aussi les clés inconnues ; nul au premier niveau.
void DataForm::Fields(ui::Form &f, const std::string &base, const std::vector<FieldSchema> &fields, const NodePtr &at) {
	for (const FieldSchema &field : fields) {
		const std::string path = JoinPath(base, field.key);
		if (at || Matches(path, field))
			Field(f, path, field, Label(m_kind, path));
	}
	if (!at || !at->IsObject())
		return;
	for (const auto &[key, value] : at->AsObject())
		if (std::ranges::find(fields, std::string_view(key), [](const FieldSchema &s) { return std::string_view(s.key); }) == fields.end())
			Field(f, JoinPath(base, std::string_view(key)), InferField(std::string_view(key), value), Humanize(std::string_view(key)));
}

void DataForm::Field(ui::Form &f, const std::string &path, const FieldSchema &declared, std::string_view label) {
	const NodePtr value = ValueAt(m_doc->value, path);
	const FieldSchema &field = value ? VariantFor(declared, value) : declared.type == ValueType::OneOf && !declared.fields.empty() ? declared.fields.front() : declared;
	f.PushId(path);
	const auto trailing = [&] {
		if (declared.type == ValueType::OneOf && declared.fields.size() > 1) {
			std::vector<ui::Form::MenuEntry> forms;
			for (const FieldSchema &variant : declared.fields)
				forms.push_back({TypeLabel(variant)});
			if (const int picked = f.Menu(Ico(MI::SWAP_HORIZ), ui::Tr("studio.data.variant"), forms); picked >= 0)
				Set(path, DefaultValue(declared.fields[size_t(picked)]));
		}
		if (f.ToolButton(Ico(MI::BACKSPACE), ui::Tr("studio.data.reset"), value != nullptr)) {
			m_raw.erase(path);
			Remove(path);
		}
	};
	const int buttons = declared.type == ValueType::OneOf && declared.fields.size() > 1 ? 2 : 1;
	if (value && !Accepts(field, value)) { // forme inattendue : on montre le JSON tel quel
		ButtonRow(f, {1.f}, buttons);
		Json(f, path, value, label);
		trailing();
		f.PopId();
		return;
	}
	const bool simple = !field.Compound() && field.type != ValueType::Any;
	const bool showsAbsent = simple && (!field.fallback.empty() || IsText(field.type) || field.type == ValueType::LongText || field.type == ValueType::Message || field.type == ValueType::Choice);
	if (!value && !showsAbsent) { // absent, sans valeur par défaut connue : une ligne pour l'ajouter
		const ui::Form::ItemEvent e = f.Item(label, {.icon = Ico(MI::ADD), .dim = true, .tooltip = Help(m_kind, path)});
		if (e.clicked) {
			Set(path, DefaultValue(field));
			Toggle(path, true);
		}
	} else if (field.Compound()) {
		Compound(f, path, declared, value, label);
	} else if (field.type == ValueType::Any) {
		ButtonRow(f, {1.f}, buttons);
		Json(f, path, value, label);
		trailing();
	} else if (IsText(field.type)) {
		const std::string text = value ? std::string(value->AsString()) : std::string();
		const bool pick = field.type != ValueType::Text;
		const bool jump = field.type == ValueType::Reference || field.type == ValueType::Function;
		const bool known = m_store.Known(field, m_doc->definition.plugin, text);
		const ui::Theme &th = f.Host().GetTheme();
		ButtonRow(f, {-kLabelWidth, 1.f}, buttons + int(pick) + int(jump));
		const std::string help = Help(m_kind, path);
		f.Label(label, known ? sdl3::Color{0, 0, 0, 0} : th.warning, 13, known ? std::string_view(help) : ui::Tr("studio.data.unknown_reference"));
		Named(f, path, field, value);
		trailing();
		Picker(f, path, field);
	} else if (field.type == ValueType::Message) {
		if (field.size == 0) {
			ButtonRow(f, {-kLabelWidth, 1.f}, buttons + 1);
			f.Label(label, {0, 0, 0, 0}, 13, Help(m_kind, path));
		} else {
			ButtonRow(f, {1.f}, buttons + 1);
		}
		Message(f, path, field, value, label);
		trailing();
	} else if (field.type == ValueType::Int || field.type == ValueType::Float || field.type == ValueType::Choice) {
		ButtonRow(f, {-kLabelWidth, 1.f}, buttons);
		f.Label(label, {0, 0, 0, 0}, 13, Help(m_kind, path));
		Scalar(f, path, field, value, {});
		trailing();
	} else {
		ButtonRow(f, {1.f}, buttons);
		Scalar(f, path, field, value, label);
		trailing();
	}
	f.PopId();
}

void DataForm::Message(ui::Form &f, const std::string &path, const FieldSchema &field, const NodePtr &value, std::string_view label) {
	std::string text = DataStore::Text(*m_doc, value);
	const std::string key(value && value->IsString() ? std::string_view(value->AsString()) : std::string_view());
	if (field.size == 0 ? f.TextInput("##text", text, nullptr, key) : f.TextBox(std::string(label) + "##value", text, 60.f))
		m_store.SetText(*m_doc, path, text);
	const bool translatable = i18n::LooksLikeKey(key);
	if (f.ToolButton(Ico(MI::TRANSLATE), translatable ? i18n::Fmt("studio.data.translate", key) : std::string(ui::Tr("studio.data.not_translatable")), translatable))
		m_bench.openTranslation(m_doc->definition.plugin, key);
}

/// Champ de texte et ses boutons : liste des valeurs connues, aller à la définition.
void DataForm::Named(ui::Form &f, const std::string &path, const FieldSchema &field, const NodePtr &value) {
	std::string text = value ? std::string(value->AsString()) : std::string();
	if (f.TextInput("##text", text, nullptr, field.fallback))
		Set(path, Node::MakeString(text));
	if (field.type == ValueType::Text)
		return;
	if (f.ToolButton(Ico(IconOf(field.type)), ui::Tr("studio.data.pick"), true, m_picker == path)) {
		m_picker = m_picker == path ? std::string() : path;
		m_search.clear();
		m_hasPick = false;
	}
	if (field.type == ValueType::Reference) {
		std::string target;
		for (const std::string &kind : field.args)
			if (const std::string key = kind + " " + (kind == "plugin" ? text : voxel::BlockRegistry::Qualify(text, m_doc->definition.plugin)); target.empty() && !text.empty() && m_store.Find(key))
				target = key;
		if (f.ToolButton(Ico(MI::OPEN_IN_NEW), ui::Tr("studio.data.open_reference"), !target.empty()))
			m_bench.openDefinition(target, {});
	} else if (field.type == ValueType::Function) {
		const auto where = text.empty() ? std::nullopt : m_store.FindFunction(text);
		if (f.ToolButton(Ico(MI::OPEN_IN_NEW), ui::Tr("studio.data.open_function"), where.has_value()))
			m_bench.openFile(where->first, where->second, 1);
	}
}

void DataForm::Scalar(ui::Form &f, const std::string &path, const FieldSchema &field, const NodePtr &value, std::string_view label) {
	const std::string id = std::string(label) + "##value";
	const auto number = [&](double v) { return field.whole ? Node::MakeInt(std::llround(v)) : Node::MakeFloat(std::round(v * 1e5) / 1e5); };
	switch (field.type) {
	case ValueType::Bool: {
		bool on = value ? value->AsBool() : field.fallback == "true";
		if (f.Checkbox(id, on, Help(m_kind, path)))
			Set(path, Node::MakeBool(on));
		break;
	}
	case ValueType::Int: {
		int v = int(std::lround(value ? value->AsNumber() : Fallback(field)));
		if (field.max - field.min <= 256) {
			if (f.SliderInt(id, v, int(field.min), int(field.max)))
				Set(path, Node::MakeInt(v));
			break;
		}
		float wide = float(v);
		if (f.Number(id, wide, 1.f, 0, float(field.min), float(field.max)))
			Set(path, number(wide));
		break;
	}
	case ValueType::Float: {
		float v = float(value ? value->AsNumber() : Fallback(field));
		const double span = field.max - field.min;
		const bool changed = span <= 128 ? f.SliderFloat(id, v, float(field.min), float(field.max), span <= 4 ? 3 : 2)
										 : f.Number(id, v, span > 1e6 ? 0.1f : float(std::clamp(span / 1000.0, 0.1, 10.0)), 2, float(field.min), float(field.max));
		if (changed)
			Set(path, number(v));
		break;
	}
	case ValueType::Choice: {
		std::vector<std::string_view> options;
		const std::string current(value ? value->AsString() : std::string_view(field.fallback));
		int index = -1;
		if (!std::ranges::contains(field.args, current)) { // absent, ou valeur hors de la liste
			options.push_back(current.empty() ? std::string_view("—") : std::string_view(current));
			index = 0;
		}
		for (const std::string &arg : field.args) {
			if (arg == current)
				index = int(options.size());
			options.push_back(arg);
		}
		if (f.Choice(id, index, options) && index >= 0 && size_t(index) < options.size() && options[size_t(index)] != "—")
			Set(path, Node::MakeString(std::string(options[size_t(index)])));
		break;
	}
	case ValueType::Color: {
		const bool unit = !field.args.empty();
		const double scale = unit ? 255.0 : 1.0;
		const NodePtr source = value ? value : DefaultValue(field);
		std::array<uint8_t, 4> c{0, 0, 0, 255};
		for (size_t i = 0; i < source->items.size() && i < 4; ++i)
			c[i] = uint8_t(std::clamp(std::lround(source->items[i]->AsNumber() * scale), 0l, 255l));
		sdl3::Color color{c[0], c[1], c[2], c[3]};
		if (f.ColorEdit(id, color)) {
			NodePtr out = Node::MakeArray();
			const uint8_t parts[] = {color.r, color.g, color.b, color.a};
			for (size_t i = 0; i < (color.a != 255 || source->items.size() > 3 ? 4u : 3u); ++i)
				out->Push(unit ? Node::MakeFloat(std::round(parts[i] / 255.0 * 1000) / 1000) : Node::MakeInt(parts[i]));
			Set(path, out);
		}
		break;
	}
	case ValueType::Vector: {
		std::array<float, 4> v{};
		const NodePtr source = value ? value : DefaultValue(field);
		const size_t n = std::min<size_t>(source->items.size(), 4);
		for (size_t i = 0; i < n; ++i)
			v[i] = float(source->items[i]->AsNumber());
		if (f.DragFloats(id, std::span(v).first(n), field.whole ? 1.f : 0.1f, field.whole ? 0 : 3)) {
			NodePtr out = Node::MakeArray();
			for (size_t i = 0; i < n; ++i)
				out->Push(number(v[i]));
			Set(path, out);
		}
		break;
	}
	case ValueType::LongText: {
		std::string text(value ? value->AsString() : std::string_view{});
		if (f.TextBox(id, text, 60.f))
			Set(path, Node::MakeString(text));
		break;
	}
	case ValueType::Message: Message(f, path, field, value, label); break;
	case ValueType::Text:
	case ValueType::Reference:
	case ValueType::Tag:
	case ValueType::Texture:
	case ValueType::Sound:
	case ValueType::File:
	case ValueType::Function:
		Named(f, path, field, value);
		break;
	default: // intervalle à bornes facultatives, valeur libre
		Json(f, path, value, label);
		break;
	}
}

/// Valeur libre, écrite en JSON : appliquée dès qu'elle est lisible.
void DataForm::Json(ui::Form &f, const std::string &path, const NodePtr &value, std::string_view label) {
	Raw &raw = m_raw[path];
	if (raw.version != m_doc->version && !raw.wrong) {
		raw.text = Compact(value);
		raw.tall = raw.text.size() > 40;
		if (raw.tall)
			raw.text = std::string(dataio::WriteJson(value, 2));
	}
	raw.version = m_doc->version;
	const std::string id = std::format("{}{}##json", raw.wrong ? "⚠ " : "", label);
	const float lines = float(std::clamp<std::ptrdiff_t>(std::ranges::count(raw.text, '\n') + 1, 4, 14));
	const bool changed = raw.tall ? f.CodeBox(id, raw.text, ui::JsonSyntax(), raw.errorLine, lines * 17.f + 26.f) : !label.empty() ? f.TextBox(id, raw.text, 30.f) : f.TextInput(id, raw.text);
	if (!changed)
		return;
	const auto parsed = dataio::ParseJson(StringView(raw.text));
	raw.wrong = !parsed;
	raw.errorLine = parsed ? 0 : std::max(1, parsed.Error().line);
	if (!parsed)
		return;
	Set(path, parsed.Value());
	raw.version = m_doc->version; // le texte tapé reste tel quel
}

void DataForm::DescribeJson(ui::Form &f, DataDocument &doc) {
	m_doc = &doc;
	Raw &raw = m_raw["$"];
	if (raw.version != doc.version && !raw.wrong)
		raw.text = std::string(dataio::WriteJson(doc.value, 2));
	raw.version = doc.version;
	f.BeginBar();
	f.Label(!raw.wrong ? std::string(ui::Tr("studio.data.json.hint")) : raw.error.empty() ? std::string(ui::Tr("studio.data.json.wrong")) : std::format("{} — {}", ui::Tr("studio.data.json.wrong"), i18n::Localize(raw.error)), raw.wrong ? f.Host().GetTheme().danger : f.Host().GetTheme().textDim, 12);
	f.EndBar();
	if (!f.CodeBox("##document", raw.text, ui::JsonSyntax(), raw.wrong ? raw.errorLine : 0))
		return;
	const auto parsed = dataio::ParseJson(StringView(raw.text));
	raw.wrong = !parsed || !parsed.Value()->IsObject();
	raw.errorLine = parsed ? 0 : std::max(1, parsed.Error().line);
	raw.error = parsed ? std::string() : std::string(parsed.Error().Format());
	if (raw.wrong)
		return;
	m_store.Edit(doc, "$", [](const NodePtr &) {});
	doc.value = parsed.Value();
	m_store.Edit(doc, "$", [](const NodePtr &) {}); // défauts recalculés
	raw.version = doc.version;
}

// ── Objets, listes, dictionnaires ──

void DataForm::Compound(ui::Form &f, const std::string &path, const FieldSchema &declared, const NodePtr &value, std::string_view label) {
	const FieldSchema &field = VariantFor(declared, value);
	const bool open = Open(path, field.type == ValueType::Object || value->Size() <= 4) || !m_filter.empty();
	const bool many = field.type != ValueType::Object, variants = declared.type == ValueType::OneOf && declared.fields.size() > 1;
	ButtonRow(f, {1.f}, 1 + int(many) + int(variants));
	const std::string title = many ? std::format("{}  ({})##head", label, value->Size()) : std::format("{}##head", label);
	if (f.Item(title, {.icon = Ico(open ? MI::EXPAND_MORE : MI::CHEVRON_RIGHT), .tooltip = Help(m_kind, path)}).clicked)
		Toggle(path, !open);
	if (many && f.ToolButton(Ico(MI::ADD), ui::Tr("studio.data.add"))) {
		std::string at = JoinPath(path, std::to_string(value->Size()));
		if (field.type == ValueType::Map)
			for (int n = 1;; ++n)
				if (const std::string key = std::format("new_{}", n); !value->Has(String(key))) {
					at = JoinPath(path, key);
					break;
				}
		Set(at, DefaultValue(field.fields.empty() ? FieldSchema{} : field.fields[0]));
		Toggle(path, true);
		Toggle(at, true);
	}
	if (variants) {
		std::vector<ui::Form::MenuEntry> forms;
		for (const FieldSchema &variant : declared.fields)
			forms.push_back({TypeLabel(variant)});
		if (const int picked = f.Menu(Ico(MI::SWAP_HORIZ), ui::Tr("studio.data.variant"), forms); picked >= 0)
			Set(path, DefaultValue(declared.fields[size_t(picked)]));
	}
	if (f.ToolButton(Ico(MI::BACKSPACE), ui::Tr("studio.data.reset")))
		Remove(path);
	if (!open)
		return;
	const NodePtr now = ValueAt(m_doc->value, path); // peut venir de changer
	if (!now)
		return;
	f.BeginGroup();
	if (many)
		Elements(f, path, field, now);
	else
		Fields(f, path, field.fields, now);
	f.EndGroup();
}

void DataForm::ElementMenu(ui::Form &f, const std::string &path, bool list, size_t index, size_t count) {
	const ui::Form::MenuEntry entries[] = {
		{ui::Tr("studio.explorer.duplicate")},
		{ui::Tr("studio.data.move_up"), list && index > 0},
		{ui::Tr("studio.data.move_down"), list && index + 1 < count},
		{ui::Tr("ui.action.delete")},
	};
	switch (f.Menu(Ico(MI::MORE_VERT), ui::Tr("studio.data.actions"), entries)) {
	case 0: m_store.Edit(*m_doc, "+" + path, [&](const NodePtr &root) { DuplicateAt(root, path); }); break;
	case 1: m_store.Edit(*m_doc, "^" + path, [&](const NodePtr &root) { MoveAt(root, path, -1); }); break;
	case 2: m_store.Edit(*m_doc, "v" + path, [&](const NodePtr &root) { MoveAt(root, path, 1); }); break;
	case 3: Remove(path); break;
	default: break;
	}
}

void DataForm::Elements(ui::Form &f, const std::string &path, const FieldSchema &field, const NodePtr &value) {
	const bool list = field.type == ValueType::List;
	std::vector<std::pair<std::string, NodePtr>> elements;
	if (list)
		for (size_t i = 0; i < value->items.size(); ++i)
			elements.emplace_back(std::to_string(i), value->items[i]);
	else
		for (const auto &[key, child] : value->AsObject())
			elements.emplace_back(std::string(key), child);
	constexpr size_t kShown = parameters::layout::kListedElements; // au-delà, la vue JSON
	for (size_t i = 0; i < elements.size() && i < kShown; ++i) {
		const auto &[key, child] = elements[i];
		const std::string at = JoinPath(path, key);
		const FieldSchema declared = field.fields.empty() || field.fields[0].type == ValueType::Any ? InferField({}, child) : field.fields[0];
		const FieldSchema &shape = VariantFor(declared, child);
		f.PushId(at);
		const auto name = [&] { // clé d'un dictionnaire : renommée à la validation, sinon le chemin changerait à chaque frappe
			Raw &raw = m_raw["@" + at];
			if (raw.version == 0)
				raw.text = key, raw.version = 1;
			bool submitted = false;
			(void)f.TextInput("##key", raw.text, &submitted);
			if (submitted && raw.text != key) {
				bool done = false;
				m_store.Edit(*m_doc, "@" + at, [&](const NodePtr &root) { done = RenameAt(root, at, raw.text); });
				if (!done)
					m_bench.SetStatus(i18n::Msg("studio.content.error.exists", raw.text));
				m_raw.erase("@" + at);
			}
		};
		if (!Accepts(shape, child)) {
			f.Row({1.f, 0.f});
			Json(f, at, child, key);
			ElementMenu(f, at, list, i, elements.size());
		} else if (shape.Compound()) {
			const bool open = Open(at, false);
			const std::string title = list ? std::format("{}. {}##item", i + 1, Summary(child)) : std::format("{}##item", key);
			f.Row({1.f, 0.f});
			if (f.Item(title, {.icon = Ico(open ? MI::EXPAND_MORE : MI::CHEVRON_RIGHT)}).clicked)
				Toggle(at, !open);
			ElementMenu(f, at, list, i, elements.size());
			if (open) {
				f.BeginGroup();
				if (!list) {
					f.Row({.6f, 1.f});
					f.Label(ui::Tr("studio.data.key"));
					name();
				}
				if (const NodePtr now = ValueAt(m_doc->value, at)) {
					if (shape.type == ValueType::Object)
						Fields(f, at, shape.fields, now);
					else
						Elements(f, at, shape, now);
				}
				f.EndGroup();
			}
		} else {
			const bool text = IsText(shape.type), pick = text && shape.type != ValueType::Text;
			const bool jump = shape.type == ValueType::Reference || shape.type == ValueType::Function;
			if (list) {
				ButtonRow(f, {1.f}, 1 + int(pick) + int(jump));
			} else {
				ButtonRow(f, {.7f, 1.f}, 1 + int(pick) + int(jump));
				name();
			}
			Scalar(f, at, shape, child, {});
			ElementMenu(f, at, list, i, elements.size());
			if (pick)
				Picker(f, at, shape);
		}
		f.PopId();
	}
	if (elements.size() > kShown)
		f.Label(i18n::Fmt("studio.data.more", elements.size() - kShown), f.Host().GetTheme().textDim, 12);
}

/// Liste cherchable des valeurs connues, sous le champ.
void DataForm::Picker(ui::Form &f, const std::string &path, const FieldSchema &field) {
	if (m_picker != path)
		return;
	if (std::exchange(m_hasPick, false)) {
		Set(path, Node::MakeString(m_picked));
		m_picker.clear();
		return;
	}
	const auto all = m_store.Options(field, m_doc->definition.plugin);
	f.PushId("picker");
	(void)f.TextInput("##search", m_search, nullptr, ui::Tr("studio.data.search"), ui::icons::Codepoint(ui::icons::MaterialIcons::SEARCH));
	const std::string query = Lower(m_search);
	const auto shown = std::make_shared<std::vector<std::string>>();
	for (const std::string &name : *all)
		if (query.empty() || Lower(name).contains(query))
			shown->push_back(name);
	const bool texture = field.type == ValueType::Texture;
	const bool block = field.type == ValueType::Tag || std::ranges::contains(field.args, "block");
	f.Widget("list", ui::Signature{}.Add(query).Add(all->size()).Add(path).value, [this, shown, texture, block, th = f.Host().GetTheme()] {
		ui::CellGridOptions grid;
		grid.count = shown->size();
		grid.cellHeight = 26.f;
		grid.gap = 1.f;
		grid.paint = [this, shown, texture, block, th](sdl3::Canvas &c, const sdl3::FRect &r, size_t i, bool hovered) {
			const std::string &name = (*shown)[i];
			if (hovered)
				c.FillRoundRect(r, 4, th.widgetHover);
			float x = r.x + 8;
			if (texture || block) {
				const sdl3::FRect icon{r.x + 5, r.y + 4, 18, 18};
				if (texture) {
					if (sdl3::Texture *t = m_bench.TexturePreview(name))
						c.Image(*t, icon);
				} else if (m_bench.app.content.blocks.Find(name) != voxel::kAir) {
					c.FillRoundRect(icon, 3, m_bench.BlockColor(name));
				}
				x += 22;
			}
			c.Text(x, r.y + 5, c.Ellipsize(name, r.Right() - x - 6, 13), th.text, 13);
		};
		grid.onClick = [this, shown](size_t i, const ui::PointerEvent &) {
			if (i < shown->size()) {
				m_picked = (*shown)[i];
				m_hasPick = true;
			}
		};
		return ui::Scroll().Class("picker").Height(190.f).Shrink(0.f).Child(ui::CellGrid(std::move(grid)));
	});
	f.PopId();
}

} // namespace voxelia::studio
