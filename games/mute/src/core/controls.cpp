// Définitions de mute/core/controls.hpp
#include "mute/core/controls.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include <dataio/json.hpp>

namespace mute {

namespace {

constexpr std::array<const char *, size_t(GameAction::Count)> kActionIds = {
	"forward", "back", "left", "right", "sprint", "crouch_held", "crouch_toggle", "jump",
	"interact", "throw", "radio", "grab", "letgo", "lamp",
	"rotate_y", "rotate_x", "rotate_z", "slot1", "slot2", "slot3", "slot4", "camera", "pause",
};

constexpr std::array<const char *, kControlGestureCount> kGestureIds = {"single", "double", "long"};

void SetKey(ControlsConfig &c, GameAction action, size_t gesture, SDL_Scancode key, SDL_Keymod mods = SDL_KMOD_NONE) {
	c.actions[size_t(action)].keys[gesture] = {key, mods};
}

void SetPad(ControlsConfig &c, GameAction action, size_t gesture, sdl3::GamepadButton button) {
	c.actions[size_t(action)].pad[gesture] = PadElementOf(button);
}

std::string_view ScancodeName(SDL_Scancode scan) {
	const char *name = SDL_GetScancodeName(scan);
	return name && *name ? std::string_view(name) : std::string_view{};
}

// Mêmes positions que SDL/test/gamepadutils.c (image 512×317).
constexpr std::array<std::pair<float, float>, 20> kButtonPositions = {{
	{413, 190}, // SOUTH
	{456, 156}, // EAST
	{372, 159}, // WEST
	{415, 127}, // NORTH
	{199, 157}, // BACK
	{257, 153}, // GUIDE
	{314, 157}, // START
	{98, 177},  // LEFT_STICK
	{331, 254}, // RIGHT_STICK
	{102, 65},  // LEFT_SHOULDER
	{421, 61},  // RIGHT_SHOULDER
	{179, 213}, // DPAD_UP
	{179, 274}, // DPAD_DOWN
	{141, 242}, // DPAD_LEFT
	{211, 242}, // DPAD_RIGHT
	{257, 199}, // MISC1
	{157, 160}, // RIGHT_PADDLE1
	{355, 160}, // LEFT_PADDLE1
	{157, 200}, // RIGHT_PADDLE2
	{355, 200}, // LEFT_PADDLE2
}};

struct AxisAnchor {
	float x, y, angle;
};
constexpr std::array<AxisAnchor, 10> kAxisAnchors = {{
	{99, 178, 270.f},  // LEFTX_NEGATIVE
	{99, 178, 90.f},   // LEFTX_POSITIVE
	{99, 178, 0.f},    // LEFTY_NEGATIVE
	{99, 178, 180.f},  // LEFTY_POSITIVE
	{331, 256, 270.f}, // RIGHTX_NEGATIVE
	{331, 256, 90.f},  // RIGHTX_POSITIVE
	{331, 256, 0.f},   // RIGHTY_NEGATIVE
	{331, 256, 180.f}, // RIGHTY_POSITIVE
	{116, 5, 180.f},   // LEFT_TRIGGER
	{400, 5, 180.f},   // RIGHT_TRIGGER
}};
constexpr float kButtonSize = 50.f;
constexpr float kAxisSize = 50.f;

} // namespace

ControlsConfig::ControlsConfig() { ResetDefaults(); }

void ControlsConfig::ResetDefaults() {
	actions = {};
	// Touches physiques : les mêmes positions WASD/ZQSD sur les deux dispositions.
	SetKey(*this, GameAction::Forward, 0, SDL_SCANCODE_W);
	SetKey(*this, GameAction::Back, 0, SDL_SCANCODE_S);
	SetKey(*this, GameAction::Left, 0, SDL_SCANCODE_A);
	SetKey(*this, GameAction::Right, 0, SDL_SCANCODE_D);
	SetKey(*this, GameAction::Sprint, 0, SDL_SCANCODE_LSHIFT);
	SetKey(*this, GameAction::CrouchHeld, 0, SDL_SCANCODE_LCTRL);
	SetKey(*this, GameAction::CrouchToggle, 0, SDL_SCANCODE_C);
	SetKey(*this, GameAction::Jump, 0, SDL_SCANCODE_SPACE);
	SetKey(*this, GameAction::Interact, 0, SDL_SCANCODE_E);
	SetKey(*this, GameAction::Throw, 0, SDL_SCANCODE_G);
	SetKey(*this, GameAction::Radio, 0, SDL_SCANCODE_R);
	SetKey(*this, GameAction::Grab, 0, SDL_SCANCODE_T);
	SetKey(*this, GameAction::LetGo, 0, SDL_SCANCODE_X);
	SetKey(*this, GameAction::Lamp, 0, SDL_SCANCODE_F);
	SetKey(*this, GameAction::RotateY, 0, SDL_SCANCODE_T);
	SetKey(*this, GameAction::RotateX, 0, SDL_SCANCODE_T, SDL_KMOD_SHIFT);
	SetKey(*this, GameAction::RotateZ, 0, SDL_SCANCODE_T, SDL_KMOD_CTRL);
	SetKey(*this, GameAction::Slot1, 0, SDL_SCANCODE_1);
	SetKey(*this, GameAction::Slot2, 0, SDL_SCANCODE_2);
	SetKey(*this, GameAction::Slot3, 0, SDL_SCANCODE_3);
	SetKey(*this, GameAction::Slot4, 0, SDL_SCANCODE_4);
	SetKey(*this, GameAction::Camera, 0, SDL_SCANCODE_F3);
	SetKey(*this, GameAction::Pause, 0, SDL_SCANCODE_ESCAPE);
	// Manette : sticks = déplacement/regard, boutons SDL normalisés.
	SetPad(*this, GameAction::Interact, 0, sdl3::GamepadButton::SOUTH);
	SetPad(*this, GameAction::Throw, 0, sdl3::GamepadButton::EAST);
	SetPad(*this, GameAction::Lamp, 0, sdl3::GamepadButton::WEST);
	SetPad(*this, GameAction::Grab, 0, sdl3::GamepadButton::NORTH);
	SetPad(*this, GameAction::Sprint, 0, sdl3::GamepadButton::LEFT_SHOULDER);
	SetPad(*this, GameAction::CrouchHeld, 0, sdl3::GamepadButton::RIGHT_SHOULDER);
	SetPad(*this, GameAction::Jump, 0, sdl3::GamepadButton::D_PAD_UP);
	SetPad(*this, GameAction::CrouchToggle, 0, sdl3::GamepadButton::RIGHT_STICK);
	SetPad(*this, GameAction::LetGo, 0, sdl3::GamepadButton::LEFT_STICK);
	SetPad(*this, GameAction::RotateY, 0, sdl3::GamepadButton::D_PAD_LEFT);
	SetPad(*this, GameAction::RotateX, 0, sdl3::GamepadButton::D_PAD_RIGHT);
	SetPad(*this, GameAction::RotateZ, 0, sdl3::GamepadButton::D_PAD_DOWN);
	SetPad(*this, GameAction::Camera, 0, sdl3::GamepadButton::BACK);
	SetPad(*this, GameAction::Pause, 0, sdl3::GamepadButton::START);
}

const char *ActionId(GameAction action) noexcept { return kActionIds[std::min(size_t(action), kActionIds.size() - 1)]; }

const char *GestureId(sdl3::ButtonEvent gesture) noexcept { return kGestureIds[GestureIndex(gesture)]; }

const char *KeyboardLayoutId(KeyboardLayout layout) noexcept { return layout == KeyboardLayout::Qwerty ? "qwerty" : "azerty"; }
KeyboardLayout KeyboardLayoutFromId(std::string_view id, KeyboardLayout fallback) noexcept {
	if (id == "azerty")
		return KeyboardLayout::Azerty;
	if (id == "qwerty")
		return KeyboardLayout::Qwerty;
	return fallback;
}

const char *PadButtonId(sdl3::GamepadButton button) noexcept {
	if (button == sdl3::GamepadButton::INVALID)
		return "none";
	const char *name = sdl3::gamepad::ButtonName(button);
	return name && *name ? name : "none";
}

float PadElementValue(PadElement element, const std::array<bool, SDL_GAMEPAD_BUTTON_COUNT> &buttons,
					  const std::array<float, SDL_GAMEPAD_AXIS_COUNT> &axes) noexcept {
	if (IsPadButton(element)) {
		const int i = int(element);
		return i >= 0 && i < SDL_GAMEPAD_BUTTON_COUNT && buttons[size_t(i)] ? 1.f : 0.f;
	}
	if (!IsPadAxisElement(element))
		return 0.f;
	const sdl3::GamepadAxis axis = PadElementAxis(element);
	if (!sdl3::IsGamepadAxis(axis) || size_t(axis) >= axes.size())
		return 0.f;
	const float v = axes[size_t(axis)];
	if (element == PadElement::AxisLeftTrigger || element == PadElement::AxisRightTrigger)
		return std::clamp(v, 0.f, 1.f);
	return std::clamp(float(PadElementSign(element)) * v, 0.f, 1.f);
}

bool PadElementActive(PadElement element, const std::array<bool, SDL_GAMEPAD_BUTTON_COUNT> &buttons,
					  const std::array<float, SDL_GAMEPAD_AXIS_COUNT> &axes, float deadzone) noexcept {
	if (IsPadButton(element))
		return PadElementValue(element, buttons, axes) >= 0.5f;
	return PadElementValue(element, buttons, axes) > std::clamp(deadzone, 0.05f, 0.95f);
}

PadElement StepPadElement(PadElement current, int delta) noexcept {
	const auto &order = kPadElementOrder;
	const int n = int(order.size());
	if (n == 0)
		return PadElement::Invalid;
	int index = PadElementOrderIndex(current);
	if (index < 0)
		index = delta >= 0 ? -1 : 0;
	index = ((index + delta) % n + n) % n;
	return order[size_t(index)];
}

int PadElementOrderIndex(PadElement element) noexcept {
	for (size_t i = 0; i < kPadElementOrder.size(); ++i)
		if (kPadElementOrder[i] == element)
			return int(i);
	return -1;
}

void BindPadElement(ControlsConfig &config, PadElement element, GameAction action, size_t gesture) {
	if (!IsPadElement(element) || action >= GameAction::Count || gesture >= kControlGestureCount)
		return;
	for (size_t a = 0; a < size_t(GameAction::Count); ++a)
		if (config.actions[a].pad[gesture] == element)
			config.actions[a].pad[gesture] = PadElement::Invalid;
	config.actions[size_t(action)].pad[gesture] = element;
}

void ClearPadElement(ControlsConfig &config, PadElement element, size_t gesture) {
	if (!IsPadElement(element))
		return;
	if (gesture < kControlGestureCount) {
		for (ActionBinding &b : config.actions)
			if (b.pad[gesture] == element)
				b.pad[gesture] = PadElement::Invalid;
		return;
	}
	for (ActionBinding &b : config.actions)
		for (PadElement &bound : b.pad)
			if (bound == element)
				bound = PadElement::Invalid;
}

std::optional<PadBindingRef> FindPadElement(const ControlsConfig &config, PadElement element, size_t gesture) noexcept {
	if (!IsPadElement(element))
		return std::nullopt;
	const auto scan = [&](size_t g) -> std::optional<PadBindingRef> {
		for (size_t a = 0; a < size_t(GameAction::Count); ++a)
			if (config.actions[a].pad[g] == element)
				return PadBindingRef{GameAction(a), g};
		return std::nullopt;
	};
	if (gesture < kControlGestureCount)
		return scan(gesture);
	for (size_t g = 0; g < kControlGestureCount; ++g)
		if (auto found = scan(g))
			return found;
	return std::nullopt;
}

PadElementImageAnchor PadElementImage(PadElement element) noexcept {
	if (IsPadButton(element)) {
		const int i = int(element);
		if (i >= 0 && i < int(kButtonPositions.size())) {
			const bool front = !(i >= SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1 && i <= SDL_GAMEPAD_BUTTON_LEFT_PADDLE2);
			return {kButtonPositions[size_t(i)].first, kButtonPositions[size_t(i)].second, 0.f, front};
		}
		return {256.f, 158.f, 0.f, true};
	}
	if (IsPadAxisElement(element)) {
		const int i = int(element) - SDL_GAMEPAD_BUTTON_COUNT;
		if (i >= 0 && i < int(kAxisAnchors.size()))
			return {kAxisAnchors[size_t(i)].x, kAxisAnchors[size_t(i)].y, kAxisAnchors[size_t(i)].angle, true};
	}
	return {0.f, 0.f, 0.f, true};
}

PadElement PadElementAtImagePoint(float x, float y, bool front) noexcept {
	const auto inside = [&](float cx, float cy, float w, float h) {
		return x >= cx - w * 0.5f && x <= cx + w * 0.5f && y >= cy - h * 0.5f && y <= cy + h * 0.5f;
	};
	if (front) {
		// Gâchettes (axes LT/RT).
		if (inside(kAxisAnchors[8].x, kAxisAnchors[8].y, kAxisSize, kAxisSize))
			return PadElement::AxisLeftTrigger;
		if (inside(kAxisAnchors[9].x, kAxisAnchors[9].y, kAxisSize, kAxisSize))
			return PadElement::AxisRightTrigger;
		// Sticks : quadrants directionnels hors du rayon central.
		const auto stick = [&](const std::pair<float, float> &center, PadElement negX, PadElement negY, PadElement posX, PadElement posY) -> PadElement {
			if (!inside(center.first, center.second, kButtonSize * 2.f, kButtonSize * 2.f))
				return PadElement::Invalid;
			const float dx = x - center.first, dy = y - center.second;
			const float radius = kButtonSize * 0.1f;
			if (dx * dx + dy * dy <= radius * radius)
				return PadElement::Invalid;
			float angle = std::atan2(dy, dx) + 3.14159265358979323846f;
			constexpr float pi = 3.14159265358979323846f;
			if (angle < pi * 0.25f)
				return negX;
			if (angle < pi * 0.75f)
				return negY;
			if (angle < pi * 1.25f)
				return posX;
			if (angle < pi * 1.75f)
				return posY;
			return negX;
		};
		if (const PadElement e = stick(kButtonPositions[SDL_GAMEPAD_BUTTON_LEFT_STICK], PadElement::AxisLeftXNegative, PadElement::AxisLeftYNegative, PadElement::AxisLeftXPositive, PadElement::AxisLeftYPositive);
			e != PadElement::Invalid)
			return e;
		if (const PadElement e = stick(kButtonPositions[SDL_GAMEPAD_BUTTON_RIGHT_STICK], PadElement::AxisRightXNegative, PadElement::AxisRightYNegative, PadElement::AxisRightXPositive, PadElement::AxisRightYPositive);
			e != PadElement::Invalid)
			return e;
	}
	for (int i = 0; i < int(kButtonPositions.size()); ++i) {
		const bool onFront = !(i >= SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1 && i <= SDL_GAMEPAD_BUTTON_LEFT_PADDLE2);
		if (onFront != front)
			continue;
		if (inside(kButtonPositions[size_t(i)].first, kButtonPositions[size_t(i)].second, kButtonSize, kButtonSize))
			return static_cast<PadElement>(i);
	}
	return PadElement::Invalid;
}

std::string KeyChordToString(const KeyChord &chord) {
	if (chord.Empty())
		return {};
	std::string out;
	if ((chord.mods & SDL_KMOD_CTRL) != 0)
		out += "Ctrl+";
	if ((chord.mods & SDL_KMOD_SHIFT) != 0)
		out += "Shift+";
	if ((chord.mods & SDL_KMOD_ALT) != 0)
		out += "Alt+";
	const std::string_view name = ScancodeName(chord.key);
	if (!name.empty())
		out += name;
	else
		out += "Scan" + std::to_string(int(chord.key));
	return out;
}

KeyChord KeyChordFromString(std::string_view text) {
	KeyChord chord;
	// Accepte aussi les préfixes historiques Ctrl/Shift/Alt dans n'importe quel ordre.
	for (bool changed = true; changed;) {
		changed = false;
		if (text.starts_with("Ctrl+")) {
			chord.mods = SDL_Keymod(chord.mods | SDL_KMOD_CTRL);
			text.remove_prefix(5);
			changed = true;
		} else if (text.starts_with("Shift+")) {
			chord.mods = SDL_Keymod(chord.mods | SDL_KMOD_SHIFT);
			text.remove_prefix(6);
			changed = true;
		} else if (text.starts_with("Alt+")) {
			chord.mods = SDL_Keymod(chord.mods | SDL_KMOD_ALT);
			text.remove_prefix(4);
			changed = true;
		}
	}
	if (text.starts_with("Scan")) {
		char *end = nullptr;
		const long value = std::strtol(std::string(text.substr(4)).c_str(), &end, 10);
		if (value > 0 && value < SDL_SCANCODE_COUNT)
			chord.key = SDL_Scancode(value);
	} else if (!text.empty()) {
		chord.key = SDL_GetScancodeFromName(std::string(text).c_str());
	}
	if (chord.key == SDL_SCANCODE_UNKNOWN)
		chord.mods = SDL_KMOD_NONE;
	return chord;
}

std::string KeyChordLabel(const KeyChord &chord, KeyboardLayout layout) {
	if (chord.Empty())
		return {};
	std::string out;
	if ((chord.mods & SDL_KMOD_CTRL) != 0)
		out += "Ctrl+";
	if ((chord.mods & SDL_KMOD_SHIFT) != 0)
		out += "Shift+";
	if ((chord.mods & SDL_KMOD_ALT) != 0)
		out += "Alt+";
	const SDL_Scancode switchKey = [&]() -> SDL_Scancode {
		if (layout != KeyboardLayout::Azerty)
			return chord.key;
		switch (chord.key) {
		case SDL_SCANCODE_W: return SDL_SCANCODE_Z;
		case SDL_SCANCODE_Z: return SDL_SCANCODE_W;
		case SDL_SCANCODE_A: return SDL_SCANCODE_Q;
		case SDL_SCANCODE_Q: return SDL_SCANCODE_A;
		default: return chord.key;
		}
	}();
	switch (chord.key) {
	case SDL_SCANCODE_ESCAPE: out += "Esc"; break;
	case SDL_SCANCODE_SPACE: out += "Space"; break;
	case SDL_SCANCODE_BACKSPACE: out += "Bksp"; break;
	case SDL_SCANCODE_DELETE: out += "Del"; break;
	case SDL_SCANCODE_RETURN:
	case SDL_SCANCODE_KP_ENTER: out += "Enter"; break;
	case SDL_SCANCODE_LEFT: out += "←"; break;
	case SDL_SCANCODE_RIGHT: out += "→"; break;
	case SDL_SCANCODE_UP: out += "↑"; break;
	case SDL_SCANCODE_DOWN: out += "↓"; break;
	default: {
		const std::string_view name = ScancodeName(switchKey);
		if (!name.empty())
			out += name;
		else
			out += "Scan" + std::to_string(int(switchKey));
	} break;
	}
	return out;
}

std::string PadButtonLabel(sdl3::GamepadButton button) {
	switch (button) {
	case sdl3::GamepadButton::INVALID: return "—";
	case sdl3::GamepadButton::SOUTH: return "A/Sud";
	case sdl3::GamepadButton::EAST: return "B/Est";
	case sdl3::GamepadButton::WEST: return "X/Ouest";
	case sdl3::GamepadButton::NORTH: return "Y/Nord";
	case sdl3::GamepadButton::BACK: return "Retour";
	case sdl3::GamepadButton::GUIDE: return "Guide";
	case sdl3::GamepadButton::START: return "Menu";
	case sdl3::GamepadButton::LEFT_STICK: return "Stick gauche";
	case sdl3::GamepadButton::RIGHT_STICK: return "Stick droit";
	case sdl3::GamepadButton::LEFT_SHOULDER: return "LB";
	case sdl3::GamepadButton::RIGHT_SHOULDER: return "RB";
	case sdl3::GamepadButton::D_PAD_UP: return "Croix ↑";
	case sdl3::GamepadButton::D_PAD_DOWN: return "Croix ↓";
	case sdl3::GamepadButton::D_PAD_LEFT: return "Croix ←";
	case sdl3::GamepadButton::D_PAD_RIGHT: return "Croix →";
	default: {
		const char *name = sdl3::gamepad::ButtonName(button);
		return name && *name ? name : PadButtonId(button);
	}
	}
}

std::string PadElementLabel(PadElement element) {
	if (IsPadButton(element))
		return PadButtonLabel(PadButtonOf(element));
	switch (element) {
	case PadElement::AxisLeftXNegative: return "Stick gauche ←";
	case PadElement::AxisLeftXPositive: return "Stick gauche →";
	case PadElement::AxisLeftYNegative: return "Stick gauche ↑";
	case PadElement::AxisLeftYPositive: return "Stick gauche ↓";
	case PadElement::AxisRightXNegative: return "Stick droit ←";
	case PadElement::AxisRightXPositive: return "Stick droit →";
	case PadElement::AxisRightYNegative: return "Stick droit ↑";
	case PadElement::AxisRightYPositive: return "Stick droit ↓";
	case PadElement::AxisLeftTrigger: return "Gâchette gauche";
	case PadElement::AxisRightTrigger: return "Gâchette droite";
	default: return "—";
	}
}

std::string GamepadProfileToJson(const ControlsConfig &controls) {
	dataio::NodePtr root = dataio::Node::MakeObject(), bindings = dataio::Node::MakeObject();
	root->Set("gamepad_enabled", dataio::Node::MakeBool(controls.gamepadEnabled));
	root->Set("deadzone", dataio::Node::MakeFloat(controls.gamepadDeadzone));
	root->Set("look_speed", dataio::Node::MakeFloat(controls.gamepadLookSpeed));
	root->Set("invert_y", dataio::Node::MakeBool(controls.invertLookY));
	for (size_t a = 0; a < size_t(GameAction::Count); ++a) {
		dataio::NodePtr pads = dataio::Node::MakeArray();
		for (size_t g = 0; g < kControlGestureCount; ++g)
			pads->Push(dataio::Node::MakeInt(int(controls.actions[a].pad[g])));
		bindings->Set(ActionId(GameAction(a)), pads);
	}
	root->Set("bindings", bindings);
	return std::string(dataio::WriteJson(root, -1));
}

bool GamepadProfileFromJson(ControlsConfig &controls, std::string_view json) {
	auto parsed = dataio::ParseJson(StringView(json.data(), json.size()));
	if (parsed.IsError() || !parsed.Value() || !parsed.Value()->IsObject())
		return false;
	const dataio::NodePtr root = parsed.Value();
	if (const dataio::NodePtr v = root->Get("gamepad_enabled"); v && v->IsBool())
		controls.gamepadEnabled = v->AsBool(controls.gamepadEnabled);
	if (const dataio::NodePtr v = root->Get("deadzone"); v && v->IsNumber())
		controls.gamepadDeadzone = std::clamp(float(v->AsNumber(controls.gamepadDeadzone)), 0.f, 0.85f);
	if (const dataio::NodePtr v = root->Get("look_speed"); v && v->IsNumber())
		controls.gamepadLookSpeed = std::clamp(float(v->AsNumber(controls.gamepadLookSpeed)), 0.5f, 8.f);
	if (const dataio::NodePtr v = root->Get("invert_y"); v && v->IsBool())
		controls.invertLookY = v->AsBool(controls.invertLookY);
	if (const dataio::NodePtr bindings = root->Get("bindings"); bindings && bindings->IsObject()) {
		for (size_t a = 0; a < size_t(GameAction::Count); ++a) {
			const dataio::NodePtr pads = bindings->Get(ActionId(GameAction(a)));
			if (!pads || !pads->IsArray())
				continue;
			for (size_t g = 0; g < kControlGestureCount && g < pads->GetSize(); ++g)
				if (const dataio::NodePtr v = pads->At(g); v && v->IsNumber())
					controls.actions[a].pad[g] = ToPadElement(int(v->AsInt(-1)));
		}
	}
	return true;
}

namespace {

constexpr int kAxisMin = -32768;
constexpr int kAxisMax = 32767;
constexpr int kAxisJitter = kAxisMax / 80;

int StandardizeAxis(int value) noexcept {
	if (value > kAxisMax / 2)
		return kAxisMax;
	if (value < kAxisMin / 2)
		return kAxisMin;
	return 0;
}

struct MappingParts {
	std::string guid, name;
	std::vector<std::pair<std::string, std::string>> fields;
};

MappingParts SplitMapping(std::string_view text) {
	MappingParts parts;
	std::vector<std::string_view> chunks;
	size_t start = 0;
	while (start <= text.size()) {
		const size_t comma = text.find(',', start);
		const size_t end = comma == std::string_view::npos ? text.size() : comma;
		chunks.push_back(text.substr(start, end - start));
		if (comma == std::string_view::npos)
			break;
		start = comma + 1;
	}
	if (!chunks.empty())
		parts.guid = std::string(chunks[0]);
	if (chunks.size() > 1)
		parts.name = std::string(chunks[1]);
	for (size_t i = 2; i < chunks.size(); ++i) {
		const std::string_view chunk = chunks[i];
		if (chunk.empty())
			continue;
		const size_t colon = chunk.find(':');
		if (colon == std::string_view::npos)
			continue;
		parts.fields.emplace_back(std::string(chunk.substr(0, colon)), std::string(chunk.substr(colon + 1)));
	}
	return parts;
}

std::string JoinMapping(const MappingParts &parts) {
	std::string out = parts.guid + "," + parts.name;
	for (const auto &[key, value] : parts.fields)
		out += "," + key + ":" + value;
	return out;
}

std::string AxisNameOf(PadElement element) {
	static const char *const names[] = {"leftx", "lefty", "rightx", "righty", "lefttrigger", "righttrigger"};
	switch (PadElementAxis(element)) {
	case sdl3::GamepadAxis::LEFT_X: return names[0];
	case sdl3::GamepadAxis::LEFT_Y: return names[1];
	case sdl3::GamepadAxis::RIGHT_X: return names[2];
	case sdl3::GamepadAxis::RIGHT_Y: return names[3];
	case sdl3::GamepadAxis::LEFT_TRIGGER: return names[4];
	case sdl3::GamepadAxis::RIGHT_TRIGGER: return names[5];
	default: return {};
	}
}

std::string MappingKeyOf(PadElement element) {
	if (IsPadButton(element)) {
		const char *name = sdl3::gamepad::ButtonName(PadButtonOf(element));
		return name && *name ? name : std::string{};
	}
	return AxisNameOf(element);
}

bool IsTriggerElement(PadElement element) {
	return element == PadElement::AxisLeftTrigger || element == PadElement::AxisRightTrigger;
}

bool IsAxisDirection(PadElement element) {
	return IsPadAxisElement(element) && !IsTriggerElement(element);
}

} // namespace

std::string PadRawAxisBinding(int axis, int start, int farthest) {
	const int axisMin = StandardizeAxis(start);
	const int axisMax = StandardizeAxis(farthest);
	if (axisMin == 0 && axisMax == kAxisMin)
		return "-a" + std::to_string(axis);
	if (axisMin == 0 && axisMax == kAxisMax)
		return "+a" + std::to_string(axis);
	std::string out = "a" + std::to_string(axis);
	if (axisMin > axisMax)
		out += "~";
	return out;
}

std::string PadElementMappingKey(PadElement element) { return MappingKeyOf(element); }

std::string PadMappingBindingFor(std::string_view mapping, PadElement element) {
	const MappingParts parts = SplitMapping(mapping);
	const std::string key = MappingKeyOf(element);
	for (const auto &[fieldKey, value] : parts.fields)
		if (fieldKey == key)
			return value;
	if (IsAxisDirection(element)) {
		const std::string half = std::string(PadElementSign(element) < 0 ? "-" : "+") + key;
		for (const auto &[fieldKey, value] : parts.fields)
			if (fieldKey == half)
				return value;
	}
	return {};
}

std::string PadMappingBindRaw(std::string_view mapping, PadElement element, std::string_view rawBinding) {
	if (!IsPadElement(element) || rawBinding.empty())
		return std::string(mapping);
	MappingParts parts = SplitMapping(mapping);
	std::string key = MappingKeyOf(element);
	if (key.empty())
		return std::string(mapping);
	std::string value(rawBinding);
	if (IsAxisDirection(element)) {
		const int desired = PadElementSign(element); // -1 ou +1
		const bool axisInput = value.size() >= 2 && (value[0] == '+' || value[0] == '-') && value[1] == 'a';
		if (axisInput) {
			const int rawSign = value[0] == '+' ? 1 : -1;
			value.erase(0, 1); // clé d'axe entière : aN, avec ~ si le sens est inversé
			if (rawSign != desired && value.find('~') == std::string::npos)
				value += "~";
		} else if (value.size() >= 2 && value[0] == 'a' && std::isdigit(static_cast<unsigned char>(value[1]))) {
			// axe entier : conserver la valeur (et son éventuel ~)
		} else {
			// bouton ou chapeau affecté à une demi-direction : clé d'axe signée
			key = std::string(desired < 0 ? "-" : "+") + key;
		}
	}
	// Retire l'ancienne liaison de cet élément et celles qui utilisaient la même entrée brute.
	const std::string axisName = IsAxisDirection(element) ? AxisNameOf(element) : std::string{};
	std::vector<std::pair<std::string, std::string>> kept;
	kept.reserve(parts.fields.size() + 1);
	for (auto &[fieldKey, fieldValue] : parts.fields) {
		if (fieldKey == key)
			continue;
		if (!axisName.empty() && (fieldKey == axisName || fieldKey == "+" + axisName || fieldKey == "-" + axisName))
			continue;
		const bool sameRaw = fieldValue == rawBinding || fieldValue == value;
		const bool sameAxis = IsAxisDirection(element) && rawBinding.size() >= 2 && (rawBinding[0] == '+' || rawBinding[0] == '-') &&
							  fieldValue.size() >= 2 && (fieldValue[0] == '+' || fieldValue[0] == '-') && fieldValue.substr(1) == rawBinding.substr(1);
		if (sameRaw || sameAxis)
			continue;
		kept.emplace_back(std::move(fieldKey), std::move(fieldValue));
	}
	kept.emplace_back(key, value);
	parts.fields = std::move(kept);
	return JoinMapping(parts);
}

void PadBindingTracker::Reset(const PadRawState &raw) {
	m_prevButtons = raw.buttons;
	m_prevHats = raw.hats;
	m_axes.resize(raw.axes.size());
	for (size_t i = 0; i < raw.axes.size(); ++i)
		m_axes[i] = AxisState{raw.axes[i], raw.axes[i], raw.axes[i]};
}

std::optional<std::string> PadBindingTracker::Update(const PadRawState &raw) {
	if (m_prevButtons.size() != raw.buttons.size() || m_prevHats.size() != raw.hats.size() || m_axes.size() != raw.axes.size()) {
		Reset(raw);
		return std::nullopt;
	}
	std::optional<std::string> binding;
	// Boutons : front montant.
	for (size_t i = 0; i < raw.buttons.size() && !binding; ++i)
		if (raw.buttons[i] && !m_prevButtons[i])
			binding = "b" + std::to_string(i);
	// Chapeaux : passage à une direction non centrée.
	for (size_t i = 0; i < raw.hats.size() && !binding; ++i)
		if (raw.hats[i] != 0 && raw.hats[i] != m_prevHats[i])
			binding = "h" + std::to_string(i) + "." + std::to_string(int(raw.hats[i]));
	// Axes : sortie franche puis retour au repos (comme testcontroller.c).
	int bestAxis = -1;
	int bestDistance = 0;
	std::string axisBinding;
	for (size_t i = 0; i < raw.axes.size(); ++i) {
		AxisState &state = m_axes[i];
		const int value = raw.axes[i];
		if (std::abs(value - int(state.last)) > kAxisJitter)
			state.last = Sint16(value);
		const int currentDistance = std::abs(value - int(state.start));
		const int farthestDistance = std::abs(int(state.farthest) - int(state.start));
		if (currentDistance > farthestDistance)
			state.farthest = Sint16(value);
		const int farNow = std::abs(int(state.farthest) - int(state.start));
		if (farNow >= 16000 && currentDistance <= 10000 && farNow > bestDistance) {
			bestDistance = farNow;
			bestAxis = int(i);
			axisBinding = PadRawAxisBinding(int(i), int(state.start), int(state.farthest));
		}
	}
	if (!binding && bestAxis >= 0)
		binding = axisBinding;
	m_prevButtons = raw.buttons;
	m_prevHats = raw.hats;
	return binding;
}

} // namespace mute
