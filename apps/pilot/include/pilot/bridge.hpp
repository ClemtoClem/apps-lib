#pragma once
/**
 * @file bridge.hpp
 * @brief Applications ouvertes et connexions gardées d'un appel à l'autre : la part commune à la ligne de
 *        commande et au serveur MCP.
 */
#include <chrono>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>

#include <remote/server.hpp>

#include "launcher.hpp"

namespace pilot {

class Bridge {
public:
	/// `sockets` : dossier des sockets ; `binaries` : dossier des exécutables à lancer.
	Bridge(std::filesystem::path sockets, std::filesystem::path binaries) : m_sockets(std::move(sockets)), m_binaries(std::move(binaries)) {}

	/// `{running: [{app, pid}], available: [{app, summary}]}`.
	[[nodiscard]] remote::Json Applications() const;
	/// Application visée : son nom, son pid, ou vide s'il n'y en a qu'une d'ouverte.
	[[nodiscard]] Result<remote::Instance, remote::Error> Select(std::string_view app) const;
	/// Envoie une requête à une application et attend sa réponse.
	[[nodiscard]] remote::Outcome Call(std::string_view app, std::string_view method, const remote::Json &params, std::chrono::milliseconds timeout);
	/// Lance une application ; rend son pid et son premier état (`app.state`).
	[[nodiscard]] remote::Outcome Launch(std::string app, std::vector<std::string> arguments = {});
	/// Demande la fermeture et attend qu'elle soit effective.
	[[nodiscard]] remote::Outcome Quit(std::string_view app, bool discard);

private:
	std::filesystem::path m_sockets, m_binaries;
	std::map<std::filesystem::path, remote::Connection> m_connections;
};

} // namespace pilot
