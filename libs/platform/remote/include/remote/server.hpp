#pragma once
/**
 * @file server.hpp
 * @brief Transport local d'une `Api` : socket Unix du seul utilisateur, une requête JSON par ligne.
 *
 * La socket est un fichier `<application>-<pid>.sock` d'un dossier que seul l'utilisateur peut
 * ouvrir (`$XDG_RUNTIME_DIR/apps-lib`, droits 0700) : ni le réseau, ni un navigateur, ni un autre
 * compte ne l'atteignent ; l'identité de chaque client est revérifiée par le noyau. Rien n'est
 * bloquant : `Poll()`, une fois par image, lit les requêtes, avance l'`Api` et écrit les réponses.
 *
 *     $ echo '{"id":1,"method":"api.describe"}' | nc -U $XDG_RUNTIME_DIR/apps-lib/daw-4242.sock
 *
 * Systèmes sans socket Unix : `Start` rend une erreur.
 */
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "api.hpp"

namespace remote {

/// Dossier des sockets de l'utilisateur (pas créé).
[[nodiscard]] std::filesystem::path SocketDirectory();

/// Plus longue requête acceptée : au-delà, le client est déconnecté.
inline constexpr size_t kMaxRequest = size_t(16) << 20;

class Server {
public:
	explicit Server(Api &api);
	~Server();
	Server(const Server &) = delete;
	Server &operator=(const Server &) = delete;

	/// Écoute sur `<directory>/<application>-<pid>.sock`. Rend le chemin, ou un message d'erreur.
	Result<std::filesystem::path, std::string> Start(const std::filesystem::path &directory = SocketDirectory());
	void Stop();
	[[nodiscard]] bool Listening() const noexcept;
	[[nodiscard]] const std::filesystem::path &Path() const noexcept { return m_path; }
	[[nodiscard]] size_t ClientCount() const noexcept;

	/// Une image : clients, requêtes, exécution, réponses. N'attend jamais.
	void Poll();

private:
	struct Client;
	void Accept();
	void Receive(Client &client);
	static void Send(Client &client);

	Api &m_api;
	int m_listener = -1;
	std::filesystem::path m_path;
	std::vector<std::shared_ptr<Client>> m_clients;
};

/// Application en cours d'exécution qui écoute.
struct Instance {
	std::string application;
	int64_t pid = 0;
	std::filesystem::path path;
};

/// Applications joignables, triées par nom puis pid. Les sockets d'applications disparues sont effacées.
[[nodiscard]] std::vector<Instance> Discover(const std::filesystem::path &directory = SocketDirectory());

/// Client bloquant (service, script, test).
class Connection {
public:
	[[nodiscard]] static Result<Connection, std::string> Open(const std::filesystem::path &socket);
	Connection(Connection &&other) noexcept;
	Connection &operator=(Connection &&other) noexcept;
	~Connection();

	/// Envoie une requête et attend sa réponse, au plus `timeout`.
	[[nodiscard]] Outcome Call(std::string_view method, const Json &params = nullptr, std::chrono::milliseconds timeout = std::chrono::seconds(60));
	/// Faux après une coupure : il faut rouvrir une connexion.
	[[nodiscard]] bool Connected() const noexcept { return m_socket >= 0; }

private:
	explicit Connection(int socket) noexcept : m_socket(socket) {}
	void Close() noexcept;
	int m_socket = -1;
	int64_t m_nextId = 1;
	std::string m_received;
};

} // namespace remote
