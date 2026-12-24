// Messages, mots de passe, découverte (voir protocol.hpp).
#include <algorithm>
#include <cmath>
#include <random>

#include <archive/archive_crypto.hpp>

#include "voxelia/net/protocol.hpp"

namespace voxelia::net {

namespace {
// Espace de noms de la bibliothèque de chiffrement.
using Sha256 = ::archive::Sha256;
template <typename H> using Hmac = ::archive::Hmac<H>;

std::span<const uint8_t> AsBytes(std::string_view s) { return {reinterpret_cast<const uint8_t *>(s.data()), s.size()}; }
} // namespace

void Connection::SendFrame(uint8_t type, std::span<const uint8_t> data) {
	if (!m_alive)
		return;
	std::vector<uint8_t> out(5 + data.size());
	const uint32_t n = uint32_t(data.size() + 1);
	std::memcpy(out.data(), &n, 4);
	out[4] = type;
	if (!data.empty())
		std::memcpy(out.data() + 5, data.data(), data.size());
	sent += out.size();
	if (!m_socket.Send(out.data(), int(out.size())))
		m_alive = false;
}

bool Connection::Poll() {
	if (!m_alive)
		return false;
	uint8_t chunk[32768];
	size_t total = 0;
	for (;;) {
		const int n = m_socket.Receive(chunk, int(sizeof chunk));
		if (n < 0) {
			m_alive = false;
			break;
		}
		if (n == 0)
			break;
		received += uint64_t(n);
		m_buffer.insert(m_buffer.end(), chunk, chunk + n);
		total += size_t(n);
		if (total > (4u << 20)) // le reste à la prochaine image
			break;
	}
	size_t at = 0;
	while (m_buffer.size() - at >= 5) {
		uint32_t n = 0;
		std::memcpy(&n, m_buffer.data() + at, 4);
		if (n == 0 || n > m_maxFrame) { // trame impossible : on ne continue pas
			m_alive = false;
			break;
		}
		if (m_buffer.size() - at - 4 < n)
			break;
		Frame f;
		f.type = m_buffer[at + 4];
		f.data.assign(m_buffer.begin() + std::ptrdiff_t(at + 5), m_buffer.begin() + std::ptrdiff_t(at + 4 + n));
		m_frames.push_back(std::move(f));
		at += 4 + n;
	}
	if (at)
		m_buffer.erase(m_buffer.begin(), m_buffer.begin() + std::ptrdiff_t(at));
	return m_alive || !m_frames.empty();
}

std::optional<Frame> Connection::Next() {
	if (m_frames.empty())
		return std::nullopt;
	Frame f = std::move(m_frames.front());
	m_frames.pop_front();
	return f;
}

std::string Connection::Address() const { return std::string(m_socket.RemoteAddress().ToString()); }

void Connection::Close() {
	if (m_alive)
		(void)m_socket.WaitDrained(300);
	m_alive = false;
	m_socket = sdl3::TcpSocket(nullptr);
}

std::vector<uint8_t> RandomBytes(size_t n) {
	static thread_local std::random_device device; // source du système
	std::vector<uint8_t> out(n);
	for (uint8_t &b : out)
		b = uint8_t(device());
	return out;
}

std::vector<uint8_t> PasswordVerifier(std::string_view password, std::span<const uint8_t> salt) {
	const auto bytes = ::archive::Pbkdf2Hmac<Sha256>(AsBytes(password), salt, kPasswordRounds, 32);
	return {bytes.begin(), bytes.end()};
}

std::vector<uint8_t> PasswordProof(std::span<const uint8_t> verifier, std::span<const uint8_t> nonce) {
	Hmac<Sha256> h(verifier);
	h.Update(nonce);
	const auto d = h.Final();
	return {d.begin(), d.end()};
}

bool SameBytes(std::span<const uint8_t> a, std::span<const uint8_t> b) noexcept {
	if (a.size() != b.size() || a.empty())
		return false;
	uint8_t diff = 0;
	for (size_t i = 0; i < a.size(); ++i)
		diff = uint8_t(diff | (a[i] ^ b[i]));
	return diff == 0;
}

std::string ToHex(std::span<const uint8_t> b) {
	static constexpr char kDigits[] = "0123456789abcdef";
	std::string out;
	for (const uint8_t x : b) {
		out += kDigits[x >> 4];
		out += kDigits[x & 15];
	}
	return out;
}

std::vector<uint8_t> FromHex(std::string_view hex) {
	auto value = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
	std::vector<uint8_t> out;
	for (size_t i = 0; i + 1 < hex.size(); i += 2) {
		const int hi = value(hex[i]), lo = value(hex[i + 1]);
		if (hi < 0 || lo < 0)
			return {};
		out.push_back(uint8_t(hi * 16 + lo));
	}
	return out;
}

bool ValidName(std::string_view name) noexcept {
	if (name.size() < 2 || name.size() > 20)
		return false;
	return std::ranges::all_of(name, [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; });
}

std::vector<uint8_t> EncodeBeacon(const ServerBeacon &b) {
	Writer w;
	w.Text("VOXELIA!1").Text(b.name).Text(b.motd).Text(b.version).U16(b.port).U16(uint16_t(b.players)).U16(uint16_t(b.maxPlayers)).Bool(b.whitelist);
	return {w.Data().begin(), w.Data().end()};
}

std::optional<ServerBeacon> DecodeBeacon(std::span<const uint8_t> data) {
	Reader r(data);
	if (r.Text(16) != "VOXELIA!1")
		return std::nullopt;
	ServerBeacon b;
	b.name = r.Text(80);
	b.motd = r.Text(200);
	b.version = r.Text(20);
	b.port = r.U16();
	b.players = r.U16();
	b.maxPlayers = r.U16();
	b.whitelist = r.Bool();
	if (!r.Ok())
		return std::nullopt;
	return b;
}

} // namespace voxelia::net
