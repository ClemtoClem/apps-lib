// Définitions de mute/app/mute_app.hpp : enchaînement des écrans, commandes du joueur, son et image.
#include "mute/app/mute_app.hpp"

#include "mute/core/save.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <optional>

#include <i18n/i18n.hpp>
#include <remote_ui/service.hpp>
#include <sdl3/core/misc.hpp>
#include <sdl3/input/input.hpp>
#include <sdl3/io/net.hpp>

#include "mute/app/dedicated.hpp"
#include "mute/app/hud.hpp"
#include "mute/app/input.hpp"
#include <sdl3/input/gamepad_store.hpp>

#include "mute/app/match.hpp"
#include "mute/app/screens.hpp"
#include "mute/app/style.hpp"
#include "mute/audio/microphone.hpp"
#include "mute/audio/sound_engine.hpp"
#include "mute/audio/world_audio.hpp"
#include "mute/render/world_view.hpp"

namespace mute {

namespace {

constexpr float kShotSeconds = 15.f;	///< plan du décor de l'accueil
constexpr float kReportDelay = 2.4f;	///< fin de mission → bilan
constexpr float kFadeSeconds = 0.9f;
constexpr float kJoinSeconds = 8.f;
constexpr float kArmMargin = 0.18f;		///< entre la caméra et le mur (m)
constexpr float kArmHides = 0.75f;		///< perche plus courte : la caméra repasse dans les yeux (m)
constexpr uint16_t kLoopbackVoice = 0xfffe;

uint64_t NowMs() { return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); }
std::string T(std::string_view key) { return std::string(i18n::Tr(key)); }

/// Adresse à donner aux invités : la première du réseau privé, sinon n'importe laquelle.
std::string LocalAddress() {
	std::string best = "127.0.0.1";
	for (const sdl3::IpAddress &a : sdl3::IpAddress::LocalAddresses()) {
		const std::string text(a.ToString().CStr());
		if (text.find(':') != std::string::npos || text.starts_with("127."))
			continue;
		if (text.starts_with("192.168.") || text.starts_with("10."))
			return text;
		best = text;
	}
	return best;
}

PadRawState ReadRawPadState(const sdl3::Gamepad &pad) {
	PadRawState raw;
	const int buttons = std::max(0, pad.RawButtonCount());
	const int axes = std::max(0, pad.RawAxisCount());
	const int hats = std::max(0, pad.RawHatCount());
	raw.buttons.resize(size_t(buttons));
	raw.axes.resize(size_t(axes));
	raw.hats.resize(size_t(hats));
	for (int i = 0; i < buttons; ++i)
		raw.buttons[size_t(i)] = pad.RawButton(i);
	for (int i = 0; i < axes; ++i)
		raw.axes[size_t(i)] = pad.RawAxis(i);
	for (int i = 0; i < hats; ++i)
		raw.hats[size_t(i)] = pad.RawHat(i);
	return raw;
}

/// Regard et déplacements du joueur.
struct Controls {
	float yaw = 0.f, pitch = 0.f;
	bool lamp = true, crouched = false;
	bool inside = false; ///< caché dans un meuble à l'image précédente
	uint8_t slot = 0;	 ///< dernier emplacement 1 à 4 sélectionné
	bool slotPulse = false; ///< une touche 1 à 4 vient d'être pressée
};

/// Tenue automatique des commandes (pilotage JSON).
struct Autopilot {
	PlayerSimInput input;
	float left = 0.f;
};

} // namespace

/// Point de vue (F3) : par les yeux du robot, derrière son épaule, ou face à lui.
enum class Viewpoint : uint8_t { Eyes, Back, Front, Count };

struct MuteApp::Impl {
	MuteApp &app;
	LaunchOptions options;
	std::string storedNickname; ///< pseudo des réglages, avant `--name`
	Shell shell;
	Hud hud;
	SoundEngine sound;
	WorldAudio worldAudio{sound};
	Microphone mic;
	VoiceSender sender;
	std::optional<sdl3::NetContext> net;
	std::unique_ptr<WorldView> view;
	sdl3::RenderTarget3D target;
	std::unique_ptr<ui::Ui> menuUi, hudUi;
	std::unique_ptr<Match> match;
	std::unique_ptr<DedicatedServer> server;
	std::unique_ptr<net::lan::Scanner> scanner;
	std::unique_ptr<remote::AppService> service;

	// Décor de l'accueil
	MissionSimulation backdrop;
	std::vector<int> shots;
	float shotTime = 0.f;
	size_t shot = 0;

	Controls controls;
	Autopilot autopilot;
	int bootFrames = 0;
	bool booted = false, buildPending = false;
	std::optional<std::pair<MissionSetup, int>> built; ///< niveau que montre `view`, et sa qualité
	Page settingsFrom = Page::Main;
	bool readyBeforeMission = false;
	uint32_t seenRevision = 0;
	size_t seenMembers = 0;
	float missionTimer = 0.f, saveTimer = 0.f, joinTimer = 0.f, endTimer = 0.f, noticeTimer = 0.f;
	bool missionDirty = false, grabbed = false;
	InputMapper input;
	std::unique_ptr<sdl3::Gamepad> gamepad;
	sdl3::GamepadStore gamepadStore; ///< registre partagé des manettes (GUID -> profils)
	std::string gamepadProfileGuid; ///< référence de la manette dont le profil est actif
	PadBindingTracker padTracker;   ///< détection des entrées brutes pour le mapping SDL
	bool padRemapSession = false;
	int padRemapTrackedStep = -1;
	std::string padRemapMapping, padRemapOriginalMapping; ///< mapping SDL en cours / d'origine
	float gamepadScan = 0.f;
	std::array<bool, kPadElementCount> padPrev{};
	bool inputCaptured = false;
	bool blockMenuGamepad = false;
	float fade = 0.f;  ///< 1 : noir
	float eye = kEyeHeight, bob = 0.f, roll = 0.f;
	sdl3::Camera3D camera;
	sdl3::Camera3D head; ///< les yeux et les oreilles du robot, quel que soit le point de vue
	Viewpoint viewpoint = Viewpoint::Eyes;
	bool adopt = false; ///< le salon attend le premier mode personnalisé : il le prendra dès son enregistrement
	float arm = 0.f; ///< recul actuel de la caméra (m)
	[[nodiscard]] bool ShowsSelf() const { return viewpoint != Viewpoint::Eyes && arm > kArmHides; }

	explicit Impl(MuteApp &a) : app(a) {}

	void Boot();
	[[nodiscard]] MatchOptions OptionsOf() const;
	void Say(std::string text, bool bad = true);
	void Go(Page page);
	void Execute(const Command &c);
	void Begin(std::unique_ptr<Match> next, Page page);
	void Leave(std::string why = {});
	/// Vrai si un mode de difficulté attend d'être enregistré : `next` est alors mis en attente.
	bool Unsaved(const Command &next);
	bool SaveMode();
	void Follow(float dt);
	void FollowMatch(float dt);
	void EnterLobby();
	void EnsureLevel(const MissionSimulation &sim);
	void Backdrop(const MissionSetup &setup);
	void AimShot();
	void ReadControls(float dt);
	void UpdateGamepad(float dt);
	void UpdateInput(float dt);
	void Speak(uint64_t now);
	void Listen(float dt);
	void Frame(float dt);
	void ServerNews();
	void SetupRemote();
	[[nodiscard]] bool InMission() const { return match && match->Started() && !match->Travelling(); }
	/// Enregistre les réglages ; un pseudo donné par `--name` ne vaut que pour ce lancement.
	void SaveSettings() {
		Settings kept = shell.settings;
		if (!options.nickname.empty() && kept.nickname == options.nickname)
			kept.nickname = storedNickname;
		(void)kept.Save();
		if (!gamepadProfileGuid.empty()) {
			const sdl3::Guid guid = sdl3::Guid::FromString(String(gamepadProfileGuid));
			(void)gamepadStore.SetProfile(guid, "mute", GamepadProfileToJson(kept.controls));
		}
	}
	[[nodiscard]] bool OverGame() const { return shell.page == Page::Game || shell.page == Page::Pause || (shell.page == Page::Settings && settingsFrom == Page::Pause); }
	[[nodiscard]] bool Playing() const { return shell.page == Page::Game && match && match->Sim().MissionActive(); }
	void Grab(bool on);
};

// ── Démarrage ────────────────────────────────────────────────────────────────

MuteApp::MuteApp(LaunchOptions options) : m_impl(std::make_unique<Impl>(*this)) { m_impl->options = std::move(options); }
MuteApp::~MuteApp() = default;

bool MuteApp::OnInit() {
	Impl &im = *m_impl;
	Shell &s = im.shell;
	s.settings = Settings::Load();
	im.storedNickname = s.settings.nickname;
	if (!im.options.nickname.empty())
		s.settings.nickname = im.options.nickname;
	const auto language = i18n::Setup({.appName = "mute", .source = "fr", .fallback = "en", .language = im.options.language.empty() ? s.settings.language : im.options.language});
	if (language.ok)
		s.settings.language = language.language;
	s.modes.library = ModeLibrary(ModeLibrary::DefaultFile());
	s.modes.library.Load();
	s.joinAddress = s.settings.serverAddress;
	s.joinPort = std::to_string(s.settings.tcpPort);
	s.mission = im.options.mission;
	if (!im.options.missionChosen) {
		s.mission.map = MapId::Mall;
		s.mission.seed = uint32_t(Dice(NowMs()).Next());
	}
	im.menuUi = style::MakeUi(Ui(), Window().GetId());
	im.hudUi = style::MakeUi(Ui(), Window().GetId());
	im.hudUi->SetBlocked(true); // jamais cliqué : la souris vise le monde
	if (s.settings.fullscreen)
		(void)Window().SetFullscreen(true);
	if (auto net = sdl3::NetContext::Create(); net.IsOk())
		im.net.emplace(std::move(net.Value()));
	im.sound.ApplySettings(s.settings);
	(void)im.sound.Open();
	im.sender.Configure(48000, net::audio::kDefaultFrameSamples, s.settings.voiceBitrateKbps > 64 ? net::audio::VoiceCodec::Pcm16 : net::audio::VoiceCodec::AdpcmIma);
	if (im.options.remote)
		im.SetupRemote();
	return true;
}

/// Chargement, une fois l'écran d'attente affiché.
void MuteApp::Impl::Boot() {
	booted = true;
	std::string error;
	view = app.Gpu() ? WorldView::Create(*app.Gpu(), &error) : nullptr;
	if (!view) {
		shell.notice = i18n::Fmt("mute.boot.failed", error);
		return;
	}
	Execute({Command::Kind::OpenMicrophone, 0, {}});
	using Start = LaunchOptions::Start;
	const Start start = options.start;
	if (!options.loadPath.empty()) {
		Execute({Command::Kind::ResumeSave, 0, options.loadPath});
		return;
	}
	if (start != Start::Solo)
		{
		MissionSetup scene;
		scene.map = MapId::Mall;
		scene.seed = 1207u;
		Backdrop(scene);
	}
	Go(Page::Main);
	fade = 1.f;
	if (start == Start::Solo) {
		Execute({Command::Kind::Solo, 0, {}});
		(void)match->Start();
		(void)match->Arrive();
	} else if (start == Start::Host) {
		Execute({Command::Kind::Host, 0, {}});
	} else if (start == Start::Connect) {
		Execute({Command::Kind::Connect, int(options.connectPort), options.connectAddress});
	}
}

