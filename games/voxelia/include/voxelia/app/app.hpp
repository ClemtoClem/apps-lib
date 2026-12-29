#pragma once
// Voxelia — application : état partagé par la boucle, les menus, le jeu et le Studio.
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <app/application.hpp>
#include <sdl3/core/events_manager.hpp>
#include <ui/retained.hpp>
#include <ui/ui.hpp>

#include "voxelia/app/multiplayer.hpp"
#include "voxelia/app/terminal.hpp"
#include "voxelia/audio/audio.hpp"
#include "voxelia/avatar/studio.hpp"
#include "voxelia/common.hpp"
#include "voxelia/content/content.hpp"
#include "voxelia/core/worlds.hpp"
#include "voxelia/content/hotreload.hpp"
#include "voxelia/plugins/plugin_toolchain.hpp"
#include "voxelia/core/settings.hpp"
#include "voxelia/game/game.hpp"
#include "voxelia/net/client.hpp"

#include "voxelia/servers/window.hpp"
#include "voxelia/studio/studio.hpp"

namespace voxelia {

class InGameEditor;

/// Lance Voxelia (options de la ligne de commande) ; rend le code de sortie.
int Run(int argc, char **argv);

// ── Application : état partagé par la boucle, les menus et le Studio ──────
enum class Screen { Main, NewWorld, Worlds, WorldSettings, Plugins, PluginDetail, PluginSettings, Settings, Skins, Playing, Paused, Features, Multiplayer, Connecting };

struct Options {
	std::string language; // --lang=CODE : langue de cette session (sans modifier les réglages)
	std::string world;
	bool fresh = false;
	uint64_t seed = 0;
	bool seedSet = false;
	std::string generator; // --generator : générateur de plugin d'un monde neuf (« vanilla:islands »)
	fs::path plugins = "games/voxelia/plugins";
	fs::path data; // ~/.local/share/apps-lib/voxelia (posé par ParseArgs)
	int frames = -1;
	std::string screenshot;
	std::vector<std::string> exec;
	bool vsyncOverride = false, vsync = true;
	bool studio = false;
	bool servers = false; // --servers : ouvre la fenêtre de gestion des serveurs au démarrage
	bool studioEdit = false; // --studio-edit : ouvre le Studio en mode édition de blocs
	std::vector<fs::path> studioFiles; // --open : fichiers ouverts dans le Studio
	std::vector<std::string> studioTabs; // --studio-tab : onglets du dock activés (captures)
	std::vector<std::string> studioDrags; // --studio-drag x0,y0,x1,y1 (répétable) : gestes simulés (tests)
	std::vector<std::string> clicks;		  // --click x,y[,right][,shift] | --drag x0,y0,x1,y1 | --type texte | --key ctrl+shift+c : gestes simulés, dans l'ordre (tests)
	bool editor = false;				  // --editor : partie lancée en mode éditeur du monde
	std::string screen; // capture d'un écran de menu précis (tests)
	bool noInput = false; // --no-input : souris et clavier ignorés par le joueur (captures automatisées)
	std::string i18nDump; ///< `--i18n-dump F` : écrit les textes des plugins (clé → texte) puis quitte
	std::string testPlugins; ///< `--test-plugins a,b` : essaie ces plugins dans un monde jetable puis quitte
	bool check = false; ///< `--check` : liste les textures introuvables puis quitte
	fs::path server;	   // --server DOSSIER : lance un serveur, sans fenêtre
	uint16_t port = 0;	   // --port N
	std::string join, name; // --join ADRESSE[:PORT] --name PSEUDO
	std::string role;	   // --role visitor|survival|creative|developer|admin
	std::string hold; ///< `--hold` : actions maintenues (« primary,forward ») pour les essais automatiques
};

/// Souris simulée (tests) : `which` de ses évènements, seuls gardés avec --no-input.
inline constexpr uint32_t kSimulatedMouse = 0x5E1F;

class App : public app::Application {
public:
	Options opt;
	Settings settings, draft; // draft : copie éditée par la page Paramètres
	fs::path settingsFile, pluginSettingsFile;
	PluginSettingsStore pluginSettings, pluginDraft;
	jobs::ThreadPool &pool = jobs::ThreadPool::Global();
	std::unique_ptr<ui::Ui> interface; // interface retenue (factory builder), rendue par Begin/Render/End
	std::unique_ptr<ui::Ui> formsUi; // écran « Paramètres » retenu (factory builder + CSS statique + i18n)
	std::unique_ptr<voxel::Renderer> renderer;
	Content content;
	bool contentDirty = false;
	std::unique_ptr<Game> game;		  // partie en cours
	std::unique_ptr<Game> background; // monde animé derrière les menus
	std::unique_ptr<net::Client> client; // connexion à un serveur
	MultiplayerState multiplayer;		 // écran « Multijoueur » (serveurs connus, recherche LAN, formulaire)
	AudioSystem audio;
	HotReload hotReload; // rechargement à chaud du code, des définitions et des textures des plugins
	CommandRunner builder; // compilation des plugins et terminal du Studio
	bool builderCompiles = false;			// la commande en cours compile des plugins
	std::vector<fs::path> pendingBuilds;	// plugins à compiler dès que `builder` est libre
	std::vector<std::string> reloadLog; // derniers rechargements (affichés par le Studio)
	std::unique_ptr<Studio> studio;
	std::unique_ptr<ServersWindow> servers; // fenêtre « Serveurs » (gestion des serveurs locaux)
	Screen screen = Screen::Main;
	Screen settingsReturn = Screen::Main;
	PlayerInput player;
	bool hudHidden = false;				  // F1 : masque le HUD et les superpositions d'édition
	double lastWPress = -10.0;			  // double-tap W : course (comme Ctrl)
	double lastSpacePress = -10.0;		  // double-tap Espace : vol (comme F)
	bool sprintLatch = false;
	std::unique_ptr<InGameEditor> editor; // mode éditeur de la fenêtre du jeu (F4)
	float editorWheel = 0;
	int clickFrame = 0; // image du clic simulé en cours
	int holdFrame = 0;	// images depuis les commandes --exec (--hold attend un peu)
	size_t clickIndex = 0;
	void SimulateClicks();
	bool execDone = false; // commandes --exec appliquées une fois le monde chargé
	bool consoleOpen = false;
	bool modalShown = false; // dernière fenêtre modale du jeu vue (souris)
	Terminal terminal;
	bool mouseCaptured = false;
	float displayScale = 1.f;
	// État des menus
	WorldSettings newWorld;
	/// Réglages de départ d'un nouveau monde (nom, graine, terrain du jeu actif).
	void PrepareNewWorld();
	std::string newSeedText;
	std::string selectedWorld;
	WorldSettings editWorld;
	std::string editWorldFolder;
	// Écran « Mondes »
	std::vector<WorldEntry> worldList;
	WorldSort worldSort = WorldSort::LastPlayed;
	int worldMode = 0;		  // filtre : 0 tous, 1 survie, 2 créatif
	std::string worldQuery;
	std::string renameFolder, renameText; // renommage en cours (dossier, texte)
	std::string deleteFolder;			  // suppression à confirmer
	fs::path trashedWorld;				  // dernier monde mis à la corbeille (annulable)
	std::string trashedFolder;
	bool formsDirty = false; // reconstruire l'écran courant
	std::string selectedPlugin;
	Screen pluginReturn = Screen::Plugins;
	int settingsCategory = 0;
	Screen m_builtForm = Screen::Main; // dernier écran de formulaire construit (re-root au changement)
	std::string pluginFilter;
	int pluginCategory = 0;
	float tipTimer = 0;
	size_t tipIndex = 0;
	// Menu principal retenu : liste des mondes relue à l'entrée dans le menu puis toutes les 3 s.
	std::vector<std::pair<std::string, WorldSettings>> menuWorlds;
	uint64_t menuWorldsAt = 0;
	Screen menuWorldsScreen = Screen::Playing; // écran à la dernière mise à jour (entrée dans le menu)
	// Sélecteur de skin
	Screen skinReturn = Screen::Main; // écran de retour
	/// Orientation de l'aperçu 3D du skin (glisser pour tourner, inertie, rotation au repos).
	struct SkinView {
		float yaw = 0.45f, pitch = 0.08f;
		float velocity = 0.f;
		float idle = 0.f;
		float lastX = 0.f, lastY = 0.f;
		bool dragging = false;
	} skinView;
	std::map<std::string, sdl3::Texture> skinTextures; // aperçus mis en cache
	// Apparence complète du joueur (Studio d'avatar) et brouillon de l'écran de personnalisation.
	std::shared_ptr<avatar::Appearance> playerAppearance;
	std::unique_ptr<avatar::AvatarStudio> avatarStudio;

