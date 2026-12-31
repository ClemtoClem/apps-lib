// Commandes configurables : dispositions clavier, gestes simple/double/long, manette et écran.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include <i18n/i18n.hpp>
#include <sdl3/core/events_manager.hpp>
#include <sdl3/input/gamepad_store.hpp>
#include <sdl3/input/input.hpp>

#include "../../../libs/graphics/ui/tests/ui_fixture.hpp"
#include "mute/app/input.hpp"
#include "mute/app/screens.hpp"
#include "mute/app/style.hpp"
#include "support.hpp"

using namespace mute;

namespace {

int UiFaults(uitest::Fixture &f, const ui::Node &node, const sdl3::FRect &view, bool scrolled, const std::string &where) {
	if (!node.IsVisible())
		return 0;
	int faults = 0;
	const auto complain = [&](const char *what) {
		std::printf("  %s : %s « %s »\n", where.c_str(), what, node.text.c_str());
		++faults;
	};
	if (node.text.starts_with("mute.") || (node.tooltip && node.tooltip->text.starts_with("mute.")))
		complain("clé non traduite");
	if (node.type == ui::wt::text && !node.text.empty() && !node.wordWrap && !node.ellipsis) {
		const auto font = node.computed.fontFamily == ui::FontFamily::Mono ? sdl3::CanvasFont::Mono : sdl3::CanvasFont::Regular;
		if (f.canvas.MeasureText(node.text, node.computed.fontSize, font) > node.content.w + 1.5f)
			complain("texte coupé");
		if (!scrolled && (node.bounds.x < -0.5f || node.bounds.Right() > view.w + 0.5f || node.bounds.y < -0.5f || node.bounds.Bottom() > view.h + 0.5f))
			complain("hors de l'écran");
	}
	scrolled = scrolled || node.type == ui::wt::scroll;
	for (const ui::NodePtr &child : node.children)
		faults += UiFaults(f, *child, view, scrolled, where);
	return faults;
}

} // namespace

TEST(Controls, DefaultsFollowLayoutAndGesturesAndPersist) {
	ControlsConfig cfg;
	CHECK(cfg.layout == KeyboardLayout::Azerty);
	CHECK(cfg.actions[size_t(GameAction::Forward)].keys[0].key == SDL_SCANCODE_W);
	CHECK(cfg.actions[size_t(GameAction::Left)].keys[0].key == SDL_SCANCODE_A);
	CHECK(KeyChordLabel(cfg.actions[size_t(GameAction::Forward)].keys[0], KeyboardLayout::Azerty) == "Z");
	CHECK(KeyChordLabel(cfg.actions[size_t(GameAction::Forward)].keys[0], KeyboardLayout::Qwerty) == "W");
	CHECK(KeyChordLabel(cfg.actions[size_t(GameAction::Left)].keys[0], KeyboardLayout::Azerty) == "Q");
	CHECK(cfg.actions[size_t(GameAction::Interact)].keys[0].key == SDL_SCANCODE_E);
	CHECK(cfg.actions[size_t(GameAction::RotateY)].keys[0] == (KeyChord{SDL_SCANCODE_T, SDL_KMOD_NONE}));
	CHECK(cfg.actions[size_t(GameAction::RotateX)].keys[0] == (KeyChord{SDL_SCANCODE_T, SDL_KMOD_SHIFT}));
	CHECK(cfg.actions[size_t(GameAction::RotateZ)].keys[0] == (KeyChord{SDL_SCANCODE_T, SDL_KMOD_CTRL}));
	CHECK(cfg.actions[size_t(GameAction::Interact)].pad[0] == PadElementOf(sdl3::GamepadButton::SOUTH));
	cfg.layout = KeyboardLayout::Qwerty;
	cfg.ResetDefaults();
	CHECK(cfg.actions[size_t(GameAction::Forward)].keys[0].key == SDL_SCANCODE_W);
	CHECK(cfg.actions[size_t(GameAction::Left)].keys[0].key == SDL_SCANCODE_A);
	CHECK(KeyChordLabel(cfg.actions[size_t(GameAction::Forward)].keys[0], cfg.layout) == "W");
	// Les gestes SDL sont distincts et sérialisables.
	cfg.actions[size_t(GameAction::Interact)].keys[1] = {SDL_SCANCODE_E, SDL_KMOD_SHIFT};
	cfg.actions[size_t(GameAction::Interact)].keys[2] = {SDL_SCANCODE_F, SDL_KMOD_NONE};
	const KeyChord shifted{SDL_SCANCODE_E, SDL_KMOD_SHIFT};
	CHECK(KeyChordFromString(KeyChordToString(shifted)) == shifted);
	CHECK(KeyChordToString(shifted).find("Shift+") == 0);
	CHECK(KeyChordLabel(KeyChord{SDL_SCANCODE_ESCAPE, SDL_KMOD_NONE}) == "Esc");
	CHECK(GestureAt(0) == sdl3::ButtonEvent::Clic);
	CHECK(GestureAt(1) == sdl3::ButtonEvent::DoubleClic);
	CHECK(GestureAt(2) == sdl3::ButtonEvent::Hold);
	CHECK(GestureIndex(sdl3::ButtonEvent::Hold) == 2);
	CHECK(sdl3::IsGamepadButton(sdl3::GamepadButton::SOUTH));
	CHECK(!sdl3::IsGamepadButton(sdl3::GamepadButton::INVALID));
	CHECK(sdl3::Deadzone(0.1f, 0.25f) == 0.f);
	CHECK_NEAR(sdl3::Deadzone(0.625f, 0.25f), 0.5f, 0.001f);

	// Sauvegarde et relecture des réglages (dans un dossier temporaire isolé).
	const char *oldXdg = std::getenv("XDG_DATA_HOME");
	const std::string old = oldXdg ? oldXdg : "";
	const std::filesystem::path home = "/tmp/opencode/mute-controls-test";
	std::error_code ec;
	std::filesystem::remove_all(home, ec);
	::setenv("XDG_DATA_HOME", home.c_str(), 1);
	Settings save;
	save.controls = cfg;
	CHECK(save.Save());
	const Settings loaded = Settings::Load();
	CHECK(loaded.controls.layout == KeyboardLayout::Qwerty);
	CHECK(loaded.controls.actions[size_t(GameAction::Forward)].keys[0].key == SDL_SCANCODE_W);
	CHECK(loaded.controls.actions[size_t(GameAction::Interact)].keys[1] == shifted);
	CHECK(loaded.controls.actions[size_t(GameAction::Interact)].keys[2] == (KeyChord{SDL_SCANCODE_F, SDL_KMOD_NONE}));
	CHECK(loaded.controls.actions[size_t(GameAction::Interact)].pad[0] == PadElementOf(sdl3::GamepadButton::SOUTH));
	if (oldXdg)
		::setenv("XDG_DATA_HOME", old.c_str(), 1);
	else
		::unsetenv("XDG_DATA_HOME");
	std::filesystem::remove_all(home, ec);
}