MatchOptions MuteApp::Impl::OptionsOf() const {
	const Settings &s = shell.settings;
	MatchOptions o;
	o.nickname = s.nickname.empty() ? "Unite-07" : s.nickname;
	o.mission = shell.mission;
	o.tcpPort = s.tcpPort;
	o.udpPort = s.udpPort;
	o.maxPlayers = s.maxPlayers;
	o.jitterPackets = s.jitterPackets;
	o.voiceBitrateKbps = s.voiceBitrateKbps;
	return o;
}

// ── Écrans ───────────────────────────────────────────────────────────────────

void MuteApp::Impl::Say(std::string text, bool bad) {
	shell.notice = std::move(text);
	shell.noticeBad = bad;
	noticeTimer = 6.f;
}

void MuteApp::Impl::Go(Page page) {
	if (page != Page::Join)
		scanner.reset();
	shell.page = page;
	shell.asking.reset();
	adopt = false;
	if (menuUi)
		menuUi->ClearFocus();
	if (page == Page::Main || page == Page::Join || page == Page::Server || page == Page::Credits || (page == Page::Modes && !match) || (page == Page::Settings && settingsFrom == Page::Main))
		sound.SetScene(Scene::Menu);
	else if (page == Page::Lobby)
		sound.SetScene(match && match->Mode() == GameMode::Solo ? Scene::Menu : Scene::Lobby);
}

void MuteApp::Impl::Grab(bool on) {
	on = on && !options.remote;
	if (on == grabbed)
		return;
	grabbed = on;
	(void)sdl3::mouse::SetRelative(app.Window().Get(), on);
}

void MuteApp::Impl::Begin(std::unique_ptr<Match> next, Page page) {
	match = std::move(next);
	shell.mode = match->Mode();
	shell.members.clear();
	shell.chat.clear();
	shell.address.clear();
	shell.notice.clear();
	seenRevision = 0;
	seenMembers = 0;
	readyBeforeMission = false;
	sender.Reset();
	sender.SetSender(match->Self());
	if (match->Mode() == GameMode::Host)
		shell.address = LocalAddress() + ":" + std::to_string(match->Port());
	Go(page);
}

void MuteApp::Impl::Leave(std::string why) {
	const bool joining = shell.joining;
	match.reset();
	shell.joining = false;
	shell.mode = GameMode::Solo;
	shell.address.clear();
	worldAudio.Reset();
	Grab(false);
	if (built && (backdrop.Setup().map != built->first.map || backdrop.Setup().mapSize != built->first.mapSize || backdrop.Setup().seed != built->first.seed))
		Backdrop(built->first); // l'accueil montre le dernier lieu visité, déjà construit
	Go(joining ? Page::Join : Page::Main);
	if (!why.empty())
		Say(std::move(why));
	else
		shell.notice.clear();
}

bool MuteApp::Impl::Unsaved(const Command &next) {
	if (!shell.modes.Dirty())
		return false;
	shell.asking = next;
	return true;
}

bool MuteApp::Impl::SaveMode() {
	Shell &s = shell;
	const std::string before = s.modes.Chosen() >= kPresets ? s.modes.library.All()[size_t(s.modes.Chosen() - kPresets)].name : std::string();
	if (!s.modes.Save()) {
		Say(T("mute.modes.failed"));
		return false;
	}
	Say(i18n::Fmt("mute.modes.saved", s.modes.draft.name), false);
	// Le salon jouait déjà ce mode : il suit.
	if (match && s.Leads() && (std::exchange(adopt, false) || (s.mission.difficulty == Difficulty::Custom && s.mission.custom.name == before))) {
		s.modes.Apply(s.mission);
		Execute({Command::Kind::SetMission, 0, {}});
	}
	return true;
}

void MuteApp::Impl::Execute(const Command &c) {
	using Kind = Command::Kind;
	Shell &s = shell;
	switch (c.kind) {
	case Kind::Solo:
		s.mission.quota = 0;
		Begin(Match::Solo(OptionsOf()), Page::Lobby);
		break;
	case Kind::SaveGame:
		if (match && match->Save(DefaultSavePath().string()))
			Say(T("mute.pause.saved"), false);
		else
			Say(T("mute.pause.save.failed"));
		break;
	case Kind::ResumeSave: {
		if (match)
			break;
		const std::string path = c.text.empty() ? DefaultSavePath().string() : c.text;
		SavedGameData info;
		const bool multiplayer = ReadSave(path, info) && info.info.multiplayer;
		auto resumed = multiplayer ? Match::ResumeHost(OptionsOf(), path) : Match::ResumeSolo(OptionsOf(), path);
		if (resumed.IsError()) {
			Say(resumed.Error());
			break;
		}
		Begin(std::move(resumed.Value()), multiplayer ? Page::Lobby : Page::Transit);
		break;
	}
	case Kind::Host: {
		auto started = Match::Host(OptionsOf());
		if (started.IsError())
			Say(i18n::Fmt("mute.error.host", s.settings.tcpPort, started.Error()));
		else
			Begin(std::move(started.Value()), Page::Lobby);
		break;
	}
	case Kind::OpenJoin:
		s.games.clear();
		s.notice.clear();
		Go(Page::Join);
		if (auto opened = net::lan::Scanner::Open(kLanApp); opened.IsOk())
			scanner = std::move(opened.Value());
		else
			Say(T("mute.error.scan"));
		break;
	case Kind::Connect: {
		MatchOptions o = OptionsOf();
		o.address = c.text.empty() ? s.joinAddress : c.text;
		if (c.value > 0)
			o.tcpPort = uint16_t(c.value);
		if (o.address.empty()) {
			Say(T("mute.error.address"));
			break;
		}
		auto started = Match::Connect(o);
		if (started.IsError()) {
			if (s.page != Page::Join)
				Execute({Kind::OpenJoin, 0, {}});
			Say(i18n::Fmt("mute.error.connect", o.address, started.Error()));
			break;
		}
		s.settings.serverAddress = s.joinAddress = o.address;
		s.joinPort = std::to_string(o.tcpPort);
		saveTimer = 0.5f;
		Begin(std::move(started.Value()), Page::Join);
		s.joining = true;
		joinTimer = kJoinSeconds;
		break;
	}
	case Kind::OpenServer:
		s.notice.clear();
		Go(Page::Server);
		break;
	case Kind::OpenSettings:
		settingsFrom = s.page == Page::Pause ? Page::Pause : Page::Main;
		s.microphones = Microphone::Devices();
		s.notice.clear();
		Go(Page::Settings);
		break;
	case Kind::OpenCredits: Go(Page::Credits); break;
	case Kind::Quit: app.RequestQuit(); break;
	case Kind::Back:
		if (s.page == Page::Modes) {
			if (Unsaved(c))
				break;
			Go(match ? Page::Lobby : Page::Main);
		} else if (s.page == Page::Settings) {
			SaveSettings();
			Go(settingsFrom);
		} else if (match) {
			Leave();
		} else {
			Go(Page::Main);
		}
		break;
	case Kind::SetMission:
		missionDirty = true;
		missionTimer = 0.12f; // une molette sur le quota ne reconstruit pas le lieu à chaque cran
		break;
	case Kind::Launch:
		if (missionDirty) {
			missionDirty = false;
			(void)match->SetMission(s.mission);
		}
		if (!match || !match->Start())
			Say(T("mute.error.launch"));
		break;
	case Kind::Arrive: (void)match->Arrive(); break;
	case Kind::ToggleReady:
		readyBeforeMission = !readyBeforeMission;
		match->SetReady(readyBeforeMission);
		break;
	case Kind::Chat: match->SendChat(c.text); break;
	case Kind::Kick: match->Kick(uint16_t(c.value)); break;
	case Kind::CopyAddress:
		if (sdl3::clipboard::SetText(String(s.address)))
			Say(i18n::Fmt("mute.say.copied", s.address), false);
		break;
	case Kind::Resume:
		Go(Page::Game);
		break;
	case Kind::Abandon:
		if (match && match->ToLobby(match->Sim().Setup()))
			EnterLobby();
		break;
	case Kind::Leave: Leave(); break;
	case Kind::Replay:
		if (!match)
			break;
		s.mission = match->Sim().Setup();
		if (c.value == 1)
			s.mission = NextMission(s.mission, false, match->Outcome().success != 0);
		if (match->ToLobby(s.mission)) {
			EnterLobby();
			if (c.value == 0)
				(void)match->Start();
		}
		break;
	case Kind::StartServer: {
		DedicatedOptions o;
		o.name = s.settings.nickname;
		o.tcpPort = s.settings.tcpPort;
		o.udpPort = s.settings.udpPort;
		o.maxPlayers = uint16_t(s.settings.maxPlayers);
		o.mission = s.mission;
		o.rotate = true;
		auto started = DedicatedServer::Start(o);
		if (started.IsError()) {
			Say(i18n::Fmt("mute.error.host", o.tcpPort, started.Error()));
			break;
		}
		server = std::move(started.Value());
		s.serverLog.clear();
		s.serverRunning = true;
		s.address = LocalAddress() + ":" + std::to_string(server->Host().TcpPort());
		break;
	}
	case Kind::StopServer:
		server.reset();
		s.serverRunning = false;
		s.serverLog.push_back(T("mute.server.stopped"));
		s.address.clear();
		break;
	case Kind::Controls:
		input.Reset();
		saveTimer = 1.f;
		break;
	case Kind::GamepadRefresh:
		gamepad.reset();
		gamepadScan = 0.f;
		UpdateGamepad(0.5f);
		if (gamepad)
			(void)gamepad->Rumble(0x8000, 0x4000, 140);
		Say(shell.gamepadConnected ? i18n::Fmt("mute.controls.gamepad.connected", shell.gamepadName) : T("mute.controls.gamepad.none"), false);
		break;
	case Kind::Settings:
		input.Reset();
		sound.ApplySettings(s.settings);
		sender.Configure(48000, net::audio::kDefaultFrameSamples, s.settings.voiceBitrateKbps > 64 ? net::audio::VoiceCodec::Pcm16 : net::audio::VoiceCodec::AdpcmIma);
		if (match)
			sender.SetSender(match->Self());
		(void)app.Window().SetFullscreen(s.settings.fullscreen);
		saveTimer = 1.f;
		break;
	case Kind::OpenMicrophone:
		mic.Close();
		if (s.settings.micEnabled)
			(void)mic.Open(s.settings);
		s.micOpen = mic.IsOpen();
		s.micError = mic.Error();
		saveTimer = 1.f;
		break;
	case Kind::OpenModes:
		s.modesFrom = s.page == Page::Lobby ? Page::Lobby : Page::Main;
		s.notice.clear();
		s.modes.Open(s.modesFrom == Page::Lobby ? s.mission : MissionSetup{});
		Go(Page::Modes);
		break;
	case Kind::PickMode:
		if (c.value != s.modes.Chosen() && !Unsaved(c))
			s.modes.Show(c.value);
		break;
	case Kind::NewMode:
		if (Unsaved(c))
			break;
		s.modes.Show(int(Difficulty::Standard));
		s.modes.Duplicate(T("mute.modes.new.name"));
		break;
	case Kind::CopyMode: {
		if (Unsaved(c))
			break;
		const int from = s.modes.Chosen();
		s.modes.Duplicate(from >= 0 && from < kPresets ? i18n::Fmt("mute.modes.copy.of", T(std::string("mute.difficulty.") + DifficultyName(Difficulty(from)))) : s.modes.draft.name);
		break;
	}
	case Kind::SaveMode: (void)SaveMode(); break;
	case Kind::RevertMode: s.modes.Revert(); break;
	case Kind::DeleteMode: s.asking = c; break;
	case Kind::PlayMode:
		if (s.modes.Dirty() && !SaveMode())
			break;
		s.modes.Apply(s.mission);
		Execute({Kind::SetMission, 0, {}});
		Go(match ? Page::Lobby : Page::Main);
		break;
	case Kind::ChooseCustom: {
		const std::vector<CustomMode> &all = s.modes.library.All();
		if (all.empty()) { // rien à choisir : on en crée un
			Execute({Kind::OpenModes, 0, {}});
			Execute({Kind::NewMode, 0, {}});
			adopt = true;
			break;
		}
		s.mission.difficulty = Difficulty::Custom;
		s.mission.custom = all[std::min(size_t(std::max(0, c.value)), all.size() - 1)];
		Execute({Kind::SetMission, 0, {}});
		break;
	}
	case Kind::Stay: s.asking.reset(); break;
	case Kind::KeepChanges:
	case Kind::DropChanges: {
		const std::optional<Command> next = std::exchange(s.asking, {});
		if (!next)
			break;
		if (next->kind == Kind::DeleteMode) {
			const std::string name = s.modes.library.All()[size_t(s.modes.Chosen() - kPresets)].name;
			if (s.modes.Remove())
				Say(i18n::Fmt("mute.modes.deleted", name), false);
			else
				Say(T("mute.modes.failed"));
			break;
		}
		if (c.kind == Kind::DropChanges)
			s.modes.Revert();
		else if (!SaveMode())
			break;
		Execute(*next);
		break;
	}
	case Kind::Language:
		if (i18n::LoadLanguage(c.text, i18n::LanguageDirectory()))
			s.settings.language = c.text;
		saveTimer = 1.f;
		break;
	}
	if (c.kind != Kind::SetMission && c.kind != Kind::Settings && c.kind != Kind::Chat)
		sound.PlayLocal(c.kind == Kind::Launch || c.kind == Kind::Resume || c.kind == Kind::ToggleReady ? SoundId::UiConfirm : SoundId::UiMove, 0.35f);
}

