#pragma once
/**
 * @file sandbox_app.hpp
 * @brief Application sandbox : atelier de modélisation autour de l'éditeur.
 *
 *   ┌ logo · menus ────────── document ● ────────── palette · régions · jouer  _ □ x ┐
 *   ├──┬[Structure][Scènes]┬[Vue 3D][Calque][Script][Image]──┬[Inspecteur][Matériaux]┤
 *   │e │                   │ barre d'outils de l'onglet       │ cartes repliables     │
 *   │s │                   ├──┬───────────────────────────────┤                       │
 *   │p │                   │o │                               │                       │
 *   │a │                   │u │          vue 3D               │                       │
 *   │c ├───────────────────┴──┴───────────────────────────────┴───────────────────────┤
 *   │e │[Fichiers][Ressources][Historique][Console]                                   │
 *   └──┴ outil · consigne ─────────────── mesure · sélection · i/s · langue ───────────┘
 *
 * L'interface est un seul arbre `ui::Ui` décrit par la fabrique `ui::WidgetBuilder` et le style
 * d'atelier de `ui` (tool_style.hpp). Trois niveaux de mise à jour : `ShellKey` reconstruit l'arbre
 * (dock, dialogues), `PanelKey` remplace un panneau, et les valeurs sont des liaisons calculées.
 *
 * Fichiers : commands.cpp (registre des commandes), shell.cpp (fenêtre, dock, barres, dialogues),
 * inspector.cpp, materials_panel.cpp, render_panel.cpp, panels.cpp, assets_panel.cpp, script_panel.cpp,
 * explorer.cpp, home.cpp, console.cpp, overlay_view.cpp, game_mode.cpp, sandbox_app.cpp (cycle de vie,
 * souris de la vue 3D, fichiers), remote.cpp (requêtes JSON).
 */
#include <atomic>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <map>
#include <unordered_map>

#include <app/app.hpp>
#include <dataio/file.hpp>
#include <jobs/jobs.hpp>
#include <ui/catalog.hpp>
#include <ui/command_palette.hpp>
#include <ui/dock.hpp>
#include <ui/entry.hpp>
#include <ui/keymap.hpp>
#include <ui/retained.hpp>
#include <ui/script_ui.hpp>
#include <ui/tool_style.hpp>

#include "sandbox/app/viewport.hpp"
#include "sandbox/document/project.hpp"
#include <remote_ui/service.hpp>
#include <sdl3/io/dialog.hpp>

#include "sandbox/editor/editor.hpp"
#include "sandbox/game/session.hpp"
#include "sandbox/game/sound.hpp"

namespace sandbox {

/// Identifiant d'action stable d'un outil (raccourcis clavier configurables).
[[nodiscard]] const char *ToolActionId(modeling::ToolKind k) noexcept;
/// Identifiant actuel d'une commande : traduit ceux des réglages antérieurs (« fichier.ouvrir » → « file.open »).
[[nodiscard]] std::string_view CurrentActionId(std::string_view id) noexcept;

/// Projet d'exemple (relatif au dossier de lancement) : scène et scripts de la maison.
inline constexpr std::string_view kSampleProject = "apps/sandbox/projects/maison/maison.project";

struct LaunchOptions {
	std::string open;		   ///< document ou dossier de projet à ouvrir
	std::string language;	   ///< langue de l'interface pour cette session (`--lang=en`) ; vide : réglage enregistré
	bool sample = false;	   ///< projet d'exemple au démarrage (`--sample`)
	bool home = true;		   ///< écran d'accueil (projets récents) sans fichier à ouvrir ; `--empty` : scène vide
	std::string tool;		   ///< outil initial (raccourci : l, r, p…)
	std::string view;		   ///< vue initiale (iso, top, front…)
	std::string openGroup;	   ///< groupe ouvert au démarrage
	std::string selectGroup;   ///< groupe sélectionné au démarrage
	int tab = 0;			   ///< panneau affiché (0 Entité … 5 Jeu)
	bool shadows = false;
	bool play = false; ///< visite lancée au démarrage
	std::string workspace;	///< onglet de travail au démarrage : viewport, overlay, script ou image
	std::string import;		///< modèle glTF importé au démarrage
	bool remote = false;	///< accepte dès le départ les requêtes JSON des programmes de l'utilisateur
	std::filesystem::path remoteFolder; ///< dossier de la socket ; vide : celui de `remote::SocketDirectory`
};

/// Résultat d'une ouverture / création de projet effectuée en arrière-plan.
struct LoadOutcome {
	std::string path;				///< chemin de la scène (vide si erreur)
	std::string error;				///< erreur (vide : succès)
	Document doc;					///< document chargé ou construit
	std::optional<Project> project; ///< index du projet, s'il y en a un
};

class SandboxApp final : public app::Application {
public:
	explicit SandboxApp(LaunchOptions options) : m_launch(std::move(options)) {}

protected:
	bool OnInit() override;
	void OnUpdate(double frameSeconds) override;
	/// Attend la fin d'un chargement en tâche de fond (il écrit dans l'application).
	void OnShutdown() override;
	void OnFixedUpdate(double stepSeconds) override;
	void OnOffscreen() override;
	void OnRender(const sdl3::FRect &area, double alpha) override;
	bool OnCloseRequested() override;
	void OnBeforeEvents() override; ///< avance les requêtes JSON (remote.cpp)
	void OnFrameDrawn() override {
		if (m_service)
			m_service->FrameDrawn();
	}

private:
	using Side = ui::DockLayout::Side;
	enum class Tone : uint8_t { Info, Success, Warning, Danger };
	/// Notification ; `text` : clé, message (`i18n::Msg`) ou texte déjà traduit.
	void Say(std::string_view text, Tone tone = Tone::Info, float seconds = 4.f);

