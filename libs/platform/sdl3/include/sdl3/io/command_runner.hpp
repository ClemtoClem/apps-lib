#pragma once
/**
 * @file command_runner.hpp
 * @brief Suite de commandes lancée en arrière-plan, dont la sortie arrive ligne par ligne : compilation
 *        d'un greffon, outil externe, terminal d'un éditeur.
 */
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "sdl3/io/process.hpp"

namespace sdl3 {

/// Exécute des commandes en arrière-plan, l'une après l'autre, jusqu'à la première qui échoue. Leur sortie
/// arrive ligne par ligne.
class CommandRunner {
public:
	struct Command {
		std::string title; ///< ligne affichée avant la sortie (« $ make »)
		ProcessOptions options;
	};

	CommandRunner() = default;
	~CommandRunner() { Cancel(); }
	CommandRunner(const CommandRunner &) = delete;
	CommandRunner &operator=(const CommandRunner &) = delete;

	/// Lance `commands` ; faux si une exécution est déjà en cours.
	bool Start(std::vector<Command> commands);
	/// Arrête l'exécution en cours et attend sa fin.
	void Cancel();
	[[nodiscard]] bool Running() const noexcept { return m_running; }
	/// Reprend la sortie reçue ; vrai une fois, quand l'exécution vient de finir. À appeler à chaque image.
	bool Poll();
	/// Toutes les commandes de la dernière exécution ont réussi.
	[[nodiscard]] bool Succeeded() const noexcept { return m_succeeded; }

	[[nodiscard]] const std::vector<std::string> &Lines() const noexcept { return m_lines; }
	/// Change à chaque ligne reçue ou effacée.
	[[nodiscard]] uint64_t Revision() const noexcept { return m_revision; }
	/// Sortie de la dernière exécution seulement.
	[[nodiscard]] std::string LastOutput() const;
	void Print(std::string line);
	void Clear();

private:
	void Run(std::stop_token stop, const std::vector<Command> &commands);

	std::jthread m_thread;
	std::mutex m_mutex;
	std::vector<std::string> m_received; // protégé par m_mutex
	bool m_finished = false, m_result = false; // protégés par m_mutex
	bool m_running = false, m_succeeded = false;
	std::vector<std::string> m_lines;
	size_t m_lastStart = 0; // première ligne de la dernière exécution
	uint64_t m_revision = 0;
};

} // namespace sdl3
