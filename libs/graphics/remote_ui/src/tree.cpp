// Lecture de l'interface : éléments visibles, références, description JSON.
#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <ranges>
#include <unordered_map>

#include "remote_ui/driver.hpp"

namespace remote {

namespace {

namespace wt = ui::wt;

[[nodiscard]] bool OneOf(std::string_view type, std::initializer_list<const char *> types) {
	return std::ranges::any_of(types, [&](const char *t) { return type == t; });
}

[[nodiscard]] bool IsField(const ui::Node &n) { return OneOf(n.type, {wt::lineedit, wt::textarea, wt::codeeditor}); }
[[nodiscard]] bool IsNumeric(const ui::Node &n) { return OneOf(n.type, {wt::slider, wt::knob, wt::spinbox, wt::progress}); }
[[nodiscard]] bool IsCheck(const ui::Node &n) { return OneOf(n.type, {wt::checkbox, wt::switchbox, wt::toggle, wt::radio}); }
[[nodiscard]] bool IsText(const ui::Node &n) { return OneOf(n.type, {wt::text, wt::label, wt::richtext, wt::section, wt::badge}); }

/// Répond à la souris ou au clavier.
[[nodiscard]] bool Interactive(const ui::Node &n) {
	return IsField(n) || IsCheck(n) || n.customPaint || n.customImmediate || n.onClick || n.onMouseEvent || n.onButtonLeft || n.onButtonRight || !n.menus.empty() ||
		   OneOf(n.type, {wt::button, wt::toolbutton, wt::slider, wt::knob, wt::spinbox, wt::combobox, wt::selectable, wt::menubutton, wt::listview, wt::treeview,
						  wt::tableview, wt::tabbar, wt::tabwidget, wt::menubar, wt::subwindow, wt::expander, wt::splitter, wt::joystick});
}

/// Cible de clic d'un seul tenant : le texte de ses enfants est son libellé.
[[nodiscard]] bool Clickable(const ui::Node &n) {
	return n.onClick || n.onButtonLeft || n.menuOnClick || OneOf(n.type, {wt::button, wt::toolbutton, wt::toggle, wt::checkbox, wt::switchbox, wt::radio, wt::selectable, wt::menubutton});
}

[[nodiscard]] std::string OneLine(std::string_view text, size_t limit) {
	std::string out;
	for (const char c : text)
		out += c == '\n' || c == '\t' ? ' ' : c;
	if (out.size() <= limit)
		return out;
	size_t cut = limit;
	while (cut > 0 && (out[cut] & 0xC0) == 0x80) // pas au milieu d'un caractère
		--cut;
	return out.substr(0, cut) + "…";
}

void AppendTexts(const ui::Node &n, std::string &out) {
	if (!n.IsVisible())
		return;
	if (!n.text.empty() && !IsField(n))
		out += (out.empty() ? "" : " ") + n.text;
	for (const ui::NodePtr &c : n.children)
		AppendTexts(*c, out);
}

[[nodiscard]] std::string TooltipOf(const ui::Node &n) {
	std::string out;
	if (n.tooltip)
		AppendTexts(*n.tooltip, out);
	return out;
}

[[nodiscard]] std::string_view PartName(ui::WidgetPart::Kind kind) {
	switch (kind) {
	case ui::WidgetPart::Kind::Tab: return "tab";
	case ui::WidgetPart::Kind::Title: return "title";
	case ui::WidgetPart::Kind::Row: return "row";
	case ui::WidgetPart::Kind::Header: return "header";
	case ui::WidgetPart::Kind::Option: return "option";
	case ui::WidgetPart::Kind::Item: return "item";
	case ui::WidgetPart::Kind::Close: return "close";
	}
	return "part";
}

[[nodiscard]] std::string PartRef(std::string_view owner, const ui::WidgetPart &p) {
	if (p.kind == ui::WidgetPart::Kind::Close)
		return std::format("{}#close", owner);
	return p.parent >= 0 ? std::format("{}#{}{}.{}", owner, PartName(p.kind), p.parent, p.index) : std::format("{}#{}{}", owner, PartName(p.kind), p.index);
}

[[nodiscard]] std::string Lower(std::string_view text) {
	std::string out(text);
	for (char &c : out)
		c = c >= 'A' && c <= 'Z' ? char(c + 32) : c;
	return out;
}

[[nodiscard]] float Round(float v, float step) { return std::round(v / step) * step; }

[[nodiscard]] Json Colour(const ui::Color &c) { return Value(std::format("#{:02x}{:02x}{:02x}", c.r, c.g, c.b)).Node(); }

} // namespace

Json RectJson(const sdl3::FRect &r) { return Array({int(std::lround(r.x)), int(std::lround(r.y)), int(std::lround(r.w)), int(std::lround(r.h))}); }

void UiDriver::CollectParts(ui::Ui &ui, ui::Node &node, const std::string &ref, bool enabled, const Walk &walk, std::vector<Element> &out) {
	// Longue liste : les lignes montrées d'abord, le reste sur demande.
	size_t first = 0;
	if (!walk.hidden && OneOf(node.type, {wt::listview, wt::treeview, wt::tableview})) {
		const float row = std::max(22.f, node.computed.fontSize + 8.f);
		first = size_t(std::max(0.f, node.scroll.y) / row);
	}
	const sdl3::FRect zone = ui.VisibleBounds(node);
	for (ui::WidgetPart &p : ui.Parts(node, first, walk.rows)) {
		Element e;
		e.ui = &ui;
		e.node = &node;
		e.ref = PartRef(ref, p);
		e.label = p.text;
		e.enabled = enabled && p.enabled;
		const float x0 = std::max(p.bounds.x, zone.x), y0 = std::max(p.bounds.y, zone.y);
		const float x1 = std::min(p.bounds.Right(), zone.Right()), y1 = std::min(p.bounds.Bottom(), zone.Bottom());
		if (p.shown && x1 > x0 && y1 > y0)
			e.visible = {x0, y0, x1 - x0, y1 - y0};
		else if (!walk.hidden)
			continue;
		e.part = std::move(p);
		out.push_back(std::move(e));
	}
}

void UiDriver::CollectNode(const Walk &walk, ui::Ui &ui, ui::Node &n, const std::string &ref, bool enabled, bool labelled, std::vector<Element> &out) {
	if (!n.IsVisible() && !walk.hidden)
		return;
	enabled = enabled && !n.disabled;
	Element e;
	e.ui = &ui;
	e.node = &n;
	e.ref = ref;
	e.enabled = enabled;
	e.visible = ui.VisibleBounds(n);
	const bool seen = Seen(e);
	const bool clickable = Clickable(n);
	const bool interactive = Interactive(n);
	e.label = IsField(n) ? std::string() : n.text;
	if (e.label.empty() && clickable)
		AppendTexts(n, e.label);
	// Le texte d'un bouton composé est déjà son libellé.
	const bool shown = interactive || (IsText(n) && !n.text.empty() && !labelled) || OneOf(n.type, {wt::modal, wt::popup, wt::progress, wt::spinner, wt::plot, wt::settingrow});
	if ((shown || walk.containers) && (seen || walk.hidden))
		out.push_back(std::move(e));
	if (n.type == wt::tabwidget || n.type == wt::tabbar || n.type == wt::menubar || n.type == wt::subwindow || n.type == wt::listview || n.type == wt::treeview || n.type == wt::tableview)
		if (seen || walk.hidden)
			CollectParts(ui, n, ref, enabled, walk, out);
	for (size_t i = 0; i < n.children.size(); ++i) {
		ui::Node &c = *n.children[i];
		// L'identifiant fait la référence s'il désigne bien ce widget-ci.
		const bool named = !c.id.empty() && ui.Find(c.id).Peek() == &c;
		CollectNode(walk, ui, c, named ? c.id : std::format("{}>{}", ref, i), enabled, labelled || clickable, out);
	}
}

std::vector<UiDriver::Element> UiDriver::Collect(const Walk &walk, const ui::Node *root) {
	std::vector<Element> out;
	if (!root)
		for (const auto &place : m_app.TitleButtonPlaces()) {
			Element e;
			e.ref = "titlebar#" + place.id;
			e.label = place.label.empty() ? place.tooltip : place.label;
			e.visible = place.bounds;
			e.enabled = place.enabled;
			e.title = place;
			out.push_back(std::move(e));
		}
	for (const Layer &layer : m_layers)
		if (ui::Ui *ui = layer.get(); ui && ui->RootNode()) {
			ui::Node &top = *ui->RootNode();
			if (!root)
				CollectNode(walk, *ui, top, top.id.empty() ? layer.name : top.id, true, false, out);
			else { // sous-arbre : chemin depuis la racine, pour hériter de ses références
				std::vector<Element> all;
				CollectNode({true, true, 0}, *ui, top, top.id.empty() ? layer.name : top.id, true, false, all);
				for (const Element &e : all)
					if (e.node == root && !e.part)
						CollectNode(walk, *ui, *e.node, e.ref, e.enabled, false, out);
			}
		}
	if (!root)
		if (ui::Ui *ui = PopupLayer())
			for (ui::WidgetPart &p : ui->PopupParts()) {
				if (!p.shown && !walk.hidden)
					continue;
				Element e;
				e.ui = ui;
				e.node = ui->PopupOwner();
				e.ref = PartRef("popup", p);
				e.label = p.text;
				e.visible = p.shown ? p.bounds : sdl3::FRect{};
				e.enabled = p.enabled;
				e.part = std::move(p);
				out.push_back(std::move(e));
			}
	return out;
}

ui::Ui *UiDriver::PopupLayer() {
	for (const Layer &layer : m_layers | std::views::reverse)
		if (ui::Ui *ui = layer.get(); ui && ui->PopupOpen())
			return ui;
	return nullptr;
}

bool UiDriver::Seen(const Element &e) noexcept { return e.visible.w >= 1.f && e.visible.h >= 1.f; }

Result<UiDriver::Element, Error> UiDriver::Resolve(const std::string &target) {
	if (target.empty())
		return Err(Error{ErrorCode::InvalidParams, "'target' is empty: give a ref from ui.tree, or the visible text of an element"});
	std::vector<Element> all = Collect({true, true, SIZE_MAX});
	for (Element &e : all)
		if (e.ref == target)
			return Ok(std::move(e));
	// Texte affiché : un seul élément doit le porter, à la casse près ; ce qui se voit l'emporte.
	const std::string wanted = Lower(target);
	std::vector<const Element *> found;
	const auto search = [&](auto matches) {
		for (const bool seen : {true, false})
			for (const Element &e : all)
				if ((seen || found.empty() || !Seen(*found.front())) && Seen(e) == seen && matches(e))
					found.push_back(&e);
	};
	const auto text = [&](const Element &e) { return Lower(e.label) == wanted; };
	const auto hint = [&](const Element &e) { return e.node && !e.part && Lower(TooltipOf(*e.node)) == wanted; };
	search([&](const Element &e) { return text(e) && (e.part || e.title || Interactive(*e.node)); });
	if (found.empty())
		search(hint);
	if (found.empty())
		search(text);
	if (found.size() == 1)
		return Ok(*found.front());
	if (found.size() > 1) {
		Json candidates = Array();
		for (const Element *e : found | std::views::take(12))
			candidates->Push(Describe(*e));
		return Err(Error{ErrorCode::InvalidParams, std::format("'{}' matches {} elements: use one of the refs in 'data'", target, found.size()), candidates});
	}
	std::vector<std::string> known;
	for (const Element &e : all)
		if (Seen(e)) {
			known.push_back(e.ref);
			if (!e.label.empty() && e.label.size() < 60)
				known.push_back(e.label);
		}
	std::ranges::sort(known);
	known.erase(std::ranges::unique(known).begin(), known.end());
	std::string near;
	for (const std::string &s : Closest(target, known, 4))
		near += (near.empty() ? "; close: '" : ", '") + s + "'";
	return Err(Error{ErrorCode::NotFound, std::format("no element '{}'{}; the interface may have changed, read ui.tree again", target, near)});
}

Json UiDriver::Describe(const Element &e) {
	Json out = Object({{"ref", e.ref}});
	const auto finish = [&] {
		if (!e.enabled)
			Put(out, "enabled", false);
		if (Seen(e))
			Put(out, "rect", RectJson(e.visible));
		else
			Put(out, "visible", false);
		return out;
	};
	if (e.title) {
		Put(out, "type", "button");
		Put(out, "text", e.label);
		if (e.title->active)
			Put(out, "active", true);
		return finish();
	}
	if (e.part) {
		const ui::WidgetPart &p = *e.part;
		Put(out, "type", PartName(p.kind));
		Put(out, "text", OneLine(p.text, 200));
		if (!p.shortcut.empty())
			Put(out, "shortcut", p.shortcut);
		if (p.depth > 0)
			Put(out, "depth", p.depth);
		if (p.selected)
			Put(out, "selected", true);
		if (p.checkable)
			Put(out, "checked", p.checked);
		if (p.expandable)
			Put(out, "expanded", p.expanded);
		return finish();
	}
	const ui::Node &n = *e.node;
	Put(out, "type", n.customPaint ? "canvas" : n.type.c_str());
	if (!e.label.empty())
		Put(out, "text", OneLine(e.label, 300));
	if (const std::string tip = TooltipOf(n); !tip.empty() && tip != e.label)
		Put(out, "tooltip", OneLine(tip, 200));
	if (IsField(n)) {
		Put(out, "value", n.password ? std::string("(hidden)") : OneLine(n.text, 400));
		if (!n.placeholder.empty())
			Put(out, "placeholder", OneLine(n.placeholder, 120));
		if (!n.editable)
			Put(out, "read_only", true);
	} else if (IsNumeric(n) && !n.indeterminate) {
		Put(out, "value", n.value);
		Put(out, "min", n.valueMin);
		Put(out, "max", n.valueMax);
	} else if (IsCheck(n) || (n.type == wt::toolbutton && n.checked) || (n.type == wt::selectable && n.checked)) {
		Put(out, "checked", n.checked);
	} else if (n.type == wt::combobox) {
		const size_t at = size_t(n.selectedIndex);
		Put(out, "value", n.selectedIndex >= 0 && at < n.options.size() ? n.options[at] : std::string());
		std::vector<std::string> options(n.options.begin(), n.options.begin() + std::ptrdiff_t(std::min<size_t>(n.options.size(), 30)));
		Put(out, "options", Strings(options));
		if (n.options.size() > options.size())
			Put(out, "more_options", n.options.size() - options.size());
	} else if (n.type == wt::expander) {
		Put(out, "expanded", n.open);
	} else if (n.modelView.model.rowCount && OneOf(n.type, {wt::listview, wt::tableview})) {
		Put(out, "rows", n.modelView.model.rowCount());
	}
	if (n.swatch.a > 0)
		Put(out, "color", Colour(n.swatch));
	if (n.contextMenu && !n.menus.empty())
		Put(out, "menu", n.menuOnClick ? "click" : "right-click");
	return finish();
}

Json UiDriver::WindowInfo() {
	const sdl3::Canvas &canvas = m_app.Canvas();
	return Object({{"title", m_app.Config().title}, {"width", int(canvas.Width())}, {"height", int(canvas.Height())}, {"pixels_per_unit", Round(canvas.Scale(), 0.01f)}});
}

Json UiDriver::State() {
	Json out = Object(), popup = Array(), dialogs = Array();
	std::string focus;
	for (const Element &e : Collect({})) {
		if (e.ref.starts_with("popup#")) {
			popup->Push(Describe(e));
			continue;
		}
		if (!e.node || e.part)
			continue;
		if (ui::HasState(e.node->state, ui::State::Focus))
			focus = e.ref;
		if (OneOf(e.node->type, {wt::modal, wt::popup, wt::subwindow})) {
			std::string text = e.node->text;
			if (text.empty())
				AppendTexts(*e.node, text);
			dialogs->Push(Object({{"ref", e.ref}, {"type", e.node->type}, {"text", OneLine(text, 200)}}));
		}
	}
	std::vector<std::string> messages = m_app.Ui().Notifications();
	for (const Layer &layer : m_layers)
		if (ui::Ui *ui = layer.get())
			messages.append_range(ui->Notifications());
	if (popup->Size() > 0)
		Put(out, "popup", popup);
	if (dialogs->Size() > 0)
		Put(out, "dialogs", dialogs);
	if (!messages.empty())
		Put(out, "notifications", Strings(messages));
	if (!focus.empty())
		Put(out, "focus", focus);
	return out;
}

} // namespace remote