// ── Suivi de la partie ───────────────────────────────────────────────────────

void MuteApp::Impl::EnterLobby() {
	worldAudio.Reset();
	shell.mission = match->Sim().Setup();
	seenRevision = 0;
	readyBeforeMission = false;
	if (match->Mode() == GameMode::Client)
		match->SetReady(false);
	Go(Page::Lobby);
}

/// Construit le décor du lieu, sauf s'il est déjà là.
void MuteApp::Impl::EnsureLevel(const MissionSimulation &sim) {
	const MissionSetup setup = sim.Setup();
	const int quality = shell.settings.quality;
	if (!view || (built && built->first.map == setup.map && built->first.mapSize == setup.mapSize && built->first.seed == setup.seed && built->second == quality))
		return;
	view->Build(sim.Level(), quality);
	built = {setup, quality};
}

void MuteApp::Impl::FollowMatch(float dt) {
	Shell &s = shell;
	Match &m = *match;
	if (s.joining) {
		joinTimer -= dt;
		if (m.State() == Match::Link::Joining && joinTimer <= 0.f)
			return Leave(T("mute.error.timeout"));
	}
	if (m.State() == Match::Link::Rejected)
		return Leave(i18n::Fmt("mute.error.rejected", m.Error()));
	if (m.State() == Match::Link::Lost)
		return Leave(m.Error().empty() ? T("mute.error.lost") : i18n::Fmt("mute.error.lost.why", m.Error()));
	if (m.State() == Match::Link::Joining)
		return;
	if (s.joining) {
		s.joining = false;
		sender.SetSender(m.Self());
		EnterLobby();
	}
	const MissionSimulation &sim = m.Sim();
	s.self = m.Self();
	s.missionState = sim.Mission();
	s.maxPlayers = m.MaxPlayers();
	s.members = m.Roster();
	if (s.members.size() > seenMembers && seenMembers > 0 && s.page == Page::Lobby)
		sound.PlayStinger(Stinger::Join);
	seenMembers = s.members.size();
	for (const ChatLine &line : m.TakeChat()) {
		std::string who = "?";
		for (const Member &x : s.members)
			if (x.id == line.playerId)
				who = x.name;
		s.chat.push_back(who + " : " + line.text);
		if (s.chat.size() > 60)
			s.chat.erase(s.chat.begin());
	}
	if (missionDirty && (missionTimer -= dt) <= 0.f) {
		missionDirty = false;
		(void)m.SetMission(s.mission);
	}
	if (!missionDirty && sim.LevelRevision() != seenRevision) {
		seenRevision = sim.LevelRevision();
		s.SetPlan(sim.Level());
		s.mission = sim.Setup();
	}
	if (m.Mode() == GameMode::Client && !m.Started())
		s.mission.quota = sim.Mission().quota;

	const bool onGround = OverGame() || s.page == Page::Report;
	if (!m.Started()) {
		if (onGround || s.page == Page::Transit) // l'hôte ramène tout le monde au salon
			EnterLobby();
		return;
	}
	if (m.Travelling()) {
		if (s.page != Page::Transit) {
			if (onGround)
				worldAudio.Reset();
			s.mission = sim.Setup();
			Go(Page::Transit);
			sound.PlayStinger(Stinger::Launch);
			sound.SetScene(Scene::Transit);
			fade = 1.f;
			buildPending = true; // pendant que l'écran est noir
			bootFrames = 0;
		}
		return;
	}
	if (m.Ended()) {
		if (s.page == Page::Report)
			return;
		if (endTimer == 0.f) {
			sound.SetScene(m.Outcome().success != 0 ? Scene::Won : Scene::Lost);
			fade = 0.f;
		}
		endTimer += dt;
		if (endTimer >= kReportDelay) {
			s.result = m.Outcome();
			s.mission = sim.Setup();
			worldAudio.Reset();
			Go(Page::Report);
		}
		return;
	}
	endTimer = 0.f;
	if (!onGround || s.page == Page::Report) { // arrivée
		EnsureLevel(sim);
		buildPending = false;
		hud.Reset();
		worldAudio.Reset();
		s.mission = sim.Setup();
		if (const auto me = sim.Player(m.Self())) { // il descend du camion tourné vers l'espace libre
			controls = {me->yaw, 0.f, true, false};
			float widest = 0.f;
			for (int i = 0; i < 16; ++i) {
				const float yaw = float(i) * kPi / 8.f, open = sim.OpenDistance(me->feet + FVector3{0.f, kEyeHeight, 0.f}, ForwardXZ(yaw), 40.f);
				if (open > widest + 0.2f) {
					widest = open;
					controls.yaw = WrapAngle(yaw);
				}
			}
		}
		autopilot = {};
		eye = kEyeHeight;
		Go(Page::Game);
		sound.SetScene(Scene::Mission, sim.Setup().map);
		fade = 1.f;
	}
}

// ── Commandes du joueur ──────────────────────────────────────────────────────

void MuteApp::Impl::UpdateGamepad(float dt) {
	Shell &s = shell;
	if (gamepadScan > 0.f)
		gamepadScan -= dt;
	if (gamepadScan <= 0.f) {
		gamepadScan = 0.5f;
		const std::vector<sdl3::JoystickID> ids = sdl3::Gamepad::Enumerated();
		if (gamepad && (ids.empty() || std::ranges::find(ids, gamepad->GetId()) == ids.end())) {
			gamepad.reset();
			padPrev.fill(false);
		}
		if (!gamepad && !ids.empty()) {
			auto opened = sdl3::Gamepad::Open(ids.front());
			if (opened.IsOk()) {
				gamepad = std::make_unique<sdl3::Gamepad>(std::move(opened.Value()));
				const sdl3::Guid guid = gamepad->GetGuid();
				const std::string savedMapping = gamepadStore.Mapping(guid);
				if (!savedMapping.empty())
					(void)sdl3::gamepad::SetMapping(gamepad->GetId(), savedMapping.c_str());
				const std::string currentMapping = savedMapping.empty() ? std::string(gamepad->Mapping()) : savedMapping;
				(void)gamepadStore.Remember(guid, gamepad->Name() ? std::string_view(gamepad->Name()) : std::string_view{}, int(gamepad->Type()), currentMapping);
				const std::string key = sdl3::GamepadStore::Key(gamepad->GetGuid());
				if (key != gamepadProfileGuid) {
					gamepadProfileGuid = key;
					const std::string profile = gamepadStore.Profile(gamepad->GetGuid(), "mute");
					if (!profile.empty() && GamepadProfileFromJson(shell.settings.controls, profile)) {
						input.Reset();
						saveTimer = 1.f;
					} else {
						(void)gamepadStore.SetProfile(gamepad->GetGuid(), "mute", GamepadProfileToJson(shell.settings.controls));
					}
				}
				(void)gamepad->Rumble(0x4000, 0x2000, 90);
			}
		}
	}
	s.gamepadConnected = gamepad != nullptr;
	s.gamepadType = gamepad ? int(gamepad->Type()) : 0;
	if (gamepad) {
		s.gamepadName = gamepad->Name() ? gamepad->Name() : "";
		s.padDown = gamepad->Buttons();
		const auto axes = gamepad->Axes();
		for (size_t i = 0; i < axes.size() && i < s.padAxes.size(); ++i)
			s.padAxes[i] = axes[i];
	} else {
		s.gamepadName.clear();
		s.padDown.fill(false);
		s.padAxes.fill(0.f);
	}
}

