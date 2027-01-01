#pragma once
/**
 * @file game_runtime.hpp
 * @brief Exécution réseau de MUTE : `HostRuntime` (hôte ou serveur dédié autoritaire) et
 *        `ClientRuntime` (lobby, réception des instantanés, prédiction, envoi des entrées, voix).
 *
 * L'hôte choisit une `MissionSetup` dans le salon et la diffuse : chacun reconstruit le même
 * bâtiment à partir du lieu et de la graine. Seul l'hôte simule ; un client prédit son robot et
 * se corrige à chaque instantané. Après une mission, la session revient au salon et peut
 * recommencer sans se reconnecter.
 */
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <core/result.hpp>
#include <net/session.hpp>

#include "mute/core/world.hpp"
#include "mute/net/voice.hpp"

namespace mute {

/// Identifie MUTE et son protocole dans les annonces du réseau local.
inline constexpr const char *kLanApp = "mute/11";

struct ChatLine {
	uint16_t playerId = 0;
	std::string text;
	uint64_t timeMs = 0;
};

struct HostRuntimeConfig {
	net::session::SessionConfig session;
	MissionSetup mission;
	bool dedicated = false;
	bool announce = true; ///< visible dans la liste des parties du réseau local
	bool travel = false;  ///< trajet en camion entre le salon et la mission
	float voiceRange = 16.f;
	size_t jitterPackets = 2;
};

class HostRuntime {
public:
	[[nodiscard]] static Result<std::unique_ptr<HostRuntime>, std::string> Start(const HostRuntimeConfig &config);
	~HostRuntime();
	HostRuntime(const HostRuntime &) = delete;
	HostRuntime &operator=(const HostRuntime &) = delete;

	/// Réseau + simulation + envoi des snapshots (20 Hz UDP, TCP fiable toutes les 2 s).
	void Update(uint64_t nowMs, float dt);
	void SetLocalInput(const PlayerSimInput &input);
	void SetLocalVoice(float voiceDb, bool active);
	bool SendLocalVoice(std::span<const uint8_t> voicePacket);
	/// Démarre la mission depuis le lobby (hôte) et diffuse l'état de départ.
	bool StartMission();
	/// Écourte le trajet.
	bool Arrive();
	/// Change la mission proposée (au salon seulement) et la montre aux clients.
	bool SetMission(const MissionSetup &mission);
	/// Mission terminée : retour au salon avec `mission`, l'escouade reste connectée.
	bool ReturnToLobby(const MissionSetup &mission);
	/// Même chose en pleine mission (escouade partie, vote d'abandon).
	bool AbortMission(const MissionSetup &mission);
	bool SendChat(const std::string &text);
	void Kick(uint16_t playerId, const std::string &reason = "expulsé");
	void DisconnectAll(const std::string &reason = "fin de partie");

	[[nodiscard]] HostRuntimeConfig Config() const;
	[[nodiscard]] bool Dedicated() const noexcept;
	[[nodiscard]] MissionSimulation &Sim() noexcept;
	[[nodiscard]] const MissionSimulation &Sim() const noexcept;
	[[nodiscard]] net::session::HostSession &Session() noexcept;
	[[nodiscard]] const net::session::HostSession &Session() const noexcept;
	[[nodiscard]] uint16_t TcpPort() const noexcept;
	[[nodiscard]] uint16_t UdpPort() const noexcept;
	[[nodiscard]] uint32_t SessionId() const noexcept;
	[[nodiscard]] bool MissionStarted() const noexcept;
	[[nodiscard]] bool MissionEnded() const noexcept;
	[[nodiscard]] net::MissionResult Outcome() const noexcept;
	[[nodiscard]] std::vector<SimEvent> TakeEvents();
	[[nodiscard]] std::vector<VoicePlayback> TakeVoicePlayback();
	[[nodiscard]] std::vector<ChatLine> TakeChat();
	/// Sauvegarde serveur de la session en cours (mission, escouade, monde) pour la reprendre plus tard.
	bool SaveSession(const std::string &path) const;
	/// Restaure une session sauvegardée et la diffuse aux clients qui se reconnectent.
	bool LoadSession(const std::string &path);

private:
	explicit HostRuntime(const HostRuntimeConfig &config);
	struct Impl;
	std::unique_ptr<Impl> m_impl;
};

struct ClientRuntimeConfig {
	net::session::ClientConfig client;
	size_t jitterPackets = 2;
};

class ClientRuntime {
public:
	[[nodiscard]] static Result<std::unique_ptr<ClientRuntime>, std::string> Start(const ClientRuntimeConfig &config);
	~ClientRuntime();
	ClientRuntime(const ClientRuntime &) = delete;
	ClientRuntime &operator=(const ClientRuntime &) = delete;

	void Update(uint64_t nowMs, float dt);
	/// Commandes de l'image courante : appliquées aussitôt au robot prédit, envoyées à 30 Hz.
	void PushLocalInput(const PlayerSimInput &input);
	bool SendReady(bool ready);
	bool SendVoice(std::span<const uint8_t> voicePacket);
	bool SendChat(const std::string &text);
	void Disconnect(const std::string &reason = "déconnexion");

	[[nodiscard]] bool Joined() const noexcept;
	[[nodiscard]] bool Rejected() const noexcept;
	[[nodiscard]] bool Disconnected() const noexcept;
	[[nodiscard]] bool MissionStarted() const noexcept;
	[[nodiscard]] bool MissionEnded() const noexcept;
	[[nodiscard]] const std::string &Error() const noexcept;
	[[nodiscard]] uint16_t LocalId() const noexcept;
	[[nodiscard]] uint32_t SessionId() const noexcept;
	[[nodiscard]] uint16_t HostUdpPort() const noexcept;
	[[nodiscard]] uint64_t LastSnapshotMs() const noexcept;
	[[nodiscard]] bool HasSnapshot() const noexcept;
	[[nodiscard]] const std::vector<net::session::PeerInfo> &Roster() const noexcept;
	[[nodiscard]] net::MissionResult Outcome() const noexcept;
	[[nodiscard]] std::vector<SimEvent> TakeEvents();
	[[nodiscard]] MissionSimulation &Sim() noexcept;
	[[nodiscard]] const MissionSimulation &Sim() const noexcept;
	[[nodiscard]] net::session::ClientSession &Session() noexcept;
	[[nodiscard]] const net::session::ClientSession &Session() const noexcept;
	[[nodiscard]] std::vector<VoicePlayback> TakeVoicePlayback();
	[[nodiscard]] std::vector<ChatLine> TakeChat();

private:
	explicit ClientRuntime(const ClientRuntimeConfig &config);
	struct Impl;
	std::unique_ptr<Impl> m_impl;
};

} // namespace mute