TEST(Controls, LayoutLabelsAndScancodesFollowSdl) {
	CHECK(SDL_GetScancodeFromName("W") == SDL_SCANCODE_W);
	CHECK(KeyChordLabel({SDL_SCANCODE_W, SDL_KMOD_NONE}, KeyboardLayout::Azerty) == "Z");
	CHECK(KeyChordLabel({SDL_SCANCODE_W, SDL_KMOD_NONE}, KeyboardLayout::Qwerty) == "W");
	CHECK(KeyChordLabel({SDL_SCANCODE_A, SDL_KMOD_NONE}, KeyboardLayout::Azerty) == "Q");
	CHECK(KeyChordLabel({SDL_SCANCODE_Q, SDL_KMOD_NONE}, KeyboardLayout::Azerty) == "A");
	CHECK(KeyChordLabel({SDL_SCANCODE_SPACE, SDL_KMOD_NONE}, KeyboardLayout::Qwerty) == "Space");
	CHECK(KeyChordLabel({SDL_SCANCODE_E, SDL_KMOD_SHIFT}, KeyboardLayout::Qwerty) == "Shift+E");
	CHECK(KeyChordFromString("Ctrl+Shift+T") == (KeyChord{SDL_SCANCODE_T, SDL_Keymod(SDL_KMOD_CTRL | SDL_KMOD_SHIFT)}));
}

TEST(Controls, SettingsControlsScreensFitInBothLanguages) {
	uitest::Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	const auto setup = i18n::Setup({.appName = "mute", .source = "fr", .fallback = "en", .language = "fr"});
	REQUIRE(setup.ok);
	ui::Context immediate(f.canvas, f.events);
	for (const char *language : {"fr", "en"}) {
		REQUIRE(i18n::LoadLanguage(language, setup.directory, "fr"));
		for (const sdl3::FRect view : {sdl3::FRect{0, 0, 1280, 720}, sdl3::FRect{0, 0, 960, 600}})
			for (int controlsTab = 0; controlsTab < 2; ++controlsTab)
				for (int demo = 0; demo < 4; ++demo) {
					Shell s;
					s.page = Page::Settings;
					s.settingsTab = 3;
					s.controlsTab = controlsTab;
					s.gamepadConnected = demo > 0;
					s.gamepadName = "Manette sans fil tres longue avec un nom interminable";
					s.padDown[0] = true;
					s.padDown[11] = true;
					s.padAxes = {0.4f, -0.7f, -0.2f, 0.6f, 0.8f, 0.15f};
					s.padSelected = demo == 1 ? int(PadElement::AxisLeftYNegative) : -1;
					s.padMode = controlsTab == 1 && demo == 1 ? 1 : 0;
					s.padBack = controlsTab == 1 && demo == 1;
					s.padView = controlsTab == 1 && demo == 2 ? 1 : 0;
					s.padListen = controlsTab == 1 && demo == 1;
					s.padRemap = controlsTab == 1 && demo == 3;
					s.padRemapStep = demo == 3 ? 1 : 0;
					s.padRemapBinding = "b0";
					if (demo == 2) {
						s.captureAction = int(GameAction::Interact);
						s.captureGesture = int(GestureIndex(sdl3::ButtonEvent::Hold));
						s.capturePad = controlsTab == 1;
					}
					auto made = style::MakeUi(immediate, 0);
					made->Root(BuildScreen(s));
					for (int frame = 0; frame < 2; ++frame) {
						f.canvas.Begin();
						made->Present(0.016f, view);
						f.canvas.End();
					}
					REQUIRE(made->RootNode() != nullptr);
					CHECK_EQ(UiFaults(f, *made->RootNode(), view, false, std::string("controls ") + language), 0);
				}
	}
}

