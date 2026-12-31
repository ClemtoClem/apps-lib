#pragma once
/**
 * @brief Configuration des commandes : clavier (AZERTY/QWERTY), gestes simples/doubles/longs
 *        et manette. Les touches, boutons, axes et gestes viennent directement de l'API d'entrée
 *        SDL (`sdl3/input/input.hpp`). Les éléments de manette reprennent le découpage de
 *        `SDL/test/gamepadutils.h` : boutons SDL puis directions d'axes et gâchettes, ce qui
 *        permet d'itérer sur chaque contrôle physique pour lui associer une action.
 */
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <sdl3/input/input.hpp>

namespace mute {

enum class KeyboardLayout : uint8_t { Azerty, Qwerty, Count };

/// Les trois gestes configurables sont les évènements SDL `Clic`, `DoubleClic` et `Hold`.
inline constexpr std::array<sdl3::ButtonEvent, 3> kControlGestures = {
	sdl3::ButtonEvent::Clic, sdl3::ButtonEvent::DoubleClic, sdl3::ButtonEvent::Hold,
};
inline constexpr size_t kControlGestureCount = kControlGestures.size();
[[nodiscard]] constexpr size_t GestureIndex(sdl3::ButtonEvent gesture) noexcept {
	if (gesture == sdl3::ButtonEvent::DoubleClic)
		return 1;
	if (gesture == sdl3::ButtonEvent::Hold)
		return 2;
	return 0;
}
[[nodiscard]] constexpr sdl3::ButtonEvent GestureAt(size_t index) noexcept {
	return kControlGestures[index < kControlGestures.size() ? index : 0];
}

enum class GameAction : uint8_t {
	Forward, Back, Left, Right,
	Sprint, CrouchHeld, CrouchToggle, Jump,
	Interact, Throw, Radio, Grab, LetGo, Lamp,
	RotateY, RotateX, RotateZ,
	Slot1, Slot2, Slot3, Slot4,
	Camera, Pause,
	Count,
};

/// Touche physique SDL + modificateurs SDL (`SDL_KMOD_*`).
struct KeyChord {
	SDL_Scancode key = SDL_SCANCODE_UNKNOWN;
	SDL_Keymod mods = SDL_KMOD_NONE;
	[[nodiscard]] bool Empty() const noexcept { return key == SDL_SCANCODE_UNKNOWN; }
	bool operator==(const KeyChord &) const = default;
};

/// Élément physique d'une manette, codé comme dans SDL gamepadutils :
/// - `0 .. SDL_GAMEPAD_BUTTON_COUNT - 1` : un `sdl3::GamepadButton` ;
/// - `SDL_GAMEPAD_BUTTON_COUNT .. Count - 1` : une direction d'axe ou une gâchette.
enum class PadElement : int16_t {
	Invalid = -1,
	AxisLeftXNegative = SDL_GAMEPAD_BUTTON_COUNT,
	AxisLeftXPositive,
	AxisLeftYNegative,
	AxisLeftYPositive,
	AxisRightXNegative,
	AxisRightXPositive,
	AxisRightYNegative,
	AxisRightYPositive,
	AxisLeftTrigger,
	AxisRightTrigger,
	Count,
};
inline constexpr size_t kPadElementCount = size_t(PadElement::Count);

/// Ordre d'itération des éléments (même logique que `s_arrBindingOrder` de SDL).
inline constexpr std::array<PadElement, 30> kPadElementOrder = {
	static_cast<PadElement>(SDL_GAMEPAD_BUTTON_SOUTH),
	static_cast<PadElement>(SDL_GAMEPAD_BUTTON_EAST),
	static_cast<PadElement>(SDL_GAMEPAD_BUTTON_WEST),
	static_cast<PadElement>(SDL_GAMEPAD_BUTTON_NORTH),
	static_cast<PadElement>(SDL_GAMEPAD_BUTTON_DPAD_LEFT),
	static_cast<PadElement>(SDL_GAMEPAD_BUTTON_DPAD_RIGHT),
	static_cast<PadElement>(SDL_GAMEPAD_BUTTON_DPAD_UP),
	static_cast<PadElement>(SDL_GAMEPAD_BUTTON_DPAD_DOWN),
	PadElement::AxisLeftXNegative,
	PadElement::AxisLeftXPositive,
	PadElement::AxisLeftYNegative,
	PadElement::AxisLeftYPositive,
	static_cast<PadElement>(SDL_GAMEPAD_BUTTON_LEFT_STICK),
	PadElement::AxisRightXNegative,
	PadElement::AxisRightXPositive,
	PadElement::AxisRightYNegative,
	PadElement::AxisRightYPositive,
	static_cast<PadElement>(SDL_GAMEPAD_BUTTON_RIGHT_STICK),
	static_cast<PadElement>(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER),
	PadElement::AxisLeftTrigger,
	static_cast<PadElement>(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER),
	PadElement::AxisRightTrigger,
	static_cast<PadElement>(SDL_GAMEPAD_BUTTON_BACK),
	static_cast<PadElement>(SDL_GAMEPAD_BUTTON_START),
	static_cast<PadElement>(SDL_GAMEPAD_BUTTON_GUIDE),
	static_cast<PadElement>(SDL_GAMEPAD_BUTTON_MISC1),
	static_cast<PadElement>(SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1),
	static_cast<PadElement>(SDL_GAMEPAD_BUTTON_LEFT_PADDLE1),
	static_cast<PadElement>(SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2),
	static_cast<PadElement>(SDL_GAMEPAD_BUTTON_LEFT_PADDLE2),
};
[[nodiscard]] constexpr std::span<const PadElement> PadElementOrder() noexcept { return kPadElementOrder; }

[[nodiscard]] constexpr bool IsPadButton(PadElement element) noexcept {
	return int(element) >= 0 && int(element) < SDL_GAMEPAD_BUTTON_COUNT;
}
[[nodiscard]] constexpr bool IsPadAxisElement(PadElement element) noexcept {
	return int(element) >= SDL_GAMEPAD_BUTTON_COUNT && int(element) < int(PadElement::Count);
}
[[nodiscard]] constexpr bool IsPadElement(PadElement element) noexcept {
	return IsPadButton(element) || IsPadAxisElement(element);
}
[[nodiscard]] constexpr sdl3::GamepadButton PadButtonOf(PadElement element) noexcept {
	return IsPadButton(element) ? static_cast<sdl3::GamepadButton>(int(element)) : sdl3::GamepadButton::INVALID;
}
[[nodiscard]] constexpr PadElement PadElementOf(sdl3::GamepadButton button) noexcept {
	return sdl3::IsGamepadButton(button) ? static_cast<PadElement>(int(button)) : PadElement::Invalid;
}
[[nodiscard]] constexpr PadElement ToPadElement(int code) noexcept {
	return code >= 0 && code < int(PadElement::Count) ? static_cast<PadElement>(code) : PadElement::Invalid;
}
/// Axe SDL porté par un élément d'axe, ou `INVALID` pour un bouton.
[[nodiscard]] constexpr sdl3::GamepadAxis PadElementAxis(PadElement element) noexcept {
	switch (element) {
	case PadElement::AxisLeftXNegative:
	case PadElement::AxisLeftXPositive: return sdl3::GamepadAxis::LEFT_X;
	case PadElement::AxisLeftYNegative:
	case PadElement::AxisLeftYPositive: return sdl3::GamepadAxis::LEFT_Y;
	case PadElement::AxisRightXNegative:
	case PadElement::AxisRightXPositive: return sdl3::GamepadAxis::RIGHT_X;
	case PadElement::AxisRightYNegative:
	case PadElement::AxisRightYPositive: return sdl3::GamepadAxis::RIGHT_Y;
	case PadElement::AxisLeftTrigger: return sdl3::GamepadAxis::LEFT_TRIGGER;
	case PadElement::AxisRightTrigger: return sdl3::GamepadAxis::RIGHT_TRIGGER;
	default: return sdl3::GamepadAxis::INVALID;
	}
}
/// Signe de l'axe pour une direction (`-1` négative, `+1` positive/gâchette, `0` bouton).
[[nodiscard]] constexpr int PadElementSign(PadElement element) noexcept {
	switch (element) {
	case PadElement::AxisLeftXNegative:
	case PadElement::AxisLeftYNegative:
	case PadElement::AxisRightXNegative:
	case PadElement::AxisRightYNegative: return -1;
	case PadElement::AxisLeftXPositive:
	case PadElement::AxisLeftYPositive:
	case PadElement::AxisRightXPositive:
	case PadElement::AxisRightYPositive:
	case PadElement::AxisLeftTrigger:
	case PadElement::AxisRightTrigger: return 1;
	default: return 0;
	}
}
/// Intensité normalisée d'un élément (0..1) d'après les états SDL.
[[nodiscard]] float PadElementValue(PadElement element, const std::array<bool, SDL_GAMEPAD_BUTTON_COUNT> &buttons,
									const std::array<float, SDL_GAMEPAD_AXIS_COUNT> &axes) noexcept;
/// Vrai si l'élément dépasse la zone morte (bouton enfoncé, axe déplacé, gâchette pressée).
[[nodiscard]] bool PadElementActive(PadElement element, const std::array<bool, SDL_GAMEPAD_BUTTON_COUNT> &buttons,
									const std::array<float, SDL_GAMEPAD_AXIS_COUNT> &axes, float deadzone = 0.5f) noexcept;
/// Passage à l'élément précédent/suivant dans `kPadElementOrder` (cyclique).
[[nodiscard]] PadElement StepPadElement(PadElement current, int delta) noexcept;
/// Index d'un élément dans `kPadElementOrder` (-1 s'il n'y figure pas).
[[nodiscard]] int PadElementOrderIndex(PadElement element) noexcept;

struct ActionBinding {
	std::array<KeyChord, kControlGestureCount> keys{};
	std::array<PadElement, kControlGestureCount> pad{PadElement::Invalid, PadElement::Invalid, PadElement::Invalid};
};

struct ControlsConfig {
	KeyboardLayout layout = KeyboardLayout::Azerty;
	bool gamepadEnabled = true;
	float gamepadDeadzone = 0.25f;
	float gamepadLookSpeed = 2.8f; ///< rad/s au stick droit
	bool invertLookY = false;
	std::array<ActionBinding, size_t(GameAction::Count)> actions{};

