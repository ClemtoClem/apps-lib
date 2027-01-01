#pragma once
/// @file dedicated.hpp
/// @brief MUTE sans fenêtre ni son : serveur dédié, et simulation de missions par des robots.
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <core/result.hpp>

#include "mute/core/world.hpp"
#include "mute/net/game_runtime.hpp"

namespace mute {

struct DedicatedOptions {
	std::string name = "SERVEUR-MUTE";
	uint16_t tcpPort = 48700;
	uint16_t udpPort = 48701;
	uint16_t maxPlayers = 4;
	float voiceRange = 16.f;
	MissionSetup mission;
	bool rotate = false; ///< change de lieu après chaque mission
	std::string loadPath; ///< sauvegarde de session à reprendre au démarrage
	std::string savePath; ///< sauvegarde automatique de la session en cours (vide : désactivée)
};

/// Fait du serveur, à afficher dans la console ou dans l'application.
struct ServerNote {
	enum class Kind : uint8_t { Proposed, Departure, Success, Failure, Abandoned, Chat };
	Kind kind = Kind::Proposed;
	MissionSetup mission;
	uint32_t players = 0, collected = 0, quota = 0;
	float seconds = 0.f;
	std::string text; ///< `Chat` : auteur et message
};

/// Serveur dédié sans boucle ni affichage. Au salon, la mission part quand tous les joueurs présents
/// sont prêts ; après le bilan, ou si l'escouade s'en va, une nouvelle mission est proposée.
class DedicatedServer {
public:
	[[nodiscard]] static Result<std::unique_ptr<DedicatedServer>, std::string> Start(const DedicatedOptions &options);
	~DedicatedServer();
	void Update(uint64_t nowMs);
	[[nodiscard]] bool SaveSession() const;
	[[nodiscard]] std::vector<ServerNote> TakeNotes();
	[[nodiscard]] const HostRuntime &Host() const noexcept { return *m_host; }

private:
	explicit DedicatedServer(const DedicatedOptions &options) : m_options(options) {}
	void Note(ServerNote::Kind kind, std::string text = {});
	void Propose(const MissionSetup &mission);

	DedicatedOptions m_options;
	std::unique_ptr<HostRuntime> m_host;
	std::vector<ServerNote> m_notes;
	uint64_t m_last = 0, m_endedAt = 0, m_savedAt = 0;
};

/// Fait tourner un `DedicatedServer` dans la console, jusqu'à SIGINT ou SIGTERM. Rend le code de sortie.
int RunDedicatedServer(const DedicatedOptions &options);

/// Joue `runs` missions par lieu avec `players` robots automatiques et affiche le bilan :
/// sert à étalonner la difficulté. `allMaps` : tous les lieux, sinon celui de `mission`.
int RunSimulations(const MissionSetup &mission, int runs, int players, bool allMaps);

} // namespace mute
