#pragma once
/**
 * @brief Traduction des entrées clavier/manette en actions configurables, avec les gestes
 *        SDL `Clic`, `DoubleClic` et `Hold`. Les codes de touches/boutons manipulent directement
 *        `SDL_Scancode` et `sdl3::GamepadButton` (voir `sdl3/input/input.hpp`).
 */
#include <array>
#include <cstdint>

#include <sdl3/core/events_manager.hpp>
#include <sdl3/input/input.hpp>

#include "mute/core/controls.hpp"

namespace mute {

struct PadSnapshot {
	std::array<bool, SDL_GAMEPAD_BUTTON_COUNT> buttons{};
	std::array<float, SDL_GAMEPAD_AXIS_COUNT> axes{};
};

[[nodiscard]] KeyChord CaptureKeyChord(const sdl3::EventsManager &events, SDL_Keycode keycode) noexcept;

class InputMapper {
public:
	void Reset() noexcept;
	/// Lit clavier + manette et met à jour les états par action. `dt` en secondes.
	void Update(const ControlsConfig &config, const sdl3::EventsManager &events, const sdl3::Gamepad *pad, float dt);

	[[nodiscard]] bool Down(GameAction action) const noexcept { return m_down[size_t(action)]; }
	[[nodiscard]] bool Pressed(GameAction action) const noexcept { return m_pressed[size_t(action)]; }
	[[nodiscard]] bool Released(GameAction action) const noexcept { return m_released[size_t(action)]; }
	/// Pour savoir si un élément de manette est actif (test visuel, capture).
	[[nodiscard]] bool PadHeld(const sdl3::Gamepad *pad, PadElement element) const noexcept;

private:
	sdl3::ButtonGestureTracker m_tracker;
	uint64_t m_nowMs = 0;
	std::array<bool, SDL_SCANCODE_COUNT> m_keyPrev{}, m_keyDown{}, m_keyDouble{}, m_keyLong{}, m_keyProcessed{};
	std::array<bool, kPadElementCount> m_padPrev{}, m_padDown{}, m_padDouble{}, m_padLong{}, m_padProcessed{};
	PadSnapshot m_snapshot{};
	std::array<bool, size_t(GameAction::Count)> m_down{}, m_pressed{}, m_released{}, m_prev{};
};

} // namespace mute