	// ── Commandes (commands.cpp) ─────────────────────────────────────────
	struct Command {
		std::string id, title; ///< `title` : clé de traduction
		char32_t icon = 0;
		std::function<void()> run;
		std::function<bool()> enabled{}, checked{};
	};
	void Add(std::string id, std::string_view title, ui::icons::MaterialIcons icon, ui::KeyChord chord, std::function<void()> run, std::function<bool()> enabled = {}, std::function<bool()> checked = {});
	/// Déclare toutes les commandes et leurs raccourcis par défaut (avant de lire les réglages).
	void AddCommands();
	[[nodiscard]] const Command *FindCommand(std::string_view id) const;
	[[nodiscard]] bool CommandEnabled(std::string_view id) const;
	/// Faux si la commande n'existe pas ou n'a pas de sens maintenant.
	bool RunCommand(std::string_view id);
	[[nodiscard]] std::string ShortcutLabel(std::string_view action) const;
	/// « Titre (raccourci) ».
	[[nodiscard]] std::string CommandTip(std::string_view id) const;
	void OpenPalette();
	/// Où poser la bulle de saisie d'une commande de modélisation.
	[[nodiscard]] sdl3::FRect EntryAnchor();
	void HandleKeyboard();
	/// Raccourci d'une lettre tapée (outil, navigation, vue) : consulté après la boîte de mesures.
	void DispatchLetter(char c);
	void HandleShortcutCapture();
	[[nodiscard]] ui::WidgetBuilder BuildShortcutsModal();
	/// Bulles de saisie près de la souris : rayon d'un congé, nombre de copies, nom.
	void AskBevel(bool round);
	void ApplyBevel(bool round);
	void AskArray(bool radial);
	void AskName(EntityId id);
	/// Bulle d'un champ de texte non vide ; `done` reçoit le texte changé.
	void AskText(std::string_view title, std::string_view text, std::function<void(const std::string &)> done);

	// ── Coquille (shell.cpp) ─────────────────────────────────────────────
	[[nodiscard]] uint64_t ShellKey(float width, float height) const;
	[[nodiscard]] ui::WidgetBuilder BuildShell(float width, float height);
	[[nodiscard]] ui::WidgetBuilder TitleBar();
	[[nodiscard]] ui::WidgetBuilder MenuBar();
	[[nodiscard]] ui::WidgetBuilder Activities();
	[[nodiscard]] ui::WidgetBuilder StatusBar();
	[[nodiscard]] ui::WidgetBuilder Region(Side side);
	[[nodiscard]] ui::WidgetBuilder Dock(float width, float height);
	[[nodiscard]] ui::WidgetBuilder ViewportPanel();
	[[nodiscard]] ui::WidgetBuilder ViewportBar();
	[[nodiscard]] ui::WidgetBuilder ToolRail();
	[[nodiscard]] int RailColumns() const noexcept;
	/// Reprend les séparateurs déplacés à la souris.
	void ReadSplitters(float width, float height);
	/// État montré par les menus (commandes possibles, cochées) : ils sont refaits quand il change.
	[[nodiscard]] uint64_t MenuKey() const;
	/// Choix de menu qui lancent des commandes ; un identifiant vide est une séparation.
	[[nodiscard]] std::vector<ui::MenuItem> MenuItems(std::initializer_list<std::string_view> ids);
	[[nodiscard]] std::vector<ui::MenuItem> LanguageItems();
	[[nodiscard]] ui::MenuItem SubMenu(std::string_view title, std::vector<ui::MenuItem> items) const;
	[[nodiscard]] ui::WidgetBuilder CommandButton(std::string_view command, float size = 30.f);
	[[nodiscard]] ui::WidgetBuilder DropButton(std::string id, ui::icons::MaterialIcons icon, std::string_view tip, std::vector<ui::MenuItem> items);
	/// Un dialogue, la palette ou une bulle de saisie est devant l'éditeur.
	[[nodiscard]] bool Covered() const noexcept { return m_showCatalog || m_showShortcuts || m_unsaved || m_palette.IsOpen() || m_entry.open; }
	/// Panneaux que le dock peut accueillir (titres traduits, icônes).
	[[nodiscard]] std::vector<ui::DockTab> PanelCatalog() const;
	[[nodiscard]] static std::vector<ui::DockWorkspace> DefaultWorkspaces();
	/// Fichier des dispositions (`~/.config/apps-lib/sandbox/workspaces.json`).
	[[nodiscard]] static std::filesystem::path WorkspacesFile();
	void LoadWorkspaces();
	/// Mémorise la disposition courante dans son espace, puis enregistre toutes les dispositions.
	void CaptureLayout();
	void SwitchWorkspace(size_t index);
	void ResetLayout();
	/// Déplace un onglet vers une région ; `Side::Count` : le ferme.
	void MoveDockTab(std::string_view id, Side to);
	/// Affiche l'onglet `id` (région dépliée, onglet actif), où qu'il ait été glissé.
	void ShowPanel(std::string_view id);
	[[nodiscard]] ui::WidgetBuilder MakePanel(std::string_view id);
	/// Signature des données affichées par un panneau.
	[[nodiscard]] uint64_t PanelKey(std::string_view id);
	/// Remplace les panneaux dont les données ont changé.
	void UpdatePanels();
	void UpdateStatusText();
	/// Exécute `then`, après avoir demandé quoi faire des modifications non enregistrées s'il y en a.
	void AskUnsaved(std::function<void()> then);
	[[nodiscard]] bool Unsaved() const;
	[[nodiscard]] ui::WidgetBuilder BuildUnsavedModal();
	[[nodiscard]] ui::WidgetBuilder BuildLoadingOverlay();
	/// Enregistre les réglages et quitte, sans rien demander.
	void Leave();

