#pragma once
// Serveurs de cette machine : liste, création, démarrage, arrêt, console. Chaque serveur est un programme à
// part : il continue si le jeu se ferme, et le jeu le retrouve en se rouvrant.
#include <deque>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <i18n/i18n.hpp>
#include <sdl3/io/net.hpp>
#include <sdl3/io/process.hpp>

#include "voxelia/content/content.hpp"
#include "voxelia/core/features.hpp"
#include "voxelia/net/protocol.hpp"
#include "voxelia/net/server_files.hpp"

namespace voxelia::servers {

enum class State : uint8_t { Stopped, Starting, Running, Stopping, Failed };

struct PlayerStat {
	std::string name, address, position;
	Role role = Role::Survival;
	float ping = 0, health = 0, hunger = 0;
	int level = 0, mode = 0;
	int64_t seconds = 0;
};

struct LiveStats {
	float tps = 0, ms = 0, time = 0;
	int64_t memory = 0, chunks = 0, entities = 0, uptime = 0;
	int maxPlayers = 0;
	std::vector<PlayerStat> players;
};

/// Une commande ou une action ; usage, description et catégorie s'affichent avec `i18n::Localize`.
struct CommandRow {
	std::string id, usage, description, category;
	RoleMask roles = 0, defaults = 0;
	bool enabled = true, cheat = false, modified = false, blocked = false;
};

struct RuleParam {
	std::string key, label, value;
	bool isBool = false, isNumber = false;
	std::vector<std::string> options;
};
struct Rule {
	std::string id, name, description, category;
	bool enabled = true, modified = false;
	std::vector<RuleParam> params;
};

/// Lignes des commandes connues sans serveur en marche (celles des plugins manquent).
[[nodiscard]] std::vector<CommandRow> CommandRows(const Permissions &permissions);
/// Ce que le serveur en marche envoie à la fenêtre (JSON), et sa lecture.
[[nodiscard]] std::string EncodeInfo(const std::vector<CommandRow> &commands, const FeatureRegistry &features);
bool DecodeInfo(std::string_view json, std::vector<CommandRow> &commands, std::vector<Rule> &rules);

struct Server {
	std::string id;
	std::filesystem::path dir;
	net::ServerConfig config;
	net::Accounts accounts;
	State state = State::Stopped;
	std::string problem; // pourquoi il n'a pas démarré (à afficher avec `i18n::Localize`)
	net::RuntimeInfo runtime;
	LiveStats stats;
	std::deque<std::string> console;
	std::deque<float> tps, memory, players; // une valeur par seconde
	std::vector<CommandRow> commands;
	std::vector<Rule> rules; // vide tant que le serveur n'a pas répondu
	uint64_t revision = 0;	 // quelque chose a changé
	[[nodiscard]] bool Online() const noexcept { return state == State::Running || state == State::Stopping; }

	// Interne.
	std::optional<sdl3::TcpSocket> socket;
	std::unique_ptr<net::Connection> link;
	std::optional<sdl3::Process> process;
	double since = 0, nextTry = 0;
	std::filesystem::file_time_type configTime{}, accountsTime{}, permissionsTime{};
};

struct NewServer {
	std::string name{i18n::Tr("server.default.name")}, motd{i18n::Tr("server.default.motd")};
	int port = parameters::server::kNewPort.value; // 0 : le premier libre
	int maxPlayers = parameters::server::kMaxPlayers.value;
	int difficulty = parameters::world::kDifficulty.value, generator = parameters::world::kGenerator.value;
	bool creatures = true, trees = true, cheats = true, announce = true;
	bool open[kRoleCount] = {true, true, false, false, false};
	std::string seed;			 // vide : au hasard
	std::string scriptGenerator; // générateur d'un plugin
	std::string terrain;
	std::filesystem::path copyWorld; // monde solo copié ; vide : monde neuf
	std::string adminPassword;		 // facultatif
};

class Manager {
public:
	Manager(std::filesystem::path root, std::filesystem::path plugins);
	/// Relit les dossiers, les connexions et les statistiques.
	void Update(double now);
	[[nodiscard]] const std::vector<std::unique_ptr<Server>> &All() const noexcept { return m_servers; }
	[[nodiscard]] Server *Find(std::string_view id);
	[[nodiscard]] const std::filesystem::path &Root() const noexcept { return m_root; }
	[[nodiscard]] uint64_t Revision() const noexcept { return m_revision; }

	/// Rend l'identifiant (nom du dossier), ou l'erreur (`i18n::Msg`).
	Result<std::string, std::string> Create(const NewServer &spec);
	void Start(Server &s);
	void Stop(Server &s);
	void Restart(Server &s);
	/// Arrêt sans attendre (rien n'est enregistré).
	void Kill(Server &s);
	/// Met le dossier à la corbeille (root/../servers_trash).
	Result<bool, std::string> Trash(Server &s);
	/// Commande écrite dans la console du serveur en marche ; faux s'il est arrêté.
	bool Command(Server &s, std::string_view line);

	// ── Réglages : par la console si le serveur marche, sinon directement dans ses fichiers. ──
	void SetProperty(Server &s, std::string_view key, std::string_view value);
	void SetRolePassword(Server &s, Role role, std::string_view password);
	void SetCommandRoles(Server &s, std::string_view id, RoleMask roles);
	void SetCommandEnabled(Server &s, std::string_view id, bool on);
	void ResetCommand(Server &s, std::string_view id); // « all » : toutes
	/// Plugins voulus par ce serveur (voir `voxel::ResolvePlugins`).
	[[nodiscard]] static voxel::PluginSelection PluginChoice(const Server &s);
	void SetPlugin(Server &s, const std::vector<voxel::PluginInfo> &plugins, std::string_view plugin, bool on); // au prochain démarrage
	void SetAutoStart(Server &s, bool on);
	/// Modifie un compte (rôle, interdiction, liste blanche, mot de passe) d'un serveur arrêté.
	void SaveAccounts(Server &s);
	/// Premier port libre parmi les serveurs connus.
	[[nodiscard]] uint16_t FreePort() const;
	/// Autre serveur qui utilise ce port ; nul : aucun.
	[[nodiscard]] const Server *PortUser(uint16_t port, std::string_view except) const;

private:
	void Scan(double now);
	void UpdateLink(Server &s, double now);
	void ReadFiles(Server &s);
	void Closed(Server &s, double now);
	[[nodiscard]] Permissions LoadPermissions(const Server &s) const;
	void Changed(Server &s) { ++s.revision, ++m_revision; }

	std::filesystem::path m_root, m_plugins;
	sdl3::NetContext m_net;
	std::vector<std::unique_ptr<Server>> m_servers;
	double m_nextScan = 0, m_nextFiles = 0;
	bool m_first = true;
	uint64_t m_revision = 1;
};

} // namespace voxelia::servers
