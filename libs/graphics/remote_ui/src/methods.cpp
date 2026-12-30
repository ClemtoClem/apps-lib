// Déclaration des méthodes `ui.*`.
#include <algorithm>

#include "remote_ui/driver.hpp"

namespace remote {

std::string_view UiDriver::Guide() noexcept {
	return "Driving the interface: ui.tree lists what is on screen; each element has a 'ref' to pass as 'target' to the other ui.* methods "
		   "(the visible text of an element also works when it is unique). Coordinates are interface units from the top-left corner of the window, "
		   "the same as in ui.screenshot images when their 'scale' is 1. Elements of type 'canvas' are drawn by the application (timeline, 3D view, curve): "
		   "take a ui.screenshot to see them, then act with ui.click or ui.drag using 'at' offsets from their top-left corner. "
		   "Prefer the application's own methods to gestures when both can do the job: they are exact and immediate. "
		   "Refs can change when the interface is rebuilt: read ui.tree again after a not_found error.";
}

void UiDriver::Register(Api &api) {
	const auto target = [](std::string_view what) { return Text("target", std::string(what) + ": a ref given by ui.tree, or its visible text if it is unique"); };
	const auto at = [] { return ArrayOf("at", remote::Type::Number, "Precise point [x, y], offset from the top-left corner of the target. Default: its center"); };
	const auto modifiers = [] { return ArrayOf("modifiers", remote::Type::Text, "Keys held meanwhile: 'ctrl', 'shift', 'alt'"); };
	const auto button = [] { return Text("button", "Mouse button").OneOf({"left", "right", "middle"}).Default("left"); };

	/// Bouton et modificateurs d'un appel ; vide si un modificateur est inconnu.
	const auto pointer = [](const Args &a) -> std::optional<Pointer> {
		Pointer p;
		const std::string name = a.Str("button", "left");
		p.button = name == "right" ? SDL_BUTTON_RIGHT : name == "middle" ? SDL_BUTTON_MIDDLE : SDL_BUTTON_LEFT;
		unsigned mods = SDL_KMOD_NONE;
		for (const std::string &m : a.Strings("modifiers")) {
			if (m == "ctrl")
				mods |= SDL_KMOD_LCTRL;
			else if (m == "shift")
				mods |= SDL_KMOD_LSHIFT;
			else if (m == "alt")
				mods |= SDL_KMOD_LALT;
			else
				return std::nullopt;
		}
		p.mods = SDL_Keymod(mods);
		return p;
	};
	static const Error kBadModifier{ErrorCode::InvalidParams, "'modifiers' accepts 'ctrl', 'shift' and 'alt'"};
	static const auto isPoint = [](const Json &n) { return n->IsArray() && n->Size() == 2 && n->At(size_t(0))->IsNumber() && n->At(size_t(1))->IsNumber(); };
	static const Error kBadPoint{ErrorCode::InvalidParams, "a point is written [x, y]"};

	api.Read("ui.tree",
			 "Lists the elements of the interface that are on screen, with their ref, type, text, value, state and rect [x, y, width, height]. "
			 "Also gives the open menu ('popup'), dialogs, notifications and the focused element.",
			 {Text("root", "Only this element and what it contains"), Text("contains", "Only the elements whose ref, text or tooltip contains this text (case ignored)"),
			  Text("type", "Only the elements of this type, for example 'button' or 'canvas'"),
			  Flag("hidden", "Also list the elements scrolled out of view or in closed panels").Default(false),
			  Int("rows", "Rows listed at most for each list or table").Between(0, 5000).Default(60), Int("limit", "Elements listed at most").Between(1, 5000).Default(400)},
			 [this](const Args &a) -> Reply {
				 const Walk walk{a.Bool("hidden"), false, size_t(a.Int("rows"))};
				 std::vector<Element> all;
				 if (const std::string root = a.Str("root"); !root.empty()) {
					 const auto found = Resolve(root);
					 if (!found)
						 return found.Error();
					 if (!found->node || found->part)
						 return Describe(*found);
					 all = Collect(walk, found->node);
				 } else
					 all = Collect(walk);
				 const std::string type = a.Str("type");
				 std::string contains = a.Str("contains");
				 const auto lower = [](std::string s) {
					 std::ranges::transform(s, s.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; });
					 return s;
				 };
				 contains = lower(contains);
				 const size_t limit = size_t(a.Int("limit"));
				 Json list = Array();
				 size_t matching = 0;
				 for (const Element &e : all) {
					 const Json d = Describe(e);
					 if (!type.empty() && (*d)["type"]->AsString() != type)
						 continue;
					 if (!contains.empty() && !lower(e.ref).contains(contains) && !lower(e.label).contains(contains) &&
						 !lower(std::string((*d)["tooltip"]->AsString())).contains(contains))
						 continue;
					 if (++matching <= limit)
						 list->Push(d);
				 }
				 Json out = Object({{"window", WindowInfo()}, {"state", State()}, {"elements", list}});
				 if (matching > limit)
					 Put(out, "omitted", matching - limit);
				 return out;
			 });