	// ── Compositions liées au document (shell.cpp) ───────────────────────
	/// Carte repliable d'un panneau ; son état est gardé dans `m_closedCards`.
	[[nodiscard]] ui::WidgetBuilder Card(std::string id, std::string_view title, ui::icons::MaterialIcons icon, const std::function<ui::WidgetBuilder()> &body, std::string detail = {}, std::vector<ui::WidgetBuilder> actions = {}, bool dim = false);
	/// Réglages liés à une valeur du document : `at` la retrouve (nul : disparue), `undo` nomme le pas
	/// d'annulation (vide : réglage de l'application, sans annulation).
	[[nodiscard]] ui::WidgetBuilder SliderOf(std::string_view label, std::string undo, std::function<float *()> at, float lo, float hi, int decimals, std::string_view suffix = {});
	[[nodiscard]] ui::WidgetBuilder SwitchOf(std::string_view label, std::string undo, std::function<bool *()> at);
	[[nodiscard]] ui::WidgetBuilder ChoiceOf(std::string_view label, std::vector<std::string> options, std::function<int()> get, std::function<void(int)> set);
	/// Champ de texte et couleur tenus en accord avec le document (`SyncFields`). `target` change quand le
	/// champ montre autre chose ; `live` : faux, le texte n'est appliqué qu'avec Entrée ou en quittant.
	[[nodiscard]] ui::WidgetBuilder TextField(std::string id, uint64_t target, std::function<std::string()> get, std::function<void(const std::string &)> set, bool live = true);
	[[nodiscard]] ui::WidgetBuilder ColorField(std::string id, std::string_view label, uint64_t target, std::function<modeling::Color()> get, std::function<void(modeling::Color)> set);
	void SyncFields();
	/// Modifie un groupe en un pas d'annulation ; `merge` : prolonge le précédent (glissé).
	void EditEntity(EntityId id, std::string_view undo, bool merge, const std::function<void(Entity &)> &edit);
	[[nodiscard]] Entity *OnlySelected() { return m_editor.SelectedEntities().size() == 1 ? m_editor.Doc().Find(m_editor.SelectedEntities().front()) : nullptr; }

