#pragma once
/**
 * @file mcp.hpp
 * @brief Serveur MCP (Model Context Protocol) sur l'entrée et la sortie standard : un message JSON-RPC par ligne.
 *
 * Deux générations du protocole coexistent chez les clients :
 *  - jusqu'à 2025-11-25, la session s'ouvre par `initialize`, qui fixe la version ;
 *  - depuis 2026-07-28, chaque requête porte sa version dans `_meta` et le client découvre le serveur
 *    par `server/discover`.
 * Le serveur répond aux deux, requête par requête.
 */
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "bridge.hpp"

namespace pilot {

class McpServer {
public:
	explicit McpServer(Bridge &bridge) : m_bridge(bridge) {}

	/// Traite un message ; vide si rien n'est à répondre (notification).
	[[nodiscard]] std::optional<std::string> Handle(std::string_view line);

private:
	[[nodiscard]] remote::Outcome Dispatch(const std::string &method, const remote::Json &params, bool modern);
	[[nodiscard]] remote::Json CallTool(const std::string &name, const remote::Json &arguments);

	Bridge &m_bridge;
	bool m_initialized = false; ///< session ouverte par `initialize`
};

/// Lit les messages sur l'entrée standard jusqu'à sa fermeture.
int RunMcp(Bridge &bridge);

} // namespace pilot