	api.Change("ui.click",
			   "Clicks on an element, scrolling it into view first. Refused when it is disabled, hidden or covered by a dialog or a menu.",
			   {target("What to click"), at(), Number("x", "Without target: horizontal position in the window"), Number("y", "Without target: vertical position in the window"),
				button(), Int("count", "2 for a double click, 3 for a triple click").Between(1, 3).Default(1), modifiers()},
			   [this, pointer](const Args &a) -> Reply {
				   auto p = pointer(a);
				   if (!p)
					   return kBadModifier;
				   p->clicks = int(a.Int("count"));
				   if (a.Has("target")) {
					   if (a.Has("at") && !isPoint(a.Node("at")))
						   return kBadPoint;
					   return Click(a.Str("target"), a.Node("at"), *p);
				   }
				   if (!a.Has("x") || !a.Has("y"))
					   return Error{ErrorCode::InvalidParams, "give 'target', or both 'x' and 'y'"};
				   if (a.Number("x") < 0 || a.Number("y") < 0 || a.Number("x") >= double(m_app.Canvas().Width()) || a.Number("y") >= double(m_app.Canvas().Height()))
					   return Error{ErrorCode::InvalidParams, "the point is outside the window"};
				   return Click({}, Array({a.Number("x"), a.Number("y")}), *p);
			   });

	api.Change("ui.drag",
			   "Presses the mouse button on an element, moves, and releases. The end is another element ('to'), or a list of 'points' passed through one after the other.",
			   {target("Where the drag starts"), at(), Text("to", "Element where the button is released"),
				ArrayOf("to_at", remote::Type::Number, "Precise end point [x, y], offset from the top-left corner of 'to'. Default: its center"),
				ArrayOf("points", remote::Type::Array,
						"Points [[x, y], …]: offsets from the top-left corner of 'target', after 'at' if it is given; positions in the window without 'target'"),
				button(), modifiers(), Int("frames", "Duration of the movement, in frames").Between(1, 600).Default(12)},
			   [this, pointer](const Args &a) -> Reply {
				   const auto p = pointer(a);
				   if (!p)
					   return kBadModifier;
				   if ((a.Has("at") && !isPoint(a.Node("at"))) || (a.Has("to_at") && !isPoint(a.Node("to_at"))))
					   return kBadPoint;
				   std::vector<sdl3::FPoint> path;
				   for (const Json &n : a.Items("points")) {
					   if (!isPoint(n))
						   return kBadPoint;
					   path.push_back({n->At(size_t(0))->AsFloat(), n->At(size_t(1))->AsFloat()});
				   }
				   return Drag(a.Str("target"), a.Node("at"), a.Str("to"), a.Node("to_at"), std::move(path), *p, int(a.Int("frames")));
			   });

