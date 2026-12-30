#include "remote/server.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <format>

#if defined(__unix__) || defined(__APPLE__)
#define REMOTE_UNIX_SOCKETS 1
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace remote {

namespace fs = std::filesystem;

/// Client connecté. Une réponse différée peut lui arriver après son départ : elle est ignorée.
struct Server::Client {
	int socket = -1;
	std::string received; ///< octets reçus, pas encore coupés en lignes
	std::string pending;  ///< réponses pas encore parties
	size_t sent = 0;	  ///< début de `pending` déjà parti
	bool finished = false; ///< le client n'enverra plus rien (demi-fermeture)
	size_t waiting = 0;	  ///< requêtes sans réponse

	[[nodiscard]] bool Flushed() const noexcept { return sent == pending.size(); }
	void Close() noexcept;
	~Client() { Close(); }
	Client() = default;
	Client(const Client &) = delete;
	Client &operator=(const Client &) = delete;
};

#if REMOTE_UNIX_SOCKETS

namespace {

/// Réponses accumulées pour un client qui ne lit plus : au-delà, il est déconnecté.
constexpr size_t kMaxPending = size_t(256) << 20;
/// Lu au plus par image et par client : une rafale ne fige pas l'interface.
constexpr size_t kReadPerPoll = size_t(4) << 20;

[[nodiscard]] std::string LastError() { return std::strerror(errno); }

[[nodiscard]] bool MakeAddress(const fs::path &path, sockaddr_un &address) {
	address = {};
	address.sun_family = AF_UNIX;
	const std::string text = path.string();
	if (text.size() >= sizeof(address.sun_path))
		return false;
	std::memcpy(address.sun_path, text.c_str(), text.size() + 1);
	return true;
}

/// `sockaddr` vu par l'API des sockets.
[[nodiscard]] const sockaddr *Generic(const sockaddr_un &address) noexcept {
	return static_cast<const sockaddr *>(static_cast<const void *>(&address));
}

[[nodiscard]] int MakeSocket() {
	const int s = ::socket(AF_UNIX, SOCK_STREAM, 0);
	if (s >= 0)
		(void)::fcntl(s, F_SETFD, FD_CLOEXEC); // pas transmise aux programmes lancés
	return s;
}

[[nodiscard]] bool SetNonBlocking(int s) {
	const int flags = ::fcntl(s, F_GETFL);
	return flags >= 0 && ::fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
}

/// Le dossier existe, appartient à l'utilisateur et lui seul y entre.
[[nodiscard]] std::optional<std::string> PrepareDirectory(const fs::path &directory) {
	std::error_code ec;
	if (directory.has_parent_path())
		fs::create_directories(directory.parent_path(), ec);
	if (::mkdir(directory.c_str(), 0700) != 0 && errno != EEXIST)
		return std::format("{}: {}", directory.string(), LastError());
	struct stat info{};
	if (::lstat(directory.c_str(), &info) != 0)
		return std::format("{}: {}", directory.string(), LastError());
	if (!S_ISDIR(info.st_mode) || info.st_uid != ::geteuid())
		return std::format("{} is not a directory of the current user", directory.string());
	if ((info.st_mode & 0077) != 0)
		return std::format("{} must be private to its owner (mode 0700)", directory.string());
	return std::nullopt;
}

/// Le programme à l'autre bout appartient au même utilisateur.
[[nodiscard]] bool SameUser(int s) {
#if defined(__linux__)
	ucred peer{};
	socklen_t size = sizeof(peer);
	return ::getsockopt(s, SOL_SOCKET, SO_PEERCRED, &peer, &size) == 0 && peer.uid == ::geteuid();
#else
	uid_t uid = 0;
	gid_t gid = 0;
	return ::getpeereid(s, &uid, &gid) == 0 && uid == ::geteuid();
#endif
}

[[nodiscard]] int Connect(const fs::path &path) {
	sockaddr_un address;
	if (!MakeAddress(path, address)) {
		errno = ENAMETOOLONG;
		return -1;
	}
	const int s = MakeSocket();
	if (s < 0)
		return -1;
	if (::connect(s, Generic(address), sizeof(address)) != 0) {
		const int error = errno;
		::close(s);
		errno = error;
		return -1;
	}
	return s;
}

#if defined(MSG_NOSIGNAL)
constexpr int kNoSignal = MSG_NOSIGNAL; // un client parti ne tue pas l'application (SIGPIPE)
#else
constexpr int kNoSignal = 0;
#endif

} // namespace

void Server::Client::Close() noexcept {
	if (socket >= 0)
		::close(std::exchange(socket, -1));
}

fs::path SocketDirectory() {
	if (const char *runtime = std::getenv("XDG_RUNTIME_DIR"); runtime && *runtime)
		return fs::path(runtime) / "apps-lib";
	std::error_code ec;
	const fs::path temporary = fs::temp_directory_path(ec);
	return (ec ? fs::path("/tmp") : temporary) / std::format("apps-lib-{}", ::geteuid());
}

Result<fs::path, std::string> Server::Start(const fs::path &directory) {
	Stop();
	if (auto error = PrepareDirectory(directory))
		return Err(std::move(*error));
	const fs::path path = directory / std::format("{}-{}.sock", m_api.Application(), ::getpid());
	sockaddr_un address;
	if (!MakeAddress(path, address))
		return Err(std::format("socket path too long: {}", path.string()));
	(void)::unlink(path.c_str()); // reste d'un ancien programme du même pid : le dossier est à nous
	const int s = MakeSocket();
	if (s < 0)
		return Err(std::format("socket: {}", LastError()));
	if (::bind(s, Generic(address), sizeof(address)) != 0 || ::chmod(path.c_str(), 0600) != 0 || ::listen(s, 16) != 0 || !SetNonBlocking(s)) {
		const std::string reason = LastError();
		::close(s);
		(void)::unlink(path.c_str());
		return Err(std::format("{}: {}", path.string(), reason));
	}
	m_listener = s;
	m_path = path;
	return Ok(path);
}

void Server::Stop() {
	m_clients.clear();
	if (m_listener < 0)
		return;
	::close(std::exchange(m_listener, -1));
	(void)::unlink(m_path.c_str());
	m_path.clear();
}

void Server::Accept() {
	for (;;) {
		const int s = ::accept(m_listener, nullptr, nullptr);
		if (s < 0)
			return;
		(void)::fcntl(s, F_SETFD, FD_CLOEXEC);
		if (!SameUser(s) || !SetNonBlocking(s)) {
			::close(s);
			continue;
		}
		auto client = std::make_shared<Client>();
		client->socket = s;
		m_clients.push_back(std::move(client));
	}
}

void Server::Receive(Client &client) {
	char chunk[65536];
	for (size_t total = 0; client.socket >= 0 && !client.finished && total < kReadPerPoll;) {
		const ssize_t n = ::recv(client.socket, chunk, sizeof(chunk), 0);
		if (n > 0) {
			client.received.append(chunk, size_t(n));
			total += size_t(n);
		} else if (n == 0) {
			client.finished = true; // une réponse peut encore lui être envoyée
		} else {
			if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
				client.Close();
			break;
		}
	}
}

void Server::Send(Client &client) {
	while (client.socket >= 0 && !client.Flushed()) {
		const ssize_t n = ::send(client.socket, client.pending.data() + client.sent, client.pending.size() - client.sent, kNoSignal);
		if (n >= 0) {
			client.sent += size_t(n);
			continue;
		}
		if (errno == EINTR)
			continue;
		if (errno != EAGAIN && errno != EWOULDBLOCK)
			client.Close();
		break;
	}
	if (client.Flushed()) {
		client.pending.clear();
		client.sent = 0;
	} else if (client.pending.size() - client.sent > kMaxPending) {
		client.Close();
	}
}

void Server::Poll() {
	if (m_listener < 0)
		return;
	Accept();
	for (const std::shared_ptr<Client> &client : m_clients) {
		Receive(*client);
		size_t from = 0;
		for (size_t end; (end = client->received.find('\n', from)) != std::string::npos || (client->finished && from < client->received.size()); from = end + 1) {
			end = std::min(end, client->received.size()); // dernière ligne sans saut final
			const std::string_view line = std::string_view(client->received).substr(from, end - from);
			if (line.find_first_not_of(" \t\r") == std::string_view::npos)
				continue;
			++client->waiting;
			// Le client peut partir avant la réponse : référence faible.
			m_api.SubmitText(line, [weak = std::weak_ptr(client)](const Json &response) {
				if (const auto to = weak.lock()) {
					to->pending += Compact(response) + '\n';
					--to->waiting;
				}
			});
		}
		client->received.erase(0, std::min(from, client->received.size()));
		if (client->received.size() > kMaxRequest)
			client->Close();
	}
	m_api.Poll();
	for (const std::shared_ptr<Client> &client : m_clients)
		Send(*client);
	std::erase_if(m_clients, [this](const std::shared_ptr<Client> &c) {
		return c->socket < 0 || (c->finished && c->Flushed() && (c->waiting == 0 || m_api.Idle()));
	});
}

std::vector<Instance> Discover(const fs::path &directory) {
	std::vector<Instance> out;
	std::error_code ec;
	for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
		const std::string name = it->path().filename().string();
		if (!name.ends_with(".sock"))
			continue;
		const std::string stem = name.substr(0, name.size() - 5);
		const size_t dash = stem.rfind('-');
		if (dash == std::string::npos || dash == 0)
			continue;
		int64_t pid = 0;
		const auto parsed = std::from_chars(stem.data() + dash + 1, stem.data() + stem.size(), pid);
		if (parsed.ec != std::errc{} || parsed.ptr != stem.data() + stem.size())
			continue;
		const int s = Connect(it->path());
		if (s < 0) {
			std::error_code ignored;
			if (errno == ECONNREFUSED && fs::is_socket(it->path(), ignored)) // plus personne n'écoute
				fs::remove(it->path(), ignored);
			continue;
		}
		::close(s);
		out.push_back({stem.substr(0, dash), pid, it->path()});
	}
	std::ranges::sort(out, [](const Instance &a, const Instance &b) { return std::tie(a.application, a.pid) < std::tie(b.application, b.pid); });
	return out;
}