void MuteApp::Impl::UpdateInput(float dt) {
	Shell &s = shell;
	inputCaptured = false;
	blockMenuGamepad = false;
	// L'assistant de redéfinition ne vit que dans Réglages > Contrôles > Manette.
	if (s.padRemap && (s.page != Page::Settings || s.settingsTab != 3 || s.controlsTab != 1)) {
		s.padRemap = false;
		s.padRemapStep = 0;
		s.padRemapDone = false;
		s.padRemapBinding.clear();
	}
	const bool remapping = s.padRemap;
	const PadElement currentRemapElement = kPadElementOrder.empty()
		? PadElement::Invalid
		: kPadElementOrder[size_t(std::clamp(s.padRemapStep, 0, int(kPadElementOrder.size()) - 1))];
	PadRawState raw;
	if (gamepad && (remapping || padRemapSession))
		raw = ReadRawPadState(*gamepad);

	// ── Assistant SDL : liaison des entrées brutes (comme testcontroller.c) ─────
	if (remapping && !padRemapSession) {
		padRemapSession = true;
		padRemapTrackedStep = s.padRemapStep;
		padRemapMapping = gamepad ? std::string(gamepad->Mapping()) : std::string{};
		padRemapOriginalMapping = padRemapMapping;
		if (gamepad)
			padTracker.Reset(raw);
		if (IsPadElement(currentRemapElement)) {
			s.padSelected = int(currentRemapElement);
			s.padBack = !PadElementImage(currentRemapElement).front;
			s.padRemapBinding = PadMappingBindingFor(padRemapMapping, currentRemapElement);
		}
	} else if (remapping && (padRemapTrackedStep != s.padRemapStep)) {
		padRemapTrackedStep = s.padRemapStep;
		if (gamepad)
			padTracker.Reset(raw);
		if (IsPadElement(currentRemapElement)) {
			s.padSelected = int(currentRemapElement);
			s.padBack = !PadElementImage(currentRemapElement).front;
			s.padRemapBinding = PadMappingBindingFor(padRemapMapping, currentRemapElement);
		}
	}
	if (remapping) {
		// Chaque appui est consommé par la liaison courante et jamais transmis au menu.
		blockMenuGamepad = true;
		inputCaptured = true;
		if (app.Events().KeycodeJustPressed(SDLK_ESCAPE)) {
			s.padRemap = false;
			s.padRemapStep = 0;
			s.padRemapDone = false;
			s.padRemapBinding.clear();
			input.Reset();
			sound.PlayLocal(SoundId::UiMove, 0.3f);
		} else if (gamepad && IsPadElement(currentRemapElement) && !padRemapMapping.empty()) {
			if (const std::optional<std::string> rawBinding = padTracker.Update(raw); rawBinding.has_value()) {
				const std::string nextMapping = PadMappingBindRaw(padRemapMapping, currentRemapElement, *rawBinding);
				padRemapMapping = nextMapping;
				(void)sdl3::gamepad::SetMapping(gamepad->GetId(), padRemapMapping.c_str());
				(void)gamepadStore.Remember(gamepad->GetGuid(), gamepad->Name() ? std::string_view(gamepad->Name()) : std::string_view{}, int(gamepad->Type()), padRemapMapping);
				saveTimer = 0.6f;
				input.Reset();
				sound.PlayLocal(SoundId::UiConfirm, 0.3f);
				const int next = s.padRemapStep + 1;
				if (next >= int(kPadElementOrder.size())) {
					s.padRemap = false;
					s.padRemapStep = 0;
					s.padRemapDone = true;
					s.padRemapBinding.clear();
				} else {
					s.padRemapStep = next;
					padRemapTrackedStep = next;
					const PadElement nextElement = kPadElementOrder[size_t(next)];
					s.padSelected = int(nextElement);
					s.padBack = !PadElementImage(nextElement).front;
					s.padRemapBinding = PadMappingBindingFor(padRemapMapping, nextElement);
					padTracker.Reset(raw);
				}
			}
		}
	} else if (padRemapSession) {
		// Fin / annulation : annuler restaure le mapping d'origine, terminer le conserve.
		if (!s.padRemapDone && gamepad && !padRemapOriginalMapping.empty()) {
			(void)sdl3::gamepad::SetMapping(gamepad->GetId(), padRemapOriginalMapping.c_str());
			(void)gamepadStore.Remember(gamepad->GetGuid(), gamepad->Name() ? std::string_view(gamepad->Name()) : std::string_view{}, int(gamepad->Type()), padRemapOriginalMapping);
		}
		padRemapSession = false;
		padRemapTrackedStep = -1;
		padRemapMapping.clear();
		padRemapOriginalMapping.clear();
		s.padRemapDone = false;
		s.padRemapBinding.clear();
	}

	// ── Capture d'une action MUTE (clavier, bouton, élément) ──────────────────
	const float captureThreshold = std::max(s.settings.controls.gamepadDeadzone, 0.5f);
	std::array<bool, kPadElementCount> padActive{};
	for (size_t i = 0; i < kPadElementCount; ++i)
		padActive[i] = PadElementActive(static_cast<PadElement>(i), s.padDown, s.padAxes, captureThreshold);
	const auto findNewElement = [&]() -> PadElement {
		for (const PadElement element : kPadElementOrder)
			if (IsPadButton(element) && padActive[size_t(element)] && !padPrev[size_t(element)])
				return element;
		for (int i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; ++i)
			if (padActive[size_t(i)] && !padPrev[size_t(i)])
				return static_cast<PadElement>(i);
		PadElement best = PadElement::Invalid;
		float bestValue = 0.f;
		for (int i = SDL_GAMEPAD_BUTTON_COUNT; i < int(PadElement::Count); ++i) {
			if (!padActive[size_t(i)] || padPrev[size_t(i)])
				continue;
			const float value = PadElementValue(static_cast<PadElement>(i), s.padDown, s.padAxes);
			if (value > bestValue) {
				bestValue = value;
				best = static_cast<PadElement>(i);
			}
		}
		return best;
	};
	const PadElement newElement = findNewElement();
	if (!remapping) {
		// Mode « écouter un bouton » de l'écran manette : le prochain élément physique devient
		// l'élément sélectionné à affecter.
		if (s.padListen) {
			blockMenuGamepad = true;
			inputCaptured = true;
			if (app.Events().KeycodeJustPressed(SDLK_ESCAPE)) {
				s.padListen = false;
				sound.PlayLocal(SoundId::UiMove, 0.3f);
			} else if (IsPadElement(newElement)) {
				s.padSelected = int(newElement);
				s.padListen = false;
				saveTimer = 0.6f;
				sound.PlayLocal(SoundId::UiConfirm, 0.3f);
				input.Reset();
			}
		}
		if (s.captureAction >= 0 && size_t(s.captureAction) < size_t(GameAction::Count)) {
			const size_t gesture = size_t(std::clamp(s.captureGesture, 0, int(kControlGestureCount) - 1));
			ActionBinding &binding = s.settings.controls.actions[size_t(s.captureAction)];
			bool assigned = false, cancelled = false;
			if (s.capturePad) {
				blockMenuGamepad = true;
				if (app.Events().KeycodeJustPressed(SDLK_ESCAPE))
					cancelled = true;
				else if (IsPadElement(newElement)) {
					BindPadElement(s.settings.controls, newElement, GameAction(s.captureAction), gesture);
					assigned = true;
				}
			} else {
				for (sdl3::Keycode kc : app.Events().PressedKeycodes()) {
					if (!app.Events().KeycodeJustPressed(kc))
						continue;
					if (kc == SDLK_ESCAPE) {
						cancelled = true;
						break;
					}
					if (kc == SDLK_DELETE || kc == SDLK_BACKSPACE) {
						binding.keys[gesture] = {};
						assigned = true;
						break;
					}
					const KeyChord chord = CaptureKeyChord(app.Events(), kc);
					if (chord.Empty())
						continue;
					binding.keys[gesture] = chord;
					assigned = true;
					break;
				}
			}
			if (assigned || cancelled) {
				s.captureAction = -1;
				s.captureGesture = 0;
				s.capturePad = false;
				input.Reset();
				if (assigned)
					saveTimer = 0.6f;
				sound.PlayLocal(assigned ? SoundId::UiConfirm : SoundId::UiMove, 0.3f);
				inputCaptured = true;
			} else {
				inputCaptured = true;
			}
		}
	}
	padPrev = padActive;
	input.Update(s.settings.controls, app.Events(), gamepad.get(), dt);
}

void MuteApp::Impl::ReadControls(float dt) {
	const sdl3::EventsManager &e = app.Events();
	const bool active = Playing() && e.WindowFocused(app.Window().GetId());
	const bool padActive = Playing() && shell.settings.controls.gamepadEnabled && gamepad != nullptr;
	const bool useInput = active || padActive;
	Grab(active || (grabbed && Playing()));
	PlayerSimInput in;
	const auto flag = [&](bool on, uint16_t bit) { in.flags = uint16_t(on ? in.flags | bit : in.flags); };
	if (active && grabbed) {
		const float turn = shell.settings.mouseSensitivity * kPi / 180.f;
		controls.yaw = WrapAngle(controls.yaw - e.MouseRelX() * turn);
		controls.pitch = std::clamp(controls.pitch - e.MouseRelY() * turn, -1.45f, 1.45f);
	}
	if (padActive && gamepad) {
		const float dz = shell.settings.controls.gamepadDeadzone;
		const auto dead = [dz](float v) {
			const float a = std::abs(v);
			if (a <= dz)
				return 0.f;
			return std::copysign((a - dz) / std::max(0.01f, 1.f - dz), v);
		};
		const float lx = dead(shell.padAxes[0]), ly = dead(shell.padAxes[1]);
		const float rx = dead(shell.padAxes[2]), ry = dead(shell.padAxes[3]);
		in.moveRight += lx;
		in.moveForward -= ly;
		const float speed = shell.settings.controls.gamepadLookSpeed * dt * 1.6f;
		controls.yaw = WrapAngle(controls.yaw - rx * speed);
		controls.pitch = std::clamp(controls.pitch - (shell.settings.controls.invertLookY ? -ry : ry) * speed, -1.45f, 1.45f);
	}
	if (useInput) {
		if (active) { // flèches historiques en plus des touches configurées
			const auto key = [&](SDL_Scancode k) { return e.KeyScan(k).IsPressed(); };
			in.moveForward += float(key(SDL_SCANCODE_UP)) - float(key(SDL_SCANCODE_DOWN));
			in.moveRight += float(key(SDL_SCANCODE_RIGHT)) - float(key(SDL_SCANCODE_LEFT));
		}
		in.moveForward += float(input.Down(GameAction::Forward)) - float(input.Down(GameAction::Back));
		in.moveRight += float(input.Down(GameAction::Right)) - float(input.Down(GameAction::Left));
		in.moveForward = std::clamp(in.moveForward, -1.f, 1.f);
		in.moveRight = std::clamp(in.moveRight, -1.f, 1.f);
		if (input.Pressed(GameAction::Lamp))
			controls.lamp = !controls.lamp;
		if (input.Pressed(GameAction::CrouchToggle))
			controls.crouched = !controls.crouched;
		flag(input.Down(GameAction::Sprint), net::kInputSprint);
		flag(controls.crouched || input.Down(GameAction::CrouchHeld), net::kInputCrouch);
		flag(input.Down(GameAction::Jump), net::kInputJump);
		flag(input.Down(GameAction::Interact) || (active && grabbed && e.MouseButton(SDL_BUTTON_LEFT).IsPressed()), net::kInputInteract);
		flag(input.Down(GameAction::Throw) || (active && grabbed && e.MouseButton(SDL_BUTTON_RIGHT).IsPressed()), net::kInputDrop);
		flag(input.Down(GameAction::Radio), net::kInputRadio);
		// T tourne l'objet tenu ou visé ; sur un meuble, T garde la prise/dépose.
		// Si la même touche/le même bouton sert aux deux, le contexte tranche.
		const HudState &hs = hud.State();
		const bool rotating = hs.heldItem != 0 || (hs.aim.kind == Aim::Kind::Item && hs.aimKind != ItemKind::Toolbox);
		const ActionBinding &grabB = shell.settings.controls.actions[size_t(GameAction::Grab)];
		const ActionBinding &rotB = shell.settings.controls.actions[size_t(GameAction::RotateY)];
		const bool sharedKey = !grabB.keys[0].Empty() && grabB.keys[0] == rotB.keys[0];
		const bool sharedPad = IsPadElement(grabB.pad[0]) && grabB.pad[0] == rotB.pad[0];
		bool grabDown = input.Down(GameAction::Grab);
		bool rotY = input.Down(GameAction::RotateY);
		if (sharedKey || sharedPad) {
			if (rotating)
				grabDown = false;
			else
				rotY = false;
		}
		flag(rotating && rotY, net::kInputRotateY);
		flag(rotating && input.Down(GameAction::RotateX), net::kInputRotateX);
		flag(rotating && input.Down(GameAction::RotateZ), net::kInputRotateZ);
		flag(grabDown, net::kInputGrab);
		flag(input.Down(GameAction::LetGo), net::kInputLetGo);
		const std::array slots = {GameAction::Slot1, GameAction::Slot2, GameAction::Slot3, GameAction::Slot4};
		for (size_t i = 0; i < slots.size(); ++i)
			if (input.Pressed(slots[i])) {
				controls.slot = uint8_t(i);
				controls.slotPulse = true;
			}
		if (in.moveForward != 0.f || in.flags & net::kInputSprint)
			controls.crouched = controls.crouched && !(in.flags & net::kInputSprint);
	}
	if (autopilot.left > 0.f) {
		autopilot.left -= dt;
		in = autopilot.input;
		controls.yaw = in.yaw;
		controls.pitch = in.pitch;
	}
	in.slot = controls.slot;
	if (controls.slotPulse) {
		in.flags = uint16_t(in.flags | net::kInputSlotSelect);
		controls.slotPulse = false;
	}
	const HudState &h = hud.State();
	if (h.inside && !controls.inside) { // une fois entré, il se retourne vers la porte
		controls.yaw = h.shelterYaw;
		controls.pitch = 0.f;
	}
	controls.inside = h.inside;
	if (active && h.inside) { // par les fentes, on ne voit que devant soi
		controls.yaw = WrapAngle(h.shelterYaw + std::clamp(WrapAngle(controls.yaw - h.shelterYaw), -0.95f, 0.95f));
		controls.pitch = std::clamp(controls.pitch, -0.6f, 0.5f);
	}
	in.yaw = controls.yaw;
	in.pitch = controls.pitch;
	if (controls.lamp)
		in.flags |= net::kInputLamp;
	if (match && match->Started())
		match->SetInput(in);
}

