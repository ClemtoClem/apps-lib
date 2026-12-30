#pragma once
/**
 * @file app.hpp
 * @brief Station de travail audio : projets ouverts, transport, interface ancrable.
 *
 * L'interface est décrite par la fabrique statique de `graphics.ui` ; chaque panneau vit dans son
 * fichier (`song_view.cpp`, `mixer_view.cpp`…) sous forme de méthodes `Make…`. Un panneau n'est
 * reconstruit que lorsque sa signature (`PanelKey`) change, et jamais pendant un geste.
 */
#include <array>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <unordered_map>
#include <vector>

#include <app/application.hpp>
#include <audio/engine.hpp>
#include <remote_ui/service.hpp>
#include <sdl3/input/mixer.hpp>
#include <ui/dock_view.hpp>
#include <ui/icons.hpp>
#include <ui/keymap.hpp>
#include <ui/meters.hpp>
#include <ui/retained.hpp>
#include <ui/entry.hpp>
#include <ui/timeline.hpp>

#include "daw/audio_io.hpp"
#include "daw/document.hpp"
#include "daw/plugins/host.hpp"
#include "daw/presets.hpp"
#include "daw/settings.hpp"
#include "daw/soundfont.hpp"

namespace daw {

struct LaunchOptions {
	std::vector<std::filesystem::path> files;
	std::filesystem::path plugins; ///< dossier des plugins ; vide : celui de l'application
	std::string language, theme;
	std::string view;	 ///< onglet central montré au départ
	std::string dialog;	 ///< boîte ouverte au départ (captures d'écran)
	bool demo = false, play = false, silent = false;
	bool isolated = false; ///< ne lit ni n'écrit les préférences (essais automatiques)
	bool remote = false;   ///< accepte dès le départ les requêtes JSON des programmes de l'utilisateur
	std::filesystem::path remoteFolder; ///< dossier de la socket ; vide : celui de `remote::SocketDirectory`
};

/// Réglages de fenêtre de l'application, ajoutés à `config`.
[[nodiscard]] app::AppConfig WindowConfig(app::AppConfig config);
/// Lance l'application ; rend le code de sortie.
int RunDaw(app::AppConfig config, LaunchOptions options);

/// Travaux terminés ailleurs (décodage, enregistrement, boîtes de fichiers) à achever sur le thread
/// de l'interface. Partagé : il survit à l'application si un rappel arrive en retard.
class Inbox {
public:
	void Post(std::function<void()> task) {
		std::scoped_lock lock(m_mutex);
		m_tasks.push_back(std::move(task));
	}
	void Run() {
		std::vector<std::function<void()>> ready;
		{
			std::scoped_lock lock(m_mutex);
			ready.swap(m_tasks);
		}
		for (const auto &task : ready)
			task();
	}

private:
	std::mutex m_mutex;
	std::vector<std::function<void()>> m_tasks;
};

/// Projet ouvert et état de ses vues (sélection, zoom, outils).
struct Editor {
	Editor(Project project, float sampleRate, uint64_t serialNumber) : doc(std::move(project), sampleRate), serial(serialNumber) {}
	Document doc;
	uint64_t serial; ///< désigne le projet dans les travaux de fond

	ui::TimeAxis songAxis, rollAxis, curveAxis;
	ui::ClipLanesModel lanes;
	ui::NoteGridModel notes;
	ui::CurveModel curve;

	Id track = 0;		  ///< piste choisie (morceau ou beats)
	Id beat = 0;		  ///< piste Beat montrée par l'éditeur de beats
	Id clip = 0;		  ///< extrait choisi dans le morceau
	Id noteClip = 0;	  ///< extrait ouvert dans le piano roll
	Id curveClip = 0;	  ///< extrait ouvert dans l'éditeur d'automation
	Id channel = kMaster; ///< canal choisi dans la table de mixage
	Id effect = 0;
	bool inspectChannel = false; ///< l'inspecteur montre le canal plutôt que la piste
	double start = 0.0;			 ///< départ de la lecture : l'arrêt y revient
	bool saving = false, closeAfterSave = false;
	std::string saveError; ///< raison du dernier enregistrement manqué ; vide s'il a réussi