Result<Connection, std::string> Connection::Open(const fs::path &socket) {
	const int s = Connect(socket);
	if (s < 0)
		return Err(std::format("{}: {}", socket.string(), LastError()));
	if (!SameUser(s)) {
		::close(s);
		return Err(std::format("{} belongs to another user", socket.string()));
	}
	return Ok(Connection(s));
}

void Connection::Close() noexcept {
	if (m_socket >= 0)
		::close(std::exchange(m_socket, -1));
}

Outcome Connection::Call(std::string_view method, const Json &params, std::chrono::milliseconds timeout) {
	const auto lost = [this](std::string reason) -> Outcome {
		Close();
		return Err(Error{ErrorCode::Connection, std::move(reason)});
	};
	if (m_socket < 0)
		return lost("not connected");
	const int64_t id = m_nextId++;
	const std::string request = Compact(MakeRequest(id, method, params)) + '\n';
	const auto deadline = std::chrono::steady_clock::now() + timeout;
	// Attend un évènement de la socket ; faux au bout du délai.
	const auto wait = [&](short events) {
		const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
		if (left <= 0)
			return false;
		pollfd p{m_socket, events, 0};
		const int ready = ::poll(&p, 1, int(std::min<int64_t>(left, 1000)));
		return ready >= 0 || errno == EINTR;
	};
	for (size_t sent = 0; sent < request.size();) {
		const ssize_t n = ::send(m_socket, request.data() + sent, request.size() - sent, kNoSignal | MSG_DONTWAIT);
		if (n >= 0)
			sent += size_t(n);
		else if (errno == EAGAIN || errno == EWOULDBLOCK) {
			if (!wait(POLLOUT))
				return lost("timeout while sending the request"); // requête à moitié partie : inutilisable
		} else if (errno != EINTR)
			return lost("the application closed the connection");
	}
	char chunk[65536];
	for (size_t searched = 0;;) {
		for (size_t end; (end = m_received.find('\n', searched)) != std::string::npos; searched = 0) {
			const auto parsed = dataio::ParseJson(StringView(m_received.data(), end));
			m_received.erase(0, end + 1);
			if (parsed && (**parsed)["id"]->AsInt(-1) == id)
				return ReadResponse(*parsed); // sinon : réponse tardive d'un appel abandonné
		}
		searched = m_received.size();
		const ssize_t n = ::recv(m_socket, chunk, sizeof(chunk), MSG_DONTWAIT);
		if (n > 0)
			m_received.append(chunk, size_t(n));
		else if (n == 0)
			return lost("the application closed the connection");
		else if (errno == EAGAIN || errno == EWOULDBLOCK) {
			if (!wait(POLLIN))
				return Err(Error{ErrorCode::Timeout, std::format("no reply to '{}' after {} ms", method, timeout.count())});
		} else if (errno != EINTR)
			return lost("the application closed the connection");
	}
}

