// Définitions de mute/app/input.hpp
#include "mute/app/input.hpp"

#include <algorithm>
#include <cmath>

namespace mute {

namespace {

bool RawKeyDown(const sdl3::EventsManager &events, SDL_Scancode scan) noexcept {
	switch (scan) {
	case SDL_SCANCODE_LSHIFT: return events.KeyScan(SDL_SCANCODE_LSHIFT).IsPressed() || events.KeyScan(SDL_SCANCODE_RSHIFT).IsPressed();
	case SDL_SCANCODE_LCTRL: return events.KeyScan(SDL_SCANCODE_LCTRL).IsPressed() || events.KeyScan(SDL_SCANCODE_RCTRL).IsPressed();
	case SDL_SCANCODE_LALT: return events.KeyScan(SDL_SCANCODE_LALT).IsPressed() || events.KeyScan(SDL_SCANCODE_RALT).IsPressed();
	case SDL_SCANCODE_RETURN: return events.KeyScan(SDL_SCANCODE_RETURN).IsPressed() || events.KeyScan(SDL_SCANCODE_KP_ENTER).IsPressed();
	default: return events.KeyScan(scan).IsPressed();
	}
}

PadSnapshot SnapshotPad(const sdl3::EventsManager &events, const sdl3::Gamepad *pad) noexcept {
	PadSnapshot out;
	if (pad) {
		out.buttons = pad->Buttons();
		out.axes = pad->Axes();
		return out;
	}
	for (int i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; ++i)
		out.buttons[size_t(i)] = events.GamepadButton(static_cast<SDL_GamepadButton>(i)).IsPressed();
	for (int i = 0; i < SDL_GAMEPAD_AXIS_COUNT; ++i) {
		const float raw = float(events.GamepadAxis(static_cast<SDL_GamepadAxis>(i)));
		if (i == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || i == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)
			out.axes[size_t(i)] = std::clamp(raw / 32767.f, 0.f, 1.f);
		else
			out.axes[size_t(i)] = std::clamp(raw / 32767.f, -1.f, 1.f);
	}
	return out;
}

} // namespace

KeyChord CaptureKeyChord(const sdl3::EventsManager &events, SDL_Keycode keycode) noexcept {
	KeyChord chord;
	chord.key = SDL_GetScancodeFromKey(keycode, nullptr);
	if (chord.key == SDL_SCANCODE_UNKNOWN)
		return chord;
	SDL_Keymod mods = SDL_KMOD_NONE;
	const bool pureShift = chord.key == SDL_SCANCODE_LSHIFT || chord.key == SDL_SCANCODE_RSHIFT;
	const bool pureCtrl = chord.key == SDL_SCANCODE_LCTRL || chord.key == SDL_SCANCODE_RCTRL;
	const bool pureAlt = chord.key == SDL_SCANCODE_LALT || chord.key == SDL_SCANCODE_RALT;
	if (!pureShift && events.Shift())
		mods = SDL_Keymod(mods | SDL_KMOD_SHIFT);
	if (!pureCtrl && events.Ctrl())
		mods = SDL_Keymod(mods | SDL_KMOD_CTRL);
	if (!pureAlt && events.Alt())
		mods = SDL_Keymod(mods | SDL_KMOD_ALT);
	chord.mods = mods;
	return chord;
}

bool InputMapper::PadHeld(const sdl3::Gamepad *pad, PadElement element) const noexcept {
	if (!pad || !IsPadElement(element))
		return false;
	return PadElementActive(element, pad->Buttons(), pad->Axes());
}

void InputMapper::Reset() noexcept {
	m_tracker.Reset();
	m_nowMs = 0;
	m_keyPrev = m_keyDown = m_keyDouble = m_keyLong = m_keyProcessed = {};
	m_padPrev = m_padDown = m_padDouble = m_padLong = m_padProcessed = {};
	m_down = m_pressed = m_released = m_prev = {};
}

void InputMapper::Update(const ControlsConfig &config, const sdl3::EventsManager &events, const sdl3::Gamepad *pad, float dt) {
	m_nowMs += uint64_t(std::max(0.f, dt) * 1000.f);
	m_tracker.multiClickMs = 340;
	m_tracker.holdMs = 450;
	m_tracker.slop = 1e9f; // clavier et manette n'ont pas de pointeur à déplacer
	m_keyProcessed.fill(false);
	m_padProcessed.fill(false);

	// Alimente le détecteur de gestes SDL (`ButtonInput` / `ButtonGestureTracker`) pour chaque
	// touche ou élément réellement lié à une action.
	for (size_t a = 0; a < size_t(GameAction::Count); ++a) {
		for (size_t g = 0; g < kControlGestureCount; ++g) {
			const SDL_Scancode scan = config.actions[a].keys[g].key;
			if (scan != SDL_SCANCODE_UNKNOWN && !m_keyProcessed[size_t(scan)]) {
				m_keyProcessed[size_t(scan)] = true;
				const bool down = RawKeyDown(events, scan);
				m_keyDown[size_t(scan)] = down;
				if (down != m_keyPrev[size_t(scan)]) {
					sdl3::ButtonInput in;
					in.source = sdl3::ButtonSource::Key;
					in.code = int(scan);
					in.down = down;
					in.mods = uint16_t(events.Mods());
					in.timestampMs = m_nowMs;
					for (const sdl3::ButtonGesture &gesture : m_tracker.Feed(in)) {
						if (gesture.gesture == sdl3::ButtonEvent::Press && gesture.param >= 2)
							m_keyDouble[size_t(scan)] = true;
						else if (gesture.gesture == sdl3::ButtonEvent::Release) {
							m_keyDouble[size_t(scan)] = false;
							m_keyLong[size_t(scan)] = false;
						}
					}
					m_keyPrev[size_t(scan)] = down;
				}
			}
			const PadElement element = config.actions[a].pad[g];
			if (IsPadElement(element))
				m_padProcessed[size_t(element)] = true;
		}
	}

	// Photographie manette commune (fournie par l'application ou déduite des évènements).
	m_snapshot = SnapshotPad(events, pad);
	for (size_t e = 0; e < kPadElementCount; ++e) {
		if (!m_padProcessed[e])
			continue;
		const PadElement element = static_cast<PadElement>(e);
		const bool down = PadElementActive(element, m_snapshot.buttons, m_snapshot.axes, config.gamepadDeadzone);
		m_padDown[e] = down;
		if (down != m_padPrev[e]) {
			sdl3::ButtonInput in;
			in.source = sdl3::ButtonSource::Gamepad;
			in.code = int(element);
			in.down = down;
			in.timestampMs = m_nowMs;
			for (const sdl3::ButtonGesture &gesture : m_tracker.Feed(in)) {
				if (gesture.gesture == sdl3::ButtonEvent::Press && gesture.param >= 2)
					m_padDouble[e] = true;
				else if (gesture.gesture == sdl3::ButtonEvent::Release) {
					m_padDouble[e] = false;
					m_padLong[e] = false;
				}
			}
			m_padPrev[e] = down;
		}
	}
	// Appui long : le tracker SDL émet `Hold` une seule fois par appui après son seuil.
	for (const sdl3::ButtonGesture &gesture : m_tracker.UpdateGestures(m_nowMs)) {
		if (gesture.gesture != sdl3::ButtonEvent::Hold)
			continue;
		if (gesture.source == sdl3::ButtonSource::Key && gesture.code >= 0 && gesture.code < SDL_SCANCODE_COUNT)
			m_keyLong[size_t(gesture.code)] = true;
		else if (gesture.source == sdl3::ButtonSource::Gamepad && gesture.code >= 0 && gesture.code < int(kPadElementCount))
			m_padLong[size_t(gesture.code)] = true;
	}

	// Clavier : accord explicite prioritaire sur une liaison simple de la même touche.
	std::array<std::array<bool, kControlGestureCount>, size_t(GameAction::Count)> keyMatch{}, keyExplicit{};
	for (size_t a = 0; a < size_t(GameAction::Count); ++a)
		for (size_t g = 0; g < kControlGestureCount; ++g) {
			const KeyChord chord = config.actions[a].keys[g];
			if (chord.Empty())
				continue;
			const size_t scan = size_t(chord.key);
			const bool down = m_keyDown[scan];
			const bool active = g == 0 ? down : g == 1 ? m_keyDouble[scan] : m_keyLong[scan];
			if (!active)
				continue;
			SDL_Keymod held = SDL_KMOD_NONE;
			if (events.Shift())
				held = SDL_Keymod(held | SDL_KMOD_SHIFT);
			if (events.Ctrl())
				held = SDL_Keymod(held | SDL_KMOD_CTRL);
			if (events.Alt())
				held = SDL_Keymod(held | SDL_KMOD_ALT);
			if ((held & chord.mods) != chord.mods)
				continue;
			keyMatch[a][g] = true;
			if (chord.mods != SDL_KMOD_NONE)
				keyExplicit[a][g] = true;
		}
	for (size_t a = 0; a < size_t(GameAction::Count); ++a)
		for (size_t g = 0; g < kControlGestureCount; ++g)
			if (keyMatch[a][g] && !keyExplicit[a][g]) {
				const SDL_Scancode scan = config.actions[a].keys[g].key;
				bool shadowed = false;
				for (size_t oa = 0; oa < size_t(GameAction::Count) && !shadowed; ++oa)
					for (size_t og = 0; og < kControlGestureCount && !shadowed; ++og)
						if (keyExplicit[oa][og] && config.actions[oa].keys[og].key == scan)
							shadowed = true;
				if (shadowed)
					keyMatch[a][g] = false;
			}

	for (size_t a = 0; a < size_t(GameAction::Count); ++a) {
		bool any = keyMatch[a][0] || keyMatch[a][1] || keyMatch[a][2];
		for (size_t g = 0; g < kControlGestureCount && !any; ++g) {
			if (!config.gamepadEnabled)
				break;
			const PadElement element = config.actions[a].pad[g];
			if (!IsPadElement(element))
				continue;
			const size_t code = size_t(element);
			const bool active = g == 0 ? m_padDown[code] : g == 1 ? m_padDouble[code] : m_padLong[code];
			any = active;
		}
		m_prev[a] = m_down[a];
		m_down[a] = any;
		m_pressed[a] = any && !m_prev[a];
		m_released[a] = !any && m_prev[a];
	}
}

} // namespace mute