/// Micro : vumètre partout, voix transmise en mission et au salon, retour casque dans les réglages.
void MuteApp::Impl::Speak(uint64_t now) {
	Shell &s = shell;
	if (!mic.IsOpen())
		return;
	const sdl3::EventsManager &e = app.Events();
	const bool typing = menuUi && menuUi->Typing(), online = match && !s.joining && s.page != Page::Settings;
	const bool phone = online && InMission() && match->Sim().OnPhone(match->Self());
	const bool radio = online && !typing && InMission() && (input.Down(GameAction::Radio) || phone);
	const bool talk = online && (radio || s.settings.voiceMode == VoiceMode::Continuous || (!typing && e.KeyScan(SDL_SCANCODE_V).IsPressed()));
	std::vector<VoicePacketOut> packets;
	mic.Poll(s.settings, sender, talk, radio, now, packets);
	if (online) {
		match->SetVoice(mic.LevelDb(), mic.Speaking());
		for (const VoicePacketOut &p : packets)
			match->SendVoice(p.bytes);
	}
	s.micDb = mic.LevelDb();
	s.micPeakDb = std::max(mic.PeakDb(), s.micPeakDb - 0.4f);
	s.micGate = mic.GateOpen();
	if (s.page == Page::Settings && s.settings.micLoopback && !mic.Heard().empty())
		sound.PushVoice(kLoopbackVoice, mic.Heard(), true);
}

/// Sons du monde et voix de l'escouade.
void MuteApp::Impl::Listen(float dt) {
	if (!match)
		return;
	const MissionSimulation &sim = match->Sim();
	const uint16_t self = match->Self();
	for (const SimEvent &ev : match->TakeEvents()) {
		if (!OverGame())
			continue;
		worldAudio.Hear(ev, sim, self);
		hud.Hear(ev, sim, self);
		if (view)
			view->Notice(ev);
		if (view && ev.type == SimEvent::Type::Hit && ev.player == self)
			view->Shake(1.f);
	}
	for (const VoicePlayback &v : match->TakeVoices()) {
		// Communication par les cabines : la trame radio n'est jouée qu'entre les deux correspondants.
		if (InMission()) {
			const bool senderPhone = sim.OnPhone(v.senderId);
			const bool selfPhone = sim.OnPhone(self);
			if (senderPhone && (!selfPhone || sim.PhonePartner(self) != v.senderId))
				continue;
			if (selfPhone && !senderPhone && v.senderId != sim.PhonePartner(self))
				continue;
		}
		sound.PushVoice(v.senderId, v.samples, v.radio || !InMission()); // au salon et en route, tous s'entendent
	}
	if (OverGame() && sim.MissionActive()) {
		worldAudio.Update(sim, self, {.position = head.position, .forward = head.target - head.position}, dt);
		worldAudio.PlaceVoices(sim, self);
	} else if (shell.page == Page::Transit) {
		worldAudio.Ride(sim.Mission().evacuation, {.position = {-0.6f, 1.2f, -1.f}, .forward = {0.2f, 0.f, 1.f}}, dt);
	}
}

void MuteApp::Impl::ServerNews() {
	server->Update(NowMs());
	using Kind = ServerNote::Kind;
	for (const ServerNote &n : server->TakeNotes()) {
		std::string line;
		const auto place = [&] { return T(std::string("mute.map.") + MapName(n.mission.map)); };
		switch (n.kind) {
		case Kind::Proposed: line = i18n::Fmt("mute.server.log.proposed", place(), T(DifficultyLabel(n.mission))); break;
		case Kind::Departure: line = i18n::Fmt("mute.server.log.departure", n.players, style::Number(n.quota)); break;
		case Kind::Success:
		case Kind::Failure: line = i18n::Fmt(n.kind == Kind::Success ? "mute.server.log.success" : "mute.server.log.failure", style::Number(n.collected), style::Number(n.quota), style::Clock(n.seconds)); break;
		case Kind::Abandoned: line = T("mute.server.log.abandoned"); break;
		case Kind::Chat: line = n.text; break;
		}
		shell.serverLog.push_back(std::move(line));
		if (shell.serverLog.size() > 200)
			shell.serverLog.erase(shell.serverLog.begin());
	}
	shell.serverPlayers = int(server->Host().Sim().Players().size());
}

// ── Décor de l'accueil ───────────────────────────────────────────────────────

void MuteApp::Impl::Backdrop(const MissionSetup &setup) {
	backdrop.Reset(setup, GameMode::Solo);
	backdrop.SetDirector(false);
	(void)backdrop.AddPlayer(1, "");
	backdrop.BeginMission();
	EnsureLevel(backdrop);
	// Une pièce par sorte, les plus vastes d'abord.
	const std::vector<Room> &rooms = backdrop.Level().rooms;
	std::vector<int> order;
	for (int i = 0; i < int(rooms.size()); ++i)
		order.push_back(i);
	std::ranges::sort(order, [&](int a, int b) { return rooms[size_t(a)].Area() > rooms[size_t(b)].Area(); });
	shots.clear();
	for (const int i : order)
		if (shots.size() < 6 && rooms[size_t(i)].kind != RoomKind::Stairs && std::ranges::none_of(shots, [&](int j) { return rooms[size_t(j)].kind == rooms[size_t(i)].kind; }))
			shots.push_back(i);
	shot = 0;
	shotTime = 0.f;
	AimShot();
}

/// Place le robot du décor : au milieu de la pièce, de dos, lampe allumée.
void MuteApp::Impl::AimShot() {
	if (shots.empty())
		return;
	const Room &room = backdrop.Level().rooms[size_t(shots[shot % shots.size()])];
	const FVector3 size = room.box.max - room.box.min, c = room.box.Center();
	const bool alongX = size.x > size.z;
	const float way = shot % 2 == 0 ? 1.f : -1.f, half = (alongX ? size.x : size.z) * 0.5f;
	const FVector3 axis = alongX ? FVector3{way, 0.f, 0.f} : FVector3{0.f, 0.f, way}, across = alongX ? FVector3{0.f, 0.f, 1.f} : FVector3{1.f, 0.f, 0.f};
	const FVector3 floor{c.x, room.box.min.y, c.z};
	const FVector3 want = floor + axis * (half * 0.05f) + across * 0.7f, stand = backdrop.Level().nav.Nearest(want, 3.f);
	backdrop.Teleport(1, stand);
	PlayerSimInput in;
	in.yaw = std::atan2(-axis.x, -axis.z) - 0.25f;
	in.pitch = -0.1f;
	in.flags = net::kInputLamp;
	backdrop.SetPlayerInput(1, in);
	const float back = std::min(half - 0.7f, 6.5f);
	camera.position = floor - axis * back - across * 0.5f + FVector3{0.f, 1.35f, 0.f};
	camera.target = camera.position + axis * 5.f + across * 0.9f + FVector3{0.f, 0.1f, 0.f};
}

// ── Image ────────────────────────────────────────────────────────────────────