	// ── Vue 3D (sandbox_app.cpp) ─────────────────────────────────────────
	/// Curseur de la souris selon l'outil actif (crayon pour les outils, flèche pour la sélection).
	void UpdateToolCursor();
	void DrawViewportOverlay(const sdl3::FRect &view);
	void HandleViewport(const sdl3::FRect &view);
	/// Gizmo de coin (repère d'axes X rouge / Y bleu / Z vert) : oriente la caméra ou bascule la projection.
	void DrawCornerGizmo(const sdl3::FRect &view);
	/// Clic dans le gizmo de coin ; vrai si traité.
	bool HandleCornerGizmo(const sdl3::FRect &view);
	/// Sélectionne les groupes dont la boîte projetée coupe le cadre (Maj/Ctrl : ajoute).
	void MarqueeSelect(const sdl3::FRect &view);
	/// Gizmos de transformation : flèches (Déplacer), anneaux (Rotation), cube (Échelle).
	void UpdateGizmo();
	void DrawGizmo(const sdl3::FRect &view);
	[[nodiscard]] int PickGizmo(const sdl3::FRect &view, const Pointer &pointer) const;
	void DrawMoveGizmo(const sdl3::FRect &view);
	void DrawRotateGizmo(const sdl3::FRect &view);
	void DrawScaleGizmo(const sdl3::FRect &view);
	[[nodiscard]] int PickGizmoAxis(const sdl3::FRect &view, const Pointer &pointer) const;
	[[nodiscard]] int PickRotateAxis(const sdl3::FRect &view, const Pointer &pointer) const;
	[[nodiscard]] int PickScaleGizmo(const sdl3::FRect &view, const Pointer &pointer) const;
	[[nodiscard]] Pointer MakePointer(const sdl3::FRect &view) const;
	[[nodiscard]] Option<math::FVector2> Project(const math::FVector3 &world, const sdl3::FRect &view) const;
	void SetView(StandardView v);
	void UpdateTitle();
	// ── Catalogue (catalog.cpp) ──────────────────────────────────────────
	/// Peuple le catalogue des outils, panneaux, notions et API de script (appelé une fois).
	void PopulateCatalog();
	/// Panneau « Aide → Catalogue » (recherche + description, raccourcis liés au KeyMap).
	[[nodiscard]] ui::WidgetBuilder BuildCatalogModal();
	// ── Fichiers ─────────────────────────────────────────────────────────
	void NewDocument();
	void OpenDocument();
	void SaveDocument(bool saveAs);
	void ExportModelDialog();
	/// Ouvre un fichier choisi dans l'interface, après avoir protégé le travail en cours.
	void OpenPath(const std::string &path);
	/// Écrit la scène dans `m_path` (et l'index du projet) ; l'erreur, s'il y en a une.
	[[nodiscard]] Option<String> WriteDocument();
	/// Écrit la géométrie visible en un seul modèle triangulé (.obj, .stl, .ply),
	/// ou toute la scène en glTF (.gltf).
	[[nodiscard]] Option<String> ExportTo(const std::string &path);
	// ── Réglages généraux (settings.cpp) ────────────────────────────────
	/// Charge (une fois) les réglages persistés (fractionnement des fichiers…).
	void LoadSettings();
	/// Persiste les réglages (fractionnement) dans le dossier de préférences.
	void SaveSettings();
	/// Options de fractionnement courantes (passées à `Document::Save`).
	[[nodiscard]] dataio::FileOptions SplitOptions() const noexcept;
	/// Ouvre un projet (`.project` : sa scène active), le `.project` d'un dossier, ou une scène
	/// (`.scene`, `.sandbox` ; son projet est retrouvé dans son dossier ou celui au-dessus).
	/// La lecture et l'analyse se font en arrière-plan ; un spinner s'affiche pendant ce temps.
	void Load(const std::string &path);
	/// Charge la scène `path` dans l'éditeur ; faux (et message) si elle est illisible.
	bool LoadScene(const std::string &path);
	/// Source d'un module de script du projet (`import "nom"`).
	[[nodiscard]] game::GameSession::ModuleLoader ModuleLoader() const;
	/// Dossier du module `storage` des scripts : propre au projet (ou au dossier de la scène), sous
	/// `AppDataDir("sandbox")/storage`.
	[[nodiscard]] std::filesystem::path ScriptStorageDir() const;
	// ── Chargement en arrière-plan ───────────────────────────────────────
	/// Résout `request` (dossier / projet / scène) et charge le document, sans toucher l'éditeur.
	[[nodiscard]] static LoadOutcome ResolveAndLoad(const std::string &request);
	/// Construit puis enregistre un nouveau projet (scène + index) ; rend le document prêt.
	[[nodiscard]] static LoadOutcome CreateProjectOutcome(const std::string &folder, const std::string &name);
	/// Applique un résultat de chargement à l'éditeur (thread principal).
	void ApplyOutcome(LoadOutcome &&outcome);
	/// Récupère le résultat d'un chargement en arrière-plan, s'il est prêt.
	void PollLoad();
	/// Applique les options de lancement (--select, --open-group, --view, --tool, --import, --play) au document chargé.
	void ApplyLaunchOptions();
	void PollDialogs();
	/// Réponse d'une boîte de dialogue de fichiers, traitée par `PollDialogs` (genres : `m_dialogResult`).
	[[nodiscard]] sdl3::dialog::Callback Answer(int kind);
	// ── Requêtes JSON (remote.cpp) ───────────────────────────────────────
	/// Prépare les méthodes ; la socket ne s'ouvre qu'à la demande (`SetRemote`, `--remote`).
	void SetupRemote();
	void SetRemote(bool on);
	void RemoteDocuments(remote::Api &api);
	void RemoteInterface(remote::Api &api);
	void RemoteView(remote::Api &api);
	void RemoteGame(remote::Api &api);
	[[nodiscard]] remote::Json RemoteDocument() const;
	[[nodiscard]] remote::Json RemoteState();
	[[nodiscard]] remote::Json RemoteCamera() const;
	[[nodiscard]] remote::Json RemoteGameState() const;
	[[nodiscard]] remote::Json RemoteConsole(size_t limit, bool errorsOnly) const;
	[[nodiscard]] remote::Outcome RemoteSave(std::filesystem::path path, bool overwrite);
	/// Lance un chargement en arrière-plan et répond une fois le document ouvert.
	remote::Task RemoteLoad(std::function<void()> start);
	remote::Task RemoteRender(std::filesystem::path path, RenderSettings settings, double seconds);
	remote::Task RemotePlay(double seconds, size_t logged);
	/// Répond après `frames` images : l'interface a eu le temps de se mettre à jour.
	remote::Task RemoteAfter(int frames, std::function<remote::Json()> reply);
	// ── Accueil (home.cpp) : projets récents, exemples, nouveau projet ───────
	[[nodiscard]] ui::WidgetBuilder BuildHomePanel();
	void LoadRecent();
	void AddRecent(const std::string &path);
	void SaveRecent() const;
	/// Crée un projet `folder/name/` (index, scène vide, script de scène) puis l'ouvre.
	void CreateProject(const std::string &folder, const std::string &name);
	// ── Explorateur de fichiers (explorer.cpp), région du bas ────────────
	[[nodiscard]] ui::WidgetBuilder BuildExplorerPanel();
	/// Ouvre un fichier texte (script, JSON…) dans l'éditeur du centre (onglet Script).
	void OpenFileInEditor(const std::string &path);
	/// Enregistre le fichier ouvert dans l'éditeur ; les groupes dont c'est le script le relisent.
	bool SaveOpenFile();
	[[nodiscard]] bool FileActive() const noexcept { return m_activeFile >= 0 && size_t(m_activeFile) < m_files.size(); }
	/// Dossier racine de l'explorateur (projet, sinon dossier de la scène, sinon les projets).
	[[nodiscard]] std::filesystem::path ExplorerRoot() const;
	// ── Inspecteur (inspector.cpp) ───────────────────────────────────────
	static constexpr int kObjectTab = 0, kModifierTab = 1, kGameTab = 2, kScriptTab = 3;
	[[nodiscard]] ui::WidgetBuilder BuildInspector();
	[[nodiscard]] ui::WidgetBuilder ObjectPage(Entity &entity);
	[[nodiscard]] ui::WidgetBuilder TimelineCards(const Entity &entity);
	[[nodiscard]] ui::WidgetBuilder ModifiersPage(const Entity &entity);
	[[nodiscard]] ui::WidgetBuilder SelectionPage();
	[[nodiscard]] ui::WidgetBuilder ModelPage();
	[[nodiscard]] ui::WidgetBuilder EnvironmentPage();
	[[nodiscard]] ui::WidgetBuilder BehaviorPage(const Entity &entity);
	[[nodiscard]] ui::WidgetBuilder VisitPage();
	// ── Matériaux (materials_panel.cpp) ──────────────────────────────────
	[[nodiscard]] ui::WidgetBuilder BuildMaterialsPanel();
	void EditMaterial(std::string_view undo, bool merge, const std::function<void(modeling::Material &)> &edit);
	/// Vignette d'un matériau, calculée une fois ; nul si elle attend son tour.
	[[nodiscard]] sdl3::Texture *MaterialThumbnail(const modeling::Material &material);
	// ── Rendu d'image (render_panel.cpp) ─────────────────────────────────
	[[nodiscard]] ui::WidgetBuilder BuildRenderPanel();
	[[nodiscard]] ui::WidgetBuilder BuildImagePanel();
	/// Calcule une image de la vue 3D ; `given` : réglages à la place de ceux du document.
	void StartRender(std::optional<RenderSettings> given = std::nullopt);
	void StopRender();
	[[nodiscard]] bool Rendering() const noexcept { return m_rasterPending || m_tracer.Running(); }
	void RenderRaster(); ///< hors écran
	void UpdateRender(); ///< reprend l'image du calcul en cours
	void DrawPicture(const sdl3::FRect &area);
	void SavePictureDialog();
	// ── Structure, scènes, balises, historique (panels.cpp) ──────────────
	[[nodiscard]] ui::WidgetBuilder BuildOutlinerPanel();
	[[nodiscard]] ui::WidgetBuilder BuildScenesPanel();
	[[nodiscard]] ui::WidgetBuilder BuildTagsPanel();
	[[nodiscard]] ui::WidgetBuilder BuildHistoryPanel();
	[[nodiscard]] ui::WidgetBuilder BuildConsolePanel();
	// ── Ressources (assets_panel.cpp) ────────────────────────────────────
	[[nodiscard]] ui::WidgetBuilder BuildAssetsPanel();
	void ScanAssets();
	/// Pose dans la scène un objet (.object) ou un modèle, au sol, là où regarde la caméra.
	void InsertFile(const std::string &path);
	/// Attribue un script ou un son au groupe sélectionné, une image à l'élément 2D choisi.
	void AssignFile(const std::string &path);
	// ── Mode Jeu (game_mode.cpp) ─────────────────────────────────────────
	void StartGame();
	void StopGame();
	void HandleGameKeys();
	void DrawGameHud(const sdl3::FRect &view);
	// ── Scripts (script_panel.cpp) : éditeur de code du groupe sélectionné ou de la scène ──
	/// Script édité (source, fichier) ; `label` : nom affiché. Nul si aucun.
	[[nodiscard]] std::pair<String *, String *> EditedScript(std::string *label = nullptr);
	/// Ce que montre l'éditeur de code : fichier, groupe ou scène.
	[[nodiscard]] std::string ScriptIdentity() const;
	void CheckScript();
	/// Synchronise le texte édité dans le CodeEditor retenu avec le script du document.
	void SyncScriptText();
	[[nodiscard]] ui::WidgetBuilder ScriptPage();
	[[nodiscard]] ui::WidgetBuilder ScriptParameters();
	/// Éditeur de scripts pleine taille : barre, liste, structure, code.
	[[nodiscard]] ui::WidgetBuilder BuildScriptPanel();
	void InsertSnippet(size_t index);
	void CloseOpenFile(size_t index);
	/// Vérifie le modèle actif et les groupes sélectionnés : effectifs, triangles, mémoire et
	/// topologie, journalisés dans la console ; avertit si le budget de triangles est dépassé.
	void CheckModel();
	// ── Calque 2D (overlay_view.cpp) ─────────────────────────────────────
	/// Dessine le calque (et des éléments éphémères) dans `view` (écran de référence ajusté).
	void DrawLayer2D(const Layer2D &layer, std::span<const Item2D> extra, const sdl3::FRect &view);
	void DrawItem2D(const Item2D &item, const OverlayView &v);
	void DrawTilemap(const TilemapLayer &tm, const OverlayView &v);
	/// Image d'un élément (relative au document), chargée une fois ; nullptr si illisible.
	[[nodiscard]] sdl3::Texture *OverlayImage(const String &file);
	/// Onglet Vue 2D : la scène 3D en fond, l'écran de référence, sélection, déplacement, poignée.
	void DrawOverlayEditor(const sdl3::FRect &area);
	/// Vue 2D : barre d'outils et calque.
	[[nodiscard]] ui::WidgetBuilder BuildOverlayPanel();
	/// Inspecteur quand la Vue 2D est l'onglet de travail : éléments, propriétés, tuiles.
	[[nodiscard]] ui::WidgetBuilder OverlayPage();
	[[nodiscard]] ui::WidgetBuilder TilesCard();
	void EditItem2D(uint32_t id, std::string_view undo, bool merge, const std::function<void(Item2D &)> &edit);
	void DeleteItem2D();
	/// Aligne les éléments 2D multi-sélectionnés (axe 0 X, 1 Y ; mode 0 bord bas, 1 centre, 2 bord haut).
	void AlignItems2D(int axis, int mode);
	void HandleOverlayKeys();
	// ── Console (console.cpp) : messages des scripts, erreurs cliquables ──
	void Log(game::GameMessage message);
	/// Ouvre le script d'un groupe (0 et `scene` : celui de la scène) à la ligne `line`.
	void OpenScriptAt(EntityId source, int line, const std::string &message);
	/// Applique `op` au script édité (état d'édition de son éditeur retenu) ; un pas d'annulation.
	void ApplyToScript(const std::function<bool(ui::TextEdit &, std::string &)> &op);

