// Définitions de net/lan.hpp
#include "net/lan.hpp"

#include <algorithm>
#include <array>

#include <sdl3/io/net.hpp>

#include "net/chat.hpp"
#include "protocol_bytes.hpp"

namespace net::lan {

namespace {

constexpr std::array<uint8_t, 4> kMagic = {'A', 'L', 'A', 'N'};
constexpr uint8_t kVersion = 1;
constexpr uint64_t kRefreshMs = 15000; ///< cartes réseau relues
constexpr size_t kMaxFound = 64;

/// Coupe à `kMaxText` octets sans couper un caractère UTF-8, et retire les caractères de contrôle.
std::string Clean(std::string_view text) {
	std::string out;
	for (const char c : text.substr(0, kMaxText))
		if (static_cast<unsigned char>(c) >= 0x20 && c != 0x7f)
			out.push_back(c);
	size_t tail = 0;
	while (tail < 4 && tail < out.size() && (static_cast<unsigned char>(out[out.size() - 1 - tail]) & 0xC0) == 0x80)
		++tail;
	if (tail < out.size() && text.size() > kMaxText) {
		const auto lead = static_cast<unsigned char>(out[out.size() - 1 - tail]);
		const size_t want = lead >= 0xF0 ? 3 : lead >= 0xE0 ? 2 : lead >= 0xC0 ? 1 : 0;
		if (want != tail)
			out.resize(out.size() - 1 - tail);
	}
	return out;
}

} // namespace

std::vector<uint8_t> Encode(const Advert &advert) {
	WriteBytes w;
	w.Bytes(kMagic).U8(kVersion).U32(advert.sessionId).U16(advert.tcpPort).U8(advert.players).U8(advert.maxPlayers).U8(advert.started ? 1 : 0);
	w.Text(Clean(advert.app)).Text(Clean(advert.name)).Text(Clean(advert.info));
	return std::move(w.Data());
}

Option<Advert> Decode(std::span<const uint8_t> data) {
	if (data.size() < kMagic.size() + 1 || !std::equal(kMagic.begin(), kMagic.end(), data.begin()) || data[kMagic.size()] != kVersion)
		return NONE;
	ReadBytes r(data.subspan(kMagic.size() + 1));
	const auto session = r.U32();
	const auto port = r.U16();
	const auto players = r.U8(), most = r.U8(), started = r.U8();
	if (!session || !port || !players || !most || !started || *port == 0)
		return NONE;
	Advert out;
	out.sessionId = *session;
	out.tcpPort = *port;
	out.players = *players;
	out.maxPlayers = *most;
	out.started = *started != 0;
	for (std::string *text : {&out.app, &out.name, &out.info}) {
		const auto n = r.U16();
		if (!n || *n > kMaxText)
			return NONE;
		const auto bytes = r.Bytes(*n);
		if (bytes.size() != *n)
			return NONE;
		*text = Clean({reinterpret_cast<const char *>(bytes.data()), bytes.size()});
	}
	return Some(std::move(out));
}

// ── Annonces ─────────────────────────────────────────────────────────────────

struct Announcer::Impl {
	sdl3::UdpSocket socket;
	uint16_t port = kDefaultPort;
	std::vector<sdl3::IpAddress> targets;
	uint64_t next = 0, refresh = 0;
};

Announcer::Announcer() : m_impl(std::make_unique<Impl>()) {}
Announcer::~Announcer() = default;

Result<std::unique_ptr<Announcer>, std::string> Announcer::Open(uint16_t port) {
	auto socket = sdl3::UdpSocket::Open(0, sdl3::UdpOptions{.allowBroadcast = true});
	if (!socket)
		return Err(std::string(socket.Error()));
	std::unique_ptr<Announcer> out(new Announcer());
	out->m_impl->socket = std::move(socket.Value());
	out->m_impl->port = port;
	return Ok(std::move(out));
}

void Announcer::Update(const Advert &advert, uint64_t nowMs) {
	Impl &im = *m_impl;
	if (nowMs < im.next)
		return;
	im.next = nowMs + kAnnounceEveryMs;
	if (nowMs >= im.refresh) {
		im.refresh = nowMs + kRefreshMs;
		im.targets.clear();
		std::vector<String> names = {"127.0.0.1"}; // deux programmes sur la même machine
		for (const sdl3::IpAddress &a : sdl3::IpAddress::LocalAddresses())
			if (const auto subnet = chat::SubnetBroadcast(a.ToString()); subnet && std::find(names.begin(), names.end(), *subnet) == names.end())
				names.push_back(*subnet);
		for (const String &name : names)
			if (auto address = sdl3::IpAddress::Resolve(name))
				im.targets.push_back(std::move(address.Value()));
	}
	const std::vector<uint8_t> bytes = Encode(advert);
	(void)im.socket.Broadcast(im.port, bytes.data(), int(bytes.size()));
	for (sdl3::IpAddress &target : im.targets)
		if (target.Status() == NET_SUCCESS)
			(void)im.socket.Send(target, im.port, bytes.data(), int(bytes.size()));
}

// ── Recherche ────────────────────────────────────────────────────────────────

struct Scanner::Impl {
	sdl3::UdpSocket socket;
	std::string app;
	std::vector<Found> games;
};

Scanner::Scanner() : m_impl(std::make_unique<Impl>()) {}
Scanner::~Scanner() = default;

Result<std::unique_ptr<Scanner>, std::string> Scanner::Open(std::string app, uint16_t port) {
	auto socket = sdl3::UdpSocket::Open(port, sdl3::UdpOptions{.reuseAddress = true});
	if (!socket)
		return Err(std::string(socket.Error()));
	std::unique_ptr<Scanner> out(new Scanner());
	out->m_impl->socket = std::move(socket.Value());
	out->m_impl->app = std::move(app);
	return Ok(std::move(out));
}

bool Scanner::Poll(uint64_t nowMs) {
	Impl &im = *m_impl;
	bool changed = false;
	for (int guard = 0; guard < 128; ++guard) {
		const auto datagram = im.socket.Receive();
		if (!datagram)
			break;
		auto advert = Decode(datagram->data);
		if (!advert || advert->app != im.app)
			continue;
		const std::string from = datagram->senderAddr.CStr();
		const auto it = std::find_if(im.games.begin(), im.games.end(), [&](const Found &f) { return f.advert.sessionId == advert->sessionId; });
		if (it == im.games.end()) {
			if (im.games.size() < kMaxFound) {
				im.games.push_back({std::move(*advert), from, nowMs});
				changed = true;
			}
			continue;
		}
		// Reçue par plusieurs chemins : l'adresse du réseau l'emporte sur la boucle locale.
		if (it->address != from && it->address.starts_with("127.")) {
			it->address = from;
			changed = true;
		}
		const Advert &old = it->advert;
		changed |= old.players != advert->players || old.started != advert->started || old.name != advert->name || old.info != advert->info || old.tcpPort != advert->tcpPort;
		it->advert = std::move(*advert);
		it->seenMs = nowMs;
	}
	changed |= std::erase_if(im.games, [&](const Found &f) { return nowMs > f.seenMs + kExpiresMs; }) > 0;
	return changed;
}

const std::vector<Found> &Scanner::Games() const noexcept { return m_impl->games; }

} // namespace net::lan
