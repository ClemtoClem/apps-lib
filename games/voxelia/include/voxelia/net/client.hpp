#pragma once
// Joueur connecté à un serveur Voxelia : connexion, réception du monde, envoi de ses gestes.
#include <voxelia/plugins/value.hpp>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include <sdl3/io/net.hpp>

#include "voxelia/game/game.hpp"
#include "voxelia/net/protocol.hpp"

namespace voxelia::net {

/// À qui se connecter, et comment.
struct JoinRequest {
	std::string host;
	uint16_t port = kDefaultPort;
	std::string name, skin;
	Role role = Role::Survival;
	std::string accountPassword, rolePassword;
	std::string ownerToken; // serveur lancé sur cette machine : jeton de runtime.json, tous les rôles sont ouverts
};

/// Serveur enregistré dans la liste du joueur (multiplayer.json).
struct SavedServer {
	std::string label, host, name;
	uint16_t port = kDefaultPort;
	Role role = Role::Survival;
};

class Client final : public ClientLink {
public:
	enum class Stage : uint8_t { Connecting, Waiting, Accepted, Playing, Closed };

	explicit Client(JoinRequest request);
	~Client() override;
	/// Avance la connexion ; à `Accepted`, l'application crée la partie puis appelle `Attach`.
	void Update(double now);
	void Attach(Game &game);
	/// À appeler après la mise à jour de la partie : envoie ce que le joueur a fait.
	void SendInput(double now);
	void Leave();
	/// Envoie l'apparence du joueur ; les autres clients la demandent par son empreinte.
	void SendAppearance(const avatar::Appearance &look);
	[[nodiscard]] Stage GetStage() const noexcept { return m_stage; }
	/// Message à traduire (`i18n::Localize`) ; `Status` est déjà dans la langue courante.
	[[nodiscard]] const std::string &Error() const noexcept { return m_error; }
	[[nodiscard]] std::string Status() const;
	[[nodiscard]] const WorldSettings &World() const noexcept { return m_world; }
	[[nodiscard]] int ViewDistance() const noexcept { return m_viewDistance; }
	[[nodiscard]] const std::vector<std::pair<std::string, Role>> &Players() const noexcept { return m_players; }
	[[nodiscard]] const std::vector<std::string> &MissingPlugins() const noexcept { return m_missing; }
	[[nodiscard]] const JoinRequest &Request() const noexcept { return m_request; }
	[[nodiscard]] float Ping() const noexcept { return m_ping; }

	// ── ClientLink ──
	void Craft(std::string_view recipe) override;
	void InventoryChanged() override;
	void SlotsChanged(const Value &items) override;
	void SlotsClosed() override;
	void FormSubmit(std::string_view form, const Value &values) override;
	void FormClosed(std::string_view form) override;
	void Command(std::string_view line) override;
	void DropItem(uint32_t item, int count) override;
	[[nodiscard]] std::string PlayerName() const override { return m_request.name; }
	[[nodiscard]] std::string ServerName() const override { return m_serverName; }
	[[nodiscard]] Role PlayerRole() const override { return m_request.role; }
	[[nodiscard]] const std::vector<std::string> &Commands() const override { return m_commands; }

private:
	void Fail(std::string why);
	void Handle(const Frame &f);
	void HandleWelcome(Reader &r);
	void HandleAccepted(Reader &r);
	void HandleEntities(Reader &r);
	void HandleState(Reader &r);
	void FollowRide();
	void HandleAssembly(Reader &r);
	void HandleBlocks(Reader &r);
	void DressPuppet(uint64_t id);
	void SendInventory(const std::vector<ItemStack> *window);
	[[nodiscard]] voxel::BlockId LocalBlock(uint32_t id) const { return id < m_blocks.size() ? m_blocks[id] : voxel::kAir; }
	[[nodiscard]] ItemId LocalItem(uint32_t id) const;
	[[nodiscard]] uint32_t ServerItem(ItemId id) const;
	[[nodiscard]] ItemStack ReadItem(Reader &r) const;
	void WriteItem(Writer &w, const ItemStack &s) const;

	JoinRequest m_request;
	Stage m_stage = Stage::Connecting;
	std::string m_error, m_serverName, m_motd;
	sdl3::NetContext m_net;
	sdl3::IpAddress m_address;
	std::optional<sdl3::TcpSocket> m_socket;
	std::unique_ptr<Connection> m_link;
	double m_started = -1, m_nextInput = 0, m_lastHeard = 0, m_now = 0;
	float m_ping = 0;
	Game *m_game = nullptr;
	// Partie reçue.
	WorldSettings m_world;
	int m_viewDistance = 8;
	uint64_t m_self = 0;
	math::FVector3 m_position{};
	float m_yaw = 0;
	int m_hotbar = 0;
	std::vector<std::string> m_blockNames, m_itemNames, m_missing, m_commands;
	std::vector<std::pair<std::string, std::string>> m_plugins;
	std::string m_features;
	std::vector<voxel::BlockId> m_blocks; // numéro du serveur → numéro local
	std::vector<ItemId> m_items;
	std::unordered_map<ItemId, uint32_t> m_toServer;
	std::vector<std::pair<std::string, Role>> m_players;
	// Apparences : annoncées par joueur, gardées une fois par empreinte.
	std::unordered_map<uint64_t, uint64_t> m_avatarOf;
	std::unordered_map<uint64_t, std::shared_ptr<const avatar::Appearance>> m_avatars; // nulle : demandée
	// Monde.
	std::vector<math::IVec3> m_requests;
	struct PendingBlock {
		math::IVec3 pos;
		voxel::BlockId id;
		uint8_t orient;
		double until;
	};
	std::vector<PendingBlock> m_pendingBlocks; // chunk reçu mais pas encore en place
	std::unordered_map<uint64_t, ecs::Entity> m_assemblies;
	uint32_t m_teleport = 0, m_inventoryRevision = 0;
	std::optional<uint64_t> m_vehicle; // entité (du serveur) qui porte le joueur
	math::FVector3 m_vehicleSeat{};
	std::array<ItemStack, 41> m_inventory{};
	ItemStack m_cursor;
	// Appuis depuis le dernier envoi.
	int m_primary = 0, m_secondary = 0, m_gesture = 0;
	bool m_prevPrimary = false, m_prevSecondary = false, m_swap = false;
};

/// Serveurs ouverts sur le réseau local.
class LanSearch {
public:
	LanSearch();
	void Update(double now);
	[[nodiscard]] const std::vector<ServerBeacon> &Found() const noexcept { return m_found; }
	[[nodiscard]] uint64_t Revision() const noexcept { return m_revision; }

private:
	sdl3::NetContext m_net;
	std::optional<sdl3::UdpSocket> m_socket;
	double m_next = 0;
	std::vector<ServerBeacon> m_found;
	std::vector<double> m_seen;
	uint64_t m_revision = 0;
};

[[nodiscard]] std::vector<SavedServer> LoadServers(const std::filesystem::path &file);
bool SaveServers(const std::filesystem::path &file, const std::vector<SavedServer> &list);
/// « adresse » ou « adresse:port » (IPv6 entre crochets) ; faux si illisible.
bool ParseAddress(std::string_view text, std::string &host, uint16_t &port);

} // namespace voxelia::net