void MuteApp::Impl::Follow(float dt) {
	if (!match || !match->Started())
		return;
	const auto me = match->Sim().Player(match->Self());
	if (!me)
		return;
	eye += (me->eyeHeight - eye) * (1.f - std::exp(-11.f * dt));
	const float speed = std::hypot(me->velocity.x, me->velocity.z);
	bob += speed * dt * 2.1f;
	const float sway = std::min(1.f, speed / 5.f) * 0.022f;
	const FVector3 look = LookDirection(controls.yaw, me->downed ? 0.35f : controls.pitch);
	head.position = me->visualFeet + FVector3{0.f, eye + sway * std::abs(std::sin(bob)), 0.f} + RightXZ(controls.yaw) * (sway * 0.6f * std::cos(bob));
	if (me->nook >= 0)
		head.position = me->lookout;
	head.target = head.position + look;
	if (viewpoint == Viewpoint::Eyes || me->nook >= 0) {
		camera = head;
		arm = 0.f;
		return;
	}
	// La perche part de la tête et raccourcit au premier obstacle, tout de suite ; elle se rallonge en douceur.
	const bool front = viewpoint == Viewpoint::Front;
	const FVector3 right = RightXZ(controls.yaw), up{0.f, 1.f, 0.f};
	const FVector3 flat = ForwardXZ(controls.yaw), pivot = head.position + up * 0.08f;
	const FVector3 want = front ? flat * 2.3f - up * 0.15f : look * -2.5f + right * 0.55f + up * 0.22f;
	const float length = want.Length();
	const FVector3 way = want / length;
	const float room = std::max(0.f, match->Sim().OpenDistance(pivot, way, length + kArmMargin, match->Self()) - kArmMargin);
	arm = std::min(room, arm + (length - arm) * (1.f - std::exp(-9.f * dt)));
	camera.position = pivot + way * arm;
	// De dos, le viseur reste sur ce que vise le robot ; de face, on le regarde, lui.
	const float aimed = match->Sim().OpenDistance(head.position, look, 12.f, match->Self());
	camera.target = front ? head.position - up * 0.35f : head.position + look * std::max(2.5f, aimed);
	if (!ShowsSelf()) // dos au mur : par les yeux, plutôt que l'intérieur du robot
		camera = head;
}

/// Une image de jeu, menus compris.
void MuteApp::Impl::Frame(float dt) {
	Shell &s = shell;
	const uint64_t now = NowMs();
	s.time += dt;
	s.level += (sound.Peak() - s.level) * (1.f - std::exp(-12.f * dt));
	for (const Command &c : std::exchange(s.commands, {}))
		Execute(c);
	if (server)
		ServerNews();
	if (scanner && scanner->Poll(now))
		s.games = scanner->Games();
	ReadControls(dt);
	if (match) {
		match->SetPaused(s.page == Page::Pause || s.page == Page::Settings);
		match->Update(now, dt);
		FollowMatch(dt);
	}
	Speak(now);
	Follow(dt);
	Listen(dt);
	if (match && OverGame()) {
		const MicState state{.open = mic.IsOpen(), .talking = mic.Speaking(), .radio = input.Down(GameAction::Radio), .db = mic.LevelDb()};
		hud.FaceRobot(viewpoint == Viewpoint::Front && ShowsSelf());
		hud.Update(match->Sim(), match->Self(), s.settings, state, dt);
		hud.onChestTake = [this](uint16_t box, uint16_t tool) {
			if (match)
				(void)match->ChestTake(box, tool);
		};
		hud.onChestDeposit = [this](uint16_t box) {
			if (match)
				(void)match->ChestDeposit(box);
		};
	}
	if (buildPending && ++bootFrames >= 3) {
		buildPending = false;
		EnsureLevel(match->Sim());
	}
	if (!buildPending)
		fade = std::max(0.f, fade - dt / kFadeSeconds);

	// Accueil : plans lents, coupés par un fondu.
	if (!match && !shots.empty()) {
		backdrop.Step(dt);
		(void)backdrop.TakeEvents();
		shotTime += dt;
		const FVector3 dolly = (camera.target - camera.position).Normalized() * (0.07f * dt);
		camera.position = camera.position + dolly;
		camera.target = camera.target + dolly;
		if (shotTime > kShotSeconds) {
			shotTime = 0.f;
			++shot;
			AimShot();
		}
	}
	if (!s.notice.empty() && booted && view && (noticeTimer -= dt) <= 0.f)
		s.notice.clear();
	if (saveTimer > 0.f && (saveTimer -= dt) <= 0.f)
		SaveSettings();
}

void MuteApp::OnUpdate(double frameSeconds) {
	Impl &im = *m_impl;
	if (!im.booted) {
		if (++im.bootFrames >= 3) // l'écran d'attente est affiché
			im.Boot();
		return;
	}
	Shell &s = im.shell;
	const float dt = float(std::min(frameSeconds, 0.25));
	im.UpdateGamepad(dt);
	im.UpdateInput(dt);
	const sdl3::WindowID focus = im.options.remote ? 0 : Window().GetId(); // piloté, le jeu n'a pas forcément le clavier
	if (s.page == Page::Game && (im.input.Pressed(GameAction::Camera) || Events().KeyScan(SDL_SCANCODE_F3, focus).IsJustPressed())) {
		im.viewpoint = Viewpoint((int(im.viewpoint) + 1) % int(Viewpoint::Count));
		im.arm = 0.f;
		im.sound.PlayLocal(SoundId::UiMove, 0.2f);
	}
	// Manette : B / Retour est le bouton de retour hors du jeu.
	const bool padBack = Events().GamepadButton(SDL_GAMEPAD_BUTTON_EAST).IsJustPressed() || Events().GamepadButton(SDL_GAMEPAD_BUTTON_BACK).IsJustPressed();
	// Échap / Pause : ce que ferait le bouton de retour.
	const bool back = im.input.Pressed(GameAction::Pause) || (padBack && s.page != Page::Game);
	if (back && !im.inputCaptured && !im.menuUi->PopupOpen() && !im.menuUi->Typing()) {
		if (s.page == Page::Game)
			im.Go(Page::Pause);
		else if (s.page == Page::Pause)
			s.Do(Command::Kind::Resume);
		else if (s.page == Page::Join || s.page == Page::Server || s.page == Page::Credits || s.page == Page::Settings || s.page == Page::Lobby || s.page == Page::Modes)
			s.Do(s.asking ? Command::Kind::Stay : Command::Kind::Back);
	}
	im.Frame(dt);
}

void MuteApp::OnOffscreen() {
	Impl &im = *m_impl;
	const Page page = im.shell.page;
	if (!im.view || im.buildPending || !im.booted)
		return;
	const bool match = im.match != nullptr && im.match->Started();
	const float scale = im.shell.settings.quality == 0 ? 0.75f : 1.f;
	const auto size = Window().SizeInPixels();
	if (!im.target.Resize(im.view->Renderer(), &Renderer(), std::max(16, int(float(size.x) * scale)), std::max(16, int(float(size.y) * scale))))
		return;
	auto cmd = Gpu()->AcquireCommandBuffer();
	const ViewSettings settings{im.shell.settings.quality, im.shell.settings.brightness, match && im.ShowsSelf()};
	const float dt = FrameSeconds();
	if (page == Page::Transit && match) {
		std::vector<uint16_t> squad;
		for (const Member &m : im.shell.members)
			squad.push_back(m.id);
		const sdl3::FPoint look{std::clamp(Events().MouseX() / std::max(1.f, Canvas().Width()) * 2.f - 1.f, -1.f, 1.f), std::clamp(Events().MouseY() / std::max(1.f, Canvas().Height()) * 2.f - 1.f, -1.f, 1.f)};
		im.view->RenderCabin(cmd, im.target, squad, im.match->Self(), look, im.match->Sim().Mission().evacuation, settings, dt);
	} else {
		sdl3::Camera3D camera = im.camera;
		camera.fovY = im.shell.settings.fov * kPi / 180.f;
		camera.zNear = 0.05f;
		camera.zFar = 90.f;
		if (match)
			im.view->Render(cmd, im.target, im.match->Sim(), im.match->Self(), camera, settings, dt);
		else if (!im.shots.empty())
			im.view->Render(cmd, im.target, im.backdrop, 0, camera, settings, dt);
	}
	(void)cmd.Submit();
}

void MuteApp::OnRender(const sdl3::FRect &area, double) {
	Impl &im = *m_impl;
	Shell &s = im.shell;
	sdl3::Canvas &c = Canvas();
	c.FillRect(area, style::kInk);
	const float dt = FrameSeconds();
	if (im.booted && im.view && !im.buildPending)
		if (auto *image = im.target.View())
			c.Image(*image, area);
	if (!im.match) { // fondu entre deux plans, et voile derrière le menu
		const float edge = std::min(im.shotTime, kShotSeconds - im.shotTime);
		c.FillRect(area, sdl3::WithAlpha(style::kInk, uint8_t(255.f * std::clamp(1.f - edge / 1.2f, 0.f, 1.f))));
		if (s.page == Page::Main)
			c.FillGradientH({area.x, area.y, std::min(area.w, 760.f), area.h}, sdl3::WithAlpha(style::kInk, 238), sdl3::WithAlpha(style::kInk, 0));
	}
	if (s.page == Page::Join || s.page == Page::Lobby || s.page == Page::Server || s.page == Page::Credits || s.page == Page::Settings || s.page == Page::Modes)
		c.FillRect(area, sdl3::WithAlpha(style::kInk, 150));
	if (im.match && im.OverGame() && s.page != Page::Settings) {
		im.hudUi->Rebuild(im.hud.Key(), [&] { return im.hud.Build(); });
		im.hudUi->Present(dt, area);
	}
	const bool arriving = s.page == Page::Transit && s.missionState.evacuation > 0.f;
	const float black = std::max(im.fade, arriving ? std::clamp(1.f - (1.f - s.missionState.evacuation) * kTransitSeconds / kFadeSeconds, 0.f, 1.f) : 0.f);
	if (black > 0.f)
		c.FillRect(area, sdl3::WithAlpha(style::kInk, uint8_t(255.f * black)));
	im.menuUi->SetGamepadBlocked(im.blockMenuGamepad);
	im.menuUi->Rebuild(ScreenKey(s), [&] { return BuildScreen(s); });
	im.menuUi->Present(dt, area);
}

void MuteApp::OnBeforeEvents() {
	if (m_impl->service)
		m_impl->service->BeforeEvents();
}
void MuteApp::OnFrameDrawn() {
	if (m_impl->service)
		m_impl->service->FrameDrawn();
}

void MuteApp::OnShutdown() {
	Impl &im = *m_impl;
	im.Grab(false);
	if (im.booted && !im.options.remote)
		im.SaveSettings();
	im.service.reset();
	im.match.reset();
	im.server.reset();
	im.scanner.reset();
	im.mic.Close();
	im.sound.Close();
	im.target = {};
	im.view.reset();
	im.hudUi.reset();
	im.menuUi.reset();
}

bool MuteApp::OnCloseRequested() { return true; }

// ── Pilotage JSON ────────────────────────────────────────────────────────────