	api.Change("ui.scroll", "Turns the mouse wheel above an element. Elements are scrolled into view automatically by the other methods: only needed to look around.",
			   {target("Where to scroll").Required(), Number("dy", "Notches, positive downwards").Between(-200, 200).Default(0),
				Number("dx", "Notches, positive to the right").Between(-200, 200).Default(0), modifiers()},
			   [this, pointer](const Args &a) -> Reply {
				   const auto p = pointer(a);
				   return p ? Reply(Scroll(a.Str("target"), a.Float("dx"), a.Float("dy"), p->mods)) : Reply(kBadModifier);
			   });

	api.Change("ui.type", "Types a text on the keyboard, in the focused element or in 'target' (clicked first).",
			   {Text("text", "Text to type").Required(), target("Field to fill"), Flag("clear", "Replace the current content instead of inserting").Default(false),
				Flag("submit", "Press Enter afterwards").Default(false)},
			   [this](const Args &a) -> Reply { return Type(a.Str("target"), a.Str("text"), a.Bool("clear"), a.Bool("submit")); });

	api.Change("ui.key", "Presses keys or shortcuts, one after the other.",
			   {ArrayOf("keys", remote::Type::Text, "Examples: \"Ctrl+Shift+Z\", \"F5\", \"Escape\", \"Enter\", \"Delete\", \"Left\", \"Space\"").Required(),
				Int("repeat", "Times each one is pressed").Between(1, 200).Default(1)},
			   [this](const Args &a) -> Reply {
				   std::vector<std::pair<SDL_Keycode, SDL_Keymod>> chords;
				   for (const std::string &text : a.Strings("keys")) {
					   const auto chord = ParseKeys(text);
					   if (!chord)
						   return Error{ErrorCode::InvalidParams, "unknown key '" + text + "'"};
					   chords.push_back(*chord);
				   }
				   return Keys(std::move(chords), int(a.Int("repeat")));
			   });

	api.Change("ui.set",
			   "Gives a value to an element: number for a knob, a slider or a number field; true or false for a check box or a switch; text for a text field; "
			   "option (text or rank) for a drop-down list or tabs.",
			   {target("Element to change").Required(), Anything("value", "New value").Required()}, [this](const Args &a) -> Reply { return Set(a.Str("target"), a.Node("value")); });

	api.Change("ui.choose",
			   "Chooses in a menu bar, in the menu of an element (right click), in a drop-down list, in tabs, or in a list, table or tree. "
			   "Opens what must be opened and clicks through the 'path'.",
			   {target("Menu bar, element with a menu, drop-down list, tabs or list").Required(),
				ArrayOf("path", remote::Type::Text, "Texts to choose one after the other, for example [\"File\", \"Export…\"]; \"#2\" for the third choice").Required(),
				Flag("open", "Double-click the last row of a list, to open it").Default(false)},
			   [this](const Args &a) -> Reply {
				   if (a.Items("path").empty())
					   return Error{ErrorCode::InvalidParams, "'path' is empty"};
				   return Choose(a.Str("target"), a.Strings("path"), a.Bool("open"));
			   });

	api.Read("ui.wait", "Waits for an element or a text to appear (or to disappear), or just waits.",
			 {Number("seconds", "Longest wait").Between(0, 50).Default(5), Text("target", "Ref of the element to wait for"),
			  Text("text", "Text to wait for, in an element or a notification"), Flag("gone", "Wait for it to disappear").Default(false)},
			 [this](const Args &a) -> Reply { return WaitFor(a.Number("seconds"), a.Str("target"), a.Str("text"), a.Bool("gone")); });

	api.Read("ui.screenshot",
			 "Captures the window, or a single element, as a PNG image: returned in 'data' (base64), or written to 'path'. "
			 "The point (x, y) of the image is the point origin + (x, y) / scale of the window.",
			 {Text("target", "Only this element: a ref given by ui.tree, or its visible text"), Text("path", "Absolute path of the PNG file to write"),
			  Flag("overwrite", "Replace the file if it exists").Default(false),
			  Int("max_size", "Reduce the image so that its longest side does not exceed this many pixels").Between(16, 16384)},
			 [this](const Args &a) -> Reply { return Screenshot(a.Str("target"), a.Str("path"), a.Bool("overwrite"), int(a.Int("max_size"))); });
}

} // namespace remote