	uint64_t synced = 0; ///< révision reportée dans les modèles de vue
	Id syncedNotes = 0, syncedCurve = 0;
	std::vector<Id> laneTracks; ///< piste de chaque ligne du morceau
	std::unordered_map<Id, std::pair<size_t, size_t>> where; ///< extrait → (piste, rang)

	[[nodiscard]] Project &Song() noexcept { return doc.project; }
	[[nodiscard]] const Clip *ClipAt(Id id) const {
		const auto it = where.find(id);
		return it == where.end() ? nullptr : &doc.project.tracks[it->second.first].clips[it->second.second];
	}
};

class DawApp : public app::Application {
public:
	explicit DawApp(LaunchOptions options) : m_options(std::move(options)) {}

protected:
	bool OnInit() override;
	void OnUpdate(double seconds) override;
	void OnRender(const sdl3::FRect &area, double alpha) override;
	bool OnCloseRequested() override;
	void OnShutdown() override;
	void TitleButtons(std::vector<ui::FrameButton> &left, std::vector<ui::FrameButton> &right) override;
	void OnTitleButton(std::string_view id) override;
	void OnBeforeEvents() override { m_service->BeforeEvents(); }
	void OnFrameDrawn() override { m_service->FrameDrawn(); }

	// Protégé et non privé : le test d'interface pilote une application réelle (tests/test_interface.cpp).
	using Icon = ui::icons::MaterialIcons;
	struct Action {
		std::string id; ///< suffixe de la clé de traduction `daw.action.<id>`
		std::function<void()> run;
	};
	enum class Dialog : uint8_t { None, Rename, Unsaved, Export, Audio, Shortcuts, Guide, About };

	[[nodiscard]] Editor &E() noexcept { return *m_editors[m_current]; }
	[[nodiscard]] Project &P() noexcept { return E().doc.project; }
	[[nodiscard]] Editor *FindEditor(uint64_t serial) noexcept;

	// ── Projets (app.cpp) ───────────────────────────────────────────────
	void AddEditor(Project project, std::filesystem::path path = {});
	void WireEditor(Editor &e);
	void SelectEditor(size_t index);
	void NewProject();
	void OpenDialog();
	void OpenProject(const std::filesystem::path &path);
	/// Montre un projet lu de `path`, à la place d'un projet neuf et intact.
	void AdoptProject(Project project, const std::filesystem::path &path);
	void Save(bool as);
	void SaveTo(Editor &e, const std::filesystem::path &path);
	void RequestClose(size_t index);
	void CloseEditor(size_t index);
	[[nodiscard]] std::string TitleOf(const Editor &e) const;
	/// Valide les modifications du projet courant (étape d'annulation `daw.edit.<label>`).
	void Commit(std::string_view label, std::string_view merge = {});
	void Sync(Editor &e);
	void Publish(bool force = false);

	// ── Audio et transport (transport.cpp) ──────────────────────────────
	void OpenEngine();
	void Play();
	void Stop();
	void TogglePlay();
	void ToggleRecord();
	void FinishRecording();
	void SeekTo(double tick);
	void SetScope(PlayScope::Mode mode);
	/// Position dans l'extrait ou le motif joué ; négative si rien n'y joue.
	[[nodiscard]] double SongTick() const;
	[[nodiscard]] double ClipPlayhead(Id clip);
	[[nodiscard]] int BeatStep();
	void NoteOn(int key, float velocity);
	void NoteOff(int key);
	void TypingKeyboard();
	void Audition(const Preset &preset);
	void AuditionSample(audio::SamplePtr sample);
	void AuditionFile(const std::filesystem::path &path);
	void AuditionInstrument(std::shared_ptr<audio::Instrument> instrument, int key);
	void StopAudition();

