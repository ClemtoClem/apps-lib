#pragma once
// Fichiers d'un serveur : réglages (server.json), comptes (accounts.json), journal d'activité, sauvegardes.
// Partagés par le serveur en marche et par la fenêtre de gestion.
#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "voxelia/commands/permissions.hpp"
#include "voxelia/core/settings.hpp"

namespace voxelia::net {

struct RoleAccess {
	bool open = false;			// on peut se connecter avec ce rôle sans y être nommé
	std::string salt, verifier; // mot de passe du rôle (hex) ; vide : aucun
	[[nodiscard]] bool HasPassword() const noexcept { return !verifier.empty(); }
};

/// Réglages d'un serveur ; valeurs par défaut et bornes des nombres : `parameters::server`.
struct ServerConfig {
	std::string name, motd, rules; // par défaut : textes de départ dans la langue courante
	uint16_t port = uint16_t(parameters::server::kPort.value);
	int maxPlayers = parameters::server::kMaxPlayers.value;
	int viewDistance = parameters::server::kViewDistance.value;
	int difficulty = parameters::world::kDifficulty.value;
	bool cheats = true, pvp = true, whitelist = false;
	bool announce = true;		 // visible sur le réseau local
	bool requirePassword = false; // chaque joueur doit avoir un mot de passe
	bool autoStart = false;		 // démarré à l'ouverture de la fenêtre de gestion
	int autoSaveMinutes = parameters::server::kAutoSaveMinutes.value;
	int backupHours = parameters::server::kBackupHours.value; // 0 : jamais
	int keepBackups = parameters::server::kKeepBackups.value;
	int idleStopMinutes = parameters::server::kIdleStopMinutes.value; // arrêt si personne (0 : jamais)
	std::vector<std::string> disabledPlugins;
	std::string game; // plugin « jeu » choisi (vide : aucun)
	std::array<RoleAccess, kRoleCount> roles{};

	ServerConfig();
	static std::optional<ServerConfig> Load(const std::filesystem::path &dir);
	bool Save(const std::filesystem::path &dir) const;
	void SetRolePassword(Role role, std::string_view password); // vide : retiré
	/// Réglages modifiables par /property et par la fenêtre ; faux si inconnu ou illisible. Un nombre hors des
	/// bornes y est ramené.
	bool Set(std::string_view key, std::string_view value);
	[[nodiscard]] std::optional<std::string> Get(std::string_view key) const;
	[[nodiscard]] static std::vector<std::pair<std::string_view, std::string_view>> Keys(); // nom, explication (clé i18n)
};

struct Account {
	std::string name, salt, verifier, firstSeen, lastSeen, lastAddress, banReason, bannedBy;
	Role role = Role::Survival;
	bool named = false; // rôle donné par un administrateur
	bool banned = false, whitelisted = false;
	int64_t banUntil = 0;	// secondes depuis 1970 ; 0 : pour toujours
	int64_t mutedUntil = 0; // -1 : pour toujours
	double playSeconds = 0;
	[[nodiscard]] bool BannedNow(int64_t now) const noexcept { return banned && (banUntil == 0 || now < banUntil); }
	[[nodiscard]] bool MutedNow(int64_t now) const noexcept { return mutedUntil < 0 || now < mutedUntil; }
};

class Accounts {
public:
	void Load(const std::filesystem::path &dir);
	bool Save() const;
	[[nodiscard]] Account *Find(std::string_view name); // sans tenir compte des majuscules
	Account &Get(std::string_view name);
	[[nodiscard]] std::map<std::string, Account> &All() noexcept { return m_accounts; }
	std::map<std::string, std::string> bannedAddresses; // adresse → raison

private:
	std::map<std::string, Account> m_accounts; // par nom en minuscules
	std::filesystem::path m_file;
};

[[nodiscard]] int64_t UnixNow();

struct ActivityEntry {
	std::string time, by, action, detail; // textes à afficher avec `i18n::Localize`
};
void AppendActivity(const std::filesystem::path &dir, std::string_view by, std::string_view action, std::string_view detail);
[[nodiscard]] std::vector<ActivityEntry> ReadActivity(const std::filesystem::path &dir, size_t count);

struct BackupInfo {
	std::string id, name, date;
	uint64_t bytes = 0;
};
[[nodiscard]] std::vector<BackupInfo> ListBackups(const std::filesystem::path &dir);
/// Copie le monde dans backups/ ; rend l'identifiant, ou l'erreur (`i18n::Msg`).
[[nodiscard]] Result<std::string, std::string> MakeBackup(const std::filesystem::path &dir, std::string_view name, int keep);
[[nodiscard]] Result<bool, std::string> RestoreBackup(const std::filesystem::path &dir, std::string_view id);
[[nodiscard]] Result<bool, std::string> DeleteBackup(const std::filesystem::path &dir, std::string_view id);
[[nodiscard]] uint64_t FolderSize(const std::filesystem::path &dir);

/// Serveur en marche : écrit par lui, lu par la fenêtre de gestion (jeton de la console locale).
struct RuntimeInfo {
	int64_t pid = 0;
	uint16_t port = 0;
	std::string token;
	static std::optional<RuntimeInfo> Load(const std::filesystem::path &dir);
	bool Save(const std::filesystem::path &dir) const;
};

} // namespace voxelia::net
