#pragma once
/**
 * @file match.hpp
 * @brief Partie en cours, vue par l'application : seul, hôte ou client derrière la même interface.
 *
 * Les menus et le HUD ne connaissent que `Match` ; ils ignorent donc si la simulation est ici ou
 * chez l'hôte. Ne dépend ni du rendu ni du son : tout se teste sans fenêtre.
 */
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include <core/result.hpp>

#include "mute/core/world.hpp"
#include "mute/net/game_runtime.hpp"

namespace mute {

struct MatchOptions {
	std::string nickname;
	MissionSetup mission;
	std::string address = "127.0.0.1"; ///< client : machine de l'hôte
	uint16_t tcpPort = 48700, udpPort = 48701;
	int maxPlayers = 4;
	int jitterPackets = 2;
	int voiceBitrateKbps = 64;
	bool announce = true; ///< hôte : visible sur le réseau local
};

/// Membre de l'escouade au salon.
struct Member {
	uint16_t id = 0;
	std::string name;
	bool host = false, ready = false, self = false;
};

class Match {
public:
	/// Lien avec la partie. Seul un client passe par `Joining`.
	enum class Link : uint8_t { Joining, Joined, Rejected, Lost };

	/// Mission seul, prête à démarrer.
	[[nodiscard]] static std::unique_ptr<Match> Solo(const MatchOptions &options);
	/// Reprend une sauvegarde solo et retrouve la mission là où elle s'était arrêtée.
	[[nodiscard]] static Result<std::unique_ptr<Match>, std::string> ResumeSolo(const MatchOptions &options, const std::string &path);
	[[nodiscard]] static Result<std::unique_ptr<Match>, std::string> Host(const MatchOptions &options);
	/// Reprend une session d'hôte sauvegardée par le serveur il y a quelque temps.
	[[nodiscard]] static Result<std::unique_ptr<Match>, std::string> ResumeHost(const MatchOptions &options, const std::string &path);
	[[nodiscard]] static Result<std::unique_ptr<Match>, std::string> Connect(const MatchOptions &options);
	~Match();
	Match(const Match &) = delete;
	Match &operator=(const Match &) = delete;

	[[nodiscard]] GameMode Mode() const noexcept { return m_mode; }
	/// Décide de la mission, du départ et du retour au salon.
	[[nodiscard]] bool Leads() const noexcept { return m_mode != GameMode::Client; }
	[[nodiscard]] Link State() const;
	/// Refus ou coupure, dans les mots de l'hôte ou du réseau.
	[[nodiscard]] std::string Error() const;
	[[nodiscard]] uint16_t Self() const;
	[[nodiscard]] uint16_t Port() const;

	void Update(uint64_t nowMs, float dt);
	/// Seul : la simulation s'arrête. À plusieurs, le monde continue sans nous.
	void SetPaused(bool paused) noexcept { m_paused = paused; }
	void SetInput(const PlayerSimInput &input);
	/// Niveau du micro : ce que les créatures entendent de nous.
	void SetVoice(float db, bool active);
	void SendVoice(std::span<const uint8_t> packet);
	void SendChat(const std::string &text);
	/// Menu de caisse à outils (hôte ou solo) : prise et repose de l'outil sélectionné.
	bool ChestTake(uint16_t box, uint16_t tool);
	bool ChestDeposit(uint16_t box);
	/// Sauvegarde la partie (solo) ou la session multijoueur côté serveur/hôte.
	bool Save(const std::string &path) const;

	// ── Salon ──────────────────────────────────────────────────────────────
	[[nodiscard]] std::vector<Member> Roster() const;
	void SetReady(bool ready);
	/// Tous les invités sont prêts (vrai aussi sans invité).
	[[nodiscard]] bool AllReady() const;
	bool SetMission(const MissionSetup &mission);
	/// Embarque pour le lieu ; la mission commence à l'arrivée.
	bool Start();
	/// Écourte le trajet.
	bool Arrive();
	/// Fin ou abandon de mission : tout le monde revient au salon avec `mission`.
	bool ToLobby(const MissionSetup &mission);
	void Kick(uint16_t player);

	/// Parti du salon (en route, en mission ou au bilan).
	[[nodiscard]] bool Started() const;
	[[nodiscard]] bool Travelling() const { return Sim().Travelling(); }
	[[nodiscard]] bool Ended() const;
	[[nodiscard]] net::MissionResult Outcome() const;
	[[nodiscard]] const MissionSimulation &Sim() const;
	/// Simulation d'une partie seul, modifiable (scénarios, captures) ; nul à plusieurs.
	[[nodiscard]] MissionSimulation *Scenario() noexcept { return m_solo.get(); }
	[[nodiscard]] int MaxPlayers() const;

	[[nodiscard]] std::vector<SimEvent> TakeEvents();
	[[nodiscard]] std::vector<VoicePlayback> TakeVoices();
	[[nodiscard]] std::vector<ChatLine> TakeChat();

private:
	explicit Match(GameMode mode, MatchOptions options);

	GameMode m_mode;
	MatchOptions m_options;
	bool m_paused = false;
	uint64_t m_now = 0;
	std::unique_ptr<MissionSimulation> m_solo;
	std::unique_ptr<HostRuntime> m_host;
	std::unique_ptr<ClientRuntime> m_client;
};

/// Même lieu et même difficulté, autre bâtiment. `rotate` : passe aussi au lieu suivant.
/// Une mission réussie fait progresser la campagne (cartes plus vastes, quotas et menaces).
[[nodiscard]] MissionSetup NextMission(const MissionSetup &current, bool rotate, bool succeeded = true);

} // namespace mute
