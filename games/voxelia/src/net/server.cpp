// Serveur Voxelia (voir server.hpp).
#include <voxelia/plugins/value.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <csignal>
#include <deque>
#include <format>
#include <fstream>
#include <iostream>
#include <mutex>
#include <set>
#include <thread>

#if !defined(_WIN32)
#include <unistd.h>
#endif

#include <core/log.hpp>
#include <core/string.hpp>
#include <dataio/json.hpp>
#include <diagnostics/trace.hpp>
#include <i18n/i18n.hpp>
#include <jobs/jobs.hpp>
#include <sdl3/sdl3.hpp>

#include "voxelia/commands/commands.hpp"
#include "voxelia/common.hpp"
#include "voxelia/content/content.hpp"
#include "voxelia/content/hotreload.hpp"
#include "voxelia/game/game.hpp"
#include "voxelia/net/protocol.hpp"
#include "voxelia/net/server.hpp"
#include "voxelia/plugins/plugin_toolchain.hpp"
#include "voxelia/net/server_files.hpp"

namespace voxelia::net {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using N = dataio::Node;

namespace {

std::atomic<bool> g_signal{false};
extern "C" void OnSignal(int) { g_signal = true; }

double Seconds() { return std::chrono::duration<double>(Clock::now().time_since_epoch()).count(); }

std::string Lower(std::string_view s) { return std::string(String(std::string(s)).ToLower()); }

uint64_t MemoryBytes() {
#if defined(__linux__)
	std::ifstream in("/proc/self/statm");
	uint64_t pages = 0, resident = 0;
	in >> pages >> resident;
	return resident * uint64_t(::sysconf(_SC_PAGESIZE));
#else
	return 0;
#endif
}

int64_t ProcessId() {
#if defined(_WIN32)
	return 0;
#else
	return int64_t(::getpid());
#endif
}

/// Formulaire rempli par un joueur : aucun texte ne peut contenir un message fabriqué.
dataio::NodePtr CleanTexts(const dataio::NodePtr &j) {
	if (!j)
		return j;
	if (j->IsString())
		return N::MakeString(i18n::StripControls(j->AsString()));
	if (j->IsArray()) {
		dataio::NodePtr out = N::MakeArray();
		for (const dataio::NodePtr &x : j->AsArray())
			out->Push(CleanTexts(x));
		return out;
	}
	if (j->IsObject()) {
		dataio::NodePtr out = N::MakeObject();
		for (const auto &[key, x] : j->AsObject())
			out->Set(i18n::StripControls(key), CleanTexts(x));
		return out;
	}
	return j;
}

/// « verifier:sel:empreinte » : mot de passe déjà transformé par le client.
bool ReadVerifier(std::string_view text, std::vector<uint8_t> &salt, std::vector<uint8_t> &verifier) {
	constexpr std::string_view kPrefix = "verifier:";
	if (!text.starts_with(kPrefix))
		return false;
	text.remove_prefix(kPrefix.size());
	const size_t colon = text.find(':');
	if (colon == std::string_view::npos)
		return false;
	salt = FromHex(text.substr(0, colon));
	verifier = FromHex(text.substr(colon + 1));
	return salt.size() >= 8 && salt.size() <= 64 && verifier.size() == 32;
}

struct Client {
	enum class State : uint8_t { New, Auth, Playing, Console, Closing };
	std::unique_ptr<Connection> link;
	State state = State::New;
	std::string address, name, skin;
	std::string avatar; // apparence contrôlée (code de partage)
	uint64_t avatarHash = 0;
	double nextAvatar = 0; // une apparence toutes les deux secondes au plus
	Role role = Role::Survival;
	std::vector<uint8_t> nonce;
	double since = 0, lastHeard = 0, lastPing = 0, pingSent = 0, closeAt = 0;
	float ping = 0;
	// En jeu.
	ecs::Entity entity;
	Game::RemoteInput input;
	bool haveInput = false;
	math::FVector3 sentPosition{}, sentVelocity{};
	uint32_t teleport = 0, teleportAck = 0;
	uint32_t inventoryRevision = 1;
	std::array<ItemStack, 41> inventory{};
	ItemStack cursor;
	bool inventorySent = false;
	std::deque<math::IVec3> wanted; // chunks demandés
	std::set<uint64_t> wantedKeys;
	struct Look {
		std::string skin;
		uint32_t clip = 0;
		float scale = 1.f;
		bool operator==(const Look &) const = default;
	};
	std::unordered_map<uint64_t, Look> looks; // image, animation et taille déjà envoyées
	std::unordered_map<uint64_t, std::vector<uint8_t>> known; // entités déjà envoyées (dernier état)
	std::unordered_map<uint64_t, uint64_t> assemblies; // contenu envoyé (empreinte)
	std::vector<uint8_t> lastState;
	double nextState = 0, joined = 0;
	std::optional<std::string> kick;
	int commandBudget = 10;
	int framesThisSecond = 0;
};

class Server final : public GameSink, public ServerControl {
public:
	explicit Server(const ServerOptions &o) : m_options(o), m_dir(o.directory) {}
	~Server() override;
	bool Start();
	int Loop();

	// ── GameSink ──
	void Say(ecs::Entity to, std::string_view text, sdl3::Color color) override;
	void Sound(std::string_view sound, const math::FVector3 &at, float volume) override;
	void Ambient(ecs::Entity to, std::string_view sound, float volume, std::string_view channel, bool loop, float fadeIn, float fadeOut, bool music) override;
	void StopAmbient(ecs::Entity to, std::string_view channel, float fadeOut) override;
	void Particles(const math::IVec3 &at, voxel::BlockId block, int count, float speed, float size, float life) override;
	void OpenUi(ecs::Entity to, std::string_view kind, const Value &spec) override;
	void CloseUi(ecs::Entity to) override;
	void Highlight(ecs::Entity to, std::string_view id, const math::FVector3 &min, const math::FVector3 &max, sdl3::Color color) override;
	void Swing(const math::IVec3 &root, voxel::BlockId from, uint8_t orient) override;
	void Gesture(ecs::Entity who, int gesture) override;
	void PostEffect(ecs::Entity to, std::string_view name, float strength) override;
	// ── ServerControl ──
	std::string Run(Op op, const std::vector<std::string> &args, std::string_view by) override;
	[[nodiscard]] std::string ServerName() const override { return m_config.name; }

private:
	void Log(std::string_view line);
	void Activity(std::string_view by, std::string_view action, std::string_view detail) { AppendActivity(m_dir, by, action, detail); }
	void Accept();
	void Discovery();
	void Receive(Client &c);
	void Handle(Client &c, const Frame &f);
	void HandleHello(Client &c, Reader &r);
	void HandleAuth(Client &c, Reader &r);
	void HandleCommand(Client &c, std::string line);
	void HandleAppearance(Client &c, Reader &r);
	void SendAppearance(Client &c, uint64_t hash);
	void HandleInventory(Client &c, Reader &r);
	void Refuse(Client &c, std::string_view why);
	void Join(Client &c, Account &a);
	/// `key` : phrase qui reçoit le pseudo, puis `reason` si elle est donnée.
	void Leave(Client &c, std::string_view key, std::string_view reason = {});
	void Kick(Client &c, std::string_view why); // à la fin du tour : sûr depuis une commande ou un script
	void KickNow(Client &c, std::string_view why);
	void Step(double dt);
	/// Place et vitesse changées par une commande ou un script : dites au joueur.
	void SyncMotion(Client &c);
	void SendWorld(Client &c);
	void SendEntities(Client &c);
	void SendState(Client &c, double now);
	void SendInventory(Client &c);
	void SendPlayers();
	void SendTo(ecs::Entity to, ToClient type, const Writer &w);
	void Broadcast(ToClient type, const Writer &w);
	void FlushConsole();
	void SendStats();
	void SaveAll();
	void WriteItem(Writer &w, const ItemStack &s) const { w.U32(s.Empty() ? 0 : s.id).U16(uint16_t(s.Empty() ? 0 : std::clamp(s.count, 0, 65535))); }
	[[nodiscard]] static ItemStack ReadItem(Reader &r) {
		ItemStack s;
		s.id = r.U32();
		s.count = r.U16();
		if (!s.id || s.count <= 0)
			s = {};
		return s;
	}
	Client *ClientOf(ecs::Entity e);
	Client *ClientNamed(std::string_view name);
	[[nodiscard]] size_t PlayerCount() const;
	std::string CommandFrom(std::string_view line); // console
	void ReadPermissionChanges();
	std::string StatsText();

