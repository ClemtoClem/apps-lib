// Définitions de ui/builder.hpp — fabrique déclarative.
#include "ui/builder.hpp"
#include "ui/i18n.hpp"
#include "ui/ui.hpp" // Context complet (feuilles `Custom`, sélecteurs)
#include "ui/paint.hpp"
#include "ui/icons.hpp"

#include <algorithm>
#include <memory>
#include <cmath>

namespace ui {

// ============================================================================
// WidgetBuilder
// ============================================================================

WidgetBuilder::WidgetBuilder(std::string type) {
	m_node = std::make_shared<Node>();
	m_node->type = std::move(type);
}

WidgetBuilder &WidgetBuilder::Id(std::string id) {
	m_node->id = std::move(id);
	return *this;
}
WidgetBuilder &WidgetBuilder::Class(std::string name) {
	for (size_t at = 0; at < name.size();) { // « a b » : deux classes, comme en HTML
		const size_t end = std::min(name.find(' ', at), name.size());
		if (end > at)
			m_node->classes.push_back(name.substr(at, end - at));
		at = end + 1;
	}
	return *this;
}
WidgetBuilder &WidgetBuilder::Classes(std::initializer_list<std::string> names) {
	for (const std::string &n : names)
		m_node->classes.push_back(n);
	return *this;
}
WidgetBuilder &WidgetBuilder::Type(std::string type) {
	m_node->type = std::move(type);
	return *this;
}
WidgetBuilder &WidgetBuilder::Import(std::string path) {
	if (auto sheet = StyleSheet::Load(path); sheet.IsOk())
		m_node->localSheets.push_back(std::move(sheet.Value()));
	else
		core::log::Warn("ui: {}", sheet.Error());
	return *this;
}
WidgetBuilder &WidgetBuilder::Css(std::string text) {
	m_node->localSheets.push_back(StyleSheet::Parse(text));
	return *this;
}

WidgetBuilder &WidgetBuilder::Width(Length v) { m_node->style.width = v; return *this; }
WidgetBuilder &WidgetBuilder::Height(Length v) { m_node->style.height = v; return *this; }
WidgetBuilder &WidgetBuilder::FitWidth(bool on) { m_node->style.width = on ? Length::Content() : Length::Auto(); return *this; }
WidgetBuilder &WidgetBuilder::FitHeight(bool on) { m_node->style.height = on ? Length::Content() : Length::Auto(); return *this; }
WidgetBuilder &WidgetBuilder::MinWidth(Length v) { m_node->style.minWidth = v; return *this; }
WidgetBuilder &WidgetBuilder::MinHeight(Length v) { m_node->style.minHeight = v; return *this; }
WidgetBuilder &WidgetBuilder::MaxWidth(Length v) { m_node->style.maxWidth = v; return *this; }
WidgetBuilder &WidgetBuilder::MaxHeight(Length v) { m_node->style.maxHeight = v; return *this; }
WidgetBuilder &WidgetBuilder::Position(ui::Position p) { m_node->style.position = p; return *this; }
WidgetBuilder &WidgetBuilder::Anchor(ui::Anchor a) { m_node->style.anchor = a; return *this; }
WidgetBuilder &WidgetBuilder::Top(Length v) { m_node->style.top = v; return *this; }
WidgetBuilder &WidgetBuilder::Right(Length v) { m_node->style.right = v; return *this; }
WidgetBuilder &WidgetBuilder::Bottom(Length v) { m_node->style.bottom = v; return *this; }
WidgetBuilder &WidgetBuilder::Left(Length v) { m_node->style.left = v; return *this; }

WidgetBuilder &WidgetBuilder::Margin(float all) { m_node->style.SetMargin(math::Sides(all)); return *this; }
WidgetBuilder &WidgetBuilder::Margin(const math::Sides &s) { m_node->style.SetMargin(s); return *this; }
WidgetBuilder &WidgetBuilder::Padding(float all) { m_node->style.SetPadding(math::Sides(all)); return *this; }
WidgetBuilder &WidgetBuilder::Padding(const math::Sides &s) { m_node->style.SetPadding(s); return *this; }
WidgetBuilder &WidgetBuilder::Border(const math::Sides &widths, sdl3::Color color) {
	m_node->style.SetBorderWidth(widths);
	m_node->style.borderColor = color;
	return *this;
}
WidgetBuilder &WidgetBuilder::BorderRadius(const math::Corners &c) { m_node->style.SetBorderRadius(c); return *this; }
WidgetBuilder &WidgetBuilder::Background(sdl3::Color c) { m_node->style.backgroundColor = c; return *this; }
WidgetBuilder &WidgetBuilder::Opacity(float a) { m_node->style.opacity = a; return *this; }
WidgetBuilder &WidgetBuilder::ZIndex(int z) { m_node->style.zIndex = z; return *this; }

WidgetBuilder &WidgetBuilder::Display(ui::Display d) { m_node->style.display = d; return *this; }
WidgetBuilder &WidgetBuilder::FlexDirection(ui::FlexDirection d) { m_node->style.flexDirection = d; return *this; }
WidgetBuilder &WidgetBuilder::Wrap() { m_node->style.flexWrap = FlexWrap::Wrap; return *this; }
WidgetBuilder &WidgetBuilder::Justify(ui::Justify j) { m_node->style.justifyContent = j; return *this; }
WidgetBuilder &WidgetBuilder::AlignItems(ui::Align a) { m_node->style.alignItems = a; return *this; }
WidgetBuilder &WidgetBuilder::AlignSelf(ui::Align a) { m_node->style.alignSelf = a; return *this; }
WidgetBuilder &WidgetBuilder::Grow(float g) { m_node->style.flexGrow = g; return *this; }
WidgetBuilder &WidgetBuilder::Shrink(float s) { m_node->style.flexShrink = s; return *this; }
WidgetBuilder &WidgetBuilder::Gap(float g) { m_node->style.gap = g; return *this; }
WidgetBuilder &WidgetBuilder::GridColumns(int n) { m_node->style.gridColumns = n; return *this; }
WidgetBuilder &WidgetBuilder::OverflowX(Overflow o) { m_node->style.overflowX = o; return *this; }
WidgetBuilder &WidgetBuilder::OverflowY(Overflow o) { m_node->style.overflowY = o; return *this; }

WidgetBuilder &WidgetBuilder::Color(sdl3::Color c) { m_node->style.color = c; return *this; }
WidgetBuilder &WidgetBuilder::FontSize(float px) { m_node->style.fontSize = px; return *this; }
WidgetBuilder &WidgetBuilder::FontWeight(int w) { m_node->style.fontWeight = w; return *this; }
WidgetBuilder &WidgetBuilder::Bold() { m_node->style.fontWeight = 700; return *this; }
WidgetBuilder &WidgetBuilder::Italic() { m_node->style.fontStyle = FontStyle::Italic; return *this; }
WidgetBuilder &WidgetBuilder::Underline() { m_node->style.underline = true; return *this; }
WidgetBuilder &WidgetBuilder::TextAlign(ui::TextAlign a) { m_node->style.textAlign = a; return *this; }
WidgetBuilder &WidgetBuilder::WordWrap(bool on) { m_node->wordWrap = on; return *this; }
WidgetBuilder &WidgetBuilder::Ellipsis(bool on) { m_node->ellipsis = on; return *this; }

WidgetBuilder &WidgetBuilder::Hidden(bool on) { m_node->hidden = on; return *this; }
WidgetBuilder &WidgetBuilder::Disabled(bool on) { m_node->disabled = on; return *this; }

WidgetBuilder &WidgetBuilder::Children(std::initializer_list<WidgetBuilder> children) {
	for (const WidgetBuilder &c : children)
		m_node->children.push_back(c.m_node);
	return *this;
}
WidgetBuilder &WidgetBuilder::Child(WidgetBuilder child) {
	m_node->children.push_back(std::move(child.m_node));
	return *this;
}
WidgetBuilder &WidgetBuilder::Ref(Widget &out) {
	out = Widget(m_node);
	return *this;
}

WidgetBuilder &WidgetBuilder::Bind(float &v) {
	m_node->valueRef = &v;
	m_node->value = v;
	return *this;
}
WidgetBuilder &WidgetBuilder::Bind(bool &v) {
	m_node->checkedRef = &v;
	m_node->checked = v;
	return *this;
}
WidgetBuilder &WidgetBuilder::Bind(int &v) {
	m_node->indexRef = &v;
	m_node->selectedIndex = v;
	return *this;
}
WidgetBuilder &WidgetBuilder::Bind(std::string &v) {
	m_node->textRef = &v;
	m_node->text = v;
	return *this;
}
WidgetBuilder &WidgetBuilder::BindValue(std::function<float()> get, std::function<void(float)> set) {
	m_node->value = get();
	m_node->valueGet = std::move(get);
	m_node->valueSet = std::move(set);
	return *this;
}
WidgetBuilder &WidgetBuilder::BindChecked(std::function<bool()> get, std::function<void(bool)> set) {
	m_node->checked = get();
	m_node->checkedGet = std::move(get);
	m_node->checkedSet = std::move(set);
	return *this;
}
WidgetBuilder &WidgetBuilder::BindIndex(std::function<int()> get, std::function<void(int)> set) {
	m_node->selectedIndex = get();
	m_node->indexGet = std::move(get);
	m_node->indexSet = std::move(set);
	return *this;
}
WidgetBuilder &WidgetBuilder::BindText(std::function<std::string()> get) {
	m_node->text = get();
	m_node->textGet = std::move(get);
	return *this;
}
WidgetBuilder &WidgetBuilder::BindShown(std::function<bool()> get) {
	m_node->hidden = !get();
	m_node->visibleGet = std::move(get);
	return *this;
}
WidgetBuilder &WidgetBuilder::BindActive(std::function<bool()> get) {
	m_node->disabled = !get();
	m_node->enabledGet = std::move(get);
	return *this;
}
WidgetBuilder &WidgetBuilder::Default(float v) {
	m_node->hasDefault = true;
	m_node->defaultValue = v;
	return *this;
}
WidgetBuilder &WidgetBuilder::Origin(float v) {
	m_node->valueOrigin = v;
	return *this;
}
WidgetBuilder &WidgetBuilder::CapturePointer(bool on) {
	m_node->capturePointer = on;
	return *this;
}
WidgetBuilder &WidgetBuilder::BindVisible(bool &visible) {
	m_node->visibleRef = &visible;
	m_node->hidden = !visible;
	return *this;
}
WidgetBuilder &WidgetBuilder::BindEnabled(bool &enabled) {
	m_node->enabledRef = &enabled;
	m_node->disabled = !enabled;
	return *this;
}
WidgetBuilder &WidgetBuilder::BindTooltip(std::string &text) {
	m_node->tooltipRef = &text;
	if (!m_node->tooltip || (m_node->tooltip->type != wt::label && m_node->tooltip->type != wt::text))
		m_node->tooltip = Label(text).Build();
	else
		m_node->tooltip->text = text;
	return *this;
}
WidgetBuilder &WidgetBuilder::BindJoystick(float &x, float &y) {
	m_node->joyXRef = &x;
	m_node->joyYRef = &y;
	m_node->joystick.value.x = x;
	m_node->joystick.value.y = y;
	m_node->joystick.displayX = x;
	m_node->joystick.displayY = y;
	return *this;
}
WidgetBuilder &WidgetBuilder::Deadzone(float fraction) {
	m_node->joystick.deadzone = std::clamp(fraction, 0.f, 0.95f);
	return *this;
}
WidgetBuilder &WidgetBuilder::FloatingBase(bool on) {
	m_node->joystick.floating = on;
	return *this;
}
WidgetBuilder &WidgetBuilder::JoystickVertical(float y) {
	m_node->joystick.vertical = y;
	return *this;
}
WidgetBuilder &WidgetBuilder::OnMove(std::function<void(const JoystickValue &)> fn) {
	m_node->onMove = std::move(fn);
	return *this;
}
WidgetBuilder &WidgetBuilder::OnMove3D(std::function<void(const JoyVec3 &)> fn) {
	m_node->onMove3D = std::move(fn);
	return *this;
}
WidgetBuilder &WidgetBuilder::OnClick(std::function<void()> fn) {
	m_node->onClick = std::move(fn);
	return *this;
}
WidgetBuilder &WidgetBuilder::OnChange(std::function<void(float)> fn) {
	m_node->onChanged = std::move(fn);
	return *this;
}
WidgetBuilder &WidgetBuilder::OnIndexChanged(std::function<void(int)> fn) {
	m_node->onIndexChanged = std::move(fn);
	return *this;
}
WidgetBuilder &WidgetBuilder::OnSubmit(std::function<void()> fn) {
	m_node->onSubmit = std::move(fn);
	return *this;
}
WidgetBuilder &WidgetBuilder::OnCancel(std::function<void()> fn) {
	m_node->onCancel = std::move(fn);
	return *this;
}
WidgetBuilder &WidgetBuilder::SelectOnFocus(bool on) {
	m_node->selectOnFocus = on;
	return *this;
}
WidgetBuilder &WidgetBuilder::OnEdited(std::function<void()> fn) {
	m_node->onEdited = std::move(fn);
	return *this;
}
WidgetBuilder &WidgetBuilder::OnLink(std::function<void(std::string)> fn) {
	m_node->onLink = std::move(fn);
	return *this;
}

WidgetBuilder &WidgetBuilder::OnGainFocus(std::function<void()> fn) { m_node->onGainFocus = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnLoseFocus(std::function<void()> fn) { m_node->onLoseFocus = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnMouseEnter(std::function<void()> fn) { m_node->onMouseEnter = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnMouseLeave(std::function<void()> fn) { m_node->onMouseLeave = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnResize(std::function<void()> fn) { m_node->onResize = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnKeyEvent(std::function<void(const KeyEvent &)> fn) { m_node->onKeyEvent = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnKeyEnter(std::function<void()> fn) { m_node->onKeyEnter = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnMouseEvent(std::function<void(const PointerEvent &)> fn) { m_node->onMouseEvent = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnTouchEvent(std::function<void(const PointerEvent &)> fn) { m_node->onTouchEvent = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnButtonLeft(std::function<void()> fn) { m_node->onButtonLeft = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnButtonRight(std::function<void()> fn) { m_node->onButtonRight = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnButtonMiddle(std::function<void()> fn) { m_node->onButtonMiddle = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnButtonX1(std::function<void()> fn) { m_node->onButtonX1 = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnButtonX2(std::function<void()> fn) { m_node->onButtonX2 = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnWheelX(std::function<void(float)> fn) { m_node->onWheelX = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnWheelY(std::function<void(float)> fn) { m_node->onWheelY = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnRotate(std::function<void(float)> fn) { m_node->onRotate = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnGesture(std::function<void(const GestureEvent &)> fn) { m_node->onGesture = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnSwipe(std::function<void(int)> fn) { m_node->onSwipe = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnZoom(std::function<void(float)> fn) { m_node->onZoom = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnHidden(std::function<void()> fn) { m_node->onHidden = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnVisible(std::function<void()> fn) { m_node->onVisible = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnEnable(std::function<void()> fn) { m_node->onEnable = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::OnDisable(std::function<void()> fn) { m_node->onDisable = std::move(fn); return *this; }

WidgetBuilder &WidgetBuilder::GestureZoom(bool on) { m_node->gestureZoom = on; return *this; }
WidgetBuilder &WidgetBuilder::GestureRotate(bool on) { m_node->gestureRotate = on; return *this; }
WidgetBuilder &WidgetBuilder::GesturePrevNext(bool on) { m_node->gesturePrevNext = on; return *this; }
WidgetBuilder &WidgetBuilder::Cursor(sdl3::SystemCursor cursor) { m_node->style.cursor = cursor; return *this; }
WidgetBuilder &WidgetBuilder::CursorAt(std::function<std::optional<sdl3::SystemCursor>(sdl3::FPoint)> fn) { m_node->cursorAt = std::move(fn); return *this; }
WidgetBuilder &WidgetBuilder::Cursor(Image image, int hotX, int hotY) {
	m_node->cursorImage = std::make_shared<Image>(std::move(image));
	m_node->cursorHotX = hotX;
	m_node->cursorHotY = hotY;
	return *this;
}
WidgetBuilder &WidgetBuilder::Cursor(std::string path, int hotX, int hotY) {
	if (auto img = Image::Load(path); img.IsOk())
		return Cursor(std::move(img.Value()), hotX, hotY);
	else
		core::log::Warn("ui: {}", img.Error());
	return *this;
}

WidgetBuilder &WidgetBuilder::Title(std::string_view text) {
	m_node->text = std::string(text);
	return *this;
}
WidgetBuilder &WidgetBuilder::Tooltip(std::string_view text) {
	m_node->tooltip = Label(text).Build();
	return *this;
}
WidgetBuilder &WidgetBuilder::Tooltip(WidgetBuilder content) {
	m_node->tooltip = content.Build();
	return *this;
}
WidgetBuilder &WidgetBuilder::OnClose(std::function<void()> fn) {
	m_node->onClose = std::move(fn);
	return *this;
}

namespace {
/// Nœud « croix de fermeture » d'un modal (nul si absent).
Node *ModalCloseChild(Node &modal) {
	for (const NodePtr &c : modal.children)
		if (c->modalCloseButton)
			return c.get();
	return nullptr;
}
} // namespace

WidgetBuilder &WidgetBuilder::CloseButton(bool on) {
	m_node->showClose = on;
	if (Node *c = ModalCloseChild(*m_node))
		c->hidden = !on;
	return *this;
}
WidgetBuilder &WidgetBuilder::CloseIcon(char32_t icon) {
	if (Node *c = ModalCloseChild(*m_node))
		c->icon = icon ? icon : icons::Codepoint(icons::MaterialIcons::CLOSE);
	return *this;
}
WidgetBuilder &WidgetBuilder::CloseTooltip(std::string text) {
	if (Node *c = ModalCloseChild(*m_node))
		c->tooltip = Label(text.empty() ? TrOr("ui.common.close", "Fermer") : text).Build();
	return *this;
}

WidgetBuilder &WidgetBuilder::Placeholder(std::string_view text) {
	m_node->placeholder = std::string(text);
	return *this;
}
WidgetBuilder &WidgetBuilder::Password(bool on) {
	m_node->password = on;
	return *this;
}
WidgetBuilder &WidgetBuilder::Editable(bool on) {
	m_node->editable = on;
	return *this;
}
WidgetBuilder &WidgetBuilder::AutoFocus(bool on) {
	m_node->autoFocus = on;
	return *this;
}
WidgetBuilder &WidgetBuilder::Step(float s) {
	m_node->step = s;
	return *this;
}
WidgetBuilder &WidgetBuilder::Value(float v) {
	m_node->value = v;
	return *this;
}
WidgetBuilder &WidgetBuilder::SelectedIndex(int index) {
	m_node->selectedIndex = index;
	return *this;
}
WidgetBuilder &WidgetBuilder::ShowValue(int decimals, std::string_view suffix) {
	m_node->valueDecimals = std::clamp(decimals, 0, 6);
	m_node->placeholder = std::string(suffix);
	return *this;
}
WidgetBuilder &WidgetBuilder::Indeterminate(bool on) {
	m_node->indeterminate = on;
	return *this;
}
WidgetBuilder &WidgetBuilder::Options(std::initializer_list<std::string_view> items) {
	m_node->options.clear();
	for (std::string_view s : items)
		m_node->options.emplace_back(s);
	return *this;
}
WidgetBuilder &WidgetBuilder::Options(std::vector<std::string> items) {
	m_node->options = std::move(items);
	return *this;
}
WidgetBuilder &WidgetBuilder::Group(std::string name) {
	m_node->group = std::move(name);
	return *this;
}
WidgetBuilder &WidgetBuilder::Icon(char32_t code) {
	m_node->icon = code;
	return *this;
}
WidgetBuilder &WidgetBuilder::Icon(Image image) {
	m_node->iconImage = std::make_shared<Image>(std::move(image));
	return *this;
}
WidgetBuilder &WidgetBuilder::Icon(std::string path) {
	if (auto img = Image::Load(path); img.IsOk())
		return Icon(std::move(img.Value()));
	else
		core::log::Warn("ui: {}", img.Error());
	return *this;
}
WidgetBuilder &WidgetBuilder::Selected(bool on) {
	m_node->checked = on;
	return *this;
}
WidgetBuilder &WidgetBuilder::TintIcon(bool on) {
	m_node->tintIcon = on;
	return *this;
}
WidgetBuilder &WidgetBuilder::Swatch(sdl3::Color color) {
	m_node->swatch = color;
	return *this;
}
WidgetBuilder &WidgetBuilder::PassThrough(bool on) {
	m_node->passThrough = on;
	return *this;
}
WidgetBuilder &WidgetBuilder::Subtitle(std::string_view text) {
	m_node->placeholder = std::string(text);
	return *this;
}
WidgetBuilder &WidgetBuilder::Url(std::string_view url) {
	m_node->url = std::string(url);
	return *this;
}
WidgetBuilder &WidgetBuilder::Open(bool on) {
	m_node->open = on;
	return *this;
}
WidgetBuilder &WidgetBuilder::Vertical(bool on) {
	m_node->style.flexDirection = on ? FlexDirection::Column : FlexDirection::Row;
	return *this;
}

WidgetBuilder &WidgetBuilder::Model(TableModel model) {
	m_node->modelView.model = std::move(model);
	return *this;
}
WidgetBuilder &WidgetBuilder::ColumnWeights(std::vector<float> weights) {
	m_node->modelView.columnWeights = std::move(weights);
	return *this;
}
WidgetBuilder &WidgetBuilder::Headers(std::initializer_list<std::string_view> headers) {
	m_node->modelView.headers.clear();
	for (std::string_view h : headers)
		m_node->modelView.headers.emplace_back(h);
	return *this;
}
WidgetBuilder &WidgetBuilder::MultiSelect(bool on) {
	m_node->modelView.multiSelect = on;
	return *this;
}
WidgetBuilder &WidgetBuilder::Nodes(std::vector<TreeItem> roots) {
	m_node->modelView.tree = std::move(roots);
	return *this;
}
WidgetBuilder &WidgetBuilder::Expanded(std::set<std::string> ids) {
	m_node->modelView.expanded = std::move(ids);
	return *this;
}
WidgetBuilder &WidgetBuilder::SelectedId(std::string id) {
	m_node->modelView.selectedId = std::move(id);
	return *this;
}
WidgetBuilder &WidgetBuilder::OnSelect(std::function<void(int)> fn) {
	m_node->modelView.onSelect = std::move(fn);
	return *this;
}
WidgetBuilder &WidgetBuilder::OnSelectId(std::function<void(std::string)> fn) {
	m_node->modelView.onSelectId = std::move(fn);
	return *this;
}
WidgetBuilder &WidgetBuilder::OnActivate(std::function<void(int)> fn) {
	m_node->modelView.onActivate = std::move(fn);
	return *this;
}

WidgetBuilder &WidgetBuilder::Tabs(std::initializer_list<std::string_view> tabs) {
	m_node->tabs.clear();
	for (std::string_view t : tabs)
		m_node->tabs.emplace_back(t);
	return *this;
}
WidgetBuilder &WidgetBuilder::Tabs(std::vector<std::string> tabs) {
	m_node->tabs = std::move(tabs);
	return *this;
}
WidgetBuilder &WidgetBuilder::TabIcons(std::vector<char32_t> icons) {
	m_node->tabIcons = std::move(icons);
	return *this;
}
WidgetBuilder &WidgetBuilder::TabIcons(std::initializer_list<char32_t> icons) {
	m_node->tabIcons.assign(icons.begin(), icons.end());
	return *this;
}
WidgetBuilder &WidgetBuilder::Menus(std::vector<Menu> menus) {
	m_node->menus = std::move(menus);
	return *this;
}

WidgetBuilder &WidgetBuilder::ContextMenu(std::vector<MenuItem> items) {
	m_node->menus = {Menu{"", std::move(items)}};
	m_node->contextMenu = true;
	return *this;
}
WidgetBuilder &WidgetBuilder::DropMenu(std::vector<MenuItem> items) {
	m_node->menuOnClick = true;
	return ContextMenu(std::move(items));
}

WidgetBuilder &WidgetBuilder::At(float x, float y) {
	m_node->floating.x = x;
	m_node->floating.y = y;
	return *this;
}
WidgetBuilder &WidgetBuilder::Anchor(const sdl3::FRect &target) {
	m_node->floating.anchored = true;
	m_node->floating.anchor = target;
	return *this;
}
WidgetBuilder &WidgetBuilder::Size(float w, float h) {
	m_node->floating.w = w;
	m_node->floating.h = h;
	return *this;
}
WidgetBuilder &WidgetBuilder::Resizable(bool on) {
	m_node->floating.resizable = on;
	return *this;
}

WidgetBuilder &WidgetBuilder::SlideIn(float duration, float offset, Easing easing) {
	m_node->animTime = 0.f;
	m_node->animDuration = duration;
	m_node->animOffset = offset;
	m_node->animEasing = easing;
	return *this;
}

WidgetBuilder &WidgetBuilder::Draggable(std::string payload) {
	m_node->dragDrop.draggable = true;
	m_node->dragDrop.payload = std::move(payload);
	return *this;
}
WidgetBuilder &WidgetBuilder::DropTarget(std::function<void(std::string)> fn) {
	m_node->dragDrop.dropTarget = true;
	m_node->dragDrop.onDrop = std::move(fn);
	return *this;
}
WidgetBuilder &WidgetBuilder::DropTargetAt(std::function<void(std::string, sdl3::FPoint)> fn) {
	m_node->dragDrop.dropTarget = true;
	m_node->dragDrop.onDropAt = std::move(fn);
	return *this;
}
WidgetBuilder &WidgetBuilder::DragLabel(std::string text) {
	m_node->dragDrop.label = std::move(text);
	return *this;
}

WidgetBuilder &WidgetBuilder::Plot(PlotData data) {
	m_node->plot = std::move(data);
	return *this;
}
WidgetBuilder &WidgetBuilder::Pie(std::vector<PieSlice> slices) {
	m_node->pie = std::move(slices);
	return *this;
}
WidgetBuilder &WidgetBuilder::Heatmap(std::vector<float> values, size_t cols, float min, float max) {
	m_node->heat = std::move(values);
	m_node->heatCols = cols;
	m_node->heatMin = min;
	m_node->heatMax = max;
	return *this;
}

NodePtr WidgetBuilder::Build() const { return m_node; }

namespace {
/// Écrit `value` et demande un recalcul du style seulement si elle change.
template <typename T> void Change(Node &node, T &field, T value) {
	if (field == value)
		return;
	field = std::move(value);
	node.dirty = true;
}
} // namespace

Widget &Widget::SetText(std::string text) {
	if (m_node)
		m_node->text = std::move(text);
	return *this;
}
Widget &Widget::AddClass(std::string name) {
	if (m_node && std::ranges::find(m_node->classes, name) == m_node->classes.end()) {
		m_node->classes.push_back(std::move(name));
		m_node->dirty = true;
	}
	return *this;
}
Widget &Widget::RemoveClass(std::string name) {
	if (m_node && std::erase(m_node->classes, name) > 0)
		m_node->dirty = true;
	return *this;
}
Widget &Widget::SetValue(float value) {
	if (m_node)
		m_node->value = value;
	return *this;
}
Widget &Widget::SetChecked(bool on) {
	if (m_node)
		m_node->checked = on;
	return *this;
}
Widget &Widget::SetSelectedIndex(int index) {
	if (m_node)
		m_node->selectedIndex = index;
	return *this;
}
Widget &Widget::SetHidden(bool on) {
	if (m_node)
		m_node->hidden = on;
	return *this;
}
Widget &Widget::SetVisible(bool on) {
	if (m_node)
		m_node->hidden = !on;
	return *this;
}
Widget &Widget::SetOptions(std::vector<std::string> options) {
	if (m_node)
		Change(*m_node, m_node->options, std::move(options));
	return *this;
}
Widget &Widget::SetTabs(std::vector<std::string> tabs) {
	if (m_node)
		Change(*m_node, m_node->tabs, std::move(tabs));
	return *this;
}
Widget &Widget::SetEnabled(bool on) {
	if (m_node)
		m_node->disabled = !on;
	return *this;
}
Widget &Widget::SetCursor(sdl3::SystemCursor cursor) {
	if (m_node)
		Change(*m_node, m_node->style.cursor, std::optional(cursor));
	return *this;
}
Widget &Widget::SetIcon(char32_t icon) {
	if (m_node)
		m_node->icon = icon;
	return *this;
}
Widget &Widget::SetSwatch(Color color) {
	if (m_node)
		m_node->swatch = color;
	return *this;
}
Widget &Widget::Place(const sdl3::FRect &r) {
	if (m_node) {
		Change(*m_node, m_node->style.position, std::optional(ui::Position::Absolute));
		Change(*m_node, m_node->style.left, std::optional(Length(r.x)));
		Change(*m_node, m_node->style.top, std::optional(Length(r.y)));
		Change(*m_node, m_node->style.width, std::optional(Length(r.w)));
		Change(*m_node, m_node->style.height, std::optional(Length(r.h)));
	}
	return *this;
}
Widget &Widget::SetColor(sdl3::Color color) {
	if (m_node)
		Change(*m_node, m_node->style.color, std::optional(color));
	return *this;
}

Widget &Widget::SetBackground(sdl3::Color color) {
	if (m_node)
		Change(*m_node, m_node->style.backgroundColor, std::optional(color));
	return *this;
}
Widget &Widget::SetWidth(Length width) {
	if (m_node)
		Change(*m_node, m_node->style.width, std::optional(width));
	return *this;
}

Widget &Widget::SetTooltip(std::string text) {
	if (m_node) {
		if (m_node->tooltip && (m_node->tooltip->type == wt::label || m_node->tooltip->type == wt::text))
			m_node->tooltip->text = std::move(text);
		else
			m_node->tooltip = Label(text).Build();
	}
	return *this;
}

// ============================================================================
// Fabriques du catalogue
// ============================================================================

WidgetBuilder Box() { return WidgetBuilder(wt::box); }
WidgetBuilder Row() { return WidgetBuilder(wt::box).FlexDirection(FlexDirection::Row); }
WidgetBuilder Column() { return WidgetBuilder(wt::box).FlexDirection(FlexDirection::Column); }
WidgetBuilder Text(std::string_view text) {
	WidgetBuilder b(wt::text);
	b.Spec().text = std::string(text);
	return b;
}
WidgetBuilder Label(std::string_view text) {
	WidgetBuilder b(wt::label);
	b.Spec().text = std::string(text);
	return b;
}
WidgetBuilder Button(std::string_view label) {
	WidgetBuilder b(wt::button);
	b.Spec().text = std::string(label);
	return b;
}
WidgetBuilder Spacer() { return WidgetBuilder(wt::box).Grow(); }

WidgetBuilder Slider(float min, float max) {
	WidgetBuilder b(wt::slider);
	b.Spec().valueMin = min;
	b.Spec().valueMax = max;
	b.Spec().step = 0.f; // continu
	b.Spec().stepOrigin = min;
	return b;
}
WidgetBuilder Slider(const math::F32Parameter &p) {
	WidgetBuilder b = Slider(p.min, p.max).Value(p.value).ShowValue(p.decimals, p.suffix).Step(p.step);
	b.Spec().stepOrigin = p.value;
	return b;
}
WidgetBuilder Joystick() { return WidgetBuilder(wt::joystick); }
WidgetBuilder Spinner() { return WidgetBuilder(wt::spinner).Width(28.f).Height(28.f); }
WidgetBuilder Checkbox(std::string_view label) {
	WidgetBuilder b(wt::checkbox);
	b.Spec().text = std::string(label);
	return b;
}
WidgetBuilder ProgressBar(float fraction) {
	WidgetBuilder b(wt::progress);
	b.Spec().value = fraction;
	b.Spec().valueMin = 0.f;
	b.Spec().valueMax = 1.f;
	return b;
}
WidgetBuilder Scroll() { return WidgetBuilder(wt::scroll).Display(Display::Flex).OverflowX(Overflow::Auto).OverflowY(Overflow::Auto); }
WidgetBuilder Panel(std::string_view title) {
	WidgetBuilder b(wt::panel);
	b.Spec().text = std::string(title);
	return b;
}
WidgetBuilder Modal() {
	WidgetBuilder b(wt::modal);
	// Croix de fermeture : un VRAI bouton (widget enfant `toolbutton`), avec info-bulle
	// configurable (`.CloseTooltip`), icône (`.CloseIcon`) et visibilité (`.CloseButton`).
	WidgetBuilder close = ToolButton(icons::Codepoint(icons::MaterialIcons::CLOSE));
	Node &cn = close.Spec();
	cn.id = "##modal-close";
	cn.modalCloseButton = true;
	cn.tooltip = Label(TrOr("ui.common.close", "Fermer")).Build();
	Node *closeNode = &cn;
	cn.onClick = [closeNode] {
		if (Node *owner = closeNode->parent; owner && owner->onClose)
			owner->onClose();
	};
	b.Spec().children.push_back(close.Build());
	return b;
}

WidgetBuilder Separator() { return WidgetBuilder(wt::separator).FlexDirection(FlexDirection::Row); }
WidgetBuilder ImageView(char32_t icon) {
	WidgetBuilder b(wt::image);
	b.Spec().icon = icon;
	return b;
}
WidgetBuilder ImageView(Image image) {
	WidgetBuilder b(wt::image);
	b.Spec().iconImage = std::make_shared<Image>(std::move(image));
	return b;
}
WidgetBuilder ImageView(std::string path) {
	WidgetBuilder b(wt::image);
	if (auto img = Image::Load(path); img.IsOk())
		b.Spec().iconImage = std::make_shared<Image>(std::move(img.Value()));
	else
		core::log::Warn("ui: {}", img.Error());
	return b;
}
WidgetBuilder RichTextLabel(std::string_view markdown) {
	WidgetBuilder b(wt::richtext);
	b.Spec().text = std::string(markdown);
	return b;
}
WidgetBuilder Heading(std::string_view text) {
	WidgetBuilder b(wt::text);
	b.Spec().text = std::string(text);
	b.Spec().classes.push_back("heading");
	return b;
}
WidgetBuilder Badge(std::string_view text, Color color) {
	WidgetBuilder b(wt::badge);
	b.Spec().text = std::string(text);
	b.Spec().style.color = color; // fond, contour et texte : dessin commun `paint::Badge` (comme `Context::Badge`)
	b.Spec().style.fontSize = 12.f;
	b.Spec().style.SetPadding(math::Sides(10.f, 4.f));
	return b;
}
WidgetBuilder ToggleButton(std::string_view label) {
	WidgetBuilder b(wt::toggle);
	b.Spec().text = std::string(label);
	return b;
}
WidgetBuilder Switch(std::string_view label) {
	WidgetBuilder b(wt::switchbox);
	b.Spec().text = std::string(label);
	return b;
}
WidgetBuilder Selectable(std::string_view label) {
	WidgetBuilder b(wt::selectable);
	b.Spec().text = std::string(label);
	return b;
}
WidgetBuilder MenuButton(std::string_view title, std::string_view subtitle, char32_t icon) {
	WidgetBuilder b(wt::menubutton);
	b.Spec().text = std::string(title);
	b.Spec().placeholder = std::string(subtitle);
	b.Spec().icon = icon;
	return b;
}
WidgetBuilder SettingRow(std::string_view title, std::string_view description) {
	WidgetBuilder b(wt::settingrow);
	b.Spec().classes.push_back("settingrow"); // les feuilles visent `.settingrow` comme le type
	b.Spec().text = std::string(title);
	b.Spec().placeholder = std::string(description);
	return b;
}
WidgetBuilder PropertyRow(std::string_view label, WidgetBuilder control) {
	return Row().Gap(8).AlignItems(Align::Center).Children({Label(label).Grow().Ellipsis().Tooltip(std::string(label)), std::move(control)});
}
WidgetBuilder Section(std::string_view title, char32_t icon) {
	WidgetBuilder b(wt::section);
	b.Spec().text = UpperUtf8(title);
	b.Spec().icon = icon;
	return b;
}
WidgetBuilder EmptyState(char32_t icon, std::string_view title, std::string_view text) {
	// Colonne étirée (le texte s'enroule sur toute la largeur), icône centrée.
	WidgetBuilder col = Column().Class("empty-state").Gap(6).Padding(24);
	if (icon)
		col.Child(ImageView(icon).Width(48.f).Height(48.f).Opacity(0.55f).AlignSelf(Align::Center));
	col.Child(Label(title).Bold().TextAlign(TextAlign::Center));
	if (!text.empty())
		col.Child(Label(text).WordWrap().TextAlign(TextAlign::Center).Opacity(0.7f).FontSize(12.f));
	return col;
}
WidgetBuilder ChipList(std::span<const std::string> items, Color color) {
	WidgetBuilder row = Row().Wrap().Gap(6).Class("chips");
	for (const std::string &item : items)
		row.Child(Badge(item, color));
	return row;
}
WidgetBuilder Sparkline(std::vector<float> values, Color color, float min, float max) {
	if (max <= min && !values.empty()) {
		const auto [lo, hi] = std::ranges::minmax(values);
		min = std::min(min, lo);
		max = hi > min ? hi : min + 1.f;
	}
	return Custom([values = std::move(values), color, min, max](sdl3::Canvas &canvas, const sdl3::FRect &r) {
		paint::Sparkline(canvas, r, values.data(), values.size(), color, min, max); // même courbe que `Context::Plot`
	}).Height(36.f).Class("sparkline");
}
WidgetBuilder StatTile(std::string_view label, std::string_view value, char32_t icon, Color accent) {
	WidgetBuilder head = Row().Gap(6).AlignItems(Align::Center);
	if (icon)
		head.Child(ImageView(icon).Width(16.f).Height(16.f).Opacity(0.7f));
	head.Child(Label(label).FontSize(11.f).Opacity(0.7f).Ellipsis().Grow());
	WidgetBuilder v = Label(value).FontSize(20.f).Bold().Ellipsis();
	if (accent.a > 0)
		v.Color(accent);
	return Column().Class("stat-tile").Gap(2).Children({std::move(head), std::move(v)});
}
WidgetBuilder VectorField(std::string_view label, std::span<const float> values, float step, int decimals, std::function<void(int, float)> onChange,
						  std::string_view suffix, float min, float max) {
	static constexpr Color kAxis[] = {{226, 72, 72, 255}, {86, 196, 92, 255}, {76, 140, 236, 255}, {150, 150, 160, 255}};
	auto callback = std::make_shared<std::function<void(int, float)>>(std::move(onChange));
	WidgetBuilder fields = Row().Gap(6);
	for (size_t i = 0; i < values.size() && i < 4; ++i)
		fields.Child(SpinBox(min, max, step).Value(values[i]).ShowValue(decimals, suffix).Swatch(kAxis[i]).Height(26.f).Grow().MinWidth(48.f)
						 .OnChange([callback, axis = int(i)](float v) {
							 if (*callback)
								 (*callback)(axis, v);
						 }));
	return Column().Class("vector-field").Gap(3).Children({Label(label).FontSize(12.f).Opacity(0.75f).Ellipsis(), std::move(fields)});
}
WidgetBuilder VectorField(std::string_view label, std::span<const float> values, const math::F32Parameter &p, std::function<void(int, float)> onChange) {
	return VectorField(label, values, p.step, p.decimals, std::move(onChange), p.suffix, p.min, p.max);
}
WidgetBuilder RadioButton(std::string_view label) {
	WidgetBuilder b(wt::radio);
	b.Spec().text = std::string(label);
	return b;
}
WidgetBuilder ToolButton(char32_t icon) {
	WidgetBuilder b(wt::toolbutton);
	b.Spec().icon = icon;
	return b;
}
WidgetBuilder ToolButton(std::string path, bool tint) {
	WidgetBuilder b(wt::toolbutton);
	b.Icon(std::move(path));
	b.Spec().tintIcon = tint;
	return b;
}
WidgetBuilder ToolGroup(std::string_view label) {
	WidgetBuilder b(wt::toolgroup);
	b.Spec().text = std::string(label);
	// Outils en ligne, centrés ; la légende occupe le rembourrage du bas (dessinée au rendu).
	b.FlexDirection(FlexDirection::Row).AlignItems(Align::Center).Gap(4.f).Padding(math::Sides{8.f, 4.f, 10.f, 22.f}); // gauche, haut, droite (filet), bas (légende)
	return b;
}
WidgetBuilder PrimaryButton(std::string_view label) {
	WidgetBuilder b(wt::button);
	b.Spec().text = std::string(label);
	b.Spec().classes.push_back("primary");
	return b;
}
WidgetBuilder DangerButton(std::string_view label) {
	WidgetBuilder b(wt::button);
	b.Spec().text = std::string(label);
	b.Spec().classes.push_back("danger");
	return b;
}
WidgetBuilder SuccessButton(std::string_view label) {
	WidgetBuilder b(wt::button);
	b.Spec().text = std::string(label);
	b.Spec().classes.push_back("success");
	return b;
}
WidgetBuilder LineEdit() { return WidgetBuilder(wt::lineedit); }
WidgetBuilder TextArea() { return WidgetBuilder(wt::textarea); }
WidgetBuilder CodeEditor() { return WidgetBuilder(wt::codeeditor); }
WidgetBuilder &WidgetBuilder::Syntax(std::shared_ptr<const SyntaxRules> rules) {
	m_node->syntax = std::move(rules);
	return *this;
}
WidgetBuilder &WidgetBuilder::ErrorLine(int line) {
	m_node->errorLine = line;
	return *this;
}
WidgetBuilder SpinBox(float min, float max, float step) {
	WidgetBuilder b(wt::spinbox);
	b.Spec().valueMin = min;
	b.Spec().valueMax = max;
	b.Spec().step = step;
	return b;
}
WidgetBuilder SpinBox(const math::F32Parameter &p) { return SpinBox(p.min, p.max, p.step).Value(p.value).ShowValue(p.decimals, p.suffix); }
WidgetBuilder Knob(float min, float max) {
	WidgetBuilder b(wt::knob);
	b.Spec().valueMin = min;
	b.Spec().valueMax = max;
	return b;
}
WidgetBuilder ComboBox() { return WidgetBuilder(wt::combobox); }
WidgetBuilder Expander(std::string_view title) {
	WidgetBuilder b(wt::expander);
	b.Spec().text = std::string(title);
	b.Spec().open = true;
	return b;
}
WidgetBuilder Splitter() {
	WidgetBuilder b(wt::splitter);
	b.FlexDirection(FlexDirection::Row);
	b.Spec().value = 0.5f; // poignée au milieu tant qu'elle n'a pas été déplacée
	return b;
}
WidgetBuilder Flow() { return WidgetBuilder(wt::box).FlexDirection(FlexDirection::Row).Wrap(); }
WidgetBuilder ListView() { return WidgetBuilder(wt::listview).OverflowY(Overflow::Auto); }
WidgetBuilder TreeView() { return WidgetBuilder(wt::treeview).OverflowY(Overflow::Auto); }
WidgetBuilder TableView() { return WidgetBuilder(wt::tableview).OverflowY(Overflow::Auto); }
WidgetBuilder TabBar() { return WidgetBuilder(wt::tabbar); }
WidgetBuilder TabWidget() { return WidgetBuilder(wt::tabwidget); }
WidgetBuilder MenuBar() { return WidgetBuilder(wt::menubar); }
WidgetBuilder SubWindow(std::string_view title) {
	WidgetBuilder b(wt::subwindow);
	b.Spec().text = std::string(title);
	b.Spec().floating.active = true;
	b.Spec().floating.w = 320.f;
	b.Spec().floating.h = 220.f;
	return b;
}
WidgetBuilder Popup() {
	WidgetBuilder b(wt::popup);
	b.Spec().floating.active = true;
	b.Spec().floating.w = 200.f;
	b.Spec().floating.h = 120.f;
	return b;
}
WidgetBuilder Plot() { return WidgetBuilder(wt::plot); }
WidgetBuilder PieChart() { return WidgetBuilder(wt::pie); }
WidgetBuilder Heatmap() { return WidgetBuilder(wt::heatmap); }

WidgetBuilder Custom(std::function<void(sdl3::Canvas &, const sdl3::FRect &content)> paint) {
	WidgetBuilder b("custom");
	b.Spec().customPaint = std::move(paint);
	return b;
}
WidgetBuilder Custom(std::function<void(Context &)> draw) {
	WidgetBuilder b("custom");
	b.Spec().customImmediate = std::move(draw);
	return b;
}

namespace {
/// Position des cases d'un `CellGrid` dans la boîte `content`.
struct CellLayout {
	sdl3::FRect content;
	float width, height, gap;
	size_t columns, count;

	CellLayout(const CellGridOptions &o, const sdl3::FRect &box) : content(box), height(o.cellHeight), gap(o.gap), columns(size_t(std::max(1, o.columns))), count(o.count) {
		width = o.cellWidth > 0.f ? o.cellWidth : (box.w - gap * float(columns - 1)) / float(columns);
	}
	[[nodiscard]] sdl3::FRect Cell(size_t i) const noexcept {
		return {content.x + float(i % columns) * (width + gap), content.y + float(i / columns) * (height + gap), width, height};
	}
	/// Case sous le point, `count` si aucune (intervalle, hors de la grille).
	[[nodiscard]] size_t At(float x, float y) const noexcept {
		if (!content.Contains(x, y))
			return count;
		const size_t column = size_t((x - content.x) / (width + gap)), index = size_t((y - content.y) / (height + gap)) * columns + column;
		return column < columns && index < count && Cell(index).Contains(x, y) ? index : count;
	}
};
} // namespace

WidgetBuilder CellGrid(CellGridOptions options) {
	struct GridState {
		CellGridOptions options;
		sdl3::FPoint pointer{};
		bool inside = false;
		sdl3::FRect content{};
		std::string tip;
		size_t tipIndex = SIZE_MAX;
	};
	const auto state = std::make_shared<GridState>(GridState{std::move(options), {}, false, {}, {}});
	const CellGridOptions &o = state->options;
	const size_t columns = size_t(std::max(1, o.columns)), rows = (o.count + columns - 1) / columns;
	WidgetBuilder b = Custom([state](sdl3::Canvas &c, const sdl3::FRect &content) {
		state->content = content;
		const CellLayout cells(state->options, content);
		const sdl3::FRect clip = c.ClipBounds();
		const float pitch = cells.height + cells.gap;
		const size_t first = size_t(std::max(0.f, (clip.y - content.y) / pitch)) * cells.columns;
		const size_t last = std::min(cells.count, size_t(std::max(0.f, std::ceil((clip.Bottom() - content.y) / pitch))) * cells.columns);
		const size_t hovered = state->inside && clip.Contains(state->pointer.x, state->pointer.y) ? cells.At(state->pointer.x, state->pointer.y) : cells.count;
		for (size_t i = first; i < last; ++i)
			state->options.paint(c, cells.Cell(i), i, i == hovered);
		if (state->options.tooltip && hovered != state->tipIndex) {
			state->tipIndex = hovered;
			state->tip = hovered < cells.count ? state->options.tooltip(hovered) : std::string();
		}
	});
	if (o.tooltip)
		b.BindTooltip(state->tip);
	b.Height(rows ? float(rows) * (o.cellHeight + o.gap) - o.gap : 0.f).Shrink(0.f);
	if (o.cellWidth > 0.f)
		b.Width(float(columns) * (o.cellWidth + o.gap) - o.gap);
	if (o.onClick)
		b.CursorAt([state](sdl3::FPoint p) {
			const CellLayout cells(state->options, state->content);
			return cells.At(p.x, p.y) < cells.count ? sdl3::SystemCursor::POINTER : sdl3::SystemCursor::DEFAULT;
		});
	b.OnMouseLeave([state] { state->inside = false; });
	b.OnMouseEvent([state](const PointerEvent &e) {
		state->inside = true;
		state->pointer = e.position;
		if (e.kind != PointerEvent::Kind::Click || !state->options.onClick)
			return;
		const CellLayout cells(state->options, state->content);
		if (const size_t index = cells.At(e.position.x, e.position.y); index < cells.count)
			state->options.onClick(index, e);
	});
	return b;
}

WidgetBuilder ColorPicker(Color &color, float height) { return ColorPicker("color-picker", color, height); }
WidgetBuilder ColorPicker(std::string_view id, Color &color, float height) {
	WidgetBuilder b("custom");
	b.Spec().id = std::string(id);
	b.Spec().customImmediate = [&color, height, key = std::string(id)](Context &ctx) { ctx.ColorPicker(key, color, height); };
	b.Height(height); // un widget « custom » n'a pas de hauteur propre
	return b;
}

WidgetBuilder DatePicker(Date &date) {
	WidgetBuilder b("custom");
	b.Spec().customImmediate = [&date](Context &ctx) { ctx.DatePicker("date-picker", date); };
	return b;
}

} // namespace ui