	[[nodiscard]] fs::path WorldsDir() const { return opt.data / "worlds"; }
	[[nodiscard]] std::vector<std::pair<std::string, WorldSettings>> ListWorlds() const;
	/// Vignette du monde (image actuelle du jeu), affichée dans la liste des mondes.
	void SaveThumbnail();
	void CaptureMouse(bool on);
	/// Ouvre l'écran du personnage ; « Valider » et Échap reviennent à `from`.
	void OpenAvatarStudio(Screen from);
	bool StartGame(const std::string &folder, const std::optional<WorldSettings> &fresh);
	void LeaveGame();
	/// Se connecte à un serveur (écran « Connexion »).
	void Join(net::JoinRequest request);
	void UpdateClient(double now);
	[[nodiscard]] fs::path ServerListFile() const { return opt.data / "multiplayer.json"; }
	/// Détruit la partie (sauvegarde) après avoir libéré les lectures du Studio.
	void ResetGame();
	void EnsureBackground();
	void ApplySettings();
	/// Charge la langue de l'interface (--lang, réglage, sinon langue du système).
	void ApplyLanguage();
	void OpenStudio();
	/// Ouvre la fenêtre « Serveurs » (gestion des serveurs locaux), ou la met au premier plan.
	void OpenServers();
	/// Active ou désactive un plugin (réglage persistant, appliqué au monde suivant).
	void TogglePlugin(const std::string &id, bool enabled);
	[[nodiscard]] voxel::PluginSelection PluginChoice() const;
	/// Plugins installés avec l'état qu'ils auront au prochain chargement du contenu.
	[[nodiscard]] std::vector<voxel::PluginInfo> PluginPlan() const;
	/// Ouvre le Studio, ou bascule le focus entre la fenêtre du jeu et celle du Studio (F10).
	void ToggleStudio();
	/// Ouvre la fenêtre « Serveurs », ou bascule le focus avec la fenêtre du jeu (F9).
	void ToggleServers();
	/// Ramène la fenêtre du jeu au premier plan et recapture la souris si la partie est en cours.
	void FocusGame();
	void ReloadContentIfNeeded();
	/// Applique les fichiers modifiés détectés par `hotReload` (code, définitions, textures).
	void ApplyHotReload();
	/// Compile des plugins en arrière-plan puis les recharge dans la partie ; `test` : et les essaie dans un
	/// monde jetable. Reporté si une commande est en cours.
	void BuildPlugins(const std::vector<fs::path> &pluginDirs, bool test = false);
	void UpdateBuilder();
	/// Construit l'écran « Paramètres » retenu (factory builder + CSS statique + i18n).
	void BuildFormScreens();
	/// Synchronise l'écran « Paramètres » (catégorie active, valeurs entières) à chaque image.
	void SyncFormScreens();
	/// Affiche l'écran « Paramètres » (quand `screen == Settings`).
	void PresentFormScreens(const sdl3::FRect &area, float dt);
	/// Vrai si l'écran courant est un formulaire retenu (Paramètres, Nouveau monde…).
	[[nodiscard]] bool FormScreenActive() const noexcept {
		return screen == Screen::Settings || screen == Screen::NewWorld || screen == Screen::WorldSettings || screen == Screen::PluginSettings ||
			   screen == Screen::PluginDetail || screen == Screen::Worlds || screen == Screen::Plugins || screen == Screen::Paused || screen == Screen::Features ||
			   screen == Screen::Multiplayer || screen == Screen::Connecting;
	}

protected:
	bool OnInit() override;
	void OnUpdate(double frameSeconds) override;
	void OnOffscreen() override;
	void OnRender(const sdl3::FRect &area, double alpha) override;
	void OnShutdown() override;
	// Encadrement de fenêtre custom (barre de titre dessinée par l'application).
	void TitleButtons(std::vector<ui::FrameButton> &left, std::vector<ui::FrameButton> &right) override;
	void OnTitleButton(std::string_view id) override;
};

/// Aperçus de skins de base (menus.cpp), réutilisés par la galerie du Studio d'avatar.
void DrawSkinFrontPreview(App &app, const SkinDef &skin, const sdl3::FRect &area);
void DrawSkin3DPreview(App &app, const SkinDef &skin, const sdl3::FRect &area, float dt, bool interactive);
/// Console de jeu (app/menus.cpp).
void DrawConsole(App &app);
/// Construit l'interface conservée (factory builder) à l'initialisation (app/menus.cpp).
void BuildInterface(App &app);
/// Reconstruit l'interface retenue des menus si ce qu'elle affiche a changé (à chaque image).
void UpdateInterface(App &app, float dt);

} // namespace voxelia