	// ── Réglages (params.cpp) ───────────────────────────────────────────
	[[nodiscard]] float Value(const Target &target);		   ///< valeur effective, automation comprise
	void SetValue(const Target &target, float value);	   ///< validé à la fin du geste
	[[nodiscard]] std::string ValueText(const Target &target);
	[[nodiscard]] std::string TargetName(const Target &target);
	[[nodiscard]] std::string ParamName(const Target &target); ///< nom du réglage selon son propriétaire
	/// Type (« equalizer », « modulation:flanger ») de l'effet ou de l'instrument visé ; vide sinon.
	[[nodiscard]] std::string KindOf(const Target &target);
	void Automate(const Target &target);
	/// Répète, ou non, le motif d'un extrait d'automation quand on l'étire. Sans marqueurs, le motif est la
	/// sélection de l'éditeur (deux points au moins), sinon tout l'extrait.
	void RepeatMotif(Id clip, bool on);
	/// Bulle de saisie de la valeur, accrochée au contrôle dont le menu vient de servir.
	void TypeValue(const Target &target);
	/// Bulle de saisie d'un point de la courbe ouverte : valeur dans l'unité du réglage, position en mesures.
	void TypePoint(int index, const sdl3::FRect &at);
	/// Ce que vaut un texte tapé pour ce réglage, avec les bornes ; `current` donne l'unité sous-entendue.
	[[nodiscard]] ui::EntryReading ReadValue(const Target &target, const std::string &text, float current);
	[[nodiscard]] std::vector<ui::MenuItem> ParamMenu(const Target &target);
	[[nodiscard]] ui::WidgetBuilder ParamKnob(const Target &target, float size = 40.f, bool labels = true);
	[[nodiscard]] ui::WidgetBuilder ParamControl(const Target &target); ///< potard, liste ou bascule selon l'échelle
	[[nodiscard]] ui::WidgetBuilder ParamSteps(const Target &target, std::string_view label); ///< rangée de pas d'un séquenceur
	/// Tous les réglages propres d'un effet ou d'un instrument, regroupés ; mesures et sons compris.
	[[nodiscard]] ui::WidgetBuilder NodeControls(const Target &owner);
	[[nodiscard]] ui::WidgetBuilder NodeOutputs(const Target &owner);
	[[nodiscard]] ui::WidgetBuilder NodeSamples(const Target &owner);
	[[nodiscard]] ui::WidgetBuilder ParamToggle(const Target &target, std::string_view label, std::string_view cls, std::string_view tooltip);

	// ── Commandes (actions.cpp) ─────────────────────────────────────────
	void RegisterActions();
	void Run(std::string_view action);
	[[nodiscard]] ui::MenuItem MenuAction(std::string_view action, bool enabled = true);
	[[nodiscard]] ui::MenuItem MenuToggle(std::string_view action, bool checked, std::string_view group = {});
	void Shortcuts();
	void CutCopy(bool cut);
	void Paste();
	void SelectAll();
	void DeleteSelection();
	void Duplicate();
	void Quantize();
	Id AddTrack(TrackKind kind, Place place, const InstrumentState *state = nullptr, std::string name = {});
	void SelectTrack(Id id);
	void SetInstrument(Id track, const InstrumentState &state, std::string_view name = {});
	void ImportAudio(const std::filesystem::path &path, int lane = -1, int64_t tick = -1);
	void AddAudioClip(Id sample, int lane, int64_t tick);
	void OpenClip(Id id);
	void SetSnap(ui::TimeAxis &axis, int index);
	/// Dépôt d'un élément du navigateur ou de l'explorateur de fichiers.
	void DropOnSong(const std::string &payload, int lane, int64_t tick);
	void DropOnTrack(const std::string &payload, Id track);
	void DropOnChannel(const std::string &payload, Id channel);
	/// Donne un son du projet (0 : retire) à un emplacement d'un effet ou d'un instrument.
	void SetSample(const Target &owner, size_t slot, Id sample);
	void DropOnSlot(const std::string &payload, const Target &owner, size_t slot);
	/// Décode un fichier, l'ajoute au projet puis appelle `done` avec son identifiant.
	void LoadFileSample(const std::filesystem::path &path, std::function<void(Id)> done);
	void ImportDialog();
	void StartExport();

