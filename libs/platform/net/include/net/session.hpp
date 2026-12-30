#pragma once
/**
 * @file session.hpp
 * @brief Sessions multijoueur : hôte autoritaire (`HostSession`) et client (`ClientSession`),
 *        au-dessus de SDL_net.
 *
 * Transport hybride :
 *   - **TCP fiable** : connexion, lobby, prêt, entrées joueurs, requêtes d'interaction
 *     (saisir / lâcher / utiliser), états critiques (mission, résultat) et snapshots fiables ;
 *     trames préfixées « MT » (type, émetteur, séquence, horodatage, longueur, charge utile).
 *   - **UDP non fiable** : snapshots rapides fragmentés (« MU », réassemblés par numéro de
 *     snapshot ; un snapshot incomplet est abandonné, jamais bloquant) et voix (« MV », paquets
 *     `net::audio` routés par le serveur selon la proximité ou le canal radio).
 *
 * L'hôte est la source de vérité (id 1) ; les clients reçoivent un id à partir de 2. Tout est
 * non bloquant : l'application appelle `Poll(nowMs)` à chaque image, puis dépile `TakeEvents()`.
 * `NET_Init` doit avoir été fait (`sdl3::NetContext`) avant `Start`/`Connect`.
 */
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include <core/core.hpp>
#include <math/math.hpp>

#include "net/snapshot.hpp"

namespace net::session {

inline constexpr uint16_t kHostPlayerId = 1;
inline constexpr size_t kMaxTcpPayload = 256u * 1024u;
inline constexpr size_t kUdpChunkBytes = 1100;
inline constexpr size_t kUdpMaxSnapshotBytes = 60000;
inline constexpr uint16_t kDefaultTcpPort = 48700;
inline constexpr uint16_t kDefaultUdpPort = 48701;

enum class EventType : uint8_t {
	Connected,		  ///< client : JoinAccepted reçu (roster dans `peers`)
	JoinRejected,	  ///< client : refus du serveur (`text`)
	PeerJoined,		  ///< un pair est arrivé (`peers` contient le nouveau)
	PeerUpdated,	  ///< prêt / infos modifiées (`peers` contient la mise à jour)
	PeerLeft,		  ///< un pair est parti (`playerId`, `text` = raison)
	ReadyChanged,	  ///< hôte : un client a changé son état prêt (`playerId`, `flag`)
	MissionStarted,	  ///< mission démarrée (`mission`)
	InputReceived,	  ///< hôte : entrée d'un client (`playerId`, `input`)
	GrabRequested,	  ///< hôte : demande de saisie (`playerId`, `itemId`)
	DropRequested,	  ///< hôte : demande de lâcher (`playerId`, `itemId`)
	UseRequested,	  ///< hôte : demande d'utilisation (`playerId`, `itemId`)
	SnapshotReceived, ///< client : snapshot de jeu (`snapshot`)
	MissionStateChanged,
	MissionEnded,	  ///< résultat final (`result`)
	ChatReceived,	  ///< message texte (`playerId`, `text`)
	VoiceReceived,	  ///< trame vocale reçue (`playerId` émetteur, `voicePacket`)
	Disconnected,	  ///< connexion perdue / fermée (`text` = raison)
	Error,			  ///< erreur réseau locale (`text`)
};

struct PeerInfo {
	uint16_t id = 0;
	std::string name;
	std::string address;
	uint16_t udpPort = 0;
	bool host = false;
	bool ready = false;
	bool playing = true; ///< faux : serveur dédié, présent dans la liste sans jouer
	bool connected = true;
	uint64_t lastSeenMs = 0;
};

struct SessionEvent {
	EventType type = EventType::Error;
	uint16_t playerId = 0;
	std::string text;
	uint16_t itemId = 0;
	bool flag = false;
	PlayerInput input;
	GameSnapshot snapshot;
	MissionState mission;
	MissionResult result;
	std::vector<PeerInfo> peers; // roster (Connected) ou pair concerné (PeerJoined/PeerUpdated)
	std::vector<uint8_t> voicePacket;

	// Champs de JoinAccepted (évènement Connected).
	uint32_t sessionId = 0;
	uint8_t audioCodec = 0;
	uint32_t mapSeed = 0;
	uint16_t maxPlayers = 0;
	uint16_t hostUdpPort = 0;
	uint32_t voiceBitrate = 0;
};

struct SessionConfig {
	std::string nickname = "unite";
	uint16_t tcpPort = kDefaultTcpPort;
	uint16_t udpPort = kDefaultUdpPort;
	uint16_t maxPlayers = 4;
	uint32_t mapSeed = 1337;
	/// Portée de la voix de proximité (m).
	float voiceRange = 18.f;
	/// Débit vocal indicatif (bits/s) — transmis au client.
	uint32_t voiceBitrate = 64000;
	bool hostPlays = true; ///< faux : l'hôte ne fait que servir (`PeerInfo::playing`)
};

struct ClientConfig {
	std::string host = "127.0.0.1";
	uint16_t tcpPort = kDefaultTcpPort;
	std::string nickname = "unite";
	uint8_t audioCodec = 1; // ADPCM IMA
};

struct SessionStats {
	uint64_t tcpMessagesSent = 0;
	uint64_t tcpMessagesReceived = 0;
	uint64_t udpDatagramsSent = 0;
	uint64_t udpDatagramsReceived = 0;
	uint64_t snapshotsSent = 0;
	uint64_t snapshotsReceived = 0;
	uint64_t snapshotsDropped = 0; ///< fragments incomplets/expirés ou décodage impossible
	uint64_t voicePacketsRouted = 0;
	uint64_t voicePacketsDropped = 0;
	uint64_t bytesSent = 0;
	uint64_t bytesReceived = 0;
};

// ── Hôte autoritaire ─────────────────────────────────────────────────────────

class HostSession {
public:
	[[nodiscard]] static Result<std::unique_ptr<HostSession>, std::string> Start(SessionConfig config);
	~HostSession();
	HostSession(const HostSession &) = delete;
	HostSession &operator=(const HostSession &) = delete;

