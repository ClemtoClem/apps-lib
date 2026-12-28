#pragma once
// Serveur Voxelia : une partie sans fenêtre, ouverte au réseau. Tout ce qui compte (blocs, créatures,
// inventaires, vie, commandes) est décidé ici ; les clients montrent et demandent.
#include <atomic>
#include <filesystem>
#include <memory>
#include <string>

namespace voxelia::net {

struct ServerOptions {
	std::filesystem::path directory; // dossier du serveur (server.json, world/, backups/…)
	std::filesystem::path plugins;
	uint16_t port = 0; // 0 : celui de server.json
	std::string language; // langue du journal et de la console ; vide : celle du système
	bool readStdin = true;
	std::atomic<bool> *stop = nullptr; // arrêt demandé de l'extérieur (tests)
	std::atomic<bool> *ready = nullptr;
};

/// Lance le serveur et rend la main à son arrêt. 0 : arrêt normal, 75 : redémarrage demandé.
int RunServer(const ServerOptions &options);

} // namespace voxelia::net
