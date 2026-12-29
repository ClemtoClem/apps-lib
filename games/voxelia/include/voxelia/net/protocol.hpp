#pragma once
// Messages échangés entre un client et un serveur Voxelia (TCP).
// Trame : longueur (u32, petit-boutiste), type (u8), contenu. Une trame trop longue ou mal formée coupe
// la connexion : rien de ce qui arrive du réseau n'est cru sur parole.
#include <cstdint>
#include <cmath>
#include <cstring>
#include <deque>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <math/math.hpp>
#include <sdl3/io/net.hpp>

#include "voxelia/core/parameters.hpp"

namespace voxelia::net {

inline constexpr uint16_t kProtocol = 4;
inline constexpr uint16_t kDefaultPort = uint16_t(parameters::server::kPort.value);
inline constexpr uint16_t kDiscoveryPort = 25651;
inline constexpr size_t kMaxToClient = 8u << 20, kMaxToServer = 5u << 20;
inline constexpr size_t kMaxBeforeLogin = 256u << 10; // un inconnu n'a pas à remplir la mémoire du serveur
inline constexpr size_t kMaxAppearance = 4u << 20; // code de partage d'un personnage : pièces, images, animations et sons
inline constexpr uint32_t kPasswordRounds = 20'000;

/// Du client vers le serveur.
enum class ToServer : uint8_t {
	Hello = 1, Auth, ConsoleHello, Input, ChunkRequest, Inventory, Craft, FormSubmit, FormClose, SlotsChanged, SlotsClosed, Command, Pong, DropItem, Bye,
	Appearance, // apparence du joueur (code de partage compact)
	AvatarNeed, // empreinte d'une apparence annoncée et inconnue ici
};
/// Du serveur vers le client.
enum class ToClient : uint8_t {
	Welcome = 1, Accepted, Refused, Say, Reply, Chunk, ChunkDrop, Blocks, Entities, State, Inventory, Teleport, Velocity, Sound, Ambient, StopAmbient, Particles, OpenUi,
	CloseUi, Highlight, Swing, Gesture, PostEffect, Time, Players, Ping, Kick, Commands, ConsoleLine, Stats, Assembly, AssemblyCell,
	Weather,
	AvatarRef,	// joueur → empreinte de son apparence
	AvatarData, // empreinte → apparence
};

class Writer {
public:
	Writer &U8(uint8_t v) { return Raw(&v, 1); }
	Writer &U16(uint16_t v) { return Raw(&v, 2); }
	Writer &U32(uint32_t v) { return Raw(&v, 4); }
	Writer &U64(uint64_t v) { return Raw(&v, 8); }
	Writer &I32(int32_t v) { return Raw(&v, 4); }
	Writer &F32(float v) { return Raw(&v, 4); }
	Writer &F64(double v) { return Raw(&v, 8); }
	Writer &Bool(bool v) { return U8(v ? 1 : 0); }
	Writer &Vec(const math::FVector3 &v) { return F32(v.x).F32(v.y).F32(v.z); }
	Writer &Cell(const math::IVec3 &v) { return I32(v.x).I32(v.y).I32(v.z); }
	Writer &Text(std::string_view s) {
		U32(uint32_t(s.size()));
		return Raw(s.data(), s.size());
	}
	Writer &Bytes(std::span<const uint8_t> b) {
		U32(uint32_t(b.size()));
		return Raw(b.data(), b.size());
	}
	[[nodiscard]] std::span<const uint8_t> Data() const noexcept { return m_data; }

private:
	Writer &Raw(const void *p, size_t n) {
		const auto *b = static_cast<const uint8_t *>(p);
		m_data.insert(m_data.end(), b, b + n);
		return *this;
	}
	std::vector<uint8_t> m_data;
};

/// Lecture sûre : après une erreur, tout vaut zéro et `Ok()` est faux.
class Reader {
public:
	explicit Reader(std::span<const uint8_t> data) : m_data(data) {}
	[[nodiscard]] bool Ok() const noexcept { return m_ok; }
	[[nodiscard]] bool AtEnd() const noexcept { return m_at >= m_data.size(); }
	uint8_t U8() { return Get<uint8_t>(); }
	uint16_t U16() { return Get<uint16_t>(); }
	uint32_t U32() { return Get<uint32_t>(); }
	uint64_t U64() { return Get<uint64_t>(); }
	int32_t I32() { return Get<int32_t>(); }
	float F32() {
		const float v = Get<float>();
		return std::isfinite(v) ? v : (m_ok = false, 0.f);
	}
	double F64() {
		const double v = Get<double>();
		return std::isfinite(v) ? v : (m_ok = false, 0.0);
	}
	bool Bool() { return U8() != 0; }
	math::FVector3 Vec() {
		const float x = F32(), y = F32(), z = F32();
		return {x, y, z};
	}
	math::IVec3 Cell() {
		const int32_t x = I32(), y = I32(), z = I32();
		return {x, y, z};
	}
	std::string Text(size_t max = 1u << 20) {
		const std::span<const uint8_t> b = Bytes(max);
		return {reinterpret_cast<const char *>(b.data()), b.size()};
	}
	std::span<const uint8_t> Bytes(size_t max = kMaxToClient) {
		const uint32_t n = U32();
		if (!m_ok || n > max || n > m_data.size() - m_at) {
			m_ok = false;
			return {};
		}
		const auto out = m_data.subspan(m_at, n);
		m_at += n;
		return out;
	}

private:
	template <typename T> T Get() {
		T v{};
		if (!m_ok || m_data.size() - m_at < sizeof(T)) {
			m_ok = false;
			return v;
		}
		std::memcpy(&v, m_data.data() + m_at, sizeof(T));
		m_at += sizeof(T);
		return v;
	}
	std::span<const uint8_t> m_data;
	size_t m_at = 0;
	bool m_ok = true;
};

struct Frame {
	uint8_t type = 0;
	std::vector<uint8_t> data;
};

/// Connexion TCP sans attente : envoi et réception de trames.
class Connection {
public:
	explicit Connection(sdl3::TcpSocket socket, size_t maxFrame) : m_socket(std::move(socket)), m_maxFrame(maxFrame) {}
	template <typename Type> void Send(Type type, const Writer &w) { SendFrame(uint8_t(type), w.Data()); }
	template <typename Type> void Send(Type type) { SendFrame(uint8_t(type), {}); }
	void SendFrame(uint8_t type, std::span<const uint8_t> data);
	/// Lit ce qui est arrivé ; faux : connexion perdue ou trame invalide.
	bool Poll();
	[[nodiscard]] std::optional<Frame> Next();
	[[nodiscard]] bool Alive() const noexcept { return m_alive; }
	void SetMaxFrame(size_t bytes) noexcept { m_maxFrame = bytes; }
	[[nodiscard]] int Pending() const noexcept { return m_socket.PendingWrites(); }
	[[nodiscard]] std::string Address() const;
	/// Laisse partir les derniers octets, puis ferme.
	void Close();
	uint64_t received = 0, sent = 0;

private:
	sdl3::TcpSocket m_socket;
	std::vector<uint8_t> m_buffer;
	std::deque<Frame> m_frames;
	size_t m_maxFrame;
	bool m_alive = true;
};

// ── Mots de passe ───────────────────────────────────────────────────────────
// Le mot de passe ne voyage jamais : le client prouve qu'il le connaît en répondant à un nombre tiré au
// hasard. Le serveur ne garde qu'une empreinte lente à calculer (PBKDF2-HMAC-SHA256).
[[nodiscard]] std::vector<uint8_t> RandomBytes(size_t n);
[[nodiscard]] std::vector<uint8_t> PasswordVerifier(std::string_view password, std::span<const uint8_t> salt);
[[nodiscard]] std::vector<uint8_t> PasswordProof(std::span<const uint8_t> verifier, std::span<const uint8_t> nonce);
/// Comparaison en temps constant.
[[nodiscard]] bool SameBytes(std::span<const uint8_t> a, std::span<const uint8_t> b) noexcept;
[[nodiscard]] std::string ToHex(std::span<const uint8_t> b);
[[nodiscard]] std::vector<uint8_t> FromHex(std::string_view hex);
/// Pseudo valide : 2 à 20 lettres, chiffres, « _ » ou « - ».
[[nodiscard]] bool ValidName(std::string_view name) noexcept;

// ── Découverte sur le réseau local ──────────────────────────────────────────
struct ServerBeacon {
	std::string name, motd, address, version;
	uint16_t port = kDefaultPort;
	int players = 0, maxPlayers = 0;
	bool whitelist = false;
};
[[nodiscard]] std::vector<uint8_t> EncodeBeacon(const ServerBeacon &b);
[[nodiscard]] std::optional<ServerBeacon> DecodeBeacon(std::span<const uint8_t> data);
/// Question envoyée à tout le réseau local ; les serveurs répondent.
inline constexpr std::string_view kBeaconQuery = "VOXELIA?1";

} // namespace voxelia::net