	ControlsConfig();
	/// Remet les touches par défaut selon la disposition (physique WASD/ZQSD).
	void ResetDefaults();
};

/// Référence d'une action et d'un geste de manette.
struct PadBindingRef {
	GameAction action = GameAction::Count;
	size_t gesture = 0;
	bool valid() const noexcept { return action != GameAction::Count; }
};
/// Assigne un élément à une action et un geste (retire le même élément des autres actions
/// pour ce geste ; les autres gestes de l'élément restent disponibles).
void BindPadElement(ControlsConfig &config, PadElement element, GameAction action, size_t gesture);
/// Détache un élément : pour un geste précis (`gesture < kControlGestureCount`) ou tous les gestes.
void ClearPadElement(ControlsConfig &config, PadElement element, size_t gesture = kControlGestureCount);
/// Première action/geste associée à un élément, ou `valid() == false`.
[[nodiscard]] std::optional<PadBindingRef> FindPadElement(const ControlsConfig &config, PadElement element, size_t gesture = kControlGestureCount) noexcept;

/// Point d'ancrage d'un élément sur l'image de manette (512×317, coordonnées SDL gamepadutils).
struct PadElementImageAnchor {
	float x = 0.f, y = 0.f, angle = 0.f;
	bool front = true;
};
[[nodiscard]] PadElementImageAnchor PadElementImage(PadElement element) noexcept;
/// Élément sous un point exprimé dans les coordonnées de l'image 512×317 (comme SDL gamepadutils).
[[nodiscard]] PadElement PadElementAtImagePoint(float x, float y, bool front) noexcept;

[[nodiscard]] const char *ActionId(GameAction action) noexcept;
[[nodiscard]] const char *GestureId(sdl3::ButtonEvent gesture) noexcept;
[[nodiscard]] const char *KeyboardLayoutId(KeyboardLayout layout) noexcept;
[[nodiscard]] KeyboardLayout KeyboardLayoutFromId(std::string_view id, KeyboardLayout fallback = KeyboardLayout::Azerty) noexcept;
[[nodiscard]] const char *PadButtonId(sdl3::GamepadButton button) noexcept;

[[nodiscard]] std::string KeyChordToString(const KeyChord &chord);
[[nodiscard]] KeyChord KeyChordFromString(std::string_view text);
/// Affichage court d'une touche ou d'un bouton pour l'interface.
[[nodiscard]] std::string KeyChordLabel(const KeyChord &chord, KeyboardLayout layout = KeyboardLayout::Azerty);
[[nodiscard]] std::string PadButtonLabel(sdl3::GamepadButton button);
/// Libellé d'un élément (bouton, direction de stick, gâchette).
[[nodiscard]] std::string PadElementLabel(PadElement element);

/// Profil de manette de MUTE (éléments assignés, zone morte, regard, inversion) en JSON,
/// destiné au registre partagé `sdl3::GamepadStore` (clé = GUID de la manette).
[[nodiscard]] std::string GamepadProfileToJson(const ControlsConfig &controls);
/// Applique un profil JSON aux seules commandes de manette (clavier conservé).
bool GamepadProfileFromJson(ControlsConfig &controls, std::string_view json);

/// Liaison brute SDL d'un axe (`-a0`, `+a0`, `a4`, `a4~`…) d'après son point de départ et
/// son point le plus éloigné (même normalisation que SDL gamepadutils).
[[nodiscard]] std::string PadRawAxisBinding(int axis, int start, int farthest);
/// Clé de champ SDL d'un élément logique (`a`, `b`, `leftx`, `dpup`, `lefttrigger`…).
[[nodiscard]] std::string PadElementMappingKey(PadElement element);
/// Valeur de liaison SDL d'un élément logique dans une chaîne de mapping (`a:b0,...`).
[[nodiscard]] std::string PadMappingBindingFor(std::string_view mapping, PadElement element);
/// Associe une entrée brute (`b0`, `h0.1`, `+a0`, `a4`…) à un élément logique dans une chaîne
/// de mapping SDL, en retirant les autres liaisons qui utilisaient la même entrée brute.
[[nodiscard]] std::string PadMappingBindRaw(std::string_view mapping, PadElement element, std::string_view rawBinding);

/// Photographie de l'état brut d'un joystick (pour l'assistant de mapping SDL).
struct PadRawState {
	std::vector<bool> buttons;
	std::vector<Sint16> axes;
	std::vector<uint8_t> hats;
};

/// Détecte les appuis/mouvements bruts d'un joystick : boutons (front montant), chapeaux et
/// axes (sortie puis retour au repos, avec seuil), comme dans testcontroller.c.
class PadBindingTracker {
public:
	void Reset(const PadRawState &raw);
	[[nodiscard]] std::optional<std::string> Update(const PadRawState &raw);

private:
	std::vector<bool> m_prevButtons;
	std::vector<uint8_t> m_prevHats;
	struct AxisState {
		Sint16 start = 0, last = 0, farthest = 0;
	};
	std::vector<AxisState> m_axes;
};

} // namespace mute