	// ── Banques SoundFont (soundfont_view.cpp) ──────────────────────────
	void ScanSoundFonts();
	/// Ajoute à la bibliothèque, ou rend l'entrée qui désigne déjà ce fichier.
	const SoundFontFile *KeepSoundFont(SoundFontFile file);
	[[nodiscard]] const SoundFontFile *FindSoundFont(std::string_view path) const;
	/// Ouvre une banque et la retient ; `track` : piste qui en joue aussitôt un programme (0 : aucune).
	void AddSoundFont(const std::filesystem::path &path, Id track = 0);
	void RemoveSoundFont(const std::string &path);
	/// Ajoute toutes les banques d'un dossier, qui sera relu à chaque lancement.
	void AddSoundFontFolder(const std::filesystem::path &folder);
	void RemoveSoundFontFolder(const std::string &folder);
	void SoundFontFolderDialog();
	void SoundFontDialog(Id track = 0);
	/// Préréglage de `font` au même numéro que le programme joué par la piste ; le premier à défaut.
	[[nodiscard]] size_t SameProgram(const audio::SoundFont &font, Id track);
	/// Lit un programme en arrière-plan puis appelle `done`, aussitôt si c'est le dernier lu.
	void WithProgram(const std::string &path, size_t preset, std::function<void(const Sample &)> done);
	void AuditionProgram(const std::string &path, size_t preset);
	/// Donne un programme à une piste ; 0 en crée une.
	void UseProgram(const std::string &path, size_t preset, Id track);
	void SetProgram(Id track, const Sample &sample, Place place);
	void UsePreset(const Preset &preset, Id track);
	[[nodiscard]] ui::WidgetBuilder InspectSoundFont(const Track &track);

	// ── Interface (interface.cpp) ───────────────────────────────────────
	void BuildInterface();
	void UpdatePanels();
	[[nodiscard]] uint64_t RootKey();
	[[nodiscard]] uint64_t PanelKey(std::string_view id);
	[[nodiscard]] ui::WidgetBuilder MakePanel(std::string_view id);
	[[nodiscard]] std::vector<ui::MenuItem> LanguageItems();
	[[nodiscard]] ui::WidgetBuilder MakeMenus();
	[[nodiscard]] ui::WidgetBuilder MakeTransport();
	[[nodiscard]] ui::WidgetBuilder MakeProjectTabs();
	[[nodiscard]] ui::WidgetBuilder MakeStatus();
	[[nodiscard]] ui::WidgetBuilder MakeDialog();
	[[nodiscard]] ui::DockState DefaultDock() const;
	void ApplyTheme();
	void SetLanguage(const std::string &code);
	void ShowDialog(Dialog dialog);
	void AskName(std::string_view titleKey, std::string initial, std::function<void(const std::string &)> done);
	/// Message discret dans la barre d'état (jamais de son, jamais de fenêtre).
	void Say(std::string text, bool warning = false);
	void SaveSettings();
	void ShowPanel(std::string_view id);
	/// Panneau sous le dernier clic : destinataire de Copier, Coller, Tout sélectionner…
	[[nodiscard]] std::string_view FocusPanel() const noexcept { return m_focusPanel; }

	// ── Panneaux (un fichier chacun) ────────────────────────────────────
	[[nodiscard]] ui::WidgetBuilder MakeSong();
	[[nodiscard]] ui::WidgetBuilder MakeTrackHeader(const Track &track, float height);
	[[nodiscard]] std::vector<ui::MenuItem> TrackMenu(const Track &track);
	[[nodiscard]] std::vector<ui::MenuItem> AddTrackMenu(Place place);
	void PaintClip(Editor &e, sdl3::Canvas &c, const sdl3::FRect &body, const ui::ClipItem &item);
	[[nodiscard]] ui::WidgetBuilder MakeBeat();
	[[nodiscard]] ui::WidgetBuilder MakeRoll();
	[[nodiscard]] ui::WidgetBuilder MakeAutomation();
	[[nodiscard]] ui::WidgetBuilder MakeMixer();
	[[nodiscard]] ui::WidgetBuilder MakeStrip(const ChannelState &channel, size_t index);
	[[nodiscard]] ui::WidgetBuilder MakeBrowser();
	[[nodiscard]] ui::WidgetBuilder MakeInspector();
	[[nodiscard]] ui::WidgetBuilder InspectTrack(const Track &track);
	[[nodiscard]] ui::WidgetBuilder InspectInstrument(const Track &track);
	[[nodiscard]] ui::WidgetBuilder InspectClip(const Track &track, const Clip &clip);
	[[nodiscard]] ui::WidgetBuilder InspectChannel(const ChannelState &channel);
	[[nodiscard]] ui::WidgetBuilder MakeAnalysis();
	/// Effets proposés, un sous-menu par famille ; choisir ajoute au canal.
	[[nodiscard]] std::vector<ui::MenuItem> EffectMenu(Id channel);