TEST(Controls, GamepadNavigatesAndActivatesFocusableUi) {
	uitest::Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	ui::Context immediate(f.canvas, f.events);
	auto made = style::MakeUi(immediate, 0);
	int hits = 0;
	made->Root(ui::Column().Gap(8.f).Children({
		ui::Row().Id("first").Class("entry").OnClick([&hits] { hits += 100; }).Child(ui::Text("Premier")),
		ui::Row().Id("second").Class("entry").OnClick([&hits] { hits += 1; }).Child(ui::Text("Second")),
	}));
	const sdl3::FRect view{0, 0, 960, 600};
	const auto frame = [&] {
		f.canvas.Begin();
		made->Present(0.016f, view);
		f.canvas.End();
	};
	const auto pushButton = [&](SDL_GamepadButton b, bool down) {
		SDL_Event ev{};
		ev.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
		ev.gbutton.button = uint8_t(b);
		ev.gbutton.down = down;
		SDL_PushEvent(&ev);
		f.events.Poll();
	};
	f.events.Poll();
	frame();
	frame();
	// La croix descend : premier focus, puis second.
	pushButton(SDL_GAMEPAD_BUTTON_DPAD_DOWN, true);
	frame();
	pushButton(SDL_GAMEPAD_BUTTON_DPAD_DOWN, false);
	// Une deuxième pression après le délai de répétition déplace le focus.
	frame();
	f.events.Poll();
	SDL_Event down{};
	down.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
	down.gbutton.button = SDL_GAMEPAD_BUTTON_DPAD_DOWN;
	down.gbutton.down = true;
	SDL_PushEvent(&down);
	f.events.Poll();
	frame();
	SDL_Event up{};
	up.type = SDL_EVENT_GAMEPAD_BUTTON_UP;
	up.gbutton.button = SDL_GAMEPAD_BUTTON_DPAD_DOWN;
	up.gbutton.down = false;
	SDL_PushEvent(&up);
	f.events.Poll();
	frame();
	// A valide le second élément.
	SDL_Event a{};
	a.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
	a.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
	a.gbutton.down = true;
	SDL_PushEvent(&a);
	f.events.Poll();
	frame();
	CHECK_EQ(hits, 1);
	// Relâchement.
	SDL_Event au{};
	au.type = SDL_EVENT_GAMEPAD_BUTTON_UP;
	au.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
	au.gbutton.down = false;
	SDL_PushEvent(&au);
	f.events.Poll();
	frame();
}

TEST(Controls, InputMapperDistinguishesSimpleDoubleLong) {
	uitest::Fixture f;
	if (!f.ok)
		SKIP("évènements SDL indisponibles");
	f.events.Poll();
	ControlsConfig cfg;
	for (ActionBinding &b : cfg.actions) {
		b.keys = {};
		b.pad.fill(PadElement::Invalid);
	}
	cfg.gamepadEnabled = false;
	cfg.actions[size_t(GameAction::Lamp)].keys[0] = {SDL_SCANCODE_E, SDL_KMOD_NONE};
	cfg.actions[size_t(GameAction::Radio)].keys[1] = {SDL_SCANCODE_R, SDL_KMOD_NONE};
	cfg.actions[size_t(GameAction::Interact)].keys[2] = {SDL_SCANCODE_C, SDL_KMOD_NONE};
	const auto key = [&](SDL_Scancode scan, SDL_Keycode code, bool down) {
		SDL_Event ev{};
		ev.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
		ev.key.scancode = scan;
		ev.key.key = code;
		ev.key.down = down;
		SDL_PushEvent(&ev);
		f.events.Poll();
	};
	InputMapper mapper;
	mapper.Update(cfg, f.events, nullptr, 0.016f);
	CHECK(!mapper.Down(GameAction::Lamp));
	key(SDL_SCANCODE_E, SDLK_E, true);
	mapper.Update(cfg, f.events, nullptr, 0.016f);
	CHECK(mapper.Down(GameAction::Lamp));
	key(SDL_SCANCODE_E, SDLK_E, false);
	mapper.Update(cfg, f.events, nullptr, 0.016f);
	CHECK(mapper.Released(GameAction::Lamp));
	// Double appui : rien au premier, déclenché au second.
	key(SDL_SCANCODE_R, SDLK_R, true);
	mapper.Update(cfg, f.events, nullptr, 0.02f);
	CHECK(!mapper.Pressed(GameAction::Radio));
	key(SDL_SCANCODE_R, SDLK_R, false);
	mapper.Update(cfg, f.events, nullptr, 0.08f);
	key(SDL_SCANCODE_R, SDLK_R, true);
	mapper.Update(cfg, f.events, nullptr, 0.02f);
	CHECK(mapper.Pressed(GameAction::Radio));
	key(SDL_SCANCODE_R, SDLK_R, false);
	mapper.Update(cfg, f.events, nullptr, 0.02f);
	// Appui long : rien avant le seuil, puis actif.
	key(SDL_SCANCODE_C, SDLK_C, true);
	mapper.Update(cfg, f.events, nullptr, 0.02f);
	CHECK(!mapper.Down(GameAction::Interact));
	mapper.Update(cfg, f.events, nullptr, 0.50f);
	CHECK(mapper.Down(GameAction::Interact));
	CHECK(mapper.Pressed(GameAction::Interact));
	key(SDL_SCANCODE_C, SDLK_C, false);
	mapper.Update(cfg, f.events, nullptr, 0.02f);
	CHECK(!mapper.Down(GameAction::Interact));
}