	/// Avance le réseau : acceptations, trames TCP, datagrammes UDP, expirations.
	void Poll(uint64_t nowMs);

	[[nodiscard]] uint16_t LocalPlayerId() const noexcept { return kHostPlayerId; }
	[[nodiscard]] uint16_t TcpPort() const noexcept;
	[[nodiscard]] uint16_t UdpPort() const noexcept;
	[[nodiscard]] uint32_t SessionId() const noexcept;
	[[nodiscard]] const SessionConfig &Config() const noexcept;
	[[nodiscard]] const std::vector<PeerInfo> &Peers() const noexcept;
	[[nodiscard]] bool IsFull() const noexcept;
	[[nodiscard]] bool AllReady() const noexcept;
	[[nodiscard]] const SessionStats &Stats() const noexcept;

	/// Position et portée de voix du joueur local (hôte, id 1) pour le routage de proximité.
	void SetLocalPlayer(const math::FVector3 &position, float hearRange = -1.f, bool radio = false);
	/// Vrai si le pair est dans le roster (connecté).
	[[nodiscard]] bool HasPeer(uint16_t id) const noexcept;

	/// Diffuse l'état complet aux clients. `reliable` : TCP (snapshot critique) ; sinon UDP
	/// fragmenté (snapshots rapides). Met aussi à jour les positions connues pour la voix.
	bool BroadcastSnapshot(const GameSnapshot &snapshot, bool reliable = false);
	bool BroadcastMissionState(const MissionState &mission);
	bool SendStartMission(const MissionState &mission);
	bool BroadcastMissionEnd(const MissionResult &result);
	bool SendChat(uint16_t toPlayerId, const std::string &text);
	void Kick(uint16_t playerId, const std::string &reason = "expulsé");

	/// Voix du joueur local (paquet `net::audio::EncodeVoicePacket`, émetteur id 1).
	bool SendVoice(std::span<const uint8_t> voicePacket);

	/// Dépile les évènements accumulés depuis le dernier appel.
	[[nodiscard]] std::vector<SessionEvent> TakeEvents();

private:
	explicit HostSession(SessionConfig config);
	struct Impl;
	std::unique_ptr<Impl> m_impl;
};

// ── Client ───────────────────────────────────────────────────────────────────

class ClientSession {
public:
	[[nodiscard]] static Result<std::unique_ptr<ClientSession>, std::string> Connect(ClientConfig config);
	~ClientSession();
	ClientSession(const ClientSession &) = delete;
	ClientSession &operator=(const ClientSession &) = delete;

	void Poll(uint64_t nowMs);
	[[nodiscard]] bool IsConnected() const noexcept;
	[[nodiscard]] bool IsJoined() const noexcept;
	[[nodiscard]] bool IsRejected() const noexcept;
	[[nodiscard]] uint16_t LocalPlayerId() const noexcept;
	[[nodiscard]] uint32_t SessionId() const noexcept;
	[[nodiscard]] uint32_t MapSeed() const noexcept;
	[[nodiscard]] uint16_t MaxPlayers() const noexcept;
	[[nodiscard]] uint32_t VoiceBitrate() const noexcept;
	[[nodiscard]] uint16_t HostUdpPort() const noexcept;
	[[nodiscard]] const ClientConfig &Config() const noexcept;
	[[nodiscard]] const std::vector<PeerInfo> &Peers() const noexcept;
	[[nodiscard]] const SessionStats &Stats() const noexcept;

	// Envois (faux avant JoinAccepted, sauf SendVoice qui exige le port UDP de l'hôte).
	bool SendReady(bool ready);
	/// Envoie l'état d'entrée (identifiant et séquence renseignés automatiquement).
	bool SendInput(PlayerInput input, uint64_t nowMs);
	bool SendGrabRequest(uint16_t itemId);
	bool SendDropRequest(uint16_t itemId);
	bool SendUseRequest(uint16_t itemId);
	bool SendChat(const std::string &text);
	/// Trame vocale déjà encodée (`net::audio::EncodeVoicePacket` / `VoicePacketizer`).
	bool SendVoice(std::span<const uint8_t> voicePacket);
	void Disconnect(const std::string &reason = "déconnexion");

	[[nodiscard]] std::vector<SessionEvent> TakeEvents();

private:
	explicit ClientSession(ClientConfig config);
	struct Impl;
	std::unique_ptr<Impl> m_impl;
};

} // namespace net::session