	// ── Plugins (plugins_view.cpp) ──────────────────────────────────────
	void StartPlugins();
	/// À chaque image : suit compilations et rechargements ; les projets ouverts en profitent aussitôt.
	void UpdatePlugins(double seconds);
	void ApplyPlugins();
	void SelectPlugin(const std::string &id);
	void OpenPluginFile(const std::string &file);
	bool SavePluginFile();
	void BuildPlugins(std::vector<std::string> ids, bool test);
	void CreatePlugin(bool instrument);
	[[nodiscard]] ui::WidgetBuilder MakePlugins();
	[[nodiscard]] ui::WidgetBuilder PluginDetails(const Plugin &plugin);
	[[nodiscard]] ui::WidgetBuilder PluginCode(const Plugin &plugin);
	[[nodiscard]] ui::WidgetBuilder PluginLog();

	// ── Requêtes JSON (remote.cpp, remote_song.cpp) ─────────────────────
	/// Prépare les méthodes ; la socket ne s'ouvre qu'à la demande (`SetRemote`, `--remote`).
	void SetupRemote();
	void SetRemote(bool on);
	void RemoteDocuments(remote::Api &api);
	void RemoteInterface(remote::Api &api);
	void RemoteTransport(remote::Api &api);
	void RemoteCatalog(remote::Api &api);
	void RemoteTracks(remote::Api &api);
	void RemoteClips(remote::Api &api);
	void RemoteParams(remote::Api &api);
	void RemoteMixer(remote::Api &api);
	/// Change le projet courant en une étape d'annulation ; en cas d'erreur, il redevient ce qu'il était.
	remote::Outcome RemoteEdit(std::string_view label, const std::function<remote::Outcome(Project &)> &change);
	[[nodiscard]] remote::Json RemoteDocument(size_t index);
	[[nodiscard]] remote::Json RemoteState();
	[[nodiscard]] remote::Json RemoteTransportState();
	[[nodiscard]] remote::Json RemoteParam(const Target &target, bool info);
	/// Instrument demandé par « preset », « instrument » ou « soundfont », et ses réglages « params ».
	struct RemoteVoice {
		InstrumentState state;
		std::string name;
		std::filesystem::path font; ///< banque à lire ; vide : aucune
		size_t program = 0;
	};
	[[nodiscard]] Result<RemoteVoice, remote::Error> FindVoice(const remote::Args &a);
	remote::Task RemoteOpen(std::filesystem::path path);
	remote::Task RemoteSave(std::filesystem::path path, bool overwrite);
	remote::Task RemoteExport(ExportOptions options, bool overwrite);
	remote::Task RemoteImport(std::filesystem::path path);
	remote::Task RemotePrograms(std::filesystem::path path);
	remote::Task RemoteWithProgram(RemoteVoice voice, std::string_view label, std::function<remote::Outcome(Project &, const RemoteVoice &)> change);
	/// Laisse passer quelques images, puis rend `reply()`.
	remote::Task RemoteAfter(int frames, std::function<remote::Json()> reply);

	// ── Briques communes ────────────────────────────────────────────────
	[[nodiscard]] ui::WidgetBuilder Tool(Icon icon, std::string_view tooltipKey, std::function<void()> run) const;
	[[nodiscard]] ui::WidgetBuilder ActionButton(Icon icon, std::string_view action);
	[[nodiscard]] ui::WidgetBuilder SnapBox(ui::TimeAxis &axis, std::string id);
	[[nodiscard]] ui::WidgetBuilder ZoomButtons(ui::TimeAxis &axis, std::string_view panel);
	[[nodiscard]] ui::WidgetBuilder ColorMenu(std::string_view current, std::function<void(std::string_view)> pick) const;
	[[nodiscard]] sdl3::Color NamedColor(std::string_view name) const;

	LaunchOptions m_options;
	Settings m_settings;
	std::shared_ptr<Inbox> m_inbox = std::make_shared<Inbox>();
	Option<sdl3::MixerContext> m_decoders;