TEST(Controls, PadElementsMatchSdlAndImageHitTest) {
	CHECK(std::filesystem::exists(ResolveAsset("textures/gamepad/gamepad_front.png")));
	CHECK(std::filesystem::exists(ResolveAsset("textures/gamepad/gamepad_back.png")));
	CHECK(std::filesystem::exists(ResolveAsset("textures/gamepad/gamepad_face_abxy.png")));
	CHECK(std::filesystem::exists(ResolveAsset("textures/gamepad/gamepad_button.png")));
	CHECK(std::filesystem::exists(ResolveAsset("textures/gamepad/gamepad_axis.png")));
	CHECK(kPadElementOrder.size() >= 25);
	CHECK(kPadElementOrder.front() == PadElementOf(sdl3::GamepadButton::SOUTH));
	CHECK(PadElement::AxisLeftXNegative == static_cast<PadElement>(SDL_GAMEPAD_BUTTON_COUNT));
	CHECK(IsPadButton(PadElementOf(sdl3::GamepadButton::SOUTH)));
	CHECK(IsPadAxisElement(PadElement::AxisLeftTrigger));
	CHECK(!IsPadElement(PadElement::Invalid));
	CHECK(ToPadElement(9999) == PadElement::Invalid);
	CHECK(PadButtonOf(PadElement::AxisLeftTrigger) == sdl3::GamepadButton::INVALID);
	CHECK(PadButtonOf(PadElementOf(sdl3::GamepadButton::NORTH)) == sdl3::GamepadButton::NORTH);
	CHECK(PadElementAxis(PadElement::AxisRightYPositive) == sdl3::GamepadAxis::RIGHT_Y);
	CHECK(PadElementAxis(PadElementOf(sdl3::GamepadButton::SOUTH)) == sdl3::GamepadAxis::INVALID);
	CHECK(PadElementSign(PadElement::AxisLeftXNegative) == -1);
	CHECK(PadElementSign(PadElement::AxisLeftTrigger) == 1);

	std::array<bool, SDL_GAMEPAD_BUTTON_COUNT> buttons{};
	std::array<float, SDL_GAMEPAD_AXIS_COUNT> axes{};
	buttons[SDL_GAMEPAD_BUTTON_SOUTH] = true;
	axes[SDL_GAMEPAD_AXIS_LEFTX] = -0.8f;
	axes[SDL_GAMEPAD_AXIS_LEFT_TRIGGER] = 0.7f;
	CHECK(PadElementActive(PadElementOf(sdl3::GamepadButton::SOUTH), buttons, axes, 0.25f));
	CHECK_NEAR(PadElementValue(PadElement::AxisLeftXNegative, buttons, axes), 0.8f, 0.001f);
	CHECK(PadElementActive(PadElement::AxisLeftXNegative, buttons, axes, 0.25f));
	CHECK(!PadElementActive(PadElement::AxisLeftXPositive, buttons, axes, 0.25f));
	CHECK(PadElementActive(PadElement::AxisLeftTrigger, buttons, axes, 0.25f));
	CHECK(!PadElementActive(PadElement::AxisRightTrigger, buttons, axes, 0.25f));
	CHECK(PadElementLabel(PadElementOf(sdl3::GamepadButton::SOUTH)) == "A/Sud");
	CHECK(PadElementLabel(PadElement::Invalid) == "—");
	CHECK(PadElementLabel(PadElement::AxisLeftTrigger) == "Gâchette gauche");
	CHECK(StepPadElement(kPadElementOrder.front(), 1) == kPadElementOrder[1]);
	CHECK(StepPadElement(kPadElementOrder.front(), -1) == kPadElementOrder.back());
	CHECK(PadElementOrderIndex(PadElement::AxisLeftXNegative) == 8);

	// Mêmes zones que SDL gamepadutils : boutons, gâchettes, quadrants de sticks, palettes au dos.
	CHECK(PadElementAtImagePoint(413, 190, true) == PadElementOf(sdl3::GamepadButton::SOUTH));
	CHECK(PadElementAtImagePoint(456, 156, true) == PadElementOf(sdl3::GamepadButton::EAST));
	CHECK(PadElementAtImagePoint(116, 5, true) == PadElement::AxisLeftTrigger);
	CHECK(PadElementAtImagePoint(400, 5, true) == PadElement::AxisRightTrigger);
	CHECK(PadElementAtImagePoint(98 + 30, 177, true) == PadElement::AxisLeftXPositive);
	CHECK(PadElementAtImagePoint(98 - 30, 177, true) == PadElement::AxisLeftXNegative);
	CHECK(PadElementAtImagePoint(98, 177 - 30, true) == PadElement::AxisLeftYNegative);
	CHECK(PadElementAtImagePoint(98, 177 + 30, true) == PadElement::AxisLeftYPositive);
	CHECK(PadElementAtImagePoint(98, 177, true) == PadElementOf(sdl3::GamepadButton::LEFT_STICK));
	CHECK(PadElementAtImagePoint(331 + 30, 256, true) == PadElement::AxisRightXPositive);
	CHECK(PadElementAtImagePoint(331 - 30, 256, true) == PadElement::AxisRightXNegative);
	CHECK(PadElementAtImagePoint(331, 256 - 30, true) == PadElement::AxisRightYNegative);
	CHECK(PadElementAtImagePoint(331, 256 + 30, true) == PadElement::AxisRightYPositive);
	CHECK(PadElementAtImagePoint(331, 256, true) == PadElementOf(sdl3::GamepadButton::RIGHT_STICK));
	CHECK(PadElementAtImagePoint(157, 160, false) == PadElementOf(sdl3::GamepadButton::RIGHT_PADDLE1));
	CHECK(PadElementAtImagePoint(10, 10, true) == PadElement::Invalid);
	CHECK(PadElementLabel(PadElement::AxisRightXNegative) == "Stick droit ←");
	CHECK(PadElementLabel(PadElement::AxisRightXPositive) == "Stick droit →");
	CHECK(PadElementLabel(PadElement::AxisRightYNegative) == "Stick droit ↑");
	CHECK(PadElementLabel(PadElement::AxisRightYPositive) == "Stick droit ↓");
	const PadElementImageAnchor rightAnchor = PadElementImage(PadElement::AxisRightXNegative);
	CHECK_NEAR(rightAnchor.x, 331.f, 0.01f);
	CHECK_NEAR(rightAnchor.y, 256.f, 0.01f);
	CHECK_NEAR(rightAnchor.angle, 270.f, 0.01f);
	CHECK(PadElementImage(PadElement::AxisRightYPositive).x > 300.f);
	const PadElementImageAnchor anchor = PadElementImage(PadElement::AxisLeftTrigger);
	CHECK_NEAR(anchor.x, 116.f, 0.01f);
	CHECK_NEAR(anchor.y, 5.f, 0.01f);
	CHECK_NEAR(anchor.angle, 180.f, 0.01f);
	CHECK(anchor.front);
	CHECK(!PadElementImage(PadElementOf(sdl3::GamepadButton::RIGHT_PADDLE1)).front);
}