#else // pas de socket Unix

void Server::Client::Close() noexcept {}
fs::path SocketDirectory() { return {}; }
Result<fs::path, std::string> Server::Start(const fs::path &) { return Err(std::string("local sockets are not available on this system")); }
void Server::Stop() {}
void Server::Accept() {}
void Server::Receive(Client &) {}
void Server::Send(Client &) {}
void Server::Poll() {}
std::vector<Instance> Discover(const fs::path &) { return {}; }
Result<Connection, std::string> Connection::Open(const fs::path &) { return Err(std::string("local sockets are not available on this system")); }
void Connection::Close() noexcept {}
Outcome Connection::Call(std::string_view, const Json &, std::chrono::milliseconds) { return Err(Error{ErrorCode::Connection, "not connected"}); }

#endif

Server::Server(Api &api) : m_api(api) {}
Server::~Server() { Stop(); }
bool Server::Listening() const noexcept { return m_listener >= 0; }
size_t Server::ClientCount() const noexcept { return m_clients.size(); }

Connection::Connection(Connection &&other) noexcept
	: m_socket(std::exchange(other.m_socket, -1)), m_nextId(other.m_nextId), m_received(std::move(other.m_received)) {}
Connection &Connection::operator=(Connection &&other) noexcept {
	if (this != &other) {
		Close();
		m_socket = std::exchange(other.m_socket, -1);
		m_nextId = other.m_nextId;
		m_received = std::move(other.m_received);
	}
	return *this;
}
Connection::~Connection() { Close(); }

} // namespace remote