	LaunchOptions m_launch;
	Editor m_editor;
	Viewport m_viewport;
	DisplayOptions m_display;
	sdl3::FRect m_view{};
	std::string m_path;		  ///< fichier de la scène (vide : sans titre)
	bool m_home = false;	  ///< écran d'accueil affiché à la place de l'éditeur
	std::vector<std::string> m_recent; ///< projets (ou scènes) ouverts récemment, le plus récent d'abord
	std::string m_newName = "mon_projet", m_newFolder = "apps/sandbox/projects";
	std::optional<sandbox::Project> m_project; ///< projet de la scène (index `.project`)
	std::string m_titleShown; ///< dernier titre appliqué
	std::string m_docTitle;	  ///< projet et scène, pour la barre de titre
	// Interface : un arbre retenu, et ce que ses liaisons lisent.
	std::unique_ptr<ui::Ui> m_ui;
	std::vector<Command> m_commands;
	ui::CommandPalette m_palette;
	ui::EntryModel m_entry; ///< bulle de saisie ouverte près de la souris ou d'un widget
	std::unordered_map<std::string, uint64_t> m_panelKeys; ///< signature de chaque panneau monté
	uint64_t m_menuKey = 0;
	uint64_t m_uiRevision = 0; ///< change avec ce que montrent les panneaux sans venir du document
	std::vector<std::function<void()>> m_later; ///< actions qui remplacent l'arbre : faites avant de le dessiner
	std::set<std::string> m_closedCards, m_openColors;
	int m_inspectorTab = kObjectTab;
	struct SplitPlace {
		std::string id;
		float ratio = 0.5f; ///< part de la première région, liée au séparateur
		float seen = 0.5f;	///< dernière valeur reportée dans la disposition
	};
	std::vector<SplitPlace> m_splits;
	std::optional<Side> m_maximized; ///< région affichée seule
	struct TextEntry {
		uint64_t target = 0;
		std::string value, shown, source;
		std::function<std::string()> get;
		std::function<void(const std::string &)> set;
		bool live = true;
	};
	struct ColorEntry {
		uint64_t target = 0;
		sdl3::Color value{}, shown{};
		std::function<modeling::Color()> get;
		std::function<void(modeling::Color)> set;
	};
	std::map<std::string, TextEntry> m_texts; ///< adresses stables : les champs y écrivent
	std::map<std::string, ColorEntry> m_colors;
	std::function<void()> m_unsaved;   ///< suite de la question « enregistrer les modifications ? »
	std::function<void()> m_afterSave; ///< suite d'un « Enregistrer sous… » demandé par cette question
	bool m_leaving = false;
	std::string m_statusTool, m_statusHint, m_statusMeasure, m_statusScene;
	bool m_statusError = false;
	std::string m_loadingText;
	std::string m_bevelSize = "20 mm"; ///< dernière taille de congé ou de chanfrein
	int m_bevelSegments = 6;
	// Texte des scripts dans l'éditeur de code retenu.
	std::string m_codeBuffer, m_codeSource; ///< texte lié à l'éditeur, et dernier texte en accord avec le document
	std::string m_codeIdentity, m_scriptTitle;
	std::string m_closing; ///< fichier modifié dont la fermeture attend une confirmation
	// Filtre de l'explorateur (continuité entre reconstructions).
	std::string m_explorerFilter;
	// Matériaux : vignettes, par contenu.
	std::unordered_map<uint64_t, std::optional<sdl3::Texture>> m_thumbnails;
	int m_thumbnailBudget = 0; ///< vignettes encore calculables pendant cette image
	std::string m_materialFilter;
	// Rendu d'image.
	ImageTracer m_tracer;
	Picture m_picture;
	std::optional<sdl3::Texture> m_pictureTexture;
	uint64_t m_pictureVersion = 0;
	double m_pictureTime = 0.0; ///< dernière reprise de l'image en cours
	bool m_rasterPending = false, m_pictureDirty = false, m_traceShown = false;
	std::string m_pictureInfo, m_renderError;
	RenderSettings m_rendered; ///< réglages du dernier rendu lancé
	ui::DockLayout m_dock;					  ///< dock : onglets déplaçables, régions repliables (comme le Studio)
	std::vector<ui::DockWorkspace> m_workspaces; ///< espaces de travail (dispositions persistées)
	size_t m_workspaceIndex = 0;			  ///< espace de travail actif
	ui::Widget m_viewportSheet; ///< feuille du dock (curseur dynamique au-dessus de la vue 3D)
	bool m_viewShown = true; ///< onglet Vue 3D visible à l'image précédente (rendu hors écran utile)
	struct Asset {
		enum class Kind : uint8_t { Scene, Object, Model, Sound, Script, Image } kind = Kind::Model;
		std::string path;  ///< chemin à ouvrir
		std::string name;  ///< nom affiché
		std::string value; ///< valeur attribuée (fichier de son, script relatif au document)
	};
	std::vector<Asset> m_assets;
	std::string m_assetsFor = "\x01"; ///< document dont les ressources sont listées (rescan au changement)
	std::string m_assetFilter;
	// Fichiers ouverts dans l'éditeur du centre, explorateur.
	struct OpenFile {
		std::string path;
		String text, saved;
		[[nodiscard]] bool Dirty() const { return text != saved; }
	};
	std::vector<OpenFile> m_files;
	int m_activeFile = -1;	  ///< fichier affiché par l'onglet Script (-1 : script du nœud ou de la scène)
	String m_noFile;		  ///< « fichier du script » d'un fichier ouvert : sans objet
	bool m_inspecting = false; ///< inspecteur en cours : le script édité est celui de la sélection
	std::string m_explorerDir, m_explorerSel;
	std::set<std::string> m_explorerOpen; ///< dossiers dépliés
	// Arborescence (Structure).
	std::set<EntityId> m_collapsed; ///< nœuds repliés
	std::string m_outlinerFilter;	///< filtre par nom de la Structure (vide : tout afficher)
	float m_importScale = 1.f; ///< échelle d'import des modèles (unités du fichier → mètres)
	// Réglages généraux (persistés dans le dossier de préférences).
	bool m_splitFiles = false;	   ///< fractionner automatiquement les fichiers volumineux
	uint64_t m_splitMaxMb = 100;   ///< taille maximale d'un fichier avant fractionnement (Mo)
	std::string m_language;		   ///< langue de l'interface (« fr », « en ») ; vide : langue du système
	std::string m_pendingLanguage; ///< langue choisie dans le menu, appliquée en début d'image (interface reconstruite)
	/// Charge la langue `code` (repli : français) et reconstruit l'interface retenue.
	void ApplyLanguage(std::string_view code);
	// Raccourcis clavier (persistés dans le dossier de préférences).
	ui::KeyMap m_keys;				///< registre des actions et de leurs combinaisons
	bool m_showShortcuts = false;	///< modal « Raccourcis clavier… » ouvert
	std::string m_shortcutFilter;	///< filtre du modal
	std::string m_shortcutCapture;	///< action en cours de re-liaison (vide = aucune)
	// Catalogue des outils et fonctionnalités.
	ui::Catalog m_catalog;			///< entrées du catalogue (outils, panneaux, notions, scripts)
	bool m_showCatalog = false;		///< panneau « Aide → Catalogue » ouvert
	std::string m_catalogFilter;	///< filtre du catalogue
	int m_catalogSelected = -1;		///< entrée sélectionnée (index dans `m_catalog.entries`)
	// Calque 2D en édition.
	enum class Drag2D : uint8_t { None, Move, Resize };
	struct TileGrid {
		int columns = 16, rows = 16;
		float size = 32.f;
	};
	TileGrid m_newTiles; ///< réglages de la prochaine grille de tuiles
	uint32_t m_item2D = 0; ///< élément sélectionné (0 : aucun)
	std::set<uint32_t> m_items2D; ///< sélection multiple (Ctrl+clic, pour l'alignement)
	int8_t m_paintTerrain = 0;	  ///< terrain à peindre (0 = off) — outil « tuiles »
	Drag2D m_drag2D = Drag2D::None;
	math::FVector2 m_dragFrom; ///< point de départ du glissé (repère de référence)
	Item2D m_dragStart;		   ///< élément au début du glissé
	bool m_dragDirty = false;  ///< le glissé a modifié l'élément (pas d'annulation créé)
	float m_overlaySnap = 10.f; ///< pas d'aimantation (Maj) en pixels de référence
	float m_guide2DX = -1e30f, m_guide2DY = -1e30f; ///< guides d'alignement actifs (−1e30 : aucun)
	std::unordered_map<std::string, std::optional<sdl3::Texture>> m_images;
	// Icônes SVG des outils (SketchUp) et curseurs, chargés à la demande.
	std::shared_ptr<ui::Image> m_cursorArrow, m_cursorPencil;
	std::deque<game::GameMessage> m_log; ///< console (les plus anciens retirés au-delà de 1000)
	bool m_logErrorsOnly = false;
	size_t m_gameErrors = 0; ///< erreurs de la partie en cours (console ouverte à l'arrêt)
	int m_gotoLine = 0;
	std::string m_paramsKey, m_paramsError; ///< paramètres lus pour ce script (clé : nom + empreinte du source)
	std::vector<std::pair<std::string, script::Value>> m_params;		 ///< ligne à montrer dans l'éditeur de script (0 : aucune)
	std::unordered_map<std::string, std::string> m_paramComments; ///< commentaire « # … » de chaque paramètre exporté
	std::string m_workspace = "viewport"; ///< onglet de travail actif (« viewport », « overlay », « script », « image »)
	float m_codeFontSize = 0.f;			  ///< taille du texte des scripts (0 : celle du thème)
	// Navigation à la souris.
	enum class Nav : uint8_t { None, Orbit, Pan };
	Nav m_nav = Nav::None;
	Nav m_navTool = Nav::None; ///< outil Orbite / Panoramique de la barre (glissé gauche)
	float m_lastX = 0.f, m_lastY = 0.f;
	double m_lastClick = -1.0;
	float m_clickX = 0.f, m_clickY = 0.f;
	// Sélection par cadre (outil Sélection, espace vide à la racine).
	bool m_marquee = false;							 ///< cadre en cours de tracé
	math::FVector2 m_marqueeStart, m_marqueeCurrent; ///< coins du cadre (pixels écran)
	// Gizmo de déplacement (flèches par axe, outil Déplacer).
	int m_gizmoAxis = -1;		  ///< axe survolé / saisi (−1 aucun, 0 X, 1 Y, 2 Z, 3 uniforme)
	bool m_gizmoDragging = false; ///< glissé de gizmo en cours
	math::FVector3 m_gizmoCenter{}, m_gizmoGrab{};
	math::FVector3 m_gizmoGrabDir{}; ///< direction de référence (rotation)
	float m_gizmoGrabDist = 0.f;	 ///< distance de référence (échelle)
	float m_gizmoLength = 0.f;
	// Saisies des panneaux.
	std::string m_newTag, m_newView;
	bool m_lockRatio = false; ///< dimensions modifiées dans le même rapport
	// Mode Jeu.
	game::SoundSystem m_sound;
	// Interfaces des scripts (module `ui`), détruites avant la partie (elles tiennent ses interpréteurs).
	std::unique_ptr<ui::Ui> m_gameUi;
	std::vector<std::unique_ptr<ui::ScriptUi>> m_scriptUis;
	std::unique_ptr<game::GameSession> m_game;
	std::vector<std::string> m_soundFiles; ///< fichiers de assets/sounds (onglet Jeu)
	float m_lookX = 0.f, m_lookY = 0.f;	   ///< souris accumulée depuis le dernier pas
	bool m_useQueued = false;				   ///< clic gauche : utiliser (relevé au pas suivant)
	int m_ignoreLook = 0;					   ///< images dont la souris est ignorée (passage en mode relatif)
	std::string m_scriptCheck;			   ///< résultat de « Vérifier »
	bool m_scriptValid = false;
	std::string m_scriptCheckFor;		   ///< script vérifié (le résultat s'efface en changeant de script)
	int m_scriptErrorLine = 0;			   ///< ligne en erreur du dernier « Vérifier » (0 : aucune)
	// Résultats des boîtes de dialogue (rappel possiblement sur un autre fil).
	std::mutex m_dialogMutex;
	std::optional<std::pair<int, std::string>> m_dialogResult; ///< 0 ouvrir, 1 enregistrer, 2 exporter, 3 dossier d'un projet, 4 image rendue, 5 image d'un matériau
	// Chargement en arrière-plan (ouverture / création de projet sans figer l'interface).
	std::mutex m_loadMutex;					  ///< protège m_loadResult
	std::optional<LoadOutcome> m_loadResult;  ///< résultat prêt à appliquer (thread principal)
	std::atomic<bool> m_loading{false};		  ///< une ouverture / création est en cours (spinner)
	std::string m_loadingLabel; ///< texte affiché sous le spinner
	uint64_t m_loadCount = 0;				  ///< chargements terminés, réussis ou non
	std::string m_loadError;				  ///< erreur du dernier chargement (vide : réussi)
	// Requêtes JSON.
	std::unique_ptr<remote::AppService> m_service;
	bool m_remoteTouched = false; ///< une requête a modifié la scène : champs de saisie à relire
	int m_remoteQuit = 0;		  ///< images restantes avant la fermeture demandée par une requête (0 : aucune)
	bool m_launchPending = false;			  ///< options de lancement (--select, --play…) à appliquer après le premier chargement
};

} // namespace sandbox