TEST(Controls, PadElementBindingFlowAndProfileRoundTrip) {
	ControlsConfig cfg;
	ClearPadElement(cfg, PadElementOf(sdl3::GamepadButton::SOUTH));
	CHECK(!FindPadElement(cfg, PadElementOf(sdl3::GamepadButton::SOUTH)).has_value());
	BindPadElement(cfg, PadElement::AxisLeftTrigger, GameAction::Lamp, 0);
	auto found = FindPadElement(cfg, PadElement::AxisLeftTrigger);
	REQUIRE(found.has_value());
	CHECK(found->action == GameAction::Lamp);
	CHECK(found->gesture == 0);
	// Réaffecter le même élément au même geste remplace l'ancienne action.
	BindPadElement(cfg, PadElement::AxisLeftTrigger, GameAction::Radio, 0);
	CHECK(FindPadElement(cfg, PadElement::AxisLeftTrigger)->action == GameAction::Radio);
	CHECK(cfg.actions[size_t(GameAction::Lamp)].pad[0] == PadElement::Invalid);
	CHECK(!FindPadElement(cfg, PadElement::AxisLeftTrigger, 1).has_value());
	// Un autre geste peut porter le même élément.
	BindPadElement(cfg, PadElement::AxisLeftTrigger, GameAction::Radio, 2);
	CHECK(FindPadElement(cfg, PadElement::AxisLeftTrigger, 2)->action == GameAction::Radio);
	ClearPadElement(cfg, PadElement::AxisLeftTrigger, 2);
	CHECK(!FindPadElement(cfg, PadElement::AxisLeftTrigger, 2).has_value());
	CHECK(FindPadElement(cfg, PadElement::AxisLeftTrigger, 0).has_value());
	ClearPadElement(cfg, PadElement::AxisLeftTrigger);
	CHECK(!FindPadElement(cfg, PadElement::AxisLeftTrigger).has_value());
	BindPadElement(cfg, PadElement::Invalid, GameAction::Lamp, 0);
	CHECK(!FindPadElement(cfg, PadElement::Invalid).has_value());
	BindPadElement(cfg, PadElement::AxisLeftTrigger, GameAction::Lamp, 7);
	CHECK(!FindPadElement(cfg, PadElement::AxisLeftTrigger).has_value());

	// Profil JSON de manette : éléments d'axes compris, clavier intact.
	const ControlsConfig before = cfg;
	cfg.gamepadDeadzone = 0.4f;
	cfg.gamepadLookSpeed = 4.2f;
	cfg.invertLookY = true;
	cfg.gamepadEnabled = false;
	BindPadElement(cfg, PadElement::AxisRightYPositive, GameAction::Camera, 1);
	cfg.actions[size_t(GameAction::Forward)].keys[0] = {SDL_SCANCODE_Z, SDL_KMOD_NONE};
	const std::string json = GamepadProfileToJson(cfg);
	ControlsConfig target = before;
	REQUIRE(GamepadProfileFromJson(target, json));
	CHECK_NEAR(target.gamepadDeadzone, 0.4f, 0.001f);
	CHECK_NEAR(target.gamepadLookSpeed, 4.2f, 0.001f);
	CHECK(target.invertLookY);
	CHECK(!target.gamepadEnabled);
	CHECK(target.actions[size_t(GameAction::Camera)].pad[1] == PadElement::AxisRightYPositive);
	CHECK(target.actions[size_t(GameAction::Forward)].keys[0] == before.actions[size_t(GameAction::Forward)].keys[0]);
	CHECK(!GamepadProfileFromJson(target, "{oops"));

	// Le profil MUTE se range dans le registre partagé sdl3 par référence de manette.
	const std::filesystem::path storePath = "/tmp/opencode/mute-gamepad-store-test.json";
	std::error_code ec;
	std::filesystem::remove(storePath, ec);
	sdl3::GamepadStore store(storePath);
	sdl3::Guid guid;
	guid.data[0] = 0x42;
	guid.data[15] = 0x99;
	CHECK(store.Remember(guid, "Manette de test", int(sdl3::GamepadType::STANDARD), "03000000-test"));
	CHECK(store.SetProfile(guid, "mute", json));
	ControlsConfig fromStore;
	REQUIRE(GamepadProfileFromJson(fromStore, store.Profile(guid, "mute")));
	CHECK(fromStore.actions[size_t(GameAction::Camera)].pad[1] == PadElement::AxisRightYPositive);
	CHECK(fromStore.actions[size_t(GameAction::Forward)].keys[0] == before.actions[size_t(GameAction::Forward)].keys[0]);
	std::filesystem::remove(storePath, ec);
}