	// Audio
	std::unique_ptr<audio::Engine> m_engine; ///< déclaré avant la sortie, détruit après elle
	AudioOutput m_output;
	AudioInput m_input;
	std::string m_outputError;
	uint64_t m_publishedRevision = 0, m_publishedSerial = 0;
	PlayScope m_publishedScope;
	bool m_wasPlaying = false;
	std::array<uint8_t, 128> m_held{};			 ///< touches jouées à la main
	std::array<int, 40> m_typed{};				 ///< touche MIDI tenue par chaque touche du clavier (-1 : aucune)
	int m_octave = 4;
	double m_auditionOff = -1.0; ///< fin de la note d'écoute (temps de l'application)
	int m_auditionKey = 60;
	std::string m_auditionId;
	double m_time = 0.0;

	// Enregistrement
	struct Take {
		int key = 60;
		double start = 0.0, end = -1.0;
		float velocity = 0.8f;
	};
	bool m_recording = false;
	Id m_recordTrack = 0;
	double m_recordStart = 0.0;
	std::vector<Take> m_takes;

	// Projets
	std::vector<std::unique_ptr<Editor>> m_editors;
	size_t m_current = 0;
	uint64_t m_nextSerial = 1;
	Clipboard m_clipboard;
	Target m_pending; ///< réglage en cours de geste, validé au relâchement

	// Interface
	std::unique_ptr<ui::Ui> m_ui;
	std::unique_ptr<remote::AppService> m_service;
	ui::DockView m_dock;
	ui::KeyMap m_keymap;
	std::vector<Action> m_actions;
	std::map<std::string, uint64_t, std::less<>> m_panelKeys;
	uint64_t m_structure = 1; ///< augmente quand l'arbre entier doit être reconstruit
	std::string m_focusPanel = "song";
	std::string m_message;
	bool m_messageWarning = false;
	double m_messageUntil = 0.0;
	std::string m_title;
	std::string m_nextLanguage, m_nextTheme;
	bool m_languageWasOpen = false; ///< liste des langues ouverte quand le bouton a été enfoncé
	bool m_savedOnce = false;

	Dialog m_dialog = Dialog::None;
	ui::EntryModel m_entry; ///< valeur tapée au clavier
	std::string m_nameTitle, m_nameText;
	std::function<void(const std::string &)> m_nameDone;
	size_t m_closing = 0;
	bool m_quitting = false;
	std::string m_capturing; ///< action dont on attend le nouveau raccourci

	// Export
	ExportOptions m_export;
	int m_exportFormat = 1, m_exportRate = 1, m_exportRange = 0;
	std::stop_source m_exportStop;
	std::shared_ptr<std::atomic<float>> m_exportProgress;

	// Navigateur
	std::string m_search;
	std::vector<Preset> m_userPresets, m_pluginPresets;
	uint64_t m_libraryVersion = 1;
	std::vector<std::filesystem::path> m_folders, m_files;
	void ReadFolder(const std::filesystem::path &folder);
	std::vector<SoundFontFile> m_soundFonts;
	std::string m_openFont;				   ///< banque dépliée dans le navigateur
	std::pair<std::string, Sample> m_program; ///< dernier programme lu, par « rang:banque »

	// Plugins
	std::unique_ptr<PluginHost> m_plugins;
	uint64_t m_pluginTypes = 0; ///< empreinte des bibliothèques en service
	bool m_pluginBuilding = false;
	std::string m_plugin;		///< plugin choisi dans le panneau
	int m_pluginTab = 0;		///< 0 : fiche, 1 : code, 2 : journal
	std::string m_pluginFile, m_pluginCode, m_pluginSaved; ///< fichier ouvert, texte édité, texte du disque
	std::string m_pluginLog;
	uint64_t m_pluginLogRevision = 0;
	int m_pluginErrorLine = 0;

	// Analyse
	Id m_analysisChannel = kMaster;
	std::vector<float> m_tapLeft, m_tapRight;
	std::vector<float> m_spectrum; ///< lissé, en dB

	// Outils des éditeurs
	bool m_ghosts = true;
	float m_velocity = 0.8f;
};

/// Texte traduit (copie : la langue peut changer pendant la vie du widget).
[[nodiscard]] inline std::string T(std::string_view key) { return std::string(ui::Tr(key)); }
[[nodiscard]] constexpr char32_t Glyph(ui::icons::MaterialIcons icon) { return ui::icons::Codepoint(icon); }

} // namespace daw
