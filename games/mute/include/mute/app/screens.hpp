#pragma once
/**
 * @file screens.hpp
 * @brief Écrans de MUTE hors du jeu : accueil, salon, connexion, serveur, réglages, crédits,
 *        modes de difficulté, trajet, pause et bilan.
 *
 * Les écrans décrivent `Shell` et n'agissent sur rien : un clic dépose une `Command`, que
 * l'application exécute entre deux images. Un écran se teste donc avec un `Shell` rempli à la main.
 */
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <net/lan.hpp>
#include <net/snapshot.hpp>
#include <ui/retained.hpp>

#include "mute/app/match.hpp"
#include "mute/app/mode_editor.hpp"
#include "mute/core/level.hpp"
#include "mute/core/types.hpp"

namespace mute {

struct PadImageCache;

enum class Page : uint8_t { Boot, Main, Join, Lobby, Server, Settings, Credits, Transit, Game, Pause, Report, Modes, Count };

struct Command {
	enum class Kind : uint8_t {
		Solo, Host, OpenJoin, OpenServer, OpenSettings, OpenCredits, Quit, Back,
		Connect,	  ///< `text` : adresse, `value` : port TCP
		SetMission,	  ///< `Shell::mission` a changé
		Launch, Arrive, ToggleReady,
		Chat,		  ///< `text`
		Kick,		  ///< `value` : joueur
		CopyAddress,
		Resume, Abandon, Leave,
		Replay,		  ///< `value` : 1 autre bâtiment, 0 le même
		StartServer, StopServer,
		Settings,	  ///< `Shell::settings` a changé
		Controls,	  ///< commandes ou disposition clavier modifiées
		GamepadRefresh, ///< relire les manettes et faire vibrer celle qui est détectée
		OpenMicrophone,
		Language,	  ///< `text` : code
		// Modes de difficulté (`Shell::modes`)
		OpenModes,
		PickMode,	  ///< `value` : numéro d'un mode
		NewMode, CopyMode, SaveMode, RevertMode, DeleteMode,
		PlayMode,	  ///< la mission du salon prend le mode affiché
		ChooseCustom, ///< salon : `value`, rang dans la bibliothèque ; -1 : le premier, ou un nouveau
		KeepChanges, DropChanges, Stay, ///< réponses à `Shell::asking`
		SaveGame, ResumeSave, ///< sauvegarde de la partie ou de la session, reprise d'une sauvegarde
	};
	Kind kind = Kind::Back;
	int value = 0;
	std::string text;
};

/// Pièce sur le plan d'évacuation du salon.
struct PlanRoom {
	math::FAABB box{};
	int storey = 0;
	bool open = false, exit = false;
};

/// Tout ce que montrent les écrans.
struct Shell {
	Page page = Page::Boot;
	Settings settings;
	int settingsTab = 0;
	int controlsTab = 0; ///< dans Réglages > Contrôles : 0 clavier, 1 manette
	int captureAction = -1; ///< rang de l'action dont on attend une touche/un bouton
	int captureGesture = 0; ///< index dans `kControlGestures` (`sdl3::ButtonEvent`)
	bool capturePad = false; ///< capture un bouton de manette plutôt qu'une touche
	int padSelected = -1;   ///< `PadElement` sélectionné dans l'écran manette
	int padMode = 0;        ///< manette : 0 test, 1 affectation
	int padView = 0;        ///< manette : 0 par élément (image + liste), 1 par action
	int padBindAction = int(GameAction::Interact); ///< action à affecter en mode affectation
	int padBindGesture = 0; ///< geste à affecter en mode affectation
	bool padBack = false;   ///< montre l'arrière de la manette (palettes)
	bool padListen = false; ///< attend un élément physique pour le sélectionner
	bool padRemap = false;  ///< assistant SDL : redéfinir tous les boutons de la manette
	int padRemapStep = 0;   ///< élément courant dans `kPadElementOrder`
	bool padRemapDone = false; ///< assistant terminé (conserve le nouveau mapping)
	std::string padRemapBinding; ///< liaison SDL actuelle de l'élément affiché
	bool gamepadConnected = false;
	std::string gamepadName;
	int gamepadType = 0;
	std::shared_ptr<PadImageCache> padImages; ///< textures du schéma de manette (chargées à la demande)
	float padImageX = 0.f, padImageY = 0.f, padImageW = 0.f, padImageH = 0.f; ///< dernière boîte peinte de l'image
	std::array<bool, size_t(sdl3::GamepadButton::COUNT)> padDown{};
	std::array<float, size_t(sdl3::GamepadAxis::COUNT)> padAxes{}; ///< G x/y, D x/y, gâchette G/D
	std::string notice; ///< message d'erreur ou d'information, déjà traduit
	bool noticeBad = false;

	// Salon
	GameMode mode = GameMode::Solo;
	MissionSetup mission;
	std::vector<PlanRoom> plan;
	int storeys = 1;
	float planLift = 20.f; ///< écart entre deux étages sur le plan
	uint32_t planVersion = 0;
	std::vector<Member> members;
	std::vector<std::string> chat;
	std::string draft;
	std::string address; ///< à communiquer aux invités
	int maxPlayers = 4;

	// Modes de difficulté
	ModeEditor modes;
	Page modesFrom = Page::Main;
	std::optional<Command> asking; ///< action en attente d'une confirmation

	// Connexion
	std::vector<net::lan::Found> games;
	std::string joinAddress, joinPort;
	bool joining = false;

	// Serveur dédié
	bool serverRunning = false;
	std::vector<std::string> serverLog;
	int serverPlayers = 0;

	// Micro
	std::vector<std::string> microphones;
	std::string micError;
	bool micOpen = false, micGate = false;
	float micDb = -120.f, micPeakDb = -120.f;

	// Trajet, bilan
	net::MissionState missionState;
	net::MissionResult result;
	uint16_t self = 0;

	float time = 0.f;	///< horloge des animations (s)
	float level = 0.f;	///< crête de la sortie audio, 0..1

	std::vector<Command> commands;
	void Do(Command::Kind kind, int value = 0, std::string text = {}) { commands.push_back({kind, value, std::move(text)}); }

	[[nodiscard]] bool Leads() const noexcept { return mode != GameMode::Client; }
	[[nodiscard]] bool Online() const noexcept { return mode != GameMode::Solo; }
	void SetPlan(const LevelData &level);
};

/// Change quand l'écran doit être remonté ; les valeurs vivantes sont liées.
[[nodiscard]] uint64_t ScreenKey(const Shell &shell);
/// Écran de `shell.page` (vide en jeu).
[[nodiscard]] ui::WidgetBuilder BuildScreen(Shell &shell);
/// Nom d'une difficulté : celui du joueur pour un mode personnalisé, sinon une clé i18n.
[[nodiscard]] std::string DifficultyLabel(const MissionSetup &mission);

} // namespace mute