TEST(Controls, InputMapperReadsAxisElements) {
	uitest::Fixture f;
	if (!f.ok)
		SKIP("évènements SDL indisponibles");
	f.events.Poll();
	ControlsConfig cfg;
	for (ActionBinding &b : cfg.actions) {
		b.keys = {};
		b.pad.fill(PadElement::Invalid);
	}
	cfg.gamepadEnabled = true;
	cfg.gamepadDeadzone = 0.25f;
	BindPadElement(cfg, PadElement::AxisLeftTrigger, GameAction::Lamp, 0);
	BindPadElement(cfg, PadElement::AxisLeftXPositive, GameAction::Radio, 0);
	InputMapper mapper;
	mapper.Update(cfg, f.events, nullptr, 0.016f);
	CHECK(!mapper.Down(GameAction::Lamp));
	const auto axis = [&](SDL_GamepadAxis a, Sint16 v) {
		SDL_Event ev{};
		ev.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
		ev.gaxis.axis = uint8_t(a);
		ev.gaxis.value = v;
		SDL_PushEvent(&ev);
		f.events.Poll();
	};
	axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 30000);
	mapper.Update(cfg, f.events, nullptr, 0.016f);
	CHECK(mapper.Down(GameAction::Lamp));
	CHECK(mapper.Pressed(GameAction::Lamp));
	axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 0);
	mapper.Update(cfg, f.events, nullptr, 0.016f);
	CHECK(mapper.Released(GameAction::Lamp));
	axis(SDL_GAMEPAD_AXIS_LEFTX, 30000);
	mapper.Update(cfg, f.events, nullptr, 0.016f);
	CHECK(mapper.Down(GameAction::Radio));
	axis(SDL_GAMEPAD_AXIS_LEFTX, -30000);
	mapper.Update(cfg, f.events, nullptr, 0.016f);
	CHECK(!mapper.Down(GameAction::Radio));
}


TEST(Controls, GamepadElementViewIteratesAndBinds) {
	uitest::Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	const auto setup = i18n::Setup({.appName = "mute", .source = "fr", .fallback = "en", .language = "fr"});
	REQUIRE(setup.ok);
	REQUIRE(i18n::LoadLanguage("fr", setup.directory, "fr"));
	ui::Context immediate(f.canvas, f.events);
	Shell s;
	s.page = Page::Settings;
	s.settingsTab = 3;
	s.controlsTab = 1;
	s.padView = 0;
	s.padMode = 1;
	s.padSelected = int(PadElement::AxisLeftTrigger);
	s.padBindAction = int(GameAction::Lamp);
	s.padBindGesture = 0;
	auto made = style::MakeUi(immediate, 0);
	made->Root(BuildScreen(s));
	const sdl3::FRect view{0, 0, 800, 2400};
	const auto frame = [&] {
		f.canvas.Begin();
		made->Present(0.016f, view);
		f.canvas.End();
	};
	const auto click = [&](std::string_view id) {
		frame();
		const sdl3::FRect b = made->Find(id).Bounds();
		const float cx = b.x + b.w * 0.5f, cy = b.y + b.h * 0.5f;
		uitest::Mouse(f, cx, cy, SDL_BUTTON_LEFT, true);
		frame();
		uitest::Mouse(f, cx, cy, SDL_BUTTON_LEFT, false);
		frame();
		// Comme l'application : la commande déposée déclenche la reconstruction de l'écran.
		s.commands.clear();
		made->Root(BuildScreen(s));
	};
	frame();
	REQUIRE(made->RootNode() != nullptr);
	// Affecte l'élément courant (gâchette gauche) à Lampe (simple), puis passe au suivant.
	click("pad.assign");
	CHECK(s.settings.controls.actions[size_t(GameAction::Lamp)].pad[0] == PadElement::AxisLeftTrigger);
	CHECK(s.padSelected == int(StepPadElement(PadElement::AxisLeftTrigger, 1)));
	// Un clic sur une case du schéma ou de la grille sélectionne l'élément.
	click("pad.el.1");
	CHECK(s.padSelected == int(PadElementOf(sdl3::GamepadButton::EAST)));
	click("pad.next");
	CHECK(s.padSelected == int(StepPadElement(PadElementOf(sdl3::GamepadButton::EAST), 1)));
	click("pad.el.1"); // revient sur B/Est pour le détacher
	click("pad.clear");
	CHECK(!FindPadElement(s.settings.controls, PadElementOf(sdl3::GamepadButton::EAST)).has_value());
}