	ServerOptions m_options;
	fs::path m_dir;
	ServerConfig m_config;
	Accounts m_accounts;
	Settings m_settings;
	PluginSettingsStore m_pluginSettings;
	std::optional<sdl3::NetContext> m_net;
	std::optional<sdl3::TcpServer> m_listener;
	std::optional<sdl3::UdpSocket> m_beacon;
	Content m_content;
	HotReload m_hotReload;
	CommandRunner m_builder; // compilation des plugins modifiés
	bool m_buildPending = false;
	sdl3::Canvas m_canvas; // jamais dessiné
	sdl3::EventsManager m_events;
	ui::Context m_ui{m_canvas, m_events};
	std::unique_ptr<Game> m_game;
	std::vector<std::unique_ptr<Client>> m_clients;
	RuntimeInfo m_runtime;
	std::vector<std::pair<math::IVec3, voxel::BlockId>> m_blocks; // changés depuis le dernier envoi
	std::deque<std::string> m_console;
	uint64_t m_gameLines = 0;
	std::ofstream m_logFile;
	double m_started = 0, m_nextSave = 0, m_nextStats = 0, m_nextBackup = 0, m_stopAt = 0, m_lastPlayer = 0, m_nextEntities = 0, m_nextTime = 0, m_lastWarn = 0;
	bool m_restart = false, m_running = true;
	std::string m_stopReason;
	float m_tps = 60.f, m_frameMs = 0.f;
	uint64_t m_permissionRevision = 0;
	fs::file_time_type m_configTime{}, m_accountsTime{}, m_permTime{};
	double m_nextFiles = 0;
	std::thread m_stdin;
	std::mutex m_stdinLock;
	std::deque<std::string> m_stdinLines;
	std::map<std::string, std::deque<double>> m_failures; // mots de passe faux, par adresse
};

// ── Démarrage ───────────────────────────────────────────────────────────────
Server::~Server() {
	if (m_stdin.joinable())
		m_stdin.detach(); // bloqué sur la lecture : s'arrête avec le processus
}

void Server::Log(std::string_view line) {
	const std::string text = std::format("[{}] {}", NowText(), i18n::Localize(line));
	std::cout << text << std::endl;
	if (m_logFile)
		m_logFile << text << '\n' << std::flush;
	m_console.push_back(text);
	while (m_console.size() > 1000)
		m_console.pop_front();
	Writer w;
	w.Text(text);
	for (auto &c : m_clients)
		if (c->state == Client::State::Console)
			c->link->Send(ToClient::ConsoleLine, w);
}

bool Server::Start() {
	m_content.ApplyLanguage(m_options.language); // avant tout message ; les plugins la complètent plus bas
	std::error_code ec;
	fs::create_directories(m_dir / "logs", ec);
	m_logFile.open(m_dir / "logs" / "latest.log", std::ios::trunc);
	if (const auto c = ServerConfig::Load(m_dir))
		m_config = *c;
	else
		(void)(m_config = ServerConfig{}).Save(m_dir); // textes de départ dans la langue choisie
	m_accounts.Load(m_dir);
	const uint16_t port = m_options.port ? m_options.port : m_config.port;
	auto net = sdl3::NetContext::Create();
	if (!net) {
		Log(i18n::Msg("server.log.no_network"));
		return false;
	}
	m_net.emplace(std::move(net.Value()));
	auto listener = sdl3::TcpServer::Listen(port);
	if (!listener) {
		Log(i18n::Msg("server.log.listen_failed", port, std::string_view(listener.Error())));
		return false;
	}
	m_listener.emplace(std::move(listener.Value()));
	if (m_config.announce)
		if (auto udp = sdl3::UdpSocket::Open(kDiscoveryPort, sdl3::UdpOptions{true, true}))
			m_beacon.emplace(std::move(udp.Value()));
	std::set<std::string> disabled(m_config.disabledPlugins.begin(), m_config.disabledPlugins.end());
	if (!m_content.Load(m_options.plugins, Content::Selection(std::move(disabled), m_config.game, true), jobs::ThreadPool::Global())) {
		Log(i18n::Msg("server.log.no_plugins"));
		return false;
	}
	m_content.ApplyLanguage(m_options.language);
	// Monde : world/world.json (créé par la fenêtre de gestion), sinon un monde normal.
	const fs::path world = m_dir / "world";
	fs::create_directories(world, ec);
	WorldSettings ws = WorldSettings::Load(world).value_or(WorldSettings{});
	if (!fs::exists(world / "world.json", ec)) {
		ws.name = m_config.name;
		ws.seed = uint64_t(UnixNow()) % 1'000'000'000;
		ws.created = NowText();
	}
	ws.gameMode = 0;
	ws.cheats = m_config.cheats;
	ws.difficulty = m_config.difficulty;
	(void)ws.Save(world);
	m_settings.viewDistance = m_config.viewDistance;
	m_settings.verticalDistance = parameters::graphics::kVerticalDistance.value;
	m_settings.simulationDistance = parameters::performance::kSimulationDistance.value;
	m_game = std::make_unique<Game>(m_content, m_settings, m_pluginSettings, jobs::ThreadPool::Global(), nullptr, m_ui);
	GameOptions o;
	o.headless = true;
	o.sink = this;
	if (!m_game->Open(world, ws, o)) {
		Log(i18n::Msg("server.log.world_failed"));
		return false;
	}
	m_game->SetServerControl(this);
	m_game->onBlock = [this](const math::IVec3 &p, voxel::BlockId id) { m_blocks.emplace_back(p, id); };
	if (!m_config.pvp)
		m_game->Rights().SetRoles("action.pvp", 0);
	m_runtime = {ProcessId(), port, ToHex(RandomBytes(24))};
	(void)m_runtime.Save(m_dir);
	const double now = Seconds();
	m_started = m_lastPlayer = now;
	m_nextSave = now + m_config.autoSaveMinutes * 60.0;
	m_nextBackup = now + std::max(1, m_config.backupHours) * 3600.0;
	if (m_options.readStdin)
		m_stdin = std::thread([this] {
			for (std::string line; std::getline(std::cin, line);) {
				std::lock_guard lock(m_stdinLock);
				m_stdinLines.push_back(line);
			}
		});
	Log(i18n::Msg("server.log.ready", m_config.name, port, kVersion, AllCommands().size()));
	Activity(i18n::Msg("server.by.system"), i18n::Msg("server.activity.start"), i18n::Msg("server.activity.port", port));
	if (m_options.ready)
		*m_options.ready = true;
	return true;
}

int Server::Loop() {
	double last = Seconds();
	constexpr double kFrame = 1.0 / 60.0;
	while (m_running) {
		const double now = Seconds();
		const double dt = std::min(0.25, now - last);
		last = now;
		if (g_signal.exchange(false) || (m_options.stop && m_options.stop->load()))
			m_running = false;
		Step(dt);
		m_frameMs += (float((Seconds() - now) * 1000.0) - m_frameMs) * 0.05f;
		if (dt > 1e-4)
			m_tps += (float(1.0 / dt) - m_tps) * 0.05f;
		const double left = kFrame - (Seconds() - now);
		if (left > 0)
			std::this_thread::sleep_for(std::chrono::duration<double>(left));
	}
	// Arrêt : tout le monde est prévenu, tout est enregistré.
	const std::string why = m_stopReason.empty() ? i18n::Msg(m_restart ? "server.kick.restarting" : "server.kick.stopping") : m_stopReason;
	for (auto &c : m_clients)
		if (c->state == Client::State::Playing)
			KickNow(*c, why);
	SaveAll();
	Log(i18n::Msg(m_restart ? "server.reply.restarting" : "server.reply.stopping"));
	Activity(i18n::Msg("server.by.system"), i18n::Msg(m_restart ? "server.activity.restart" : "server.activity.stop"), m_stopReason);
	for (auto &c : m_clients)
		c->link->Close();
	m_clients.clear();
	m_game.reset();
	std::error_code ec;
	fs::remove(m_dir / "runtime.json", ec);
	return m_restart ? 75 : 0;
}

// ── Boucle ──────────────────────────────────────────────────────────────────
void Server::Step(double dt) {
	DIAG_ZONE("Server::Step");
	const double now = Seconds();
	Accept();
	Discovery();
	for (auto &c : m_clients)
		Receive(*c);
	for (auto &c : m_clients)
		if (c->kick && c->state != Client::State::Closing)
			KickNow(*c, *c->kick);
	// Connexions fermées ou muettes.
	for (auto &c : m_clients) {
		const bool silent = now - c->lastHeard > (c->state == Client::State::Playing ? 30.0 : c->state == Client::State::Console ? 1e9 : 15.0);
		if (c->state == Client::State::Closing ? now > c->closeAt : (!c->link->Alive() || silent)) {
			if (c->state == Client::State::Playing)
				Leave(*c, silent ? "server.player.timeout" : "server.player.left");
			c->link->Close();
			c->state = Client::State::Closing;
			c->closeAt = -1;
		}
	}
	std::erase_if(m_clients, [](const auto &c) { return c->state == Client::State::Closing && c->closeAt < 0; });
	{ // console du terminal
		std::deque<std::string> lines;
		{
			std::lock_guard lock(m_stdinLock);
			lines.swap(m_stdinLines);
		}
		for (const std::string &l : lines)
			if (const std::string r = CommandFrom(l); !r.empty())
				Log(r);
	}
	// Joueurs, puis le monde.
	const size_t players = PlayerCount();
	if (players)
		m_lastPlayer = now;
	for (auto &c : m_clients) {
		SyncMotion(*c);
		if (c->state != Client::State::Playing || !c->haveInput)
			continue;
		const auto *t = m_game->Ecs().Get<voxel::Transform>(c->entity);
		const auto *v = m_game->Ecs().Get<voxel::Velocity>(c->entity);
		if (!t || !v)
			continue;
		if (c->teleportAck != c->teleport) { // le client n'a pas encore reçu sa nouvelle place
			c->input.position = t->position;
			c->input.velocity = {};
		}
		m_game->UpdateRemotePlayer(c->entity, c->input, float(dt));
		c->input.primaryPresses = c->input.secondaryPresses = 0;
		c->input.keys.gesture = 0;
		c->input.keys.swapHands = false;
		c->sentPosition = t->position;
		c->sentVelocity = v->value;
	}
	m_game->Update({}, float(dt));
	if (players == 0 && !m_game->Paused() && now - m_started > 5)
		m_game->SetPaused(true); // personne : le monde attend
	else if (players > 0 && m_game->Paused() && m_gameLines != ~0ull)
		m_game->SetPaused(false);
	for (auto &c : m_clients)
		SyncMotion(*c);
	// Blocs changés : avant tout nouveau chunk (qui les contient déjà).
	if (!m_blocks.empty()) {
		Writer w;
		w.U32(uint32_t(m_blocks.size()));
		for (const auto &[p, id] : m_blocks)
			w.Cell(p).U16(uint16_t(m_game->World().GetBlock(p.x, p.y, p.z))).U8(m_game->World().GetOrient(p.x, p.y, p.z));
		m_blocks.clear();
		Broadcast(ToClient::Blocks, w);
	}
	const bool entities = now >= m_nextEntities;
	if (entities)
		m_nextEntities = now + 0.05;
	for (auto &c : m_clients) {
		if (c->state != Client::State::Playing)
			continue;
		SendWorld(*c);
		if (entities)
			SendEntities(*c);
		SendState(*c, now);
		SendInventory(*c);
		if (now - c->lastPing > 2.0) {
			c->lastPing = c->pingSent = now;
			c->framesThisSecond = 0;
			c->commandBudget = std::min(10, c->commandBudget + 6);
			Writer w;
			w.F32(c->ping);
			c->link->Send(ToClient::Ping, w);
		}
	}
	if (now >= m_nextTime) {
		m_nextTime = now + 1.0;
		Writer w;
		w.F32(m_game->TimeOfDay()).Bool(m_game->WorldInfo().dayCycle).I32(m_game->WorldInfo().dayLengthMinutes);
		Broadcast(ToClient::Time, w);
		Writer ww;
		ww.U8(uint8_t(m_game->CurrentWeather())).F32(0.f).F32(m_game->SeasonDate()).F32(m_game->SnowPack());
		Broadcast(ToClient::Weather, ww);
	}
	FlushConsole();
	if (now >= m_nextStats) {
		m_nextStats = now + 1.0;
		SendStats();
	}
	if (now >= m_nextSave) {
		m_nextSave = now + m_config.autoSaveMinutes * 60.0;
		SaveAll();
	}
	if (m_config.backupHours > 0 && now >= m_nextBackup) {
		m_nextBackup = now + m_config.backupHours * 3600.0;
		Log(Run(Op::Backup, {"auto"}, i18n::Msg("server.by.system")));
	}
	if (m_config.idleStopMinutes > 0 && players == 0 && now - m_lastPlayer > m_config.idleStopMinutes * 60.0) {
		m_stopReason = i18n::Msg("server.stop.reason.idle");
		m_running = false;
	}
	if (m_stopAt > 0) {
		const double left = m_stopAt - now;
		if (left <= 0)
			m_running = false;
		else if (const double step = left > 60 ? 60 : left > 10 ? 10 : left > 5 ? 5 : 1; now - m_lastWarn >= step) {
			m_lastWarn = now;
			const int seconds = int(std::ceil(left));
			Say({}, m_stopReason.empty() ? i18n::Msg(m_restart ? "server.countdown.restart" : "server.countdown.stop", seconds)
										  : i18n::Msg(m_restart ? "server.countdown.restart_reason" : "server.countdown.stop_reason", seconds, m_stopReason),
				sdl3::Rgba(255, 190, 90));
		}
	}
	// Code et définitions des plugins modifiés : recompilés et rechargés sans redémarrer.
	m_hotReload.Update(m_content.plugins, jobs::ThreadPool::Global());
	if (const FileChanges ch = m_hotReload.Take(); !ch.Empty()) {
		if (!ch.definitions.empty()) {
			m_content.ReloadDefinitions(jobs::ThreadPool::Global());
			m_content.ApplyLanguage(m_options.language);
		}
		if (!ch.definitions.empty() && ch.sources.empty())
			m_game->RequestReloadPlugins();
		if (!ch.sources.empty())
			m_buildPending = true;
		Log(i18n::Msg("server.log.plugins_reloaded", ch.sources.size(), ch.definitions.size()));
	}
	if (m_buildPending && !m_builder.Running()) { // en arrière-plan : le monde continue pendant la compilation
		std::vector<fs::path> dirs;
		for (const voxel::PluginInfo &m : m_content.plugins.Plugins())
			if (m.enabled && !m.sources.empty())
				dirs.push_back(m.directory);
		m_builder.Clear();
		(void)m_builder.Start(PluginBuildCommands(dirs, false));
		m_buildPending = false;
	}
	if (m_builder.Poll()) {
		if (m_builder.Succeeded())
			m_game->RequestReloadPlugins();
		else
			Log(i18n::Msg("plugin.log.build_errors") + "\n" + m_builder.LastOutput());
	}
	if (now >= m_nextFiles) {
		m_nextFiles = now + 1.0;
		ReadPermissionChanges();
	}
}

void Server::SyncMotion(Client &c) {
	if (c.state != Client::State::Playing || !c.haveInput)
		return;
	const auto *t = m_game->Ecs().Get<voxel::Transform>(c.entity);
	const auto *v = m_game->Ecs().Get<voxel::Velocity>(c.entity);
	if (!t || !v)
		return;
	bool riding = false;
	m_game->WithPlayer(c.entity, [&] { riding = m_game->Ridden().has_value(); });
	if (riding) { // le client suit lui-même son véhicule
		c.sentPosition = t->position;
		c.sentVelocity = v->value;
		return;
	}
	if ((t->position - c.sentPosition).LengthSq() > 1e-4f) {
		Writer w;
		w.U32(++c.teleport).Vec(t->position);
		c.link->Send(ToClient::Teleport, w);
		c.sentPosition = t->position;
	}
	if ((v->value - c.sentVelocity).LengthSq() > 1e-4f) {
		Writer w;
		w.Vec(v->value);
		c.link->Send(ToClient::Velocity, w);
		c.input.velocity = c.sentVelocity = v->value;
	}
}

void Server::ReadPermissionChanges() {
	// Autorisations modifiées par une commande : à tous les clients (complétion, aide).
	if (m_game->Rights().Revision() == m_permissionRevision)
		return;
	m_permissionRevision = m_game->Rights().Revision();
	for (auto &c : m_clients) {
		if (c->state != Client::State::Playing)
			continue;
		Writer w;
		std::vector<std::string> names;
		for (const CommandDef &d : AllCommands())
			if (m_game->Rights().Allowed(d.id, c->role))
				names.emplace_back(d.id);
		if (m_game->PluginsHost())
			for (const auto &m : m_game->PluginsHost()->Commands())
				if (m_game->Rights().Allowed(m.id, c->role))
					names.push_back(m.id);
		w.U32(uint32_t(names.size()));
		for (const std::string &n : names)
			w.Text(n);
		c->link->Send(ToClient::Commands, w);
	}
}

void Server::Accept() {
	for (int i = 0; i < 8; ++i) {
		auto socket = m_listener->Accept();
		if (!socket.IsSome())
			return;
		auto c = std::make_unique<Client>();
		c->link = std::make_unique<Connection>(std::move(socket.Value()), kMaxBeforeLogin);
		c->address = c->link->Address();
		c->since = c->lastHeard = Seconds();
		if (m_clients.size() >= size_t(m_config.maxPlayers) + 16) // connexions en trop : refusées tout de suite
			c->link->Close();
		else
			m_clients.push_back(std::move(c));
	}
}

void Server::Discovery() {
	if (!m_beacon)
		return;
	for (int i = 0; i < 8; ++i) {
		auto d = m_beacon->Receive();
		if (!d.IsSome())
			return;
		sdl3::ReceivedDatagram &in = d.Value();
		if (std::string_view(reinterpret_cast<const char *>(in.data.data()), in.data.size()) != kBeaconQuery)
			continue;
		ServerBeacon b;
		b.name = m_config.name.substr(0, 60);
		b.motd = m_config.motd.substr(0, 150);
		b.version = kVersion;
		b.port = m_runtime.port;
		b.players = int(PlayerCount());
		b.maxPlayers = m_config.maxPlayers;
		b.whitelist = m_config.whitelist;
		const auto out = EncodeBeacon(b);
		(void)m_beacon->Send(in.sender, in.port, out.data(), int(out.size()));
	}
}

// ── Réception ───────────────────────────────────────────────────────────────
void Server::Receive(Client &c) {
	if (c.state == Client::State::Closing)
		return;
	(void)c.link->Poll();
	while (auto f = c.link->Next()) {
		c.lastHeard = Seconds();
		if (++c.framesThisSecond > 1200 && c.state != Client::State::Console) { // bien plus que le jeu n'envoie
			Kick(c, i18n::Msg("server.kick.flood"));
			return;
		}
		Handle(c, *f);
		if (c.state == Client::State::Closing || c.kick)
			return;
	}
}

void Server::Refuse(Client &c, std::string_view why) {
	Writer w;
	w.Text(why);
	c.link->Send(ToClient::Refused, w);
	c.state = Client::State::Closing;
	c.closeAt = Seconds() + 1.0; // le temps que le message parte
}

void Server::Kick(Client &c, std::string_view why) {
	if (!c.kick)
		c.kick = std::string(why);
}

void Server::KickNow(Client &c, std::string_view why) {
	if (c.state == Client::State::Playing)
		Leave(c, "server.player.kicked", why);
	Writer w;
	w.Text(why);
	c.link->Send(ToClient::Kick, w);
	c.state = Client::State::Closing;
	c.closeAt = Seconds() + 1.0;
}

void Server::HandleHello(Client &c, Reader &r) {
	const uint16_t protocol = r.U16();
	(void)r.Text(40); // version
	c.name = r.Text(40);
	const uint8_t role = r.U8();
	c.skin = i18n::StripControls(r.Text(120));
	if (!r.Ok() || role >= kRoleCount)
		return Refuse(c, i18n::Msg("server.error.unreadable"));
	if (protocol != kProtocol)
		return Refuse(c, i18n::Msg("server.refuse.version"));
	if (!ValidName(c.name))
		return Refuse(c, i18n::Msg("ui.pseudo.validation"));
	if (const auto it = m_accounts.bannedAddresses.find(c.address); it != m_accounts.bannedAddresses.end())
		return Refuse(c, i18n::Msg("server.refuse.address_banned", it->second));
	auto &fails = m_failures[c.address];
	while (!fails.empty() && Seconds() - fails.front() > 300.0)
		fails.pop_front();
	if (fails.size() >= 8)
		return Refuse(c, i18n::Msg("server.refuse.too_many_attempts"));
	c.role = Role(role);
	const Account *a = m_accounts.Find(c.name);
	c.nonce = RandomBytes(16);
	const bool known = a && !a->verifier.empty();
	Writer w;
	w.Text(m_config.name).Text(m_config.motd).Bytes(c.nonce);
	w.Bool(known).Bytes(known ? FromHex(a->salt) : RandomBytes(16));
	const RoleAccess &access = m_config.roles[role];
	w.Bool(access.HasPassword()).Bytes(access.HasPassword() ? FromHex(access.salt) : std::vector<uint8_t>(16));
	w.Bool(m_config.requirePassword);
	c.link->Send(ToClient::Welcome, w);
	c.state = Client::State::Auth;
}

void Server::HandleAuth(Client &c, Reader &r) {
	const auto accountProof = r.Bytes(64), roleProof = r.Bytes(64), newSalt = r.Bytes(64), newVerifier = r.Bytes(64);
	if (!r.Ok())
		return Refuse(c, i18n::Msg("server.error.unreadable"));
	const int64_t now = UnixNow();
	Account *a = m_accounts.Find(c.name);
	if (a && a->BannedNow(now))
		return Refuse(c, i18n::Msg("server.refuse.banned") + (a->banReason.empty() ? "" : " " + i18n::Msg("server.ban.reason", a->banReason)) +
							 (a->banUntil ? " " + i18n::Msg("server.ban.time_left", (a->banUntil - now) / 60 + 1) : ""));
	// Propriétaire : le jeton de runtime.json, lisible seulement par l'utilisateur qui a lancé le serveur.
	const std::span token(reinterpret_cast<const uint8_t *>(m_runtime.token.data()), m_runtime.token.size());
	const bool owner = SameBytes(roleProof, PasswordProof(token, c.nonce));
	// Un rôle donné à un pseudo ne compte que si ce pseudo est protégé : sinon n'importe qui le prendrait.
	const bool locked = a && !a->verifier.empty();
	const bool admin = owner || (locked && a->named && a->role == Role::Admin);
	if (m_config.whitelist && !(a && a->whitelisted) && !admin)
		return Refuse(c, i18n::Msg("server.refuse.whitelist"));
	auto fail = [&](std::string_view why) {
		m_failures[c.address].push_back(Seconds());
		Log(i18n::Msg("server.log.refused", c.name, c.address, why));
		Refuse(c, why);
	};
	if (locked && !owner && !SameBytes(accountProof, PasswordProof(FromHex(a->verifier), c.nonce)))
		return fail(i18n::Msg("server.refuse.wrong_password"));
	if (!locked && !owner && m_config.requirePassword && newVerifier.size() != 32)
		return Refuse(c, i18n::Msg("server.refuse.password_required"));
	if (PlayerCount() >= size_t(m_config.maxPlayers) && !admin)
		return Refuse(c, i18n::Msg("server.refuse.full"));
	// Rôle demandé : ouvert à tous, donné par un administrateur, ou mot de passe du rôle.
	const RoleAccess &access = m_config.roles[size_t(c.role)];
	const bool named = owner || (locked && a->named && a->role >= c.role);
	const bool proved = access.HasPassword() && SameBytes(roleProof, PasswordProof(FromHex(access.verifier), c.nonce));
	const bool lowered = a && a->named && a->role < c.role; // rôle abaissé par un administrateur
	if (!named && !proved && (lowered || !access.open || access.HasPassword())) {
		if (lowered && !access.HasPassword())
			return Refuse(c, i18n::Msg("server.refuse.role_lowered", RoleText(a->role)));
		if (access.HasPassword())
			return fail(i18n::Msg("server.refuse.wrong_role_password", RoleText(c.role)));
		return Refuse(c, i18n::Msg("server.refuse.role_closed", RoleText(c.role)));
	}
	if (Client *old = ClientNamed(c.name)) {
		if (!locked && !owner) // sans mot de passe, on ne prend pas la place de quelqu'un
			return Refuse(c, i18n::Msg("server.refuse.name_in_use"));
		KickNow(*old, i18n::Msg("server.kick.elsewhere"));
	}
	Account &account = m_accounts.Get(c.name);
	c.name = account.name;
	if (account.verifier.empty() && !(account.named && account.role > Role::Survival) && newVerifier.size() == 32 && newSalt.size() >= 8) {
		account.salt = ToHex(newSalt);
		account.verifier = ToHex(newVerifier);
	}
	account.lastSeen = NowText();
	account.lastAddress = c.address;
	if (!account.named)
		account.role = std::min(c.role, Role::Creative);
	(void)m_accounts.Save();
	Join(c, account);
}

void Server::Join(Client &c, Account &a) {
	const std::string saved = m_game->World().Storage().GetMeta("player:" + Lower(a.name));
	c.entity = m_game->AddPlayer(c.name, c.role, c.skin, saved);
	c.state = Client::State::Playing;
	c.joined = Seconds();
	c.lastPing = c.joined;
	const auto *t = m_game->Ecs().Get<voxel::Transform>(c.entity);
	Writer w;
	w.U64(c.entity.Bits()).U8(uint8_t(c.role)).Vec(t ? t->position : math::FVector3{});
	m_game->WithPlayer(c.entity, [&] { w.F32(m_game->Yaw()).U8(uint8_t(m_game->Hotbar())); });
	const WorldSettings &ws = m_game->WorldInfo();
	w.Text(m_config.name).U64(ws.seed).I32(ws.generator).Text(ws.scriptGenerator).F32(ws.relief).Text(ws.terrain).I32(m_config.viewDistance);
	w.F32(m_game->TimeOfDay()).Bool(ws.dayCycle).I32(ws.dayLengthMinutes).I32(m_config.difficulty).Bool(m_config.cheats);
	const auto &blocks = m_content.blocks;
	w.U32(uint32_t(blocks.Count()));
	for (size_t i = 0; i < blocks.Count(); ++i)
		w.Text(blocks.Get(voxel::BlockId(i)).name);
	w.U32(uint32_t(m_content.items.size()));
	for (const ItemDef &d : m_content.items)
		w.Text(d.name);
	std::vector<std::pair<std::string, std::string>> plugins;
	for (const voxel::PluginInfo &m : m_content.plugins.Plugins())
		if (m.enabled && !m.serverOnly) // les joueurs n'ont pas besoin des plugins réservés aux serveurs
			plugins.emplace_back(m.id, m.name);
	w.U32(uint32_t(plugins.size()));
	for (const auto &[id, name] : plugins)
		w.Text(id).Text(name);
	w.Text(dataio::WriteJson(m_content.features.OverridesJson(), -1).CStr());
	c.link->SetMaxFrame(kMaxToServer);
	c.link->Send(ToClient::Accepted, w);
	Log(i18n::Msg("server.log.joined", c.name, RoleText(c.role), c.address));
	Activity(c.name, i18n::Msg("server.activity.join"), std::format("{} — {}", RoleText(c.role), c.address));
	Say({}, i18n::Msg("server.player.joined", c.name, RoleText(c.role)), sdl3::Rgba(140, 230, 140));
	if (!m_config.motd.empty())
		Say(c.entity, m_config.motd, sdl3::Rgba(255, 220, 140));
	m_permissionRevision = ~0ull; // commandes permises : à envoyer
	for (const auto &other : m_clients)
		if (other->state == Client::State::Playing && other->avatarHash) {
			Writer ref;
			ref.U64(other->entity.Bits()).U64(other->avatarHash);
			c.link->Send(ToClient::AvatarRef, ref);
		}
	SendPlayers();
}

void Server::HandleAppearance(Client &c, Reader &r) {
	const std::string code = r.Text(kMaxAppearance);
	if (!r.Ok())
		return Kick(c, i18n::Msg("server.error.unreadable"));
	if (Seconds() < c.nextAvatar)
		return Say(c.entity, i18n::Msg("server.avatar.too_fast"), sdl3::Rgba(255, 190, 110));
	c.nextAvatar = Seconds() + 2.0;
	// Le décodage ramène déjà tout dans les bornes ; les budgets (voxels, triangles, calques) sont ceux du
	// serveur, jamais ceux du fichier.
	const auto look = avatar::DecodeShareCode(code);
	if (!look || !avatar::Validate(*look).errors.empty())
		return Say(c.entity, i18n::Msg("server.avatar.refused"), sdl3::Rgba(255, 190, 110));
	c.avatar = avatar::EncodeShareCode(*look);
	c.avatarHash = core::HashString(c.avatar);
	c.skin = i18n::StripControls(look->baseSkin);
	m_game->Ecs().Add(c.entity, voxel::Skin{c.skin});
	Writer ref;
	ref.U64(c.entity.Bits()).U64(c.avatarHash);
	Broadcast(ToClient::AvatarRef, ref);
}

void Server::SendAppearance(Client &c, uint64_t hash) {
	for (const auto &other : m_clients)
		if (other->avatarHash == hash && hash) {
			Writer w;
			w.U64(hash).Text(other->avatar);
			c.link->Send(ToClient::AvatarData, w);
			return;
		}
}

void Server::Leave(Client &c, std::string_view key, std::string_view reason) {
	if (!c.entity)
		return;
	m_game->World().Storage().SetMeta("player:" + Lower(c.name), m_game->RemovePlayer(std::exchange(c.entity, {})));
	if (Account *a = m_accounts.Find(c.name)) {
		a->playSeconds += Seconds() - c.joined;
		a->lastSeen = NowText();
		(void)m_accounts.Save();
	}
	const std::string message = reason.empty() ? i18n::Msg(key, c.name) : i18n::Msg(key, c.name, reason);
	Log(message);
	Activity(c.name, i18n::Msg("server.activity.leave"), message);
	c.state = Client::State::Closing;
	c.closeAt = Seconds() + 1.0;
	Say({}, message, sdl3::Rgba(200, 200, 160));
	SendPlayers();
}

void Server::Handle(Client &c, const Frame &f) {
	Reader r(f.data);
	const auto type = ToServer(f.type);
	if (c.state == Client::State::New) {
		if (type == ToServer::Hello)
			return HandleHello(c, r);
		if (type == ToServer::ConsoleHello) { // fenêtre de gestion, sur la même machine
			const std::string token = r.Text(100);
			const std::span a(reinterpret_cast<const uint8_t *>(token.data()), token.size()), b(reinterpret_cast<const uint8_t *>(m_runtime.token.data()), m_runtime.token.size());
			if (!r.Ok() || !SameBytes(a, b))
				return Refuse(c, i18n::Msg("server.refuse.token"));
			c.state = Client::State::Console;
			for (const std::string &l : m_console) {
				Writer w;
				w.Text(l);
				c.link->Send(ToClient::ConsoleLine, w);
			}
			m_nextStats = 0;
			return;
		}
		return Refuse(c, i18n::Msg("server.refuse.unexpected"));
	}
	if (c.state == Client::State::Auth) {
		if (type == ToServer::Auth)
			return HandleAuth(c, r);
		return Refuse(c, i18n::Msg("server.refuse.unexpected"));
	}
	if (c.state == Client::State::Console) {
		if (type == ToServer::Command) {
			const std::string line = i18n::StripControls(r.Text(8192));
			if (!r.Ok())
				return;
			Log("> " + HidePassword(line));
			const std::string reply = CommandFrom(line);
			if (!reply.empty())
				Log(reply);
			Activity(i18n::Msg("server.by.console"), i18n::Msg("server.activity.command"), HidePassword(line));
		}
		return;
	}
	switch (type) {
	case ToServer::Input: {
		Game::RemoteInput in;
		const uint32_t ack = r.U32();
		in.position = r.Vec();
		in.velocity = r.Vec();
		in.yaw = r.F32();
		in.pitch = r.F32();
		const uint16_t flags = r.U16();
		in.hotbar = r.U8();
		in.avatarState = r.U8();
		in.swimStyle = r.U8();
		in.primaryPresses = r.U8();
		in.secondaryPresses = r.U8();
		in.keys.moveX = std::clamp(r.F32(), -1.f, 1.f);
		in.keys.moveZ = std::clamp(r.F32(), -1.f, 1.f);
		in.keys.gesture = r.U8();
		if (!r.Ok())
			return Kick(c, i18n::Msg("server.error.unreadable"));
		in.onGround = flags & 1;
		in.flying = flags & 2;
		in.crouching = flags & 4;
		in.keys.primary = flags & 8;
		in.keys.secondary = flags & 16;
		in.keys.use = flags & 32;
		in.keys.jump = flags & 64;
		in.keys.crouch = flags & 128;
		in.keys.sprint = flags & 256;
		in.keys.swapHands = flags & 512;
		// Gestes d'un envoi pas encore appliqué : gardés.
		in.primaryPresses += c.input.primaryPresses;
		in.secondaryPresses += c.input.secondaryPresses;
		in.keys.swapHands = in.keys.swapHands != c.input.keys.swapHands;
		if (in.keys.gesture == 0)
			in.keys.gesture = c.input.keys.gesture;
		c.teleportAck = ack;
		if (!c.haveInput)
			if (const auto *t = m_game->Ecs().Get<voxel::Transform>(c.entity))
				c.sentPosition = t->position;
		if (c.haveInput && ack == c.teleport) { // déplacement impossible : ramené à sa place
			const auto *t = m_game->Ecs().Get<voxel::Transform>(c.entity);
			if (t && (in.position - t->position).Length() > 24.f) {
				Writer w;
				w.U32(++c.teleport).Vec(t->position);
				c.link->Send(ToClient::Teleport, w);
				in.position = t->position;
			}
		}
		c.input = in;
		c.haveInput = true;
		break;
	}
	case ToServer::ChunkRequest: {
		const uint32_t n = r.U32();
		for (uint32_t i = 0; i < n && i < 512 && r.Ok(); ++i) {
			const math::IVec3 p = r.Cell();
			if (r.Ok() && c.wanted.size() < 4096 && c.wantedKeys.insert(voxel::MakeChunkKey(p)).second)
				c.wanted.push_back(p);
		}
		break;
	}
	case ToServer::Inventory: HandleInventory(c, r); break;
	case ToServer::Craft: {
		const std::string id = r.Text(120);
		if (r.Ok())
			m_game->WithPlayer(c.entity, [&] { (void)m_game->CraftRecipe(id); });
		break;
	}
	case ToServer::DropItem: {
		const uint32_t raw = r.U32();
		const uint16_t count = r.U16();
		if (!r.Ok())
			return Kick(c, i18n::Msg("server.error.unreadable"));
		const ItemId id = ItemId(raw);
		const bool exists = id != 0 && (IsBlockItem(id) ? id < m_content.blocks.Count() : m_content.Item(id) != nullptr);
		if (exists && count > 0)
			m_game->WithPlayer(c.entity, [&] { (void)m_game->DropFromInventory(id, std::min<int>(count, 4096)); });
		break;
	}
	case ToServer::FormSubmit: {
		const std::string form = i18n::StripControls(r.Text(120)), json = r.Text(65536);
		if (auto parsed = dataio::ParseJson(json); r.Ok() && parsed)
			m_game->WithPlayer(c.entity, [&] { m_game->SubmitRemoteForm(form, ValueFromJson(CleanTexts(parsed.Value()))); });
		break;
	}
	case ToServer::FormClose: {
		const std::string form = i18n::StripControls(r.Text(120));
		if (r.Ok())
			m_game->WithPlayer(c.entity, [&] { m_game->CloseRemoteForm(form); });
		break;
	}
	case ToServer::SlotsClosed:
		m_game->WithPlayer(c.entity, [&] { m_game->CloseSlots(); });
		break;
	case ToServer::Command: {
		std::string line = r.Text(4096);
		if (r.Ok())
			HandleCommand(c, std::move(line));
		break;
	}
	case ToServer::Appearance: HandleAppearance(c, r); break;
	case ToServer::AvatarNeed: SendAppearance(c, r.U64()); break;
	case ToServer::Pong: c.ping = float((Seconds() - c.pingSent) * 1000.0); break;
	case ToServer::Bye: Leave(c, "server.player.quit"); break;
	default: break;
	}
}

void Server::HandleCommand(Client &c, std::string line) {
	if (--c.commandBudget < -20)
		return Kick(c, i18n::Msg("server.kick.flood"));
	if (c.commandBudget < 0) {
		Say(c.entity, i18n::Msg("server.chat.slow_down"), sdl3::Rgba(255, 190, 90));
		return;
	}
	line = i18n::StripControls(line); // un joueur ne peut pas fabriquer un message
	line = std::string(StringView(line).Trim());
	if (line.empty())
		return;
	if (line[0] == '/') {
		Log(std::format("{} : {}", c.name, HidePassword(line)));
		const std::string reply = m_game->RunCommand(c.entity, c.name, c.role, line);
		if (c.state != Client::State::Playing || reply.empty())
			return;
		Writer w;
		w.Text(reply);
		c.link->Send(ToClient::Reply, w);
		return;
	}
	const Account *a = m_accounts.Find(c.name);
	if (a && a->MutedNow(UnixNow()))
		return Say(c.entity, i18n::Msg("server.chat.muted"), sdl3::Rgba(255, 140, 120));
	if (!m_game->Rights().Allowed("action.chat", c.role))
		return Say(c.entity, i18n::Msg("server.chat.role_denied"), sdl3::Rgba(255, 140, 120));
	std::string clean;
	for (const char ch : line.substr(0, 500))
		if (static_cast<unsigned char>(ch) >= 32)
			clean += ch;
	bool refused = false;
	m_game->WithPlayer(c.entity, [&] {
		refused = m_game->Emit("player_chat", Value(Map{{"player", Value(double(c.entity.Bits()))}, {"name", Value(c.name)}, {"text", Value(clean)}}));
	});
	Log(std::format("{}<{}> {}", refused ? "[x] " : "", c.name, clean));
	if (refused)
		return; // le plugin a répondu lui-même au joueur
	Say({}, std::format("<{}> {}", c.name, clean), sdl3::Rgba(235, 238, 244));
}

void Server::HandleInventory(Client &c, Reader &r) {
	const uint32_t revision = r.U32();
	std::array<ItemStack, 41> next{};
	for (ItemStack &s : next)
		s = ReadItem(r);
	const ItemStack cursor = ReadItem(r);
	const bool slots = r.Bool();
	std::vector<ItemStack> window;
	if (slots) {
		const uint32_t n = r.U32();
		for (uint32_t i = 0; i < n && i < 108 && r.Ok(); ++i)
			window.push_back(ReadItem(r));
	}
	if (!r.Ok())
		return Kick(c, i18n::Msg("server.error.unreadable"));
	if (revision != c.inventoryRevision) { // dépassé : le serveur a changé l'inventaire entre-temps
		c.inventorySent = false;
		if (slots)
			m_game->WithPlayer(c.entity, [&] { m_game->ResendSlots(); });
		return;
	}
	m_game->WithPlayer(c.entity, [&] {
		// Rien ne peut apparaître : le total de chaque objet ne peut pas augmenter (sauf en créatif).
		std::map<ItemId, int64_t> before, after;
		for (const ItemStack &s : m_game->InventorySnapshot())
			if (!s.Empty())
				before[s.id] += s.count;
		if (!m_game->Cursor().Empty())
			before[m_game->Cursor().id] += m_game->Cursor().count;
		List items;
		if (slots)
			if (const Value now = m_game->SlotsValue(); now.IsList())
				for (const Value &it : *now.AsList())
					if (const List *l = it.AsList(); l && l->size() >= 3)
						before[m_content.FindItem((*l)[1].AsString())] += int64_t((*l)[2].AsNumber(0));
		auto add = [&](const ItemStack &s) {
			if (!s.Empty())
				after[s.id] += s.count;
		};
		for (const ItemStack &s : next)
			add(s);
		add(cursor);
		for (size_t i = 0; i < window.size(); ++i) {
			add(window[i]);
			if (!window[i].Empty())
				items.emplace_back(List{Value(double(i)), Value(m_content.ItemName(window[i].id)), Value(double(window[i].count))});
		}
		bool valid = !m_game->Visitor() && (!slots || !m_game->SlotsId().empty());
		for (const auto &[id, n] : after) {
			const bool exists = IsBlockItem(id) ? id < m_content.blocks.Count() : m_content.Item(id) != nullptr;
			valid = valid && exists && (m_game->Creative() || n <= before[id]);
		}
		for (const ItemStack &s : next)
			valid = valid && (s.Empty() || s.count <= std::max(1, m_content.MaxStack(s.id)));
		if (!valid) {
			c.inventorySent = false; // remis comme sur le serveur
			if (slots)
				m_game->ResendSlots();
			return;
		}
		m_game->SetInventory(next);
		m_game->SetCursor(cursor);
		c.inventory = next;
		c.cursor = cursor;
		if (slots)
			(void)m_game->SetSlotsItems(Value(std::move(items)));
	});
}

// ── Envoi ───────────────────────────────────────────────────────────────────
void Server::SendTo(ecs::Entity to, ToClient type, const Writer &w) {
	if (!to)
		return Broadcast(type, w);
	if (Client *c = ClientOf(to))
		c->link->Send(type, w);
}

void Server::Broadcast(ToClient type, const Writer &w) {
	for (auto &c : m_clients)
		if (c->state == Client::State::Playing)
			c->link->Send(type, w);
}

void Server::SendWorld(Client &c) {
	const auto *t = m_game->Ecs().Get<voxel::Transform>(c.entity);
	if (!t || c.wanted.empty() || c.link->Pending() > (1 << 20))
		return;
	const math::IVec3 at = voxel::ChunkOfPosition(t->position);
	const int far = m_config.viewDistance + 3;
	Writer drop;
	uint32_t dropped = 0;
	size_t sent = 0;
	for (size_t i = c.wanted.size(); i-- > 0 && sent < 24;) {
		const math::IVec3 p = c.wanted.front();
		c.wanted.pop_front();
		const math::IVec3 d = p - at;
		if (d.x * d.x + d.z * d.z > far * far || std::abs(d.y) > 8) {
			drop.Cell(p);
			++dropped;
			c.wantedKeys.erase(voxel::MakeChunkKey(p));
			continue;
		}
		const std::vector<uint8_t> blob = m_game->World().EncodeForNetwork(p);
		if (blob.empty()) { // pas encore prêt : plus tard
			c.wanted.push_back(p);
			continue;
		}
		Writer w;
		w.Cell(p).Bytes(blob);
		c.link->Send(ToClient::Chunk, w);
		c.wantedKeys.erase(voxel::MakeChunkKey(p));
		++sent;
	}
	if (dropped) {
		Writer w;
		w.U32(dropped);
		std::vector<uint8_t> all(w.Data().begin(), w.Data().end());
		all.insert(all.end(), drop.Data().begin(), drop.Data().end());
		c.link->SendFrame(uint8_t(ToClient::ChunkDrop), all);
	}
}

void Server::SendEntities(Client &c) {
	const auto *self = m_game->Ecs().Get<voxel::Transform>(c.entity);
	if (!self)
		return;
	std::vector<ecs::Entity> near;
	m_game->World().QueryEntities(self->position, 80.f, near);
	// Les joueurs, même loin, restent visibles un peu plus longtemps.
	for (const PlayerRef &p : m_game->Players())
		if (p.entity != c.entity)
			if (const auto *t = m_game->Ecs().Get<voxel::Transform>(p.entity); t && (t->position - self->position).Length() < 160.f && std::ranges::find(near, p.entity) == near.end())
				near.push_back(p.entity);
	Writer w;
	uint32_t count = 0;
	std::set<uint64_t> seen;
	Writer body;
	for (const ecs::Entity e : near) {
		if (e == c.entity)
			continue;
		const auto *t = m_game->Ecs().Get<voxel::Transform>(e);
		const auto *k = m_game->Ecs().Get<voxel::Kind>(e);
		if (!t || !k || k->id == "voxel:assembly")
			continue;
		const uint64_t id = e.Bits();
		const bool player = m_game->IsPlayer(e);
		seen.insert(id);
		Writer one;
		one.Vec(t->position).F32(std::remainder(t->yaw, math::TAU));
		const auto *h = m_game->Ecs().Get<voxel::Health>(e);
		one.F32(h ? h->current : 1.f);
		bool hidden = false;
		if (player) {
			m_game->WithPlayer(e, [&] {
				hidden = m_game->Visitor(); // les visiteurs ne se voient pas
				const auto inv = m_game->InventorySnapshot();
				one.F32(m_game->Camera().pitch).U8(uint8_t(m_game->PlayerState())).U8(uint8_t(m_game->SwimStyle()));
				one.U8(uint8_t((m_game->Crouching() ? 1 : 0) | (m_game->PlayerGravity() < 0.f ? 2 : 0) | (m_game->Swinging() ? 4 : 0)));
				one.U32(inv[size_t(m_game->Hotbar())].Empty() ? 0 : inv[size_t(m_game->Hotbar())].id).U32(inv[40].Empty() ? 0 : inv[40].id);
				for (size_t a = 36; a < 40; ++a)
					one.U32(inv[a].Empty() ? 0 : inv[a].id);
			});
		}
		if (hidden) {
			seen.erase(id);
			continue;
		}
		std::vector<uint8_t> bytes(one.Data().begin(), one.Data().end());
		auto it = c.known.find(id);
		const auto *s = m_game->Ecs().Get<voxel::Skin>(e);
		const auto *p = m_game->Ecs().Get<voxel::Props>(e);
		const auto *clip = m_game->Ecs().Get<voxel::PlayedClip>(e);
		const auto *growth = m_game->Ecs().Get<voxel::Growth>(e);
		Client::Look look{s ? s->id : std::string(), clip ? clip->serial : 0u, growth ? growth->scale : 1.f};
		const bool known = it != c.known.end(), fresh = !known || (!player && c.looks[id] != look);
		if (!fresh && it->second == bytes)
			continue;
		body.U64(id).Bool(fresh).Bool(player);
		if (fresh) {
			body.Bool(!known);
			body.Text(k->id).Text(s ? s->id : std::string()).Text(p && k->id == "voxel:item" ? p->json : std::string());
			body.Text(clip ? clip->name : std::string()).Bool(clip && clip->loop).F32(look.scale);
			c.looks[id] = std::move(look);
			if (player)
				body.Text(m_game->PlayerName(e)).U8(uint8_t(m_game->PlayerRole(e)));
		}
		body.Bytes(bytes);
		++count;
		c.known[id] = std::move(bytes);
	}
	std::vector<uint64_t> gone;
	for (const auto &[id, bytes] : c.known)
		if (!seen.contains(id))
			gone.push_back(id);
	for (const uint64_t id : gone)
		c.known.erase(id), c.looks.erase(id);
	// Assemblages mobiles (cabines d'ascenseur).
	for (const auto &[bits, a] : m_game->Assemblies()) {
		const auto *t = m_game->Ecs().Get<voxel::Transform>(a.entity);
		const auto *v = m_game->Ecs().Get<voxel::Velocity>(a.entity);
		if (!t || !v || (t->position - self->position).Length() > 128.f)
			continue;
		Writer out;
		uint64_t hash = 1469598103934665603ull;
		for (size_t i = 0; i < a.clip.cells.size(); ++i)
			hash = (hash ^ (uint64_t(a.clip.cells[i]) << 8 | (a.clip.orient.empty() ? 0u : a.clip.orient[i]))) * 1099511628211ull;
		const auto known = c.assemblies.find(bits);
		const bool full = known == c.assemblies.end() || known->second != hash;
		c.assemblies[bits] = hash;
		out.U64(bits).Vec(t->position).Vec(v->value).Bool(full);
		if (full) {
			out.Bool(a.carry).Cell(a.clip.size).U32(uint32_t(a.clip.cells.size()));
			for (size_t i = 0; i < a.clip.cells.size(); ++i)
				out.U16(uint16_t(a.clip.cells[i])).U8(a.clip.orient.empty() ? uint8_t{0} : a.clip.orient[i]);
		}
		c.link->Send(ToClient::Assembly, out);
	}
	for (auto it = c.assemblies.begin(); it != c.assemblies.end();) {
		if (m_game->Assemblies().contains(it->first)) {
			++it;
			continue;
		}
		gone.push_back(it->first);
		it = c.assemblies.erase(it);
	}
	if (!count && gone.empty())
		return;
	w.U32(count);
	std::vector<uint8_t> all(w.Data().begin(), w.Data().end());
	all.insert(all.end(), body.Data().begin(), body.Data().end());
	Writer tail;
	tail.U32(uint32_t(gone.size()));
	for (const uint64_t id : gone)
		tail.U64(id);
	all.insert(all.end(), tail.Data().begin(), tail.Data().end());
	c.link->SendFrame(uint8_t(ToClient::Entities), all);
}

void Server::SendState(Client &c, double now) {
	if (now < c.nextState)
		return;
	c.nextState = now + 0.05;
	Writer w;
	m_game->WithPlayer(c.entity, [&] {
		const auto *h = m_game->Ecs().Get<voxel::Health>(c.entity);
		w.U8(uint8_t(m_game->PlayerMode()));
		w.U8(uint8_t((m_game->CanFly() ? 1 : 0) | (m_game->God() ? 2 : 0) | (m_game->Frozen() ? 4 : 0)));
		w.F32(h ? h->current : 20.f).F32(h ? h->max : 20.f).F32(m_game->Hunger()).F32(m_game->Saturation()).F32(m_game->Air()).I32(m_game->Xp());
		w.F32(std::round(m_game->DeathTimer() * 10.f) / 10.f).Text(m_game->DeathCause()).F32(m_game->PlayerGravity());
		const auto &mv = m_game->Movement();
		w.F32(mv.speed).F32(mv.jump).F32(mv.mining).F32(mv.gravity).F32(m_game->SpeedScale());
		const auto [cell, progress] = m_game->Mining();
		w.Cell(cell).F32(progress);
		const auto seat = m_game->Seat();
		w.Bool(seat.seated).Bool(seat.bed).Vec(seat.anchor).Vec(seat.lie);
		const auto &fx = m_game->Effects(c.entity);
		w.U8(uint8_t(std::min<size_t>(fx.size(), 40)));
		for (size_t i = 0; i < std::min<size_t>(fx.size(), 40); ++i)
			w.Text(fx[i].id).F32(std::ceil(fx[i].remaining)).U8(uint8_t(fx[i].level));
		const auto &ride = m_game->Ridden();
		w.U64(ride ? ride->vehicle.Bits() : 0).Bool(ride.has_value()).Vec(ride ? ride->seat : math::FVector3{});
	});
	std::vector<uint8_t> bytes(w.Data().begin(), w.Data().end());
	if (bytes == c.lastState)
		return;
	c.lastState = bytes;
	c.link->Send(ToClient::State, w);
}

void Server::SendInventory(Client &c) {
	std::array<ItemStack, 41> now{};
	ItemStack cursor;
	m_game->WithPlayer(c.entity, [&] {
		now = m_game->InventorySnapshot();
		cursor = m_game->Cursor();
	});
	auto same = [](const ItemStack &a, const ItemStack &b) { return a.id == b.id && a.count == b.count; };
	if (c.inventorySent && std::ranges::equal(now, c.inventory, same) && same(cursor, c.cursor))
		return;
	c.inventory = now;
	c.cursor = cursor;
	c.inventorySent = true;
	Writer w;
	w.U32(++c.inventoryRevision);
	for (const ItemStack &s : now)
		WriteItem(w, s);
	WriteItem(w, cursor);
	c.link->Send(ToClient::Inventory, w);
}

void Server::SendPlayers() {
	Writer w;
	const auto players = m_game->Players();
	w.U32(uint32_t(players.size()));
	for (const PlayerRef &p : players)
		w.Text(p.name).U8(uint8_t(p.role));
	Broadcast(ToClient::Players, w);
}

void Server::Say(ecs::Entity to, std::string_view text, sdl3::Color color) {
	Writer w;
	w.Text(text).U8(color.r).U8(color.g).U8(color.b).U8(color.a);
	SendTo(to, ToClient::Say, w);
}
void Server::Sound(std::string_view sound, const math::FVector3 &at, float volume) {
	Writer w;
	w.Text(sound).Vec(at).F32(volume);
	for (auto &c : m_clients)
		if (c->state == Client::State::Playing)
			if (const auto *t = m_game->Ecs().Get<voxel::Transform>(c->entity); t && (t->position - at).Length() < 32.f)
				c->link->Send(ToClient::Sound, w);
}
void Server::Ambient(ecs::Entity to, std::string_view sound, float volume, std::string_view channel, bool loop, float fadeIn, float fadeOut, bool music) {
	Writer w;
	w.Text(sound).F32(volume).Text(channel).Bool(loop).F32(fadeIn).F32(fadeOut).Bool(music);
	SendTo(to, ToClient::Ambient, w);
}
void Server::StopAmbient(ecs::Entity to, std::string_view channel, float fadeOut) {
	Writer w;
	w.Text(channel).F32(fadeOut);
	SendTo(to, ToClient::StopAmbient, w);
}
void Server::Particles(const math::IVec3 &at, voxel::BlockId block, int count, float speed, float size, float life) {
	Writer w;
	w.Cell(at).U16(uint16_t(block)).U16(uint16_t(std::clamp(count, 0, 1000))).F32(speed).F32(size).F32(life);
	for (auto &c : m_clients)
		if (c->state == Client::State::Playing)
			if (const auto *t = m_game->Ecs().Get<voxel::Transform>(c->entity); t && (t->position - at.ToFloat()).Length() < 48.f)
				c->link->Send(ToClient::Particles, w);
}
void Server::OpenUi(ecs::Entity to, std::string_view kind, const Value &spec) {
	Writer w;
	w.Text(kind).Text(dataio::WriteJson(ValueToJson(spec), -1).CStr());
	SendTo(to, ToClient::OpenUi, w);
}
void Server::CloseUi(ecs::Entity to) { SendTo(to, ToClient::CloseUi, {}); }
void Server::Highlight(ecs::Entity to, std::string_view id, const math::FVector3 &min, const math::FVector3 &max, sdl3::Color color) {
	Writer w;
	w.Text(id).Vec(min).Vec(max).U8(color.r).U8(color.g).U8(color.b).U8(color.a);
	SendTo(to, ToClient::Highlight, w);
}
void Server::Swing(const math::IVec3 &root, voxel::BlockId from, uint8_t orient) {
	Writer w;
	w.Cell(root).U16(uint16_t(from)).U8(orient);
	Broadcast(ToClient::Swing, w);
}
void Server::Gesture(ecs::Entity who, int gesture) {
	Writer w;
	w.U64(who.Bits()).U8(uint8_t(gesture));
	Broadcast(ToClient::Gesture, w);
}
void Server::PostEffect(ecs::Entity to, std::string_view name, float strength) {
	Writer w;
	w.Text(name).F32(strength);
	SendTo(to, ToClient::PostEffect, w);
}

// ── Administration ──────────────────────────────────────────────────────────
Client *Server::ClientOf(ecs::Entity e) {
	for (auto &c : m_clients)
		if (c->state == Client::State::Playing && c->entity == e)
			return c.get();
	return nullptr;
}

Client *Server::ClientNamed(std::string_view name) {
	const std::string want = Lower(name);
	for (auto &c : m_clients)
		if (c->state == Client::State::Playing && Lower(c->name) == want)
			return c.get();
	return nullptr;
}

size_t Server::PlayerCount() const {
	return size_t(std::ranges::count_if(m_clients, [](const auto &c) { return c->state == Client::State::Playing; }));
}

std::string Server::CommandFrom(std::string_view line) {
	const std::string clean = i18n::StripControls(line);
	const std::string text(StringView(clean).Trim());
	if (text.empty())
		return {};
	return m_game->RunCommand({}, i18n::Msg("server.by.console"), Role::Admin, text);
}

void Server::FlushConsole() {
	// Messages de la partie (plugins, erreurs) : dans le journal du serveur.
	const uint64_t revision = m_game->ConsoleRevision();
	if (revision == m_gameLines)
		return;
	auto &lines = m_game->ConsoleLines();
	const size_t fresh = std::min<size_t>(size_t(revision - m_gameLines), lines.size());
	for (size_t i = lines.size() - fresh; i < lines.size(); ++i)
		Log(lines[i]);
	m_gameLines = revision;
}

void Server::SaveAll() {
	for (auto &c : m_clients)
		if (c->state == Client::State::Playing)
			m_game->WithPlayer(c->entity, [&] { m_game->World().Storage().SetMeta("player:" + Lower(c->name), m_game->SavePlayerState()); });
	m_game->Save();
	(void)m_accounts.Save();
}

std::string Server::StatsText() {
	const auto s = m_game->World().Stats();
	const int64_t up = int64_t(Seconds() - m_started);
	return i18n::Msg("server.reply.stats", m_config.name, PlayerCount(), m_config.maxPlayers,
					   std::min(m_tps, 60.f), m_frameMs, double(MemoryBytes()) / 1048576.0, s.loadedChunks, s.entities, up / 3600, up / 60 % 60);
}

void Server::SendStats() {
	if (std::ranges::none_of(m_clients, [](const auto &c) { return c->state == Client::State::Console; }))
		return;
	dataio::NodePtr o = N::MakeObject(), list = N::MakeArray();
	const auto s = m_game->World().Stats();
	o->Set("tps", N::MakeFloat(double(std::min(m_tps, 60.f))));
	o->Set("ms", N::MakeFloat(double(m_frameMs)));
	o->Set("memory", N::MakeInt(int64_t(MemoryBytes())));
	o->Set("chunks", N::MakeInt(int64_t(s.loadedChunks)));
	o->Set("entities", N::MakeInt(int64_t(s.entities)));
	o->Set("uptime", N::MakeInt(int64_t(Seconds() - m_started)));
	o->Set("maxPlayers", N::MakeInt(m_config.maxPlayers));
	o->Set("time", N::MakeFloat(double(m_game->TimeOfDay())));
	for (auto &c : m_clients) {
		if (c->state != Client::State::Playing)
			continue;
		dataio::NodePtr p = N::MakeObject();
		p->Set("name", N::MakeString(c->name));
		p->Set("role", N::MakeString(RoleId(c->role)));
		p->Set("address", N::MakeString(c->address));
		p->Set("ping", N::MakeFloat(double(c->ping)));
		p->Set("seconds", N::MakeInt(int64_t(Seconds() - c->joined)));
		m_game->WithPlayer(c->entity, [&] {
			const auto *h = m_game->Ecs().Get<voxel::Health>(c->entity);
			const auto *t = m_game->Ecs().Get<voxel::Transform>(c->entity);
			p->Set("health", N::MakeFloat(h ? double(h->current) : 0.0));
			p->Set("hunger", N::MakeFloat(double(m_game->Hunger())));
			p->Set("level", N::MakeInt(m_game->XpLevel()));
			p->Set("mode", N::MakeInt(m_game->PlayerMode()));
			p->Set("position", N::MakeString(t ? std::format("{:.0f} {:.0f} {:.0f}", t->position.x, t->position.y, t->position.z) : std::string()));
		});
		list->Push(std::move(p));
	}
	o->Set("players", std::move(list));
	Writer w;
	w.Text(dataio::WriteJson(o, -1).CStr());
	for (auto &c : m_clients)
		if (c->state == Client::State::Console)
			c->link->Send(ToClient::Stats, w);
}

std::string Server::Run(Op op, const std::vector<std::string> &args, std::string_view by) {
	auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
	auto minutes = [&](const std::string &s) { return s.empty() ? 0.0 : std::clamp(std::strtod(s.c_str(), nullptr), 0.0, 5'256'000.0); };
	const std::string who = arg(0);
	switch (op) {
	case Op::Kick: {
		Client *c = ClientNamed(who);
		if (!c)
			return i18n::Msg("server.reply.not_in_game", who);
		const std::string why = arg(1).empty() ? i18n::Msg("server.kick.default_reason") : arg(1);
		Kick(*c, why);
		Activity(by, i18n::Msg("server.activity.kick"), std::format("{} — {}", who, why));
		return i18n::Msg("server.reply.kicked", who);
	}
	case Op::KickAll: {
		size_t n = 0;
		for (auto &c : m_clients)
			if (c->state == Client::State::Playing && c->name != by) {
				Kick(*c, arg(0).empty() ? i18n::Msg("server.kick.default_reason") : arg(0));
				++n;
			}
		return i18n::Msg("server.reply.kicked_all", n);
	}
	case Op::Ban: {
		if (!ValidName(who))
			return i18n::Msg("server.reply.invalid_name");
		if (Lower(who) == Lower(by))
			return i18n::Msg("server.reply.ban_self");
		Account &a = m_accounts.Get(who);
		a.banned = true;
		a.banReason = arg(1);
		a.bannedBy = std::string(by);
		const double m = minutes(arg(2));
		a.banUntil = m > 0 ? UnixNow() + int64_t(m * 60) : 0;
		(void)m_accounts.Save();
		Activity(by, i18n::Msg("server.activity.ban"), (m > 0 ? i18n::Msg("server.activity.ban_timed", a.name, m) : a.name) + (a.banReason.empty() ? "" : " — " + a.banReason));
		if (Client *c = ClientNamed(who))
			Kick(*c, i18n::Msg("server.kick.banned") + (a.banReason.empty() ? "" : " " + i18n::Msg("server.ban.reason", a.banReason)));
		return m > 0 ? i18n::Msg("server.reply.banned_timed", a.name, m) : i18n::Msg("server.reply.banned", a.name);
	}
	case Op::BanIp: {
		std::string address = who;
		if (Client *c = ClientNamed(who))
			address = c->address;
		m_accounts.bannedAddresses[address] = arg(1);
		(void)m_accounts.Save();
		for (auto &c : m_clients)
			if (c->state == Client::State::Playing && c->address == address)
				Kick(*c, i18n::Msg("server.kick.address_banned"));
		Activity(by, i18n::Msg("server.activity.ban_address"), address);
		return i18n::Msg("server.reply.address_banned", address);
	}
	case Op::Pardon: {
		Account *a = m_accounts.Find(who);
		if (!a || !a->banned)
			return i18n::Msg("server.reply.not_banned", who);
		a->banned = false;
		(void)m_accounts.Save();
		Activity(by, i18n::Msg("server.activity.pardon"), a->name);
		return i18n::Msg("server.reply.pardoned", a->name);
	}
	case Op::PardonIp: {
		if (!m_accounts.bannedAddresses.erase(who))
			return i18n::Msg("server.reply.address_not_banned", who);
		(void)m_accounts.Save();
		Activity(by, i18n::Msg("server.activity.pardon_address"), who);
		return i18n::Msg("server.reply.address_pardoned", who);
	}
	case Op::BanList: {
		std::string s = i18n::Msg("server.reply.ban_list");
		for (const auto &[k, a] : m_accounts.All())
			if (a.BannedNow(UnixNow()))
				s += "\n  " + i18n::Msg("server.reply.ban_entry", a.name, a.banReason.empty() ? i18n::Msg("server.ban.no_reason") : a.banReason, a.bannedBy);
		for (const auto &[address, why] : m_accounts.bannedAddresses)
			s += std::format("\n  {}   {}", address, why);
		return s;
	}
	case Op::Mute: {
		Account *a = m_accounts.Find(who);
		if (!a)
			return i18n::Msg("server.reply.unknown_account", who);
		const double m = minutes(arg(1));
		a->mutedUntil = m > 0 ? UnixNow() + int64_t(m * 60) : -1;
		(void)m_accounts.Save();
		Activity(by, i18n::Msg("server.activity.mute"), a->name);
		return m > 0 ? i18n::Msg("server.reply.muted_timed", a->name, m) : i18n::Msg("server.reply.muted", a->name);
	}
	case Op::Unmute: {
		Account *a = m_accounts.Find(who);
		if (!a)
			return i18n::Msg("server.reply.unknown_account", who);
		a->mutedUntil = 0;
		(void)m_accounts.Save();
		return i18n::Msg("server.reply.unmuted", a->name);
	}
	case Op::WhitelistOn:
	case Op::WhitelistOff:
		m_config.whitelist = op == Op::WhitelistOn;
		(void)m_config.Save(m_dir);
		Activity(by, i18n::Msg("net.whitelist"), i18n::Msg(m_config.whitelist ? "server.activity.whitelist_on" : "server.activity.whitelist_off"));
		return i18n::Msg(m_config.whitelist ? "server.reply.whitelist_on" : "server.reply.whitelist_off");
	case Op::WhitelistAdd:
	case Op::WhitelistRemove:
		if (!ValidName(who))
			return i18n::Msg("server.reply.invalid_name");
		m_accounts.Get(who).whitelisted = op == Op::WhitelistAdd;
		(void)m_accounts.Save();
		return i18n::Msg(op == Op::WhitelistAdd ? "server.reply.whitelist_added" : "server.reply.whitelist_removed", who);
	case Op::WhitelistList: {
		std::string s = i18n::Msg(m_config.whitelist ? "server.reply.whitelist_list_on" : "server.reply.whitelist_list_off");
		for (const auto &[k, a] : m_accounts.All())
			if (a.whitelisted)
				s += " " + a.name;
		return s;
	}
	case Op::SetRole: {
		const auto role = ParseRole(arg(1));
		if (!role || !ValidName(who))
			return i18n::Msg("server.reply.invalid_role_or_name");
		if (const Account *known = m_accounts.Find(who); *role > Role::Survival && !(known && !known->verifier.empty()))
			return i18n::Msg("server.reply.name_unprotected", who);
		Account &a = m_accounts.Get(who);
		a.role = *role;
		a.named = true;
		(void)m_accounts.Save();
		if (Client *c = ClientNamed(who)) {
			c->role = *role;
			m_game->SetPlayerRole(c->entity, *role);
			Say(c->entity, i18n::Msg("server.player.new_role", RoleText(*role)), sdl3::Rgba(255, 220, 140));
			m_permissionRevision = ~0ull;
			for (auto &other : m_clients) // nom et couleur à jour chez les autres
				other->known.erase(c->entity.Bits());
			SendPlayers();
		}
		Activity(by, i18n::Msg("server.activity.role"), std::format("{} → {}", a.name, RoleText(*role)));
		return i18n::Msg("server.reply.role_changed", a.name, RoleText(*role));
	}
	case Op::Accounts: {
		std::string s = i18n::Msg("server.reply.accounts", m_accounts.All().size());
		for (const auto &[k, a] : m_accounts.All())
			s += "\n  " + (a.lastSeen.empty() ? i18n::Msg("server.reply.account_entry_never", a.name, RoleText(a.role), a.playSeconds / 60.0)
										   : i18n::Msg("server.reply.account_entry", a.name, RoleText(a.role), a.lastSeen, a.playSeconds / 60.0)) +
				 (a.BannedNow(UnixNow()) ? "   " + i18n::Msg("server.reply.account_banned") : "");
		return s;
	}
	case Op::AccountInfo: {
		const Account *a = m_accounts.Find(who);
		if (!a)
			return i18n::Msg("server.reply.unknown_player", who);
		return i18n::Msg("server.reply.account_info", a->name, RoleText(a->role), a->firstSeen, a->lastSeen, a->playSeconds / 60.0, a->lastAddress) +
			   (a->verifier.empty() ? "   " + i18n::Msg("server.reply.account_no_password") : "") +
			   (a->BannedNow(UnixNow()) ? "   " + i18n::Msg("server.reply.account_banned_reason", a->banReason) : "");
	}
	case Op::Stop:
	case Op::Restart: {
		const double s = std::clamp(std::strtod(arg(0).c_str(), nullptr), 0.0, 86400.0);
		m_restart = op == Op::Restart;
		m_stopReason.clear();
		for (size_t i = 1; i < args.size(); ++i)
			m_stopReason += (m_stopReason.empty() ? "" : " ") + args[i];
		if (s <= 0) {
			m_running = false;
			return i18n::Msg(m_restart ? "server.reply.restarting" : "server.reply.stopping");
		}
		m_stopAt = Seconds() + s;
		m_lastWarn = 0;
		return i18n::Msg(m_restart ? "server.reply.restart_in" : "server.reply.stop_in", s);
	}
	case Op::CancelStop:
		m_stopAt = 0;
		m_restart = false;
		return i18n::Msg("server.reply.stop_cancelled");
	case Op::Save: SaveAll(); return i18n::Msg("server.reply.world_saved");
	case Op::Backup: {
		SaveAll();
		const auto r = MakeBackup(m_dir, arg(0), m_config.keepBackups);
		if (!r)
			return r.Error();
		Activity(by, i18n::Msg("server.activity.backup"), r.Value());
		return i18n::Msg("server.reply.backup_done", r.Value());
	}
	case Op::Backups: {
		std::string s = i18n::Msg("server.reply.backups");
		for (const BackupInfo &b : ListBackups(m_dir))
			s += "\n  " + i18n::Msg("server.reply.backup_entry", b.id, b.name, double(b.bytes) / 1048576.0);
		return s;
	}
	case Op::Stats: return StatsText();
	case Op::Properties: {
		std::string s = i18n::Msg("server.reply.properties");
		for (const auto &[key, help] : ServerConfig::Keys())
			s += std::format("\n  {} = {}   ({})", key, m_config.Get(key).value_or(""), i18n::Msg(help));
		return s;
	}
	case Op::GetProperty: return m_config.Get(who) ? (who == "motd" || who == "rules" ? *m_config.Get(who) : std::format("{} = {}", who, *m_config.Get(who))) : i18n::Msg("server.reply.unknown_property", who);
	case Op::SetProperty: {
		if (!m_config.Set(who, arg(1)))
			return i18n::Msg("server.reply.property_rejected", who);
		(void)m_config.Save(m_dir);
		if (who == "cheats") {
			m_game->Rights().cheats = m_config.cheats;
			m_game->WorldInfo().cheats = m_config.cheats;
			m_permissionRevision = ~0ull;
		} else if (who == "difficulty") {
			m_game->WorldInfo().difficulty = m_config.difficulty;
		} else if (who == "pvp") {
			if (m_config.pvp)
				m_game->Rights().Reset("action.pvp");
			else
				m_game->Rights().SetRoles("action.pvp", 0);
		} else if (who == "viewDistance") {
			m_settings.viewDistance = m_config.viewDistance;
			m_game->ApplySettings();
		}
		Activity(by, i18n::Msg("server.activity.setting"), std::format("{} = {}", who, arg(1)));
		return std::format("{} = {}", who, *m_config.Get(who));
	}
	case Op::RolePassword: {
		const auto role = ParseRole(who);
		if (!role)
			return i18n::Msg("server.reply.unknown_role");
		if (std::vector<uint8_t> salt, verifier; ReadVerifier(arg(1), salt, verifier)) {
			m_config.roles[size_t(*role)].salt = ToHex(salt);
			m_config.roles[size_t(*role)].verifier = ToHex(verifier);
		} else {
			m_config.SetRolePassword(*role, arg(1));
		}
		(void)m_config.Save(m_dir);
		Activity(by, i18n::Msg("server.activity.role_password"), RoleText(*role));
		return i18n::Msg(arg(1).empty() ? "server.reply.role_password_removed" : "server.reply.role_password_changed", RoleText(*role));
	}
	case Op::SetPassword: {
		if (!ValidName(who))
			return i18n::Msg("server.reply.invalid_name");
		if (arg(1).size() < 4)
			return i18n::Msg("net.error.password_short");
		Account &a = m_accounts.Get(who); // un compte neuf peut être préparé d'avance
		std::vector<uint8_t> salt, verifier;
		if (!ReadVerifier(arg(1), salt, verifier)) {
			salt = RandomBytes(16);
			verifier = PasswordVerifier(arg(1), salt);
		}
		a.salt = ToHex(salt);
		a.verifier = ToHex(verifier);
		(void)m_accounts.Save();
		Activity(by, i18n::Msg("server.activity.password"), a.name);
		return i18n::Msg("server.reply.password_changed");
	}
	case Op::History: {
		std::string s = i18n::Msg("server.reply.history");
		for (const ActivityEntry &e : ReadActivity(m_dir, size_t(std::clamp(std::atoi(arg(0).c_str()), 10, 100))))
			s += std::format("\n  {}   {}   {}   {}", e.time, e.by, e.action, e.detail);
		return s;
	}
	}
	return i18n::Msg("server.reply.unknown_operation");
}

} // namespace

int RunServer(const ServerOptions &options) {
	std::signal(SIGINT, OnSignal);
	std::signal(SIGTERM, OnSignal);
	auto server = std::make_unique<Server>(options);
	if (!server->Start())
		return 1;
	return server->Loop();
}

} // namespace voxelia::net