void MuteApp::Impl::SetupRemote() {
	service = std::make_unique<remote::AppService>(app, "mute", "MUTE, a cooperative extraction horror game. Menus are driven through the interface; in a mission, game.drive holds the controls of the local robot.");
	service->Driver().AddLayer("main", [this] { return menuUi.get(); });
	service->Driver().AddLayer("hud", [this] { return hudUi.get(); });
	remote::Api &api = service->Methods();
	const auto vec = [](const FVector3 &v) { return remote::Object({{"x", double(v.x)}, {"y", double(v.y)}, {"z", double(v.z)}}); };
	api.Read("app.state", "Screen, mission and local robot.", {}, [this, vec](const remote::Args &) -> remote::Reply {
		static constexpr std::array<const char *, size_t(Page::Count)> kPages = {"boot", "main", "join", "lobby", "server", "settings", "credits", "transit", "game", "pause", "report", "modes"};
		remote::Json out = remote::Object({{"page", kPages[size_t(shell.page)]}, {"fps", double(app.Fps())}});
		if (!match)
			return out;
		const net::MissionState &m = match->Sim().Mission();
		out->Set("map", remote::Value(MapName(MapId(m.map))).Node());
		out->Set("phase", remote::Value(int(m.phase)).Node());
		out->Set("quota", remote::Value(int64_t(m.quota)).Node());
		out->Set("collected", remote::Value(int64_t(m.collected)).Node());
		out->Set("seconds", remote::Value(double(m.elapsedSeconds)).Node());
		out->Set("rooms", remote::Value(int(match->Sim().Level().rooms.size())).Node());
		if (const auto me = match->Sim().Player(match->Self())) {
			out->Set("feet", vec(me->feet));
			out->Set("yaw", remote::Value(double(me->yaw)).Node());
			static constexpr std::array<const char *, size_t(Viewpoint::Count)> kViews = {"eyes", "back", "front"};
			out->Set("view", remote::Value(kViews[size_t(viewpoint)]).Node());
			out->Set("health", remote::Value(double(me->health)).Node());
			out->Set("room", remote::Value(match->Sim().Level().RoomAt(me->feet)).Node());
		}
		return out;
	});
	api.Change("app.quit", "Quits the game.", {remote::Flag("discard", "Accepted like the other applications: a game has nothing to save").Default(false)}, [this](const remote::Args &) -> remote::Reply {
		shell.Do(Command::Kind::Quit);
		return remote::Object({{"quitting", true}});
	});
	api.Change("game.drive", "Holds the controls of the local robot for some seconds, as a player would.",
			{remote::Number("forward", "-1 to 1").Default(0), remote::Number("right", "-1 to 1").Default(0), remote::Number("yaw", "radians, 0 looks along -z; absent: unchanged"), remote::Number("pitch", "radians"),
			 remote::Number("seconds", "duration").Between(0, 60).Default(1), remote::ArrayOf("keys", remote::Type::Text, "sprint, crouch, interact, throw, jump, radio, move (grab or release furniture, throw turns it; pack or take a tool when a toolbox is at hand), letgo (drop the tool in hand)"), remote::Int("slot", "slot 1 to 4 to select (exchanges the tool in hand with that slot); absent: unchanged").Between(1, 4), remote::Flag("lamp", "flashlight; absent: unchanged")},
			[this](const remote::Args &a) -> remote::Reply {
				if (!InMission())
					return remote::Error{remote::ErrorCode::Refused, "no mission is running"};
				autopilot.input = {};
				autopilot.input.moveForward = a.Float("forward");
				autopilot.input.moveRight = a.Float("right");
				autopilot.input.yaw = a.Float("yaw", controls.yaw);
				autopilot.input.pitch = a.Float("pitch", controls.pitch);
				controls.lamp = a.Bool("lamp", controls.lamp);
				if (a.Has("slot")) {
					controls.slot = uint8_t(a.Int("slot") - 1);
					controls.slotPulse = true;
				}
				for (const std::string &k : a.Strings("keys"))
					autopilot.input.flags |= uint16_t(k == "sprint" ? net::kInputSprint : k == "crouch" ? net::kInputCrouch : k == "interact" ? net::kInputInteract : k == "throw" ? net::kInputDrop : k == "jump" ? net::kInputJump : k == "radio" ? net::kInputRadio : k == "move" ? net::kInputGrab : k == "letgo" ? net::kInputLetGo : 0);
				autopilot.left = a.Float("seconds", 1.f);
				return remote::Object({{"ok", true}});
			});
	api.Change("scenario.place", "Solo only: puts the robot in a room (at its centre or against the end of its long axis), in front of an item, or at the truck.",
			{remote::Int("room", "index of the room"), remote::Flag("end", "at the end of the room, looking along it").Default(true), remote::Int("item", "index among the items still in the building; the robot aims at it"), remote::Flag("truck", "in the loading area").Default(false)},
			[this, vec](const remote::Args &a) -> remote::Reply {
				MissionSimulation *sim = match ? match->Scenario() : nullptr;
				if (!sim || !InMission())
					return remote::Error{remote::ErrorCode::Refused, "needs a solo mission"};
				const LevelData &level = sim->Level();
				const auto face = [&](const FVector3 &feet, const FVector3 &point) {
					sim->Teleport(match->Self(), feet);
					const FVector3 d = point - (feet + FVector3{0.f, kEyeHeight, 0.f});
					controls.yaw = std::atan2(-d.x, -d.z);
					controls.pitch = std::atan2(d.y, std::hypot(d.x, d.z));
				};
				if (a.Bool("truck", false)) {
					face(level.nav.Nearest(level.extractionCenter, 3.f), level.extractionCenter + FVector3{0.f, 0.f, -2.f});
					return remote::Object({{"room", level.RoomAt(level.extractionCenter)}});
				}
				if (a.Has("item")) {
					const std::vector<ItemView> items = sim->Items();
					if (items.empty())
						return remote::Error{remote::ErrorCode::NotFound, "no item left"};
					const ItemView &item = items[size_t(std::max<int64_t>(0, a.Int("item"))) % items.size()];
					FVector3 best = item.center; // le côté d'où l'objet est le mieux dégagé
					float open = -1e9f;
					for (int i = 0; i < 12; ++i) {
						const FVector3 out = ForwardXZ(float(i) * kPi / 6.f), feet = level.nav.Nearest(item.center + out * 1.35f, 1.5f);
						const FVector3 sight = item.center - (feet + FVector3{0.f, kEyeHeight, 0.f});
						const float d = sight.Length();
						const float score = sim->OpenDistance(feet + FVector3{0.f, kEyeHeight, 0.f}, sight / std::max(0.1f, d), d) - d - std::abs(d - 1.5f);
						if (score > open) {
							open = score;
							best = feet;
						}
					}
					face(best, item.center);
					return remote::Object({{"item", ItemDef(item.kind).id}, {"value", int64_t(item.value)}, {"position", vec(item.center)}});
				}
				const size_t index = size_t(std::max<int64_t>(0, a.Int("room"))) % level.rooms.size();
				const Room &room = level.rooms[index];
				const FVector3 size = room.box.max - room.box.min, c = room.box.Center();
				const bool alongX = size.x > size.z;
				FVector3 at{c.x, room.box.min.y, c.z};
				if (a.Bool("end", true))
					at = at - (alongX ? FVector3{size.x * 0.5f - 0.9f, 0.f, 0.f} : FVector3{0.f, 0.f, size.z * 0.5f - 0.9f});
				sim->Teleport(match->Self(), level.nav.Nearest(at, 3.f));
				controls.yaw = alongX ? -kPi * 0.5f : kPi;
				controls.pitch = -0.06f;
				return remote::Object({{"room", int(index)}, {"kind", RoomName(room.kind)}, {"storey", room.storey}, {"wear", int(room.wear)}});
			});
	api.Change("scenario.furniture", "Solo only: puts the robot in front of a piece of furniture, with doors, drawers or none.",
			{remote::Text("kind", "furniture id, such as locker or filing_cabinet").Required(), remote::Int("index", "which one, among those of this kind").Default(0), remote::Number("distance", "metres from its front").Between(0.4, 4).Default(1.1), remote::Number("side", "metres to the right").Between(-2, 2).Default(0),
			 remote::Int("compartment", "the compartment to aim at").Default(0), remote::Flag("open", "opens the compartment aimed at").Default(false), remote::Flag("all", "opens every compartment").Default(false), remote::Flag("fill", "only a piece that hides something").Default(false)},
			[this, vec](const remote::Args &a) -> remote::Reply {
				MissionSimulation *sim = match ? match->Scenario() : nullptr;
				if (!sim || !InMission())
					return remote::Error{remote::ErrorCode::Refused, "needs a solo mission"};
				std::vector<ContainerView> found;
				const std::vector<ContainerView> all = sim->Containers();
				for (const ContainerView &c : all)
					if (a.Str("kind") == PropDef(c.kind).id && c.compartment == a.Int("compartment") &&
						(!a.Bool("fill", false) || std::ranges::any_of(all, [&](const ContainerView &o) { return o.prop == c.prop && o.item != 0; })))
						found.push_back(c);
				if (found.empty()) { // un meuble sans porte
					std::vector<size_t> plain;
					for (size_t i = 0; i < sim->Level().props.size(); ++i)
						if (a.Str("kind") == PropDef(sim->Level().props[i].kind).id && !HasOpenable(sim->Level().props[i].kind))
							plain.push_back(i);
					if (plain.empty())
						return remote::Error{remote::ErrorCode::NotFound, "no such furniture here"};
					const size_t index = plain[size_t(std::max<int64_t>(0, a.Int("index"))) % plain.size()];
					const PropSpawn &prop = sim->Level().props[index];
					const FVector3 size = PropDef(prop.kind).size, feet = prop.Point({a.Float("side", 0.f), 0.02f, size.z * 0.5f + a.Float("distance", 1.1f)});
					sim->Teleport(match->Self(), feet);
					const FVector3 d = prop.position + FVector3{0.f, size.y * 0.6f, 0.f} - (feet + FVector3{0.f, kEyeHeight, 0.f});
					controls.yaw = std::atan2(-d.x, -d.z);
					controls.pitch = std::atan2(d.y, std::hypot(d.x, d.z));
					return remote::Object({{"count", int64_t(plain.size())}, {"prop", int(index)}, {"center", vec(prop.position)}});
				}
				const ContainerView &c = found[size_t(std::max<int64_t>(0, a.Int("index"))) % found.size()];
				const PropSpawn &prop = sim->Level().props[c.prop];
				if (const bool every = a.Bool("all", false); every || a.Bool("open", false))
					for (const ContainerView &o : all)
						if (o.prop == c.prop && (every || o.index == c.index))
							(void)sim->SetContainerOpen(o.index, true);
				const FVector3 feet = prop.Point({a.Float("side", 0.f), 0.02f, PropDef(prop.kind).size.z * 0.5f + a.Float("distance", 1.1f)});
				sim->Teleport(match->Self(), feet);
				const FVector3 d = c.center - (feet + FVector3{0.f, kEyeHeight, 0.f});
				controls.yaw = std::atan2(-d.x, -d.z);
				controls.pitch = std::atan2(d.y, std::hypot(d.x, d.z));
				return remote::Object({{"count", int64_t(found.size())}, {"compartment", int(c.index)}, {"item", int(c.item)}, {"center", vec(c.center)}});
			});
	api.Change("scenario.door", "Solo only: puts the robot in front of a door, possibly blocked by a piece of furniture.",
			{remote::Int("index", "which door").Default(0), remote::Flag("blocked", "counts only the doors already blocked").Default(false), remote::Text("with", "movable furniture to push against it first, such as crate or wardrobe"),
			 remote::Flag("inside", "on the side it opens to, where the furniture is").Default(false), remote::Number("distance", "metres").Between(0.5, 5).Default(1.4)},
			[this, vec](const remote::Args &a) -> remote::Reply {
				MissionSimulation *sim = match ? match->Scenario() : nullptr;
				if (!sim || !InMission())
					return remote::Error{remote::ErrorCode::Refused, "needs a solo mission"};
				const LevelData &level = sim->Level();
				std::vector<size_t> found;
				for (size_t i = 0; i < level.doors.size(); ++i)
					if (!a.Bool("blocked", false) || sim->DoorObstacle(i) >= 0)
						found.push_back(i);
				if (found.empty())
					return remote::Error{remote::ErrorCode::NotFound, "no such door here"};
				const size_t index = found[size_t(std::max<int64_t>(0, a.Int("index"))) % found.size()];
				const Door &door = level.doors[index];
				const FVector3 out = door.alongX ? FVector3{0.f, 0.f, float(door.swing)} : FVector3{float(door.swing), 0.f, 0.f};
				if (const std::string with = a.Str("with"); !with.empty()) {
					const auto piece = std::ranges::find_if(level.props, [&](const PropSpawn &p) { return with == PropDef(p.kind).id && Movable(p.kind); });
					if (piece == level.props.end())
						return remote::Error{remote::ErrorCode::NotFound, "no such movable furniture here"};
					const uint8_t quarter = door.alongX ? (door.swing > 0 ? 0 : 2) : (door.swing > 0 ? 1 : 3);
					(void)sim->PutProp(size_t(piece - level.props.begin()), door.center + out * (0.16f + PropDef(piece->kind).size.z * 0.5f), quarter);
				}
				const float side = a.Bool("inside", false) ? 1.f : -1.f;
				const FVector3 feet = level.nav.Nearest(door.center + out * (side * a.Float("distance", 1.4f)), 1.f);
				sim->Teleport(match->Self(), feet);
				controls.yaw = std::atan2(feet.x - door.center.x, feet.z - door.center.z);
				controls.pitch = -0.2f;
				const int obstacle = sim->DoorObstacle(index);
				return remote::Object({{"count", int64_t(found.size())}, {"door", int(index)}, {"obstacle", obstacle}, {"center", vec(door.center)}, {"open", double(sim->Doors()[index].open)}});
			});
	api.Change("scenario.monster", "Solo only: makes a creature enter at some distance in front of the robot.",
			{remote::Text("species", "creature").OneOf({"listener", "moth", "watcher", "crawler", "howler", "shade", "serpent", "skeleton", "doll", "reaper", "flesh_mass", "banshee", "gargoyle", "ghoul", "spectre", "animated_armor", "zombie", "flesh_head"}).Required(), remote::Number("distance", "metres").Between(1, 40).Default(5)}, [this](const remote::Args &a) -> remote::Reply {
				MissionSimulation *sim = match ? match->Scenario() : nullptr;
				const auto me = sim && InMission() ? sim->Player(match->Self()) : std::nullopt;
				if (!me)
					return remote::Error{remote::ErrorCode::Refused, "needs a solo mission"};
				for (int i = 0; i < int(Species::Count); ++i)
					if (a.Str("species") == SpeciesDef(Species(i)).id)
						return remote::Object({{"id", int(sim->SpawnMonster(Species(i), sim->Level().nav.Nearest(me->feet + ForwardXZ(controls.yaw) * a.Float("distance", 5.f), 3.f)))}});
				return remote::Error{remote::ErrorCode::NotFound, "unknown species"};
			});
	api.Change("scenario.cart", "Solo only: puts the cart in front of the robot and loads items into it, lightest first unless heavy.",
			{remote::Int("load", "how many items to load").Between(0, 60).Default(0), remote::Flag("heavy", "heaviest first").Default(false), remote::Number("turn", "degrees, 0: seen from behind").Default(0), remote::Flag("front", "brings the cart in front of the robot").Default(true)}, [this](const remote::Args &a) -> remote::Reply {
				MissionSimulation *sim = match ? match->Scenario() : nullptr;
				const auto me = sim && InMission() ? sim->Player(match->Self()) : std::nullopt;
				if (!me)
					return remote::Error{remote::ErrorCode::Refused, "needs a solo mission"};
				if (a.Bool("front", true))
					sim->MoveCart(sim->Level().nav.Nearest(me->feet + ForwardXZ(controls.yaw) * 1.4f, 2.f), controls.yaw + a.Float("turn", 0.f) * kPi / 180.f);
				std::vector<ItemView> items = sim->Items();
				std::ranges::sort(items, {}, [heavy = a.Bool("heavy", false)](const ItemView &i) { return ItemDef(i.kind).massKg * (heavy ? -1.f : 1.f); });
				int loaded = 0;
				for (const ItemView &i : items)
					if (loaded < int(a.Int("load")) && i.state == net::kItemWorld)
						loaded += sim->LoadCart(i.id);
				const CartView c = sim->Cart();
				return remote::Object({{"items", c.count}, {"value", int64_t(c.value)}, {"weight", double(c.weight)}, {"limit", double(c.limit)}, {"full", c.full}, {"pushed", c.pusher != 0}});
			});
	api.Change("scenario.mate", "Solo only: puts a second robot in front of the local one, out of service unless standing.",
			{remote::Flag("standing", "still working").Default(false)}, [this](const remote::Args &a) -> remote::Reply {
				MissionSimulation *sim = match ? match->Scenario() : nullptr;
				const auto me = sim && InMission() ? sim->Player(match->Self()) : std::nullopt;
				if (!me)
					return remote::Error{remote::ErrorCode::Refused, "needs a solo mission"};
				const uint16_t mate = uint16_t(match->Self() + 1);
				if (!sim->HasPlayer(mate))
					(void)sim->AddPlayer(mate, "Mate");
				sim->Teleport(mate, sim->Level().nav.Nearest(me->feet + ForwardXZ(controls.yaw) * 1.3f, 2.f));
				if (!a.Bool("standing", false))
					sim->Strike(mate, 1000.f);
				return remote::Object({{"id", int(mate)}});
			});
	api.Change("scenario.machine", "Solo only: puts the robot in front of a broken system, a lift panel, a locked door, the flooded stairs or the platform's console.",
			{remote::Text("what", "where to stand").OneOf({"system", "lift", "door", "water", "platform"}).Required(), remote::Int("index", "which system, or which lift panel (0: in the cabin, 1: above, 2: below)").Default(0), remote::Number("distance", "metres").Between(0.4, 8).Default(1.2),
			 remote::Flag("repair", "repairs the system first, or the one this depends on").Default(false), remote::Flag("tools", "puts the two tools it needs in the robot's pockets").Default(false)},
			[this, vec](const remote::Args &a) -> remote::Reply {
				MissionSimulation *sim = match ? match->Scenario() : nullptr;
				if (!sim || !InMission())
					return remote::Error{remote::ErrorCode::Refused, "needs a solo mission"};
				const LevelData &level = sim->Level();
				const std::string what = a.Str("what");
				const float far = a.Float("distance", 1.2f);
				int system = -1;
				FVector3 feet{}, spot{};
				if (what == "platform") {
					const FVector3 out = level.console - level.extractionCenter;
					feet = level.console - FVector3{out.x, 0.f, out.z}.Normalized() * far;
					spot = level.console + FVector3{0.f, 1.f, 0.f};
				} else if (what == "system" && !level.systems.empty()) {
					system = int(size_t(std::max<int64_t>(0, a.Int("index"))) % level.systems.size());
					const PropSpawn &prop = level.props[size_t(level.systems[size_t(system)].prop)];
					const FVector3 size = PropDef(prop.kind).size;
					feet = prop.Point({0.f, 0.02f, size.z * 0.5f + far});
					spot = prop.position + FVector3{0.f, std::min(size.y * 0.6f, 1.2f), 0.f};
				} else if (what == "lift" && level.elevator) {
					system = level.elevator->system;
					const int panel = int(std::clamp<int64_t>(a.Int("index"), 0, 2));
					spot = level.elevator->Panel(panel, sim->Lift()->platform.y);
					feet = spot + (panel == 0 ? FVector3{-far, 0.f, 0.f} : FVector3{0.f, 0.f, -far});
					feet.y = spot.y - 1.25f + 0.02f;
				} else if (what == "water" && level.flood) {
					system = level.flood->system;
					spot = {level.flood->stop.x, level.flood->surface, level.flood->stop.z};
					feet = level.nav.Nearest(FVector3{spot.x - far, std::min(0.f, spot.y - Flood::kWade + far * 0.8f), spot.z}, 1.5f);
				} else if (const auto door = std::ranges::find_if(level.doors, [](const Door &d) { return d.lock != 0; }); what == "door" && door != level.doors.end()) {
					for (size_t i = 0; i < level.systems.size(); ++i)
						system = level.systems[i].id == door->lock ? int(i) : system;
					feet = level.nav.Nearest(door->center + (door->alongX ? FVector3{0.f, 0.f, -float(door->swing) * far} : FVector3{-float(door->swing) * far, 0.f, 0.f}), 2.f);
					spot = door->center + FVector3{0.f, 1.2f, 0.f};
				} else {
					return remote::Error{remote::ErrorCode::NotFound, "none in this building"};
				}
				remote::Json out = remote::Object({{"systems", int64_t(level.systems.size())}, {"target", vec(spot)}});
				if (system >= 0) {
					const RepairSystem &s = level.systems[size_t(system)];
					if (a.Bool("tools", false))
						for (const ItemKind kind : s.tools)
							(void)sim->GiveTool(match->Self(), kind);
					if (a.Bool("repair", false))
						(void)sim->FinishRepair(size_t(system));
					out->Set("system", remote::Value(SystemDef(s.kind).id).Node());
					out->Set("effect", remote::Value(EffectName(s.effect)).Node());
					out->Set("needs", remote::Value(s.needs).Node());
				}
				sim->Teleport(match->Self(), feet);
				const FVector3 d = spot - (feet + FVector3{0.f, kEyeHeight, 0.f});
				controls.yaw = std::atan2(-d.x, -d.z);
				controls.pitch = std::atan2(d.y, std::hypot(d.x, d.z));
				return out;
			});
	api.Change("scenario.tools", "Solo only: puts tools in the robot's pockets.",
			{remote::ArrayOf("kinds", remote::Type::Text, "wrench, screwdriver, fuse, wire, valve_key, multimeter, plunger").Required(), remote::Number("integrity", "0 to 100").Between(0, 100).Default(100)}, [this](const remote::Args &a) -> remote::Reply {
				MissionSimulation *sim = match ? match->Scenario() : nullptr;
				if (!sim || !InMission())
					return remote::Error{remote::ErrorCode::Refused, "needs a solo mission"};
				int given = 0;
				for (const std::string &name : a.Strings("kinds"))
					for (int i = 0; i < int(ItemKind::Count); ++i)
						if (IsTool(ItemKind(i)) && name == ItemDef(ItemKind(i)).id)
							given += sim->GiveTool(match->Self(), ItemKind(i), a.Float("integrity", 100.f)) != 0;
				return remote::Object({{"given", given}});
			});
	const auto path = options.remoteFolder.empty() ? service->Start() : service->Start(options.remoteFolder);
	if (path.IsError())
		std::fprintf(stderr, "mute : pilotage indisponible (%s)\n", path.Error().c_str());
}

} // namespace mute