TEST(Controls, GamepadRemapWizardIteratesAndCancels) {
	uitest::Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	const auto setup = i18n::Setup({.appName = "mute", .source = "fr", .fallback = "en", .language = "fr"});
	REQUIRE(setup.ok);
	REQUIRE(i18n::LoadLanguage("fr", setup.directory, "fr"));
	ui::Context immediate(f.canvas, f.events);
	Shell s;
	s.page = Page::Settings;
	s.settingsTab = 3;
	s.controlsTab = 1;
	s.gamepadConnected = true;
	s.gamepadName = "Manette test";
	auto made = style::MakeUi(immediate, 0);
	made->Root(BuildScreen(s));
	const sdl3::FRect view{0, 0, 800, 2400};
	const auto frame = [&] {
		f.canvas.Begin();
		made->Present(0.016f, view);
		f.canvas.End();
	};
	const auto click = [&](std::string_view id) {
		frame();
		const sdl3::FRect b = made->Find(id).Bounds();
		const float cx = b.x + b.w * 0.5f, cy = b.y + b.h * 0.5f;
		uitest::Mouse(f, cx, cy, SDL_BUTTON_LEFT, true);
		frame();
		uitest::Mouse(f, cx, cy, SDL_BUTTON_LEFT, false);
		frame();
		s.commands.clear();
		made->Root(BuildScreen(s));
	};
	frame();
	REQUIRE(made->RootNode() != nullptr);
	// Démarre l'assistant : il parcourt les 30 éléments SDL, en commençant par A/Sud.
	click("pad.remap");
	CHECK(s.padRemap);
	CHECK(s.padRemapStep == 0);
	CHECK(s.padSelected == int(PadElementOf(sdl3::GamepadButton::SOUTH)));
	CHECK(!s.padBack);
	frame();
	CHECK(made->Find("pad.remap.skip").Bounds().w > 0.f);
	CHECK(made->Find("pad.remap.cancel").Bounds().w > 0.f);
	// Passer avance d'une étape (et montre la face arrière pour les palettes), Précédent revient.
	click("pad.remap.skip");
	CHECK(s.padRemap);
	CHECK(s.padRemapStep == 1);
	CHECK(s.padSelected == int(PadElementOf(sdl3::GamepadButton::EAST)));
	click("pad.remap.prev");
	CHECK(s.padRemapStep == 0);
	// Le prompt du stick droit nomme explicitement le stick et la direction.
	const auto promptAt = [&](int step) {
		s.padRemapStep = step;
		made->Root(BuildScreen(s));
		frame();
		std::string all;
		std::function<void(const ui::Node &)> walk = [&](const ui::Node &n) {
			if (n.type == ui::wt::text)
				all += n.text + "\n";
			for (const ui::NodePtr &child : n.children)
				walk(*child);
		};
		if (made->RootNode())
			walk(*made->RootNode());
		return all;
	};
	const std::string rightLeft = promptAt(13);
	CHECK(rightLeft.find("Déplacez le stick droit vers la gauche puis relâchez") != std::string::npos);
	const std::string rightDown = promptAt(16);
	CHECK(rightDown.find("Déplacez le stick droit vers le bas puis relâchez") != std::string::npos);
	s.padRemapStep = 0;
	made->Root(BuildScreen(s));
	click("pad.remap.cancel");
	CHECK(!s.padRemap);
	CHECK(!s.padRemapDone);
}

