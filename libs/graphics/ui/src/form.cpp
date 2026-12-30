#include "ui/form.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

#include <SDL3/SDL.h>

namespace ui {

namespace {

/// Texte montré : ce qui précède « ## ».
std::string Shown(std::string_view label) { return std::string(label.substr(0, label.find("##"))); }

std::string Name(uint64_t id) { return std::format("f{:x}", id); }

uint64_t Tint(Color c) { return uint64_t(c.r) << 24 | uint64_t(c.g) << 16 | uint64_t(c.b) << 8 | c.a; }

constexpr Color kAxis[] = {{226, 72, 72, 255}, {86, 196, 92, 255}, {76, 140, 236, 255}, {150, 150, 160, 255}};

} // namespace

void Form::Begin() {
	++m_frame;
	m_ops.clear();
	m_ids.assign(1, 0x51ed270b7a3f1c95ull);
	m_open.clear();
}

void Form::PushId(std::string_view id) { m_ids.push_back(Signature{m_ids.back()}.Add(id).value); }
void Form::PushId(uint64_t id) { m_ids.push_back(Signature{m_ids.back()}.Add(id).value); }
void Form::PopId() { m_ids.pop_back(); }

uint64_t Form::IdOf(std::string_view label) const {
	const size_t cut = label.find("##");
	return Signature{m_ids.back()}.Add(cut == std::string_view::npos ? label : label.substr(cut)).value;
}

std::shared_ptr<Form::State> Form::Share(uint64_t id) {
	std::shared_ptr<State> &s = m_states[id];
	if (!s)
		s = std::make_shared<State>();
	s->frame = m_frame;
	return s;
}
Form::State &Form::StateOf(uint64_t id) { return *Share(id); }

void Form::Add(uint64_t key, std::function<WidgetBuilder()> make) { m_ops.push_back({Kind::Cell, key, 0, {}, std::move(make)}); }

void Form::Open(uint64_t key, std::function<WidgetBuilder()> make) {
	m_ops.push_back({Kind::Open, key, 0, {}, std::move(make)});
	m_open.push_back(false);
}
void Form::Close() {
	CloseSection();
	if (m_open.empty())
		return;
	m_open.pop_back();
	m_ops.push_back({Kind::Close, 0, 0, {}, {}});
}
void Form::CloseSection() {
	if (m_open.empty() || !m_open.back())
		return;
	m_open.pop_back();
	m_ops.push_back({Kind::Close, 0, 0, {}, {}});
}

WidgetBuilder Form::Build() const {
	std::vector<WidgetBuilder> stack;
	stack.push_back(Column().Class("form").Width(Length::Pct(100.f)).Height(Length::Pct(100.f)));
	int left = 0;	   // champs encore attendus sur la ligne en cours
	size_t column = 0; // rang dans la ligne
	const std::vector<float> *weights = nullptr;
	const auto endRow = [&] {
		if (weights) {
			WidgetBuilder row = std::move(stack.back());
			stack.pop_back();
			stack.back().Child(std::move(row));
			weights = nullptr;
		}
		left = 0;
	};
	for (const Op &op : m_ops) {
		if (op.kind != Kind::Cell)
			endRow();
		switch (op.kind) {
		case Kind::Cell: {
			WidgetBuilder cell = op.make();
			if (weights) {
				if (const float share = (*weights)[column++]; share > 0.f)
					cell.Width(0.f).Grow(share).MinWidth(0.f);
				else if (share < 0.f)
					cell.Width(-share).Shrink(0.f);
			}
			stack.back().Child(std::move(cell));
			if (weights && --left == 0)
				endRow();
			break;
		}
		case Kind::Open:
		case Kind::OpenSection: stack.push_back(op.make()); break;
		case Kind::OpenRow:
			stack.push_back(ui::Row().Gap(6.f).AlignItems(Align::Center).Shrink(0.f));
			weights = &op.weights;
			left = op.count;
			column = 0;
			break;
		case Kind::Close: {
			WidgetBuilder done = std::move(stack.back());
			stack.pop_back();
			stack.back().Child(std::move(done));
			break;
		}
		}
	}
	endRow();
	while (stack.size() > 1) {
		WidgetBuilder done = std::move(stack.back());
		stack.pop_back();
		stack.back().Child(std::move(done));
	}
	return std::move(stack.front());
}

void Form::End(float dt, const sdl3::FRect &area) {
	while (!m_open.empty())
		Close();
	Signature key;
	for (const Op &op : m_ops) {
		key.Add(uint8_t(op.kind)).Add(op.key).Add(op.count);
		for (const float w : op.weights)
			key.Add(w);
	}
	if (m_ui->Rebuild(key.value, [this] { return Build(); }))
		std::erase_if(m_states, [this](const auto &entry) { return entry.second->frame != m_frame; });
	if (const uint64_t id = std::exchange(m_focus, 0))
		(void)m_ui->Focus(Name(id));
	m_ui->Present(dt, area);
}

// ── Disposition ──

void Form::BeginScroll(std::string_view id) {
	const uint64_t key = IdOf(id);
	Open(key, [key] { return Scroll().Id(Name(key)).Grow().Shrink(1.f).MinHeight(0.f); });
	Open(key + 1, [] { return Column().Class("form-body").Gap(6.f).Padding(math::Sides{10.f, 8.f, 14.f, 14.f}); });
}
void Form::EndScroll() {
	Close();
	Close();
}
void Form::BeginBody() {
	Open(0xB0D, [] { return Column().Class("form-body").Gap(6.f).Padding(math::Sides{10.f, 8.f, 10.f, 8.f}).Shrink(0.f); });
}
void Form::EndBody() { Close(); }
void Form::BeginGroup() {
	Open(0x960, [] { return Column().Class("form-group").Gap(6.f).Padding(math::Sides{12.f, 0.f, 0.f, 2.f}).Margin(math::Sides{8.f, 0.f, 0.f, 0.f}).Shrink(0.f); });
}
void Form::EndGroup() { Close(); }
void Form::BeginBar() {
	Open(0xBA2, [] { return Flow().Class("form-bar").Gap(3.f).Padding(math::Sides{8.f, 4.f, 8.f, 4.f}).AlignItems(Align::Center).Shrink(0.f); });
}
void Form::EndBar() { Close(); }
void Form::BeginColumns() {
	Open(0xC01, [] { return ui::Row().Grow().MinHeight(0.f).AlignItems(Align::Stretch); });
}
void Form::BeginColumn(float width) {
	Open(Signature{0xC02}.Add(width).value, [width] {
		WidgetBuilder col = Column().MinHeight(0.f);
		return width > 0.f ? col.Class("form-side").Width(width).Shrink(0.f) : col.Grow().MinWidth(0.f);
	});
}
void Form::EndColumn() { Close(); }
void Form::EndColumns() { Close(); }

void Form::Section(char32_t icon, std::string_view title, bool open) {
	CloseSection();
	const uint64_t id = IdOf(title);
	m_ops.push_back({Kind::OpenSection, Signature{id}.Add(title).value, 0, {}, [id, icon, text = Shown(title), open] {
						 return Expander(text).Id(Name(id)).Icon(icon).Open(open).Class("form-section").Gap(6.f).Shrink(0.f);
					 }});
	m_open.push_back(true);
}
void Form::Row(std::span<const float> weights) {
	m_ops.push_back({Kind::OpenRow, 0x20, int(weights.size()), {weights.begin(), weights.end()}, {}});
}
void Form::Space(float height) {
	Add(Signature{0x5AC}.Add(height).value, [height] { return Box().Height(height).Width(height).Shrink(0.f); });
}
void Form::Separator() {
	Add(0x5E9, [] { return Box().Class("bar-separator").Width(1.f).Height(18.f).Margin(math::Sides{4.f, 0.f, 4.f, 0.f}).Shrink(0.f); });
}
void Form::Fill() {
	Add(0xF11, [] { return Spacer(); });
}

// ── Textes ──

void Form::Label(std::string_view text, Color color, float size, std::string_view tooltip) {
	// Le texte est lié : une valeur qui bouge ne reconstruit rien.
	const uint64_t id = Signature{m_ids.back()}.Add(m_ops.size()).Add(0x1AB).value;
	const auto s = Share(id);
	s->text = Shown(text);
	Add(Signature{id}.Add(Tint(color)).Add(size).Add(tooltip).value, [s, color, size, tip = std::string(tooltip)] {
		WidgetBuilder w = ui::Label(s->text).Bind(s->text).FontSize(size).Ellipsis().Shrink(1.f);
		if (color.a)
			w.Color(color);
		if (!tip.empty())
			w.Tooltip(tip);
		return w;
	});
}
void Form::Wrapped(std::string_view text, Color color, float size) {
	const uint64_t id = Signature{m_ids.back()}.Add(m_ops.size()).Add(0x1AC).value;
	const auto s = Share(id);
	s->text = Shown(text);
	Add(Signature{id}.Add(Tint(color)).Add(size).value, [s, color, size] {
		WidgetBuilder w = ui::Label(s->text).Bind(s->text).FontSize(size).WordWrap().Shrink(0.f);
		return color.a ? w.Color(color) : w;
	});
}
void Form::Empty(char32_t icon, std::string_view title, std::string_view text) {
	Add(Signature{0xE49}.Add(title).Add(text).value,
		[icon, t = std::string(title), d = std::string(text)] { return Column().Grow().Justify(Justify::Center).Child(EmptyState(icon, t, d)); });
}

// ── Champs ──

bool Form::Button(std::string_view label, bool enabled, bool primary, std::string_view tooltip) {
	const uint64_t id = IdOf(label);
	const auto s = Share(id);
	Add(Signature{id}.Add(label).Add(enabled).Add(primary).Add(tooltip).value, [s, id, text = Shown(label), enabled, primary, tip = std::string(tooltip)] {
		WidgetBuilder w = ui::Button(text).Id(Name(id)).Class("small").Disabled(!enabled).OnClick([s] { s->clicked = true; });
		if (primary)
			w.Class("primary");
		if (!tip.empty())
			w.Tooltip(tip);
		return w;
	});
	return std::exchange(s->clicked, false) && enabled;
}

bool Form::ToolButton(char32_t icon, std::string_view tooltip, bool enabled, bool active) {
	const uint64_t id = Signature{IdOf(tooltip)}.Add(uint32_t(icon)).value;
	const auto s = Share(id);
	Add(Signature{id}.Add(enabled).Add(active).value, [s, id, icon, enabled, active, tip = Shown(tooltip)] {
		return ui::ToolButton(icon).Id(Name(id)).Tooltip(tip).Disabled(!enabled).Selected(active).OnClick([s] { s->clicked = true; });
	});
	return std::exchange(s->clicked, false) && enabled;
}

bool Form::Checkbox(std::string_view label, bool &value, std::string_view tooltip) {
	const uint64_t id = IdOf(label);
	const auto s = Share(id);
	const bool changed = s->flag != s->pushedFlag;
	if (changed)
		value = s->flag;
	s->flag = s->pushedFlag = value;
	Add(Signature{id}.Add(label).Add(tooltip).value, [s, id, text = Shown(label), tip = std::string(tooltip)] {
		WidgetBuilder w = ui::Checkbox(text).Id(Name(id)).Bind(s->flag).Height(24.f);
		return tip.empty() ? w : w.Tooltip(tip);
	});
	return changed;
}

bool Form::SliderFloat(std::string_view label, float &value, float min, float max, int decimals, std::string_view suffix) {
	math::F32Parameter p; // sans pas : curseur continu
	p.value = p.min = min, p.max = max, p.decimals = decimals, p.suffix = suffix;
	return Slider(label, value, p);
}
bool Form::Slider(std::string_view label, float &value, const math::F32Parameter &p) {
	const uint64_t id = IdOf(label);
	const auto s = Share(id);
	const bool changed = s->values[0] != s->pushed[0];
	if (changed)
		value = s->values[0];
	s->values[0] = s->pushed[0] = value;
	Add(Signature{id}.Add(label).Add(p.min).Add(p.max).Add(p.step).Add(p.value).Add(p.decimals).Add(p.suffix).value, [s, id, text = Shown(label), p, unit = std::string(p.suffix)] {
		math::F32Parameter q = p;
		q.suffix = unit; // celle de `p` peut avoir disparu
		WidgetBuilder slider = ui::Slider(q).Id(Name(id)).Bind(s->values[0]).Grow().MinWidth(90.f);
		return text.empty() ? slider : ui::Row().Class("form-row").Gap(8.f).AlignItems(Align::Center).Shrink(0.f)
			.Children({ui::Label(text).FontSize(13.f).Ellipsis().Width(Length::Pct(38.f)).Tooltip(text), std::move(slider)});
	});
	return changed;
}
bool Form::SliderInt(std::string_view label, int &value, int min, int max) {
	float v = float(value);
	const bool changed = SliderFloat(label, v, float(min), float(max), 0) && int(std::lround(v)) != value;
	value = int(std::lround(v));
	return changed;
}
bool Form::Slider(std::string_view label, int &value, const math::I32Parameter &p) {
	float v = float(value);
	const bool changed = Slider(label, v, p.Float()) && int(std::lround(v)) != value;
	value = int(std::lround(v));
	return changed;
}
bool Form::Number(std::string_view label, float &value, const math::F32Parameter &p) { return Number(label, value, p.step, p.decimals, p.min, p.max, p.suffix); }
bool Form::Number(std::string_view label, int &value, const math::I32Parameter &p) {
	float v = float(value);
	const bool changed = Number(label, v, p.Float()) && int(std::lround(v)) != value;
	value = p.Clamp(int(std::lround(v)));
	return changed;
}
bool Form::DragFloats(std::string_view label, std::span<float> values, const math::F32Parameter &p) { return DragFloats(label, values, p.step, p.decimals, p.min, p.max); }

bool Form::Number(std::string_view label, float &value, float step, int decimals, float min, float max, std::string_view suffix) {
	const uint64_t id = IdOf(label);
	const auto s = Share(id);
	const bool changed = s->values[0] != s->pushed[0];
	if (changed)
		value = s->values[0];
	s->values[0] = s->pushed[0] = value;
	Add(Signature{id}.Add(label).Add(min).Add(max).value, [s, id, text = Shown(label), step, decimals, min, max, unit = std::string(suffix)] {
		WidgetBuilder box = SpinBox(min, max, step).Id(Name(id)).Bind(s->values[0]).ShowValue(decimals, unit).Height(26.f).MinWidth(84.f);
		return text.empty() ? box : ui::Row().Class("form-row").Gap(8.f).AlignItems(Align::Center).Shrink(0.f)
			.Children({ui::Label(text).FontSize(13.f).Ellipsis().Tooltip(text), std::move(box.Grow())});
	});
	return changed;
}

bool Form::DragFloats(std::string_view label, std::span<float> values, float step, int decimals, float min, float max) {
	const uint64_t id = IdOf(label);
	const auto s = Share(id);
	const size_t n = std::min<size_t>(values.size(), 4);
	const bool changed = !std::equal(s->values, s->values + n, s->pushed);
	for (size_t i = 0; i < n; ++i) {
		if (changed)
			values[i] = s->values[i];
		s->values[i] = s->pushed[i] = values[i];
	}
	Add(Signature{id}.Add(label).Add(n).Add(min).Add(max).value, [s, id, n, text = Shown(label), step, decimals, min, max] {
		WidgetBuilder fields = ui::Row().Gap(5.f);
		for (size_t i = 0; i < n; ++i) {
			WidgetBuilder box = SpinBox(min, max, step).Id(std::format("{}.{}", Name(id), i)).Bind(s->values[i]).ShowValue(decimals).Height(26.f).Width(0.f).Grow().MinWidth(44.f);
			fields.Child(n > 1 ? box.Swatch(kAxis[i]) : box);
		}
		return Column().Gap(3.f).Shrink(0.f).Children({ui::Label(text).FontSize(12.f).Opacity(0.75f).Ellipsis(), std::move(fields)});
	});
	return changed;
}

bool Form::Choice(std::string_view label, int &index, std::span<const std::string_view> options) {
	const uint64_t id = IdOf(label);
	const auto s = Share(id);
	const bool changed = s->index != s->pushedIndex;
	if (changed)
		index = s->index;
	s->index = s->pushedIndex = index;
	Signature key{id};
	key.Add(label);
	std::vector<std::string> items;
	for (const std::string_view o : options) {
		key.Add(o);
		items.emplace_back(o);
	}
	Add(key.value, [s, id, text = Shown(label), items = std::move(items)] {
		WidgetBuilder box = ComboBox().Id(Name(id)).Options(items).Bind(s->index).Height(28.f).MinWidth(90.f);
		return text.empty() ? box : ui::Row().Class("form-row").Gap(8.f).AlignItems(Align::Center).Shrink(0.f)
			.Children({ui::Label(text).FontSize(13.f).Ellipsis().Width(Length::Pct(38.f)).Tooltip(text), std::move(box.Grow())});
	});
	return changed;
}

bool Form::TextInput(std::string_view label, std::string &text, bool *submitted, std::string_view placeholder, char32_t icon) {
	const uint64_t id = IdOf(label);
	const auto s = Share(id);
	const bool changed = s->text != s->pushedText;
	if (changed)
		text = s->text;
	s->text = s->pushedText = text;
	if (submitted)
		*submitted = s->submitted;
	s->submitted = false;
	if (std::exchange(m_focusNext, false))
		m_focus = id;
	Add(Signature{id}.Add(placeholder).Add(uint32_t(icon)).value, [s, id, icon, hint = std::string(placeholder)] {
		return LineEdit().Icon(icon).Id(Name(id)).Bind(s->text).Placeholder(hint).Height(28.f).MinWidth(90.f).Shrink(0.f).OnSubmit([s] { s->submitted = true; });
	});
	return changed;
}

bool Form::TextBox(std::string_view label, std::string &text, float height) {
	const uint64_t id = IdOf(label);
	const auto s = Share(id);
	const bool changed = s->text != s->pushedText;
	if (changed)
		text = s->text;
	s->text = s->pushedText = text;
	Add(Signature{id}.Add(label).Add(height).value, [s, id, shown = Shown(label), height] {
		WidgetBuilder box = TextArea().Id(Name(id)).Bind(s->text).Height(height).Shrink(0.f);
		return shown.empty() ? box : Column().Gap(3.f).Shrink(0.f).Children({ui::Label(shown).FontSize(12.f).Opacity(0.75f).Ellipsis(), std::move(box)});
	});
	return changed;
}

bool Form::CodeBox(std::string_view label, std::string &text, std::shared_ptr<const SyntaxRules> syntax, int errorLine, float height) {
	const uint64_t id = IdOf(label);
	const auto s = Share(id);
	const bool changed = s->text != s->pushedText;
	if (changed)
		text = s->text;
	s->text = s->pushedText = text;
	Add(Signature{id}.Add(label).Add(height).Add(errorLine).value, [s, id, shown = Shown(label), syntax = std::move(syntax), errorLine, height] {
		const auto sized = [height](WidgetBuilder w) { return height > 0.f ? std::move(w).Height(height).Shrink(0.f) : std::move(w).Grow().MinHeight(0.f); };
		WidgetBuilder box = sized(CodeEditor().Id(Name(id)).Bind(s->text).Syntax(syntax).ErrorLine(errorLine));
		if (shown.empty())
			return box;
		WidgetBuilder column = Column().Gap(3.f);
		column.Children({ui::Label(shown).FontSize(12.f).Opacity(0.75f).Ellipsis(), std::move(box)});
		return height > 0.f ? column.Shrink(0.f) : column.Grow().MinHeight(0.f);
	});
	return changed;
}

bool Form::ColorEdit(std::string_view label, Color &value) {
	const uint64_t id = IdOf(label);
	const auto s = Share(id);
	const auto same = [](Color a, Color b) { return Tint(a) == Tint(b); };
	bool changed = !same(s->color, s->pushedColor);
	if (s->text != s->pushedText)
		if (const auto typed = Color::FromName(s->text)) {
			s->color = {typed->r, typed->g, typed->b, value.a};
			changed = !same(s->color, value);
			s->pushedText = s->text;
		}
	if (changed)
		value = s->color;
	if (!same(value, s->pushedColor) && !(changed && s->pushedText == s->text && !s->text.empty() && Color::FromName(s->text) && same(*Color::FromName(s->text), {value.r, value.g, value.b, 255})))
		s->text = s->pushedText = std::format("#{:02x}{:02x}{:02x}", value.r, value.g, value.b);
	s->color = s->pushedColor = value;
	Add(Signature{id}.Add(label).Add(s->open).value, [s, id, shown = Shown(label)] {
		WidgetBuilder swatch = Custom([s](sdl3::Canvas &c, const sdl3::FRect &r) {
			c.FillRoundRect(r, 5, s->color);
			c.StrokeRoundRect(r, 5, {255, 255, 255, 50});
		}).Width(28.f).Height(22.f).Shrink(0.f).PassThrough();
		WidgetBuilder head = ui::Row().Class("form-row").Gap(8.f).AlignItems(Align::Center).Shrink(0.f);
		if (!shown.empty())
			head.Child(ui::Label(shown).FontSize(13.f).Ellipsis().Width(Length::Pct(38.f)).Tooltip(shown));
		head.Child(Box().Id(Name(id)).Width(28.f).Height(22.f).Shrink(0.f).OnClick([s] { s->open = !s->open; }).Child(std::move(swatch)));
		head.Child(LineEdit().Id(Name(id) + ".text").Bind(s->text).Height(26.f).Grow().MinWidth(70.f));
		WidgetBuilder all = Column().Gap(6.f).Shrink(0.f).Child(std::move(head));
		if (s->open)
			all.Child(ColorPicker(Name(id) + ".picker", s->color));
		return all;
	});
	return changed;
}

int Form::Menu(char32_t icon, std::string_view tooltip, std::span<const MenuEntry> entries, std::string_view label) {
	const uint64_t id = Signature{IdOf(tooltip)}.Add(uint32_t(icon)).value;
	const auto s = Share(id);
	Signature key{id};
	key.Add(label);
	std::vector<std::pair<std::string, bool>> items;
	for (const MenuEntry &e : entries) {
		key.Add(e.label).Add(e.enabled);
		items.emplace_back(e.label, e.enabled);
	}
	Add(key.value, [s, id, icon, tip = Shown(tooltip), text = std::string(label), items = std::move(items)] {
		std::vector<MenuItem> menu;
		for (size_t i = 0; i < items.size(); ++i) {
			MenuItem item;
			item.label = items[i].first;
			item.enabled = items[i].second;
			item.action = [s, i] { s->picked = int(i); };
			menu.push_back(std::move(item));
		}
		WidgetBuilder w = text.empty() ? ui::ToolButton(icon) : ui::Button(text).Icon(icon).Class("small");
		return w.Id(Name(id)).Tooltip(tip).DropMenu(std::move(menu));
	});
	return std::exchange(s->picked, -1);
}

Form::ItemEvent Form::Item(std::string_view label, const ItemOptions &o) {
	const uint64_t id = IdOf(label);
	const auto s = Share(id);
	Add(Signature{id}.Add(label).Add(uint32_t(o.icon)).Add(o.indent).Add(o.selected).Add(o.dim).Add(uint32_t(o.action)).Add(o.actionTooltip).Add(o.tooltip).value,
		[s, id, o, text = Shown(label), tip = std::string(o.tooltip), actionTip = std::string(o.actionTooltip)] {
			WidgetBuilder row = ui::Row().Class("form-item").Height(26.f).Shrink(0.f).Gap(4.f).AlignItems(Align::Center).Padding(math::Sides{6.f + float(o.indent) * 16.f, 0.f, 4.f, 0.f});
			if (o.selected)
				row.Class("selected");
			if (o.dim)
				row.Opacity(0.5f);
			if (o.icon) {
				WidgetBuilder icon = ImageView(o.icon).Width(18.f).Height(18.f).Shrink(0.f).PassThrough();
				row.Child(o.iconColor.a ? icon.Color(o.iconColor) : icon);
			}
			row.Child(ui::Text(text).FontSize(13.f).Ellipsis().Grow().MinWidth(0.f).PassThrough());
			row.Id(Name(id)).CursorAt([](sdl3::FPoint) { return sdl3::SystemCursor::POINTER; }).OnMouseEvent([s](const PointerEvent &e) {
				if (e.kind == PointerEvent::Kind::Click && e.button == sdl3::MouseButton::Left) {
					s->clicked = true;
					s->mods = e.mods;
				}
			});
			if (!tip.empty())
				row.Tooltip(tip);
			if (o.action)
				row.Child(ui::ToolButton(o.action).Id(Name(id) + ".action").Width(22.f).Height(22.f).Tooltip(actionTip).OnClick([s] { s->action = true; }));
			return row;
		});
	ItemEvent e{s->clicked, s->action, (s->mods & SDL_KMOD_SHIFT) != 0, (s->mods & SDL_KMOD_CTRL) != 0};
	s->clicked = s->action = false;
	return e;
}

int Form::Swatch(std::string_view name, Color color, bool selected, std::string_view tooltip, float size) {
	const uint64_t id = IdOf(name);
	const auto s = Share(id);
	Add(Signature{id}.Add(Tint(color)).Add(selected).Add(size).Add(tooltip).value, [s, id, color, selected, size, tip = std::string(tooltip)] {
		WidgetBuilder w = Box().Id(Name(id)).Class("swatch").Width(size).Height(size).Shrink(0.f).Background(color).BorderRadius(math::Corners{4.f})
			.Border(math::Sides{selected ? 2.f : 1.f}, selected ? Color{255, 255, 255, 255} : Color{255, 255, 255, 40}).CursorAt([](sdl3::FPoint) { return sdl3::SystemCursor::POINTER; }).OnMouseEvent([s](const PointerEvent &e) {
				if (e.kind == PointerEvent::Kind::Click)
					s->picked = e.button == sdl3::MouseButton::Right ? 2 : 1;
			});
		return tip.empty() ? w : w.Tooltip(tip);
	});
	return std::max(0, std::exchange(s->picked, -1));
}

void Form::Canvas(std::string_view name, float height, std::function<void(Context &)> draw) {
	const uint64_t id = IdOf(name);
	const auto s = Share(id);
	s->draw = std::move(draw);
	Add(Signature{id}.Add(height).value, [s, id, height] {
		WidgetBuilder w = Custom([s](Context &ctx) {
			if (s->draw)
				s->draw(ctx);
		}).Id(Name(id));
		return height > 0.f ? w.Height(height).Shrink(0.f) : w.Grow().MinHeight(0.f);
	});
}

void Form::Widget(std::string_view name, uint64_t key, std::function<WidgetBuilder()> build) {
	const uint64_t id = IdOf(name);
	Add(Signature{id}.Add(key).value, [id, build = std::move(build)] { return build().Id(Name(id)); });
}

} // namespace ui
