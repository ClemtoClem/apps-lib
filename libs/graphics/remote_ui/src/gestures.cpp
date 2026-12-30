// Gestes : évènements simulés étalés sur plusieurs images, et capture de la fenêtre.
#include <algorithm>
#include <cmath>
#include <format>
#include <ranges>

#include <dataio/base64.hpp>
#include <sdl3/io/iostream.hpp>
#include <sdl3/render/image.hpp>

#include "remote_ui/driver.hpp"

/// Rend la main jusqu'à l'image suivante, `n` fois.
#define REMOTE_FRAMES(n)                                                                                                                             \
	for (int frame_ = 0; frame_ < (n); ++frame_)                                                                                                     \
	co_yield Wait()

namespace remote {

namespace {

namespace wt = ui::wt;
constexpr int kSettleFrames = 4; ///< effets d'un clic : rappel, reconstruction, mise en page

/// Tant qu'il vit, la souris réelle est ignorée.
struct Hold {
	int &count;
	explicit Hold(int &c) : count(c) { ++count; }
	~Hold() { --count; }
	Hold(const Hold &) = delete;
	Hold &operator=(const Hold &) = delete;
};

[[nodiscard]] std::string Lower(std::string_view text) {
	std::string out(text);
	for (char &c : out)
		c = c >= 'A' && c <= 'Z' ? char(c + 32) : c;
	return out;
}

/// Libellé débarrassé des points de suspension : « Ouvrir… » se désigne par « Ouvrir ».
[[nodiscard]] std::string Plain(std::string_view text) {
	std::string out = Lower(text);
	for (const std::string_view tail : {"…", "..."})
		if (out.ends_with(tail))
			out.resize(out.size() - tail.size());
	while (!out.empty() && out.back() == ' ')
		out.pop_back();
	return out;
}

/// Partie dont le texte est `name` (exact, puis sans la casse, puis seul début possible), ou de rang « #3 ».
[[nodiscard]] const ui::WidgetPart *PickPart(const std::vector<ui::WidgetPart> &parts, const std::string &name) {
	if (name.starts_with('#'))
		for (const ui::WidgetPart &p : parts)
			if (name == std::format("#{}", p.index))
				return &p;
	for (const ui::WidgetPart &p : parts)
		if (p.text == name || (!p.id.empty() && p.id == name))
			return &p;
	const std::string wanted = Plain(name);
	for (const ui::WidgetPart &p : parts)
		if (Plain(p.text) == wanted)
			return &p;
	const ui::WidgetPart *only = nullptr;
	for (const ui::WidgetPart &p : parts)
		if (Lower(p.text).starts_with(wanted)) {
			if (only)
				return nullptr;
			only = &p;
		}
	return only;
}

[[nodiscard]] Error NoSuchPart(const std::string &name, const std::vector<ui::WidgetPart> &parts) {
	std::vector<std::string> names;
	for (const ui::WidgetPart &p : parts | std::views::take(60))
		names.push_back(p.text);
	return {ErrorCode::NotFound, std::format("no choice '{}'; the choices are in 'data'", name), Strings(names)};
}

[[nodiscard]] std::optional<SDL_Keycode> KeyNamed(std::string_view name) {
	const std::string lower = Lower(name);
	static constexpr std::pair<std::string_view, SDL_Keycode> kAliases[] = {
		{"enter", SDLK_RETURN}, {"esc", SDLK_ESCAPE},	  {"del", SDLK_DELETE},		{"ins", SDLK_INSERT},	{"arrowleft", SDLK_LEFT}, {"arrowright", SDLK_RIGHT},
		{"arrowup", SDLK_UP},	{"arrowdown", SDLK_DOWN}, {"pgup", SDLK_PAGEUP},	{"page up", SDLK_PAGEUP}, {"pgdn", SDLK_PAGEDOWN},	  {"page down", SDLK_PAGEDOWN},
		{"plus", SDLK_PLUS},	{"minus", SDLK_MINUS},	  {"backspace", SDLK_BACKSPACE}, {"+", SDLK_PLUS}};
	for (const auto &[alias, key] : kAliases)
		if (lower == alias)
			return key;
	const SDL_Keycode key = SDL_GetKeyFromName(std::string(name).c_str());
	return key == SDLK_UNKNOWN ? std::nullopt : std::optional(key);
}

} // namespace

std::optional<std::pair<SDL_Keycode, SDL_Keymod>> ParseKeys(std::string_view text) {
	unsigned mods = SDL_KMOD_NONE;
	for (;;) {
		const size_t plus = text.find('+');
		if (plus == std::string_view::npos || plus == 0 || plus + 1 == text.size()) // « + » est aussi une touche
			break;
		const std::string mod = Lower(text.substr(0, plus));
		if (mod == "ctrl" || mod == "control")
			mods |= SDL_KMOD_LCTRL;
		else if (mod == "shift" || mod == "maj")
			mods |= SDL_KMOD_LSHIFT;
		else if (mod == "alt")
			mods |= SDL_KMOD_LALT;
		else if (mod == "altgr")
			mods |= SDL_KMOD_RALT;
		else
			return std::nullopt;
		text = text.substr(plus + 1);
	}
	const auto key = KeyNamed(text);
	return key ? std::optional(std::pair(*key, SDL_Keymod(mods))) : std::nullopt;
}

std::optional<Error> CheckOutputPath(const std::filesystem::path &path, bool overwrite) {
	std::error_code ec;
	if (!path.is_absolute())
		return Error{ErrorCode::InvalidParams, std::format("the path must be absolute: {}", path.string())};
	if (!std::filesystem::is_directory(path.parent_path(), ec))
		return Error{ErrorCode::NotFound, std::format("the folder {} does not exist", path.parent_path().string())};
	if (std::filesystem::is_directory(path, ec))
		return Error{ErrorCode::InvalidParams, std::format("{} is a folder", path.string())};
	if (!overwrite && std::filesystem::exists(path, ec))
		return Error{ErrorCode::Refused, std::format("{} already exists; pass overwrite=true to replace it", path.string())};
	return std::nullopt;
}

// ── Évènements simulés ──────────────────────────────────────────────────────

void UiDriver::Push(SDL_Event e) {
	e.common.timestamp = SDL_GetTicksNS();
	(void)SDL_PushEvent(&e);
}

void UiDriver::PushMotion(sdl3::FPoint at, SDL_MouseButtonFlags held) {
	SDL_Event e{};
	const float scale = m_app.Canvas().Scale(), x = at.x * scale, y = at.y * scale;
	e.type = SDL_EVENT_MOUSE_MOTION;
	e.motion.windowID = m_app.Window().GetId();
	e.motion.state = held;
	e.motion.xrel = x - m_app.Events().MouseX();
	e.motion.yrel = y - m_app.Events().MouseY();
	e.motion.x = x;
	e.motion.y = y;
	Push(e);
}

void UiDriver::PushButton(sdl3::FPoint at, uint8_t button, bool down, int clicks) {
	SDL_Event e{};
	const float scale = m_app.Canvas().Scale();
	e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
	e.button.windowID = m_app.Window().GetId();
	e.button.button = button;
	e.button.down = down;
	e.button.clicks = uint8_t(clicks);
	e.button.x = at.x * scale;
	e.button.y = at.y * scale;
	Push(e);
}

void UiDriver::PushWheel(sdl3::FPoint at, float dx, float dy) {
	SDL_Event e{};
	const float scale = m_app.Canvas().Scale();
	e.type = SDL_EVENT_MOUSE_WHEEL;
	e.wheel.windowID = m_app.Window().GetId();
	e.wheel.x = dx;
	e.wheel.y = dy;
	e.wheel.mouse_x = at.x * scale;
	e.wheel.mouse_y = at.y * scale;
	Push(e);
}

void UiDriver::PushKey(SDL_Keycode key, SDL_Keymod mods, bool down) {
	SDL_Event e{};
	e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
	e.key.windowID = m_app.Window().GetId();
	e.key.key = key;
	e.key.scancode = SDL_GetScancodeFromKey(key, nullptr);
	e.key.mod = mods;
	e.key.down = down;
	Push(e);
}

void UiDriver::PushModifiers(SDL_Keymod mods, bool down) {
	static constexpr std::pair<SDL_Keymod, SDL_Keycode> kKeys[] = {
		{SDL_KMOD_LCTRL, SDLK_LCTRL}, {SDL_KMOD_LSHIFT, SDLK_LSHIFT}, {SDL_KMOD_LALT, SDLK_LALT}, {SDL_KMOD_RALT, SDLK_RALT}};
	for (const auto &[mod, key] : kKeys)
		if (mods & mod)
			PushKey(key, down ? mods : SDL_KMOD_NONE, down); // au relâchement, plus aucun modificateur
}

void UiDriver::PushText(std::string text) {
	SDL_Event e{};
	e.type = SDL_EVENT_TEXT_INPUT;
	e.text.windowID = m_app.Window().GetId();
	e.text.text = m_texts.emplace_back(std::move(text)).c_str();
	Push(e);
}

void UiDriver::BeforeEvents() {
	m_time += double(m_app.FrameSeconds());
	if (!Busy())
		return;
	SDL_PumpEvents();
	SDL_FilterEvents(
		[](void *, SDL_Event *e) { return !(e->type >= SDL_EVENT_MOUSE_MOTION && e->type <= SDL_EVENT_MOUSE_WHEEL); }, nullptr);
}

void UiDriver::FrameDrawn() {
	m_texts.clear(); // les évènements de l'image sont lus
	if (!std::exchange(m_capture, false))
		return;
	auto surface = m_app.Renderer().ReadPixels();
	if (surface.IsOk())
		m_captured.emplace(std::move(surface.Value()));
}

bool UiDriver::MouseHeld() const {
	for (const uint8_t button : {uint8_t(SDL_BUTTON_LEFT), uint8_t(SDL_BUTTON_MIDDLE), uint8_t(SDL_BUTTON_RIGHT)})
		if (m_app.Events().MouseButton(button).IsPressed())
			return true;
	return false;
}

// ── Étapes communes ─────────────────────────────────────────────────────────

/// Attend que l'utilisateur ait fini son propre geste (trois secondes au plus).
Task UiDriver::Ready() {
	const double until = m_time + 3.0;
	while (MouseHeld() && m_time < until)
		co_yield Wait();
}

Task UiDriver::Settle(int frames, Json result) {
	REMOTE_FRAMES(frames);
	co_yield Done(std::move(result));
}

Result<sdl3::FPoint, Error> UiDriver::Aim(const Element &e, const Json &at) {
	const std::string name = e.label.empty() || e.label.size() > 60 ? e.ref : std::format("{} ('{}')", e.ref, e.label);
	if (!Seen(e))
		return Err(Error{ErrorCode::Refused, std::format("{} is not visible: open the panel, tab or section that contains it", name)});
	if (!e.enabled)
		return Err(Error{ErrorCode::Refused, std::format("{} is disabled", name)});
	sdl3::FPoint p{e.visible.x + e.visible.w * 0.5f, e.visible.y + e.visible.h * 0.5f};
	if (at && at->IsArray() && at->Size() == 2) { // décalage depuis le coin de l'élément, pas de sa partie visible
		const sdl3::FRect box = e.part ? e.part->bounds : e.title ? e.title->bounds : e.node->bounds;
		p = {box.x + float(at->At(size_t(0))->AsNumber()), box.y + float(at->At(size_t(1))->AsNumber())};
		if (!e.visible.Contains(p.x, p.y))
			return Err(Error{ErrorCode::InvalidParams, std::format("the point is outside the visible part of {}, whose size is {:.0f} x {:.0f}", name, box.w, box.h)});
	} else if (e.part && e.node->type == wt::treeview) {
		p.x = std::min(p.x, e.visible.Right() - 2.f);
	}
	if (e.title || e.ref.starts_with("popup#"))
		return Ok(p);
	if (PopupLayer())
		return Err(Error{ErrorCode::Refused, std::format("a menu is open above {}: choose an item (popup#…) or press Escape", name)});
	for (const Layer &layer : m_layers | std::views::reverse) { // de l'avant vers l'arrière
		ui::Ui *ui = layer.get();
		if (!ui)
			continue;
		ui::Node *hit = ui->NodeAt(p.x, p.y, true);
		if (ui == e.ui) {
			for (const ui::Node *n = hit; n; n = n->parent)
				if (n == e.node)
					return Ok(p);
			std::string above = hit ? hit->type : "nothing";
			for (const ui::Node *n = hit; n; n = n->parent)
				if (!n->id.empty()) {
					above = n->id;
					break;
				}
			return Err(Error{ErrorCode::Refused, std::format("{} is covered by '{}': close it first", name, above)});
		}
	}
	return Ok(p);
}

/// Trouve l'élément, l'amène dans la zone visible et choisit le point visé.
Task UiDriver::Approach(std::string target, Json at, std::shared_ptr<Element> element, std::shared_ptr<sdl3::FPoint> point, std::shared_ptr<Problem> problem) {
	auto found = Resolve(target);
	if (!found) {
		*problem = found.Error();
		co_return;
	}
	const std::string ref = found->ref;
	if (found->ui && found->node && found->ui->Reveal(*found->node, found->part ? &*found->part : nullptr)) {
		REMOTE_FRAMES(3);
		found = Resolve(ref); // l'arbre a pu être reconstruit
		if (!found) {
			*problem = found.Error();
			co_return;
		}
	}
	const auto aimed = Aim(*found, at);
	if (!aimed) {
		*problem = aimed.Error();
		co_return;
	}
	*element = *found;
	*point = *aimed;
}

/// Appuis et relâchements en un point.
Task UiDriver::Press(sdl3::FPoint at, Pointer pointer) {
	while (m_lastPress >= 0.0 && m_time - m_lastPress < 0.45) // sinon l'interface y verrait un double-clic
		co_yield Wait();
	PushModifiers(pointer.mods, true);
	PushMotion(at);
	REMOTE_FRAMES(2);
	for (int i = 1; i <= pointer.clicks; ++i) {
		PushButton(at, pointer.button, true, i);
		co_yield Wait();
		PushButton(at, pointer.button, false, i);
		co_yield Wait();
	}
	m_lastPress = m_time;
	PushModifiers(pointer.mods, false);
}

// ── Gestes ──────────────────────────────────────────────────────────────────

#define REMOTE_RUN(task) co_yield std::ranges::elements_of(task)

Task UiDriver::Click(std::string target, Json at, Pointer pointer) {
	REMOTE_RUN(Ready());
	const Hold hold(m_gestures);
	const auto element = std::make_shared<Element>();
	const auto point = std::make_shared<sdl3::FPoint>();
	const auto problem = std::make_shared<Problem>();
	Json clicked = Object();
	if (target.empty()) {
		*point = {float(at->At(size_t(0))->AsNumber()), float(at->At(size_t(1))->AsNumber())};
	} else {
		REMOTE_RUN(Approach(target, at, element, point, problem));
		if (*problem) {
			co_yield Done(**problem);
			co_return;
		}
		clicked = Describe(*element);
	}
	REMOTE_RUN(Press(*point, pointer));
	REMOTE_FRAMES(kSettleFrames);
	Put(clicked, "at", Array({int(std::lround(point->x)), int(std::lround(point->y))}));
	co_yield Done(Object({{"clicked", clicked}, {"state", State()}}));
}

Task UiDriver::Drag(std::string from, Json fromAt, std::string to, Json toAt, std::vector<sdl3::FPoint> path, Pointer pointer, int frames) {
	REMOTE_RUN(Ready());
	const Hold hold(m_gestures);
	const auto element = std::make_shared<Element>();
	const auto point = std::make_shared<sdl3::FPoint>();
	const auto problem = std::make_shared<Problem>();
	if (!from.empty()) {
		REMOTE_RUN(Approach(from, fromAt, element, point, problem));
		if (*problem) {
			co_yield Done(**problem);
			co_return;
		}
		const sdl3::FRect origin = element->part ? element->part->bounds : element->title ? element->title->bounds : element->node->bounds;
		for (sdl3::FPoint &p : path) // points donnés dans le repère de l'élément de départ
			p = {p.x + origin.x, p.y + origin.y};
		if (fromAt->IsArray() || path.empty() || !to.empty())
			path.insert(path.begin(), *point);
	}
	if (!to.empty()) {
		auto end = Resolve(to);
		if (!end) {
			co_yield Done(end.Error());
			co_return;
		}
		if (!Seen(*end)) {
			co_yield Done(Error{ErrorCode::Refused, std::format("{} is not visible at the same time as the start of the drag", to)});
			co_return;
		}
		const sdl3::FRect &r = end->visible;
		const sdl3::FRect box = end->part ? end->part->bounds : end->title ? end->title->bounds : end->node->bounds;
		path.push_back(toAt->IsArray() && toAt->Size() == 2 ? sdl3::FPoint{box.x + float(toAt->At(size_t(0))->AsNumber()), box.y + float(toAt->At(size_t(1))->AsNumber())}
															 : sdl3::FPoint{r.x + r.w * 0.5f, r.y + r.h * 0.5f});
	}
	if (path.size() < 2) {
		co_yield Done(Error{ErrorCode::InvalidParams, "a drag needs a start and an end: 'target' and 'to', or at least two 'points'"});
		co_return;
	}
	while (m_lastPress >= 0.0 && m_time - m_lastPress < 0.45)
		co_yield Wait();
	const SDL_MouseButtonFlags held = SDL_BUTTON_MASK(pointer.button);
	PushModifiers(pointer.mods, true);
	PushMotion(path.front());
	REMOTE_FRAMES(2);
	PushButton(path.front(), pointer.button, true, 1);
	co_yield Wait();
	const int perLeg = std::max(1, frames / int(path.size() - 1));
	for (size_t i = 1; i < path.size(); ++i)
		for (int f = 1; f <= perLeg; ++f) {
			const float t = float(f) / float(perLeg);
			const sdl3::FPoint &a = path[i - 1], &b = path[i];
			PushMotion({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}, held);
			co_yield Wait();
		}
	PushButton(path.back(), pointer.button, false, 1);
	co_yield Wait();
	m_lastPress = m_time;
	PushModifiers(pointer.mods, false);
	REMOTE_FRAMES(kSettleFrames);
	const auto corner = [](const sdl3::FPoint &p) { return Array({int(std::lround(p.x)), int(std::lround(p.y))}); };
	co_yield Done(Object({{"from", corner(path.front())}, {"to", corner(path.back())}, {"state", State()}}));
}

Task UiDriver::Scroll(std::string target, float dx, float dy, SDL_Keymod mods) {
	REMOTE_RUN(Ready());
	const Hold hold(m_gestures);
	const auto element = std::make_shared<Element>();
	const auto point = std::make_shared<sdl3::FPoint>();
	const auto problem = std::make_shared<Problem>();
	REMOTE_RUN(Approach(target, nullptr, element, point, problem));
	if (*problem) {
		co_yield Done(**problem);
		co_return;
	}
	PushModifiers(mods, true);
	PushMotion(*point);
	REMOTE_FRAMES(2);
	// Un cran par image, comme une vraie molette ; +y descend.
	for (float left = std::max(std::abs(dx), std::abs(dy)); left > 0.f; left -= 1.f) {
		const float part = std::min(1.f, left);
		PushWheel(*point, std::abs(dx) >= left ? std::copysign(part, dx) : 0.f, std::abs(dy) >= left ? std::copysign(part, -dy) : 0.f);
		co_yield Wait();
	}
	PushModifiers(mods, false);
	REMOTE_FRAMES(kSettleFrames);
	co_yield Done(Object({{"state", State()}}));
}

Task UiDriver::Type(std::string target, std::string text, bool clear, bool submit) {
	REMOTE_RUN(Ready());
	const Hold hold(m_gestures);
	if (!target.empty()) {
		const auto element = std::make_shared<Element>();
		const auto point = std::make_shared<sdl3::FPoint>();
		const auto problem = std::make_shared<Problem>();
		REMOTE_RUN(Approach(target, nullptr, element, point, problem));
		if (*problem) {
			co_yield Done(**problem);
			co_return;
		}
		REMOTE_RUN(Press(*point, {}));
		REMOTE_FRAMES(2);
	}
	if (clear) {
		PushModifiers(SDL_KMOD_LCTRL, true);
		PushKey(SDLK_A, SDL_KMOD_LCTRL, true);
		co_yield Wait();
		PushKey(SDLK_A, SDL_KMOD_LCTRL, false);
		PushModifiers(SDL_KMOD_LCTRL, false);
		co_yield Wait();
		if (text.empty()) {
			PushKey(SDLK_DELETE, SDL_KMOD_NONE, true);
			co_yield Wait();
			PushKey(SDLK_DELETE, SDL_KMOD_NONE, false);
			co_yield Wait();
		}
	}
	if (!text.empty()) {
		PushText(std::move(text));
		REMOTE_FRAMES(2);
	}
	if (submit) {
		PushKey(SDLK_RETURN, SDL_KMOD_NONE, true);
		co_yield Wait();
		PushKey(SDLK_RETURN, SDL_KMOD_NONE, false);
	}
	REMOTE_FRAMES(kSettleFrames);
	co_yield Done(Object({{"state", State()}}));
}

Task UiDriver::Keys(std::vector<std::pair<SDL_Keycode, SDL_Keymod>> chords, int repeat) {
	REMOTE_RUN(Ready());
	const Hold hold(m_gestures);
	for (const auto &[key, mods] : chords)
		for (int i = 0; i < repeat; ++i) {
			PushModifiers(mods, true);
			PushKey(key, mods, true);
			co_yield Wait();
			PushKey(key, mods, false);
			PushModifiers(mods, false);
			co_yield Wait();
		}
	REMOTE_FRAMES(kSettleFrames);
	co_yield Done(Object({{"state", State()}}));
}

Task UiDriver::Set(std::string target, Json value) {
	auto found = Resolve(target);
	if (!found) {
		co_yield Done(found.Error());
		co_return;
	}
	const std::string ref = found->ref;
	if (!found->node || found->part) {
		co_yield Done(Error{ErrorCode::InvalidParams, std::format("{} has no value; use ui.click or ui.choose", ref)});
		co_return;
	}
	ui::Node &n = *found->node;
	if (!found->enabled) {
		co_yield Done(Error{ErrorCode::Refused, std::format("{} is disabled", ref)});
		co_return;
	}
	const auto wrong = [&](std::string_view expected) { return Done(Error{ErrorCode::InvalidParams, std::format("{} expects {}", ref, expected)}); };
	const std::string type = n.type;
	const auto is = [&](std::initializer_list<const char *> types) { return std::ranges::any_of(types, [&](const char *t) { return type == t; }); };
	if (is({wt::slider, wt::knob, wt::spinbox})) {
		if (!value->IsNumber()) {
			co_yield wrong(std::format("a number between {} and {}", n.valueMin, n.valueMax));
			co_return;
		}
		const float v = std::clamp(value->AsFloat(), n.valueMin, n.valueMax);
		// Même suite que la saisie : le widget, son rappel, puis la variable de l'application.
		const auto changed = n.onChanged;
		const auto bound = n.valueSet;
		if (n.valueRef)
			*n.valueRef = v;
		n.value = v;
		if (changed)
			changed(v);
		if (bound)
			bound(v);
	} else if (is({wt::checkbox, wt::switchbox, wt::toggle, wt::radio})) {
		if (!value->IsBool()) {
			co_yield wrong("true or false");
			co_return;
		}
		if (n.checked != value->AsBool()) {
			if (type == wt::radio && n.checked) {
				co_yield Done(Error{ErrorCode::Refused, "a radio button is turned off by choosing another one"});
				co_return;
			}
			REMOTE_RUN(Click(ref, nullptr, {}));
			co_return;
		}
	} else if (is({wt::lineedit, wt::textarea, wt::codeeditor})) {
		if (!value->IsString()) {
			co_yield wrong("a text");
			co_return;
		}
		REMOTE_RUN(Type(ref, std::string(value->AsString()), true, false));
		co_return;
	} else if (is({wt::combobox, wt::tabbar, wt::tabwidget})) {
		REMOTE_RUN(Choose(ref, {value->IsNumber() ? std::format("#{}", value->AsInt()) : std::string(value->AsString())}, false));
		co_return;
	} else {
		co_yield Done(Error{ErrorCode::InvalidParams, std::format("{} is a {}, it has no value; use ui.click, ui.drag or ui.choose", ref, type)});
		co_return;
	}
	REMOTE_FRAMES(kSettleFrames);
	const auto after = Resolve(ref);
	co_yield Done(Object({{"element", after ? Describe(*after) : Object()}, {"state", State()}}));
}

Task UiDriver::Choose(std::string target, std::vector<std::string> path, bool open) {
	REMOTE_RUN(Ready());
	const Hold hold(m_gestures);
	const auto element = std::make_shared<Element>();
	const auto point = std::make_shared<sdl3::FPoint>();
	const auto problem = std::make_shared<Problem>();
	auto found = Resolve(target);
	if (!found) {
		co_yield Done(found.Error());
		co_return;
	}
	const std::string ref = found->ref;
	if (!found->node) {
		co_yield Done(Error{ErrorCode::InvalidParams, std::format("{} is not a menu or a list; use ui.click", ref)});
		co_return;
	}
	const std::string type = found->node->type;
	size_t next = 0;
	if (type == wt::menubar || type == wt::tabbar || type == wt::tabwidget || type == wt::listview || type == wt::treeview || type == wt::tableview) {
		const bool menu = type == wt::menubar;
		const size_t steps = menu ? 1 : type == wt::treeview ? path.size() : 1;
		for (; next < steps; ++next) {
			const auto parts = found->ui->Parts(*found->node);
			const ui::WidgetPart *part = PickPart(parts, path[next]);
			if (!part) {
				co_yield Done(NoSuchPart(path[next], parts));
				co_return;
			}
			const char *kind = menu ? "title" : part->kind == ui::WidgetPart::Kind::Tab ? "tab" : part->kind == ui::WidgetPart::Kind::Header ? "header" : "row";
			const bool last = next + 1 == steps;
			const bool branch = part->expandable && !menu;
			if (branch && part->expanded && !last)
				continue;
			REMOTE_RUN(Approach(std::format("{}#{}{}", ref, kind, part->index), nullptr, element, point, problem));
			if (*problem) {
				co_yield Done(**problem);
				co_return;
			}
			if (branch && !last) { // déplier : clic sur la flèche, en retrait selon la profondeur
				const float side = part->bounds.h;
				point->x = std::min(element->node->content.x + (float(part->depth) + 0.5f) * side, element->visible.Right() - 1.f);
			}
			REMOTE_RUN(Press(*point, {.clicks = last && open ? 2 : 1}));
			REMOTE_FRAMES(kSettleFrames);
			found = Resolve(ref);
			if (!found) {
				if (last && !menu)
					break; // le choix a fermé la liste
				co_yield Done(found.Error());
				co_return;
			}
		}
		if (!menu) {
			co_yield Done(Object({{"chosen", Strings(path)}, {"state", State()}}));
			co_return;
		}
	} else {
		const ui::Node &n = *found->node;
		if (type != wt::combobox && n.menus.empty()) {
			co_yield Done(Error{ErrorCode::InvalidParams, std::format("{} has no menu and no list of choices", ref)});
			co_return;
		}
		const uint8_t button = uint8_t(type == wt::combobox || n.menuOnClick ? SDL_BUTTON_LEFT : SDL_BUTTON_RIGHT);
		REMOTE_RUN(Approach(ref, nullptr, element, point, problem));
		if (*problem) {
			co_yield Done(**problem);
			co_return;
		}
		REMOTE_RUN(Press(*point, {.button = button}));
		REMOTE_FRAMES(2);
	}
	for (int parent = -1; next < path.size(); ++next) {
		ui::Ui *ui = PopupLayer();
		if (!ui) {
			co_yield Done(Error{ErrorCode::Failed, std::format("the menu of {} did not open", ref)});
			co_return;
		}
		std::vector<ui::WidgetPart> parts = ui->PopupParts();
		std::erase_if(parts, [&](const ui::WidgetPart &p) { return p.parent != parent; });
		const ui::WidgetPart *part = PickPart(parts, path[next]);
		std::optional<Error> error;
		if (!part)
			error = NoSuchPart(path[next], parts);
		else if (!part->enabled)
			error = Error{ErrorCode::Refused, std::format("'{}' is disabled", part->text)};
		if (error) { // referme le menu : l'interface reste utilisable
			for (int i = 0; i < 3 && PopupLayer(); ++i) {
				PushKey(SDLK_ESCAPE, SDL_KMOD_NONE, true);
				co_yield Wait();
				PushKey(SDLK_ESCAPE, SDL_KMOD_NONE, false);
				co_yield Wait();
			}
			co_yield Done(*error);
			co_return;
		}
		const std::string item = part->kind == ui::WidgetPart::Kind::Option ? std::format("popup#option{}", part->index)
								 : part->parent >= 0						  ? std::format("popup#item{}.{}", part->parent, part->index)
																			  : std::format("popup#item{}", part->index);
		parent = part->index;
		if (part->expandable && part->expanded)
			continue;
		REMOTE_RUN(Approach(item, nullptr, element, point, problem));
		if (*problem) {
			co_yield Done(**problem);
			co_return;
		}
		REMOTE_RUN(Press(*point, {}));
		REMOTE_FRAMES(kSettleFrames);
	}
	co_yield Done(Object({{"chosen", Strings(path)}, {"state", State()}}));
}

Task UiDriver::WaitFor(double seconds, std::string target, std::string text, bool gone) {
	const double until = m_time + seconds;
	const std::string wanted = Lower(text);
	for (;;) {
		bool present = false;
		if (!target.empty()) {
			const auto found = Resolve(target);
			present = found && Seen(*found);
		} else if (!wanted.empty()) {
			for (const Element &e : Collect({}))
				present = present || Lower(e.label).contains(wanted);
			for (const std::string &m : m_app.Ui().Notifications())
				present = present || Lower(m).contains(wanted);
		}
		const bool condition = !target.empty() || !wanted.empty();
		if (condition && present != gone) {
			co_yield Done(Object({{"found", present}, {"state", State()}}));
			co_return;
		}
		if (m_time >= until) {
			if (condition)
				co_yield Done(Error{ErrorCode::Timeout, std::format("the condition is still not met after {} s", seconds)});
			else
				co_yield Done(Object({{"state", State()}}));
			co_return;
		}
		co_yield Wait();
	}
}

Task UiDriver::Screenshot(std::string target, std::filesystem::path path, bool overwrite, int maxSize) {
	std::optional<sdl3::FRect> crop;
	if (!target.empty()) {
		const auto element = std::make_shared<Element>();
		const auto found = Resolve(target);
		if (!found) {
			co_yield Done(found.Error());
			co_return;
		}
		if (found->ui && found->node && found->ui->Reveal(*found->node, found->part ? &*found->part : nullptr))
			REMOTE_FRAMES(3);
		const auto after = Resolve(found->ref);
		if (!after || !Seen(*after)) {
			co_yield Done(Error{ErrorCode::Refused, std::format("{} is not visible", target)});
			co_return;
		}
		crop = after->visible;
	}
	if (!path.empty())
		if (auto error = CheckOutputPath(path, overwrite)) {
			co_yield Done(std::move(*error));
			co_return;
		}
	m_captured.reset();
	m_capture = true;
	co_yield Wait(); // l'image se dessine
	if (!m_captured) {
		co_yield Done(Error{ErrorCode::Failed, "the window could not be captured (is it minimized?)"});
		co_return;
	}
	sdl3::Surface image = std::move(*m_captured);
	m_captured.reset();
	const float width = m_app.Canvas().Width(), height = m_app.Canvas().Height();
	const sdl3::FRect zone = crop.value_or(sdl3::FRect{0, 0, width, height});
	const float x0 = std::floor(std::max(0.f, zone.x)), y0 = std::floor(std::max(0.f, zone.y));
	const float w = std::max(1.f, std::min(std::ceil(zone.Right()), width) - x0), h = std::max(1.f, std::min(std::ceil(zone.Bottom()), height) - y0);
	// Image à l'échelle de l'interface : un point de la capture est un point de `ui.click`.
	const float scale = maxSize > 0 ? std::min(1.f, float(maxSize) / std::max(w, h)) : 1.f;
	const int outW = std::max(1, int(std::lround(w * scale))), outH = std::max(1, int(std::lround(h * scale)));
	const float px = float(image.GetWidth()) / width, py = float(image.GetHeight()) / height;
	auto out = sdl3::Surface::Create(outW, outH, sdl3::PixelFormat::RGBA32);
	const sdl3::Rect source{int(x0 * px), int(y0 * py), std::max(1, int(std::lround(w * px))), std::max(1, int(std::lround(h * py)))};
	const bool same = source.w == outW && source.h == outH;
	if (out.IsError() || !out.Value().BlitScaled(image, Some(source), {0, 0, outW, outH}, same ? sdl3::ScaleMode::NEAREST : sdl3::ScaleMode::LINEAR)) {
		co_yield Done(Error{ErrorCode::Failed, "the capture could not be converted"});
		co_return;
	}
	Json reply = Object({{"width", outW}, {"height", outH}, {"origin", Array({int(x0), int(y0)})}, {"scale", scale}});
	if (!path.empty()) {
		if (!out.Value().SavePng(String(path.string()))) {
			co_yield Done(Error{ErrorCode::Failed, std::format("{} could not be written", path.string())});
			co_return;
		}
		Put(reply, "path", path.string());
	} else {
		auto stream = sdl3::IOStream::FromDynamicMemory();
		if (stream.IsError() || sdl3::ImgSavePngIO(out.Value(), stream.Value()).IsError()) {
			co_yield Done(Error{ErrorCode::Failed, "the capture could not be encoded"});
			co_return;
		}
		Put(reply, "mime", "image/png");
		Put(reply, "data", dataio::Base64Encode(stream.Value().DynamicMemoryBytes()));
	}
	co_yield Done(reply);
}

} // namespace remote