TEST(Controls, PadRawMappingTrackerBindsLikeTestController) {
	// Normalisation des axes bruts (mêmes règles que SDL gamepadutils).
	CHECK(PadRawAxisBinding(0, 0, 25000) == "+a0");
	CHECK(PadRawAxisBinding(0, 0, -25000) == "-a0");
	CHECK(PadRawAxisBinding(4, -32768, 20000) == "a4");
	CHECK(PadRawAxisBinding(4, 32767, -20000) == "a4~");
	CHECK(PadRawAxisBinding(1, 0, 18000) == "+a1");

	// Édition d'une chaîne de mapping SDL : remplacement, conflits et demi-axes.
	const std::string base = "03000000deadbeef,Test Pad,a:b0,b:b1,x:b2,y:b3,back:b4,start:b6,leftx:a0,lefty:a1,lefttrigger:a4,righttrigger:a5,dpup:h0.1";
	const PadElement south = PadElementOf(sdl3::GamepadButton::SOUTH);
	const PadElement west = PadElementOf(sdl3::GamepadButton::WEST);
	CHECK(PadMappingBindingFor(base, south) == "b0");
	CHECK(PadMappingBindingFor(base, PadElement::AxisLeftXNegative) == "a0");
	const std::string swapped = PadMappingBindRaw(base, south, "b2");
	CHECK(PadMappingBindingFor(swapped, south) == "b2");
	CHECK(PadMappingBindingFor(swapped, west).empty()); // x:b2 retiré (même entrée brute)
	CHECK(swapped.starts_with("03000000deadbeef,Test Pad,"));

	const std::string dirNeg = PadMappingBindRaw(base, PadElement::AxisLeftXNegative, "+a3");
	CHECK(PadMappingBindingFor(dirNeg, PadElement::AxisLeftXNegative) == "a3~");
	const std::string dirPos = PadMappingBindRaw(base, PadElement::AxisLeftXPositive, "-a3");
	CHECK(PadMappingBindingFor(dirPos, PadElement::AxisLeftXPositive) == "a3~");
	const std::string half = PadMappingBindRaw(base, PadElement::AxisLeftXPositive, "b7");
	CHECK(PadMappingBindingFor(half, PadElement::AxisLeftXPositive) == "b7");
	CHECK(PadMappingBindingFor(half, PadElement::AxisLeftXNegative).empty());
	const std::string trig = PadMappingBindRaw(base, PadElement::AxisLeftTrigger, "a4");
	CHECK(PadMappingBindingFor(trig, PadElement::AxisLeftTrigger) == "a4");
	// Joystick droit : axes rightx/righty, sans toucher aux axes du stick gauche.
	std::string rightMap = PadMappingBindRaw(base, PadElement::AxisRightXNegative, "-a2");
	CHECK(PadMappingBindingFor(rightMap, PadElement::AxisRightXNegative) == "a2");
	CHECK(PadMappingBindingFor(rightMap, PadElement::AxisLeftXNegative) == "a0");
	rightMap = PadMappingBindRaw(rightMap, PadElement::AxisRightYPositive, "-a3");
	CHECK(PadMappingBindingFor(rightMap, PadElement::AxisRightYPositive) == "a3~");
	CHECK(PadMappingBindingFor(rightMap, PadElement::AxisLeftYNegative) == "a1");
	CHECK(rightMap.find("rightx:a2") != std::string::npos);
	CHECK(rightMap.find("righty:a3~") != std::string::npos);

	// Détecteur brut : boutons au front montant, chapeaux, axes sortie puis retour.
	PadBindingTracker tracker;
	PadRawState raw;
	raw.buttons = {false, false};
	raw.axes = {0, 0};
	raw.hats = {0};
	tracker.Reset(raw);
	raw.buttons[1] = true;
	auto got = tracker.Update(raw);
	REQUIRE(got.has_value());
	CHECK(*got == "b1");
	tracker.Reset(raw);
	raw.buttons[1] = false;
	CHECK(!tracker.Update(raw).has_value());
	raw.hats[0] = SDL_HAT_UP;
	got = tracker.Update(raw);
	REQUIRE(got.has_value());
	CHECK(*got == "h0.1");
	tracker.Reset(raw);
	raw.axes[0] = 25000;
	CHECK(!tracker.Update(raw).has_value());
	raw.axes[0] = 0; // retour au repos : liaison complète
	got = tracker.Update(raw);
	REQUIRE(got.has_value());
	CHECK(*got == "+a0");
	tracker.Reset(raw);
	raw.axes[1] = -32768;
	tracker.Reset(raw);
	raw.axes[1] = 20000;
	CHECK(!tracker.Update(raw).has_value());
	raw.axes[1] = -32000;
	got = tracker.Update(raw);
	REQUIRE(got.has_value());
	CHECK(*got == "a1");
}

TEST(Controls, GamepadBlockedWhileCapturingDoesNotNavigate) {
	uitest::Fixture f;
	if (!f.ok)
		SKIP("renderer logiciel ou polices indisponibles");
	ui::Context immediate(f.canvas, f.events);
	auto made = style::MakeUi(immediate, 0);
	int hits = 0;
	made->Root(ui::Column().Gap(8.f).Children({
		ui::Row().Id("first").Class("entry").OnClick([&hits] { hits += 100; }).Child(ui::Text("Premier")),
		ui::Row().Id("second").Class("entry").OnClick([&hits] { hits += 1; }).Child(ui::Text("Second")),
	}));
	const sdl3::FRect view{0, 0, 960, 600};
	const auto frame = [&] {
		f.canvas.Begin();
		made->Present(0.016f, view);
		f.canvas.End();
	};
	const auto pushButton = [&](SDL_GamepadButton b, bool down) {
		SDL_Event ev{};
		ev.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
		ev.gbutton.button = uint8_t(b);
		ev.gbutton.down = down;
		SDL_PushEvent(&ev);
		f.events.Poll();
	};
	f.events.Poll();
	frame();
	frame();
	// La croix descend une fois : le premier élément prend le focus.
	pushButton(SDL_GAMEPAD_BUTTON_DPAD_DOWN, true);
	frame();
	pushButton(SDL_GAMEPAD_BUTTON_DPAD_DOWN, false);
	frame();
	// Pendant une capture, ni A ni la croix ne doivent naviguer ou valider.
	made->SetGamepadBlocked(true);
	pushButton(SDL_GAMEPAD_BUTTON_SOUTH, true);
	frame();
	pushButton(SDL_GAMEPAD_BUTTON_SOUTH, false);
	frame();
	pushButton(SDL_GAMEPAD_BUTTON_DPAD_DOWN, true);
	frame();
	CHECK_EQ(hits, 0);
	// La croix est encore maintenue au moment où la capture se termine : elle ne doit pas
	// déplacer le focus tant qu'elle n'a pas été relâchée.
	made->SetGamepadBlocked(false);
	frame();
	pushButton(SDL_GAMEPAD_BUTTON_DPAD_DOWN, false);
	frame();
	frame();
	pushButton(SDL_GAMEPAD_BUTTON_SOUTH, true);
	frame();
	pushButton(SDL_GAMEPAD_BUTTON_SOUTH, false);
	frame();
	CHECK_EQ(hits, 100); // toujours le premier élément : la croix tenue a été ignorée
}
