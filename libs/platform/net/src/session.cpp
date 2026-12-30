// Définitions de net/session.cpp
#include "net/session.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <optional>
#include <random>

#include <sdl3/io/net.hpp>

#include "net/audio_transport.hpp"
#include "protocol_bytes.hpp"

namespace net::session {

namespace {

constexpr uint8_t kTcpMagic0 = 'M', kTcpMagic1 = 'T', kTcpVersion = 1;
constexpr uint8_t kUdpMagic0 = 'M', kUdpMagic1 = 'U', kUdpVersion = 1;
constexpr size_t kTcpHeaderBytes = 2 + 1 + 1 + 2 + 4 + 8 + 4; // magie, version, type, id, seq, temps, longueur

enum MessageType : uint8_t {
	JoinRequest = 1,
	JoinAccepted = 2,
	JoinRejected = 3,
	PeerJoined = 4,
	PeerLeft = 5,
	Ready = 6,
	StartMission = 7,
	PlayerInput = 8,
	GrabRequest = 9,
	DropRequest = 10,
	Snapshot = 11,
	MissionStateUpdate = 12,
	MissionEnd = 13,
	Chat = 14,
	Ping = 15,
	Pong = 16,
	Disconnect = 17,
	UseRequest = 18,
	PeerUpdate = 19,
};

enum UdpType : uint8_t { UdpSnapshotChunk = 1, UdpHello = 2 };

struct TcpMessage {
	uint8_t type = 0;
	uint16_t playerId = 0;
	uint32_t sequence = 0;
	uint64_t timeMs = 0;
	std::vector<uint8_t> payload;
};

std::vector<uint8_t> EncodeTcpMessage(uint8_t type, uint16_t playerId, uint32_t sequence, uint64_t timeMs, std::span<const uint8_t> payload) {
	WriteBytes w;
	w.U8(kTcpMagic0).U8(kTcpMagic1).U8(kTcpVersion).U8(type).U16(playerId).U32(sequence).U64(timeMs).U32(uint32_t(payload.size())).Bytes(payload);
	return std::move(w.Data());
}

class TcpDecoder {
public:
	void Feed(std::span<const uint8_t> bytes) {
		if (m_read > 0 && m_read >= m_buffer.size() / 2) {
			m_buffer.erase(m_buffer.begin(), m_buffer.begin() + std::ptrdiff_t(m_read));
			m_read = 0;
		}
		m_buffer.insert(m_buffer.end(), bytes.begin(), bytes.end());
	}

	Option<TcpMessage> Next() {
		if (m_corrupted || m_buffer.size() - m_read < kTcpHeaderBytes)
			return NONE;
		const uint8_t *h = m_buffer.data() + m_read;
		if (h[0] != kTcpMagic0 || h[1] != kTcpMagic1 || h[2] != kTcpVersion) {
			m_corrupted = true;
			return NONE;
		}
		const uint8_t type = h[3];
		const uint16_t playerId = uint16_t(h[4] | (uint16_t(h[5]) << 8));
		uint32_t sequence = 0, length = 0;
		uint64_t timeMs = 0;
		std::memcpy(&sequence, h + 6, 4);
		std::memcpy(&timeMs, h + 10, 8);
		std::memcpy(&length, h + 18, 4);
		if (length > kMaxTcpPayload) {
			m_corrupted = true;
			return NONE;
		}
		if (m_buffer.size() - m_read < kTcpHeaderBytes + length)
			return NONE;
		TcpMessage msg;
		msg.type = type == 0 ? 0 : type;
		msg.playerId = playerId;
		msg.sequence = sequence;
		msg.timeMs = timeMs;
		msg.payload.assign(h + kTcpHeaderBytes, h + kTcpHeaderBytes + length);
		m_read += kTcpHeaderBytes + length;
		if (m_read == m_buffer.size()) {
			m_buffer.clear();
			m_read = 0;
		}
		return Some(std::move(msg));
	}

	[[nodiscard]] bool Corrupted() const noexcept { return m_corrupted; }

private:
	std::vector<uint8_t> m_buffer;
	size_t m_read = 0;
	bool m_corrupted = false;
};

uint32_t MakeSessionId(uint16_t tcpPort, uint16_t udpPort) {
	const uint64_t t = uint64_t(std::chrono::steady_clock::now().time_since_epoch().count());
	std::random_device rd;
	uint32_t v = uint32_t(t ^ (uint64_t(rd()) << 32) ^ (uint64_t(tcpPort) << 16) ^ udpPort);
	return v ? v : 1u;
}

std::string TruncateName(const std::string &name) {
	std::string out = name;
	if (out.size() > kMaxNameLength)
		out.resize(kMaxNameLength);
	return out.empty() ? std::string("unite") : out;
}

void WritePeerFields(WriteBytes &w, const PeerInfo &p) {
	const uint8_t flags = uint8_t((p.host ? 1u : 0u) | (p.ready ? 2u : 0u) | (p.playing ? 0u : 4u));
	w.U16(p.id).Text(p.name).U8(flags);
}

bool ReadPeerFields(ReadBytes &r, PeerInfo &p) {
	auto id = r.U16();
	auto name = r.Text();
	auto flags = r.U8();
	if (!id || !name || !flags || name->size() > kMaxNameLength)
		return false;
	p = {};
	p.id = *id;
	p.name = *name;
	p.host = (*flags & 1u) != 0;
	p.ready = (*flags & 2u) != 0;
	p.playing = (*flags & 4u) == 0;
	return true;
}

std::string BytesToString(std::span<const uint8_t> b) { return std::string(reinterpret_cast<const char *>(b.data()), b.size()); }

} // namespace

// ═════════════════════════════════════════════════════════════════════════════
// HostSession
// ═════════════════════════════════════════════════════════════════════════════

struct HostSession::Impl {
	explicit Impl(HostSession *owner) : self(owner) {}
	HostSession *self;
	sdl3::TcpServer server;
	sdl3::UdpSocket udp;
	uint16_t tcpPort = 0;
	uint16_t udpPort = 0;
	uint32_t sessionId = 0;
	uint64_t now = 0;
	uint32_t tcpSequence = 0;
	SessionConfig config;
	SessionStats stats;
	std::vector<SessionEvent> events;
	audio::ProximityRouter router;
	PeerInfo localPeer;

	struct Conn {
		sdl3::TcpSocket sock;
		TcpDecoder decoder;
		PeerInfo info;
		bool joined = false;
		bool dead = false;
		bool closing = false;
		uint64_t closeAtMs = 0;
		std::string deathReason;
		std::optional<sdl3::IpAddress> udpAddr;
		std::string udpSenderAddr;
		uint16_t udpPort = 0;
		bool hasUdp = false;
		uint32_t lastInputSeq = 0;
		uint64_t lastSeenMs = 0;
	};

	std::vector<std::unique_ptr<Conn>> conns;
	std::vector<PeerInfo> peerList;

	Conn *FindById(uint16_t id) {
		for (auto &c : conns)
			if (c->joined && c->info.id == id && !c->dead)
				return c.get();
		return nullptr;
	}

	Conn *FindByEndpoint(const std::string &addr, uint16_t port) {
		for (auto &c : conns)
			if (c->joined && !c->dead && c->hasUdp && c->udpPort == port && c->udpSenderAddr == addr)
				return c.get();
		return nullptr;
	}

	void RefreshPeerList() {
		peerList.clear();
		peerList.push_back(localPeer);
		for (const auto &c : conns)
			if (c->joined && !c->dead)
				peerList.push_back(c->info);
	}

	void Emit(SessionEvent ev) { events.push_back(std::move(ev)); }

	bool SendTcp(Conn &c, uint8_t type, uint16_t from, std::span<const uint8_t> payload) {
		if (c.dead || !c.sock)
			return false;
		const auto bytes = EncodeTcpMessage(type, from, ++tcpSequence, now, payload);
		if (!c.sock.Send(std::span<const uint8_t>(bytes)))
			return false;
		++stats.tcpMessagesSent;
		stats.bytesSent += bytes.size();
		return true;
	}

	void BroadcastRaw(uint8_t type, uint16_t from, std::span<const uint8_t> payload, uint16_t exceptId = 0) {
		for (auto &c : conns)
			if (c->joined && !c->dead && c->info.id != exceptId)
				(void)SendTcp(*c, type, from, payload);
	}

	bool SendUdp(Conn &c, std::span<const uint8_t> bytes) {
		if (c.dead || !c.hasUdp || !c.udpAddr)
			return false;
		if (!udp.Send(*c.udpAddr, c.udpPort, bytes.data(), int(bytes.size())))
			return false;
		++stats.udpDatagramsSent;
		stats.bytesSent += bytes.size();
		return true;
	}

	void SendSnapshotUdp(Conn &c, std::span<const uint8_t> bytes, uint32_t seq) {
		if (!c.hasUdp || bytes.empty() || bytes.size() > kUdpMaxSnapshotBytes)
			return;
		const size_t count = (bytes.size() + kUdpChunkBytes - 1) / kUdpChunkBytes;
		if (count == 0 || count > 255)
			return;
		for (size_t i = 0; i < count; ++i) {
			const size_t start = i * kUdpChunkBytes;
			const size_t len = std::min(kUdpChunkBytes, bytes.size() - start);
			WriteBytes w;
			w.U8(kUdpMagic0).U8(kUdpMagic1).U8(kUdpVersion).U8(UdpSnapshotChunk).U16(kHostPlayerId).U32(seq).U16(uint16_t(i)).U16(uint16_t(count)).U16(uint16_t(bytes.size()));
			w.Bytes(bytes.subspan(start, len));
			(void)SendUdp(c, w.Data());
		}
	}

	void UpdateRouter(uint16_t id, const std::string &name, const math::FVector3 &pos, float range, bool radio = false) {
		audio::VoicePeerState peer;
		peer.id = id;
		peer.position = pos;
		peer.hearRange = range > 0.f ? range : config.voiceRange;
		peer.radio = radio;
		if (name.empty()) {
			if (const auto *old = router.Find(id))
				peer.hearRange = range > 0.f ? range : old->hearRange;
		}
		router.UpdatePeer(peer);
	}

	void SendRoster(Conn &c, const std::vector<PeerInfo> &roster) {
		WriteBytes w;
		w.U16(c.info.id).U32(sessionId).U16(udpPort).U32(config.mapSeed).U16(config.maxPlayers).U32(config.voiceBitrate).U8(1 /* ADPCM */).U16(uint16_t(roster.size()));
		for (const PeerInfo &p : roster)
			WritePeerFields(w, p);
		(void)SendTcp(c, JoinAccepted, kHostPlayerId, w.Data());
	}

	void HandleJoin(Conn &c, const TcpMessage &msg) {
		if (c.joined) {
			// Déjà joint : ignorer.
			return;
		}
		ReadBytes r(msg.payload);
		auto version = r.U16();
		auto name = r.Text();
		auto codec = r.U8();
		(void)codec;
		auto reject = [&](std::string reason) {
			WriteBytes w;
			w.Text(reason);
			(void)SendTcp(c, JoinRejected, kHostPlayerId, w.Data());
			// Laisse le temps à la trame de refus de partir avant de fermer le socket.
			c.closing = true;
			c.closeAtMs = now + 250;
			c.deathReason = "refusé";
		};
		if (!version || *version != kProtocolVersion) {
			reject("version du protocole incompatible");
			return;
		}
		if (!name) {
			reject("demande invalide");
			return;
		}
		size_t joinedCount = 0;
		for (const auto &other : conns)
			if (other->joined && !other->dead && other.get() != &c)
				++joinedCount;
		if (1 + joinedCount >= config.maxPlayers) {
			reject("session complète");
			return;
		}
		uint16_t id = 2;
		bool used = true;
		while (used) {
			used = false;
			for (const auto &other : conns)
				if (other->joined && !other->dead && other->info.id == id) {
					used = true;
					++id;
					break;
				}
		}
		c.joined = true;
		c.info.id = id;
		c.info.name = TruncateName(*name);
		c.info.host = false;
		c.info.ready = false;
		c.info.connected = true;
		c.info.lastSeenMs = now;
		c.lastSeenMs = now;
		RefreshPeerList();
		SendRoster(c, peerList);
		// Annonce aux autres clients.
		WriteBytes pj;
		WritePeerFields(pj, c.info);
		BroadcastRaw(PeerJoined, kHostPlayerId, pj.Data(), id);
		// Évènement pour l'hôte.
		SessionEvent ev;
		ev.type = EventType::PeerJoined;
		ev.playerId = id;
		ev.text = c.info.name;
		ev.peers = {c.info};
		Emit(std::move(ev));
		UpdateRouter(id, c.info.name, {}, config.voiceRange);
	}

	void HandleReady(Conn &c, const TcpMessage &msg) {
		ReadBytes r(msg.payload);
		auto ready = r.U8();
		if (!ready)
			return;
		c.info.ready = (*ready & 1u) != 0;
		RefreshPeerList();
		WriteBytes w;
		WritePeerFields(w, c.info);
		BroadcastRaw(PeerUpdate, kHostPlayerId, w.Data());
		SessionEvent ev;
		ev.type = EventType::ReadyChanged;
		ev.playerId = c.info.id;
		ev.flag = c.info.ready;
		ev.peers = {c.info};
		Emit(std::move(ev));
	}

	void HandleInput(Conn &c, const TcpMessage &msg) {
		const auto input = DecodePlayerInput(msg.payload);
		if (!input)
			return;
		if (input->sequence <= c.lastInputSeq && c.lastInputSeq != 0 && input->sequence != 0)
			return;
		c.lastInputSeq = input->sequence;
		c.lastSeenMs = now;
		net::PlayerInput state = *input;
		state.playerId = c.info.id;
		SessionEvent ev;
		ev.type = EventType::InputReceived;
		ev.playerId = c.info.id;
		ev.input = state;
		Emit(std::move(ev));
	}

	void HandleInteraction(Conn &c, const TcpMessage &msg, EventType type) {
		ReadBytes r(msg.payload);
		auto item = r.U16();
		if (!item)
			return;
		SessionEvent ev;
		ev.type = type;
		ev.playerId = c.info.id;
		ev.itemId = *item;
		Emit(std::move(ev));
	}

	void HandleChat(Conn &c, const TcpMessage &msg) {
		ReadBytes r(msg.payload);
		auto text = r.Text();
		if (!text)
			return;
		WriteBytes w;
		w.Text(*text);
		BroadcastRaw(Chat, c.info.id, w.Data(), c.info.id);
		SessionEvent ev;
		ev.type = EventType::ChatReceived;
		ev.playerId = c.info.id;
		ev.text = *text;
		Emit(std::move(ev));
	}

	void HandleMessage(Conn &c, const TcpMessage &msg) {
		c.lastSeenMs = now;
		switch (msg.type) {
		case JoinRequest: HandleJoin(c, msg); break;
		case Ready: HandleReady(c, msg); break;
		case PlayerInput: HandleInput(c, msg); break;
		case GrabRequest: HandleInteraction(c, msg, EventType::GrabRequested); break;
		case DropRequest: HandleInteraction(c, msg, EventType::DropRequested); break;
		case UseRequest: HandleInteraction(c, msg, EventType::UseRequested); break;
		case Chat: HandleChat(c, msg); break;
		case Ping: {
			WriteBytes w;
			w.U64(now);
			(void)SendTcp(c, Pong, kHostPlayerId, w.Data());
			break;
		}
		case MessageType::Disconnect: {
			ReadBytes r(msg.payload);
			auto reason = r.Text();
			c.dead = true;
			c.deathReason = reason ? *reason : "déconnexion";
			break;
		}
		default: break;
		}
	}

	void RemoveDead() {
		for (size_t i = 0; i < conns.size();) {
			auto &c = conns[i];
			if (!c->dead && !(c->closing && now >= c->closeAtMs)) {
				++i;
				continue;
			}
			const bool wasJoined = c->joined;
			const uint16_t id = c->info.id;
			const std::string name = c->info.name;
			const std::string reason = c->deathReason.empty() ? "connexion fermée" : c->deathReason;
			(void)c->sock.WaitDrained(50); // laisse partir les dernières trames (refus, expulsion…)
			conns.erase(conns.begin() + std::ptrdiff_t(i));
			if (wasJoined) {
				router.RemovePeer(id);
				RefreshPeerList();
				WriteBytes w;
				w.U16(id).Text(reason);
				BroadcastRaw(PeerLeft, kHostPlayerId, w.Data());
				PeerInfo left;
				left.id = id;
				left.name = name;
				left.connected = false;
				SessionEvent ev;
				ev.type = EventType::PeerLeft;
				ev.playerId = id;
				ev.text = reason;
				ev.peers = {left};
				Emit(std::move(ev));
			}
		}
	}

	void HandleUdp(const std::string &senderAddr, uint16_t senderPort, std::optional<sdl3::IpAddress> sender, std::span<const uint8_t> data) {
		++stats.udpDatagramsReceived;
		stats.bytesReceived += data.size();
		// Hello UDP : mémorise l'adresse de retour du client.
		if (data.size() >= 6 && data[0] == kUdpMagic0 && data[1] == kUdpMagic1 && data[2] == kUdpVersion && data[3] == UdpHello) {
			const uint16_t senderId = uint16_t(data[4] | (uint16_t(data[5]) << 8));
			if (Conn *c = FindById(senderId); c && sender) {
				c->udpAddr = std::move(*sender);
				c->udpSenderAddr = senderAddr;
				c->udpPort = senderPort;
				c->hasUdp = true;
				c->info.udpPort = senderPort;
			}
			return;
		}
		if (!audio::IsVoicePacket(data)) {
			if (data.size() >= 4 && data[0] == kUdpMagic0 && data[1] == kUdpMagic1)
				++stats.voicePacketsDropped;
			return;
		}
		Conn *senderConn = FindByEndpoint(senderAddr, senderPort);
		if (!senderConn) {
			++stats.voicePacketsDropped;
			return;
		}
		const auto frame = audio::DecodeVoicePacket(data);
		if (!frame || frame->senderId != senderConn->info.id) {
			++stats.voicePacketsDropped;
			return;
		}
		const bool radio = frame->Radio();
		const uint16_t sid = senderConn->info.id;
		const bool audibleLocally = !router.HasPeer(kHostPlayerId) || router.Audible(sid, kHostPlayerId, radio);
		if (audibleLocally) {
			SessionEvent ev;
			ev.type = EventType::VoiceReceived;
			ev.playerId = sid;
			ev.voicePacket.assign(data.begin(), data.end());
			Emit(std::move(ev));
		}
		for (uint16_t recipient : router.Route(sid, radio)) {
			if (recipient == kHostPlayerId || recipient == sid)
				continue;
			if (Conn *dest = FindById(recipient))
				if (SendUdp(*dest, data))
					++stats.voicePacketsRouted;
		}
	}

	void Run(uint64_t nowMs) {
		now = nowMs;
		// Nouvelles connexions TCP.
		while (auto sock = server.Accept()) {
			auto c = std::make_unique<Conn>();
			c->sock = std::move(*sock);
			c->lastSeenMs = now;
			conns.push_back(std::move(c));
		}
		// Lecture TCP.
		uint8_t buf[4096];
		for (auto &c : conns) {
			if (c->dead)
				continue;
			for (;;) {
				const int n = c->sock.Receive(buf, int(sizeof(buf)));
				if (n > 0) {
					stats.bytesReceived += size_t(n);
					++stats.tcpMessagesReceived;
					c->decoder.Feed(std::span<const uint8_t>(buf, size_t(n)));
					continue;
				}
				if (n < 0) {
					c->dead = true;
					c->deathReason = "connexion interrompue";
				}
				break;
			}
			if (c->decoder.Corrupted()) {
				c->dead = true;
				c->deathReason = "flux corrompu";
			}
			while (!c->dead && !c->closing) {
				auto msg = c->decoder.Next();
				if (!msg)
					break;
				HandleMessage(*c, *msg);
			}
		}
		// Lecture UDP.
		while (auto dg = udp.Receive()) {
			const std::string addr = std::string(dg->senderAddr.View());
			HandleUdp(addr, dg->port, std::move(dg->sender), dg->data);
		}
		RemoveDead();
		RefreshPeerList();
	}
};

HostSession::HostSession(SessionConfig config) : m_impl(std::make_unique<Impl>(this)) { m_impl->config = std::move(config); }

HostSession::~HostSession() = default;

Result<std::unique_ptr<HostSession>, std::string> HostSession::Start(SessionConfig config) {
	config.nickname = TruncateName(config.nickname);
	config.maxPlayers = std::clamp<uint16_t>(config.maxPlayers, 2, 16);
	std::unique_ptr<HostSession> session(new HostSession(config));
	Impl &impl = *session->m_impl;
	auto server = sdl3::TcpServer::Listen(config.tcpPort);
	if (server.IsError())
		return Err("port TCP " + std::to_string(config.tcpPort) + " : " + BytesToString({reinterpret_cast<const uint8_t *>(server.Error().GetData()), server.Error().GetSize()}));
	impl.server = std::move(server.Value());
	auto udp = sdl3::UdpSocket::Open(config.udpPort, sdl3::UdpOptions{.allowBroadcast = false, .reuseAddress = false});
	if (udp.IsError())
		return Err("port UDP " + std::to_string(config.udpPort) + " : " + BytesToString({reinterpret_cast<const uint8_t *>(udp.Error().GetData()), udp.Error().GetSize()}));
	impl.udp = std::move(udp.Value());
	impl.tcpPort = config.tcpPort;
	impl.udpPort = config.udpPort;
	impl.sessionId = MakeSessionId(config.tcpPort, config.udpPort);
	impl.localPeer.id = kHostPlayerId;
	impl.localPeer.name = config.nickname;
	impl.localPeer.address = "hote";
	impl.localPeer.udpPort = config.udpPort;
	impl.localPeer.host = true;
	impl.localPeer.ready = true;
	impl.localPeer.playing = config.hostPlays;
	impl.localPeer.connected = true;
	impl.localPeer.lastSeenMs = 0;
	impl.RefreshPeerList();
	impl.UpdateRouter(kHostPlayerId, config.nickname, {}, config.voiceRange);
	return Ok(std::move(session));
}

void HostSession::Poll(uint64_t nowMs) { m_impl->Run(nowMs); }

uint16_t HostSession::TcpPort() const noexcept { return m_impl->tcpPort; }
uint16_t HostSession::UdpPort() const noexcept { return m_impl->udpPort; }
uint32_t HostSession::SessionId() const noexcept { return m_impl->sessionId; }
const SessionConfig &HostSession::Config() const noexcept { return m_impl->config; }
const std::vector<PeerInfo> &HostSession::Peers() const noexcept { return m_impl->peerList; }

bool HostSession::IsFull() const noexcept {
	size_t joined = 0;
	for (const auto &c : m_impl->conns)
		if (c->joined && !c->dead)
			++joined;
	return 1 + joined >= m_impl->config.maxPlayers;
}

bool HostSession::AllReady() const noexcept {
	size_t joined = 0;
	for (const auto &c : m_impl->conns) {
		if (!c->joined || c->dead)
			continue;
		++joined;
		if (!c->info.ready)
			return false;
	}
	return joined > 0;
}

const SessionStats &HostSession::Stats() const noexcept { return m_impl->stats; }

void HostSession::SetLocalPlayer(const math::FVector3 &position, float hearRange, bool radio) {
	Impl &impl = *m_impl;
	impl.localPeer.lastSeenMs = impl.now;
	impl.UpdateRouter(kHostPlayerId, impl.localPeer.name, position, hearRange > 0.f ? hearRange : impl.config.voiceRange, radio);
}

bool HostSession::HasPeer(uint16_t id) const noexcept { return m_impl->FindById(id) != nullptr; }

bool HostSession::BroadcastSnapshot(const GameSnapshot &snapshot, bool reliable) {
	Impl &impl = *m_impl;
	// Positions pour le routage vocal.
	for (const PlayerState &p : snapshot.players)
		if (p.id != 0)
			impl.UpdateRouter(p.id, p.name, p.position, impl.config.voiceRange, (p.flags & kPlayerRadio) != 0);
	const std::vector<uint8_t> bytes = EncodeSnapshot(snapshot);
	if (reliable) {
		bool any = false;
		for (auto &c : impl.conns)
			if (c->joined && !c->dead && impl.SendTcp(*c, Snapshot, kHostPlayerId, bytes)) {
				++impl.stats.snapshotsSent;
				any = true;
			}
		return any;
	}
	bool sent = false;
	for (auto &c : impl.conns) {
		if (!c->joined || c->dead || !c->hasUdp)
			continue;
		impl.SendSnapshotUdp(*c, bytes, snapshot.sequence);
		sent = true;
	}
	if (sent)
		++impl.stats.snapshotsSent;
	return sent;
}

bool HostSession::BroadcastMissionState(const MissionState &mission) {
	const std::vector<uint8_t> bytes = EncodeMissionState(mission);
	bool any = false;
	for (auto &c : m_impl->conns)
		if (c->joined && !c->dead && m_impl->SendTcp(*c, MissionStateUpdate, kHostPlayerId, bytes))
			any = true;
	return any;
}

bool HostSession::SendStartMission(const MissionState &mission) {
	const std::vector<uint8_t> bytes = EncodeMissionState(mission);
	bool any = false;
	for (auto &c : m_impl->conns)
		if (c->joined && !c->dead && m_impl->SendTcp(*c, StartMission, kHostPlayerId, bytes))
			any = true;
	return any;
}

bool HostSession::BroadcastMissionEnd(const MissionResult &result) {
	const std::vector<uint8_t> bytes = EncodeMissionResult(result);
	bool any = false;
	for (auto &c : m_impl->conns)
		if (c->joined && !c->dead && m_impl->SendTcp(*c, MissionEnd, kHostPlayerId, bytes))
			any = true;
	return any;
}

bool HostSession::SendChat(uint16_t toPlayerId, const std::string &text) {
	WriteBytes w;
	w.Text(text);
	bool any = false;
	if (toPlayerId == 0) {
		for (auto &c : m_impl->conns)
			if (c->joined && !c->dead && m_impl->SendTcp(*c, Chat, kHostPlayerId, w.Data()))
				any = true;
	} else if (Impl::Conn *c = m_impl->FindById(toPlayerId))
		any = m_impl->SendTcp(*c, Chat, kHostPlayerId, w.Data());
	return any;
}

void HostSession::Kick(uint16_t playerId, const std::string &reason) {
	if (Impl::Conn *c = m_impl->FindById(playerId)) {
		WriteBytes w;
		w.Text(reason);
		(void)m_impl->SendTcp(*c, Disconnect, kHostPlayerId, w.Data());
		c->closing = true;
		c->closeAtMs = m_impl->now + 250;
		c->deathReason = reason;
	}
}

bool HostSession::SendVoice(std::span<const uint8_t> voicePacket) {
	Impl &impl = *m_impl;
	const auto frame = audio::DecodeVoicePacket(voicePacket);
	if (!frame) {
		++impl.stats.voicePacketsDropped;
		return false;
	}
	const bool radio = frame->Radio();
	bool any = false;
	for (uint16_t recipient : impl.router.Route(kHostPlayerId, radio)) {
		if (recipient == kHostPlayerId)
			continue;
		if (Impl::Conn *dest = impl.FindById(recipient))
			if (impl.SendUdp(*dest, voicePacket)) {
				++impl.stats.voicePacketsRouted;
				any = true;
			}
	}
	return any;
}

std::vector<SessionEvent> HostSession::TakeEvents() {
	std::vector<SessionEvent> out = std::move(m_impl->events);
	m_impl->events.clear();
	return out;
}

// ═════════════════════════════════════════════════════════════════════════════
// ClientSession
// ═════════════════════════════════════════════════════════════════════════════

struct ClientSession::Impl {
	explicit Impl(ClientSession *owner) : self(owner) {}
	ClientSession *self;
	ClientConfig config;
	sdl3::TcpSocket sock;
	sdl3::UdpSocket udp;
	sdl3::IpAddress hostAddr;
	TcpDecoder decoder;
	bool tcpAlive = false;
	bool joined = false;
	bool rejected = false;
	bool disconnected = false;
	uint16_t localId = 0;
	uint32_t sessionId = 0;
	uint32_t mapSeed = 0;
	uint16_t maxPlayers = 0;
	uint32_t voiceBitrate = 0;
	uint16_t hostUdpPort = 0;
	uint8_t audioCodec = 1;
	uint64_t now = 0;
	uint32_t tcpSequence = 0;
	uint32_t inputSequence = 0;
	uint64_t lastHelloMs = 0;
	bool helloDue = false;
	SessionStats stats;
	std::vector<PeerInfo> peers;
	std::vector<SessionEvent> events;

	struct Fragment {
		std::vector<std::vector<uint8_t>> chunks;
		std::vector<bool> got;
		size_t received = 0;
		uint16_t totalLen = 0;
		uint64_t firstMs = 0;
	};
	std::map<uint32_t, Fragment> fragments;
	uint32_t lastUdpSnapshotSeq = 0;
	bool hasUdpSnapshot = false;

	void Emit(SessionEvent ev) { events.push_back(std::move(ev)); }

	bool SendTcp(uint8_t type, uint16_t playerId, std::span<const uint8_t> payload) {
		if (!tcpAlive || disconnected)
			return false;
		const auto bytes = EncodeTcpMessage(type, playerId, ++tcpSequence, now, payload);
		if (!sock.Send(std::span<const uint8_t>(bytes)))
			return false;
		++stats.tcpMessagesSent;
		stats.bytesSent += bytes.size();
		return true;
	}

	void SendHello() {
		if (!joined || !udp)
			return;
		WriteBytes w;
		w.U8(kUdpMagic0).U8(kUdpMagic1).U8(kUdpVersion).U8(UdpHello).U16(localId);
		if (udp.Send(hostAddr, hostUdpPort, w.Data().data(), int(w.Data().size()))) {
			++stats.udpDatagramsSent;
			stats.bytesSent += w.Data().size();
		}
		lastHelloMs = now;
	}

	void UpsertPeer(const PeerInfo &info, bool updatedEvent) {
		bool found = false;
		for (PeerInfo &p : peers) {
			if (p.id == info.id) {
				const uint16_t id = p.id;
				const bool host = p.host;
				const std::string address = p.address;
				p = info;
				p.host = p.host || host;
				p.address = p.address.empty() ? address : p.address;
				(void)id;
				found = true;
				break;
			}
		}
		if (!found) {
			PeerInfo copy = info;
			if (copy.id == 1 && copy.address.empty())
				copy.address = config.host;
			peers.push_back(copy);
		}
		SessionEvent ev;
		ev.type = updatedEvent && found ? EventType::PeerUpdated : EventType::PeerJoined;
		ev.playerId = info.id;
		ev.text = info.name;
		ev.flag = info.ready;
		for (const PeerInfo &p : peers)
			if (p.id == info.id) {
				ev.peers = {p};
				break;
			}
		return Emit(std::move(ev));
	}

	void RemovePeer(uint16_t id, const std::string &reason) {
		std::erase_if(peers, [id](const PeerInfo &p) { return p.id == id; });
		SessionEvent ev;
		ev.type = EventType::PeerLeft;
		ev.playerId = id;
		ev.text = reason;
		Emit(std::move(ev));
	}

	void HandleJoinAccepted(const TcpMessage &msg) {
		ReadBytes r(msg.payload);
		auto id = r.U16();
		auto sid = r.U32();
		auto udpPort = r.U16();
		auto seed = r.U32();
		auto maxP = r.U16();
		auto bitrate = r.U32();
		auto codec = r.U8();
		auto count = r.U16();
		if (!id || !sid || !udpPort || !seed || !maxP || !bitrate || !codec || !count || *count > 16)
			return;
		localId = *id;
		sessionId = *sid;
		hostUdpPort = *udpPort;
		mapSeed = *seed;
		maxPlayers = *maxP;
		voiceBitrate = *bitrate;
		audioCodec = *codec;
		peers.clear();
		for (uint16_t i = 0; i < *count; ++i) {
			PeerInfo p;
			if (!ReadPeerFields(r, p)) {
				peers.clear();
				return;
			}
			if (p.id == 1)
				p.address = config.host;
			peers.push_back(std::move(p));
		}
		joined = true;
		helloDue = true;
		SendHello();
		SessionEvent ev;
		ev.type = EventType::Connected;
		ev.playerId = localId;
		ev.sessionId = sessionId;
		ev.hostUdpPort = hostUdpPort;
		ev.mapSeed = mapSeed;
		ev.maxPlayers = maxPlayers;
		ev.voiceBitrate = voiceBitrate;
		ev.audioCodec = audioCodec;
		ev.peers = peers;
		ev.flag = true;
		Emit(std::move(ev));
	}

	void HandlePeer(const TcpMessage &msg, bool update) {
		ReadBytes r(msg.payload);
		PeerInfo p;
		if (!ReadPeerFields(r, p))
			return;
		UpsertPeer(p, update);
	}

	void HandleMessage(const TcpMessage &msg) {
		++stats.tcpMessagesReceived;
		switch (msg.type) {
		case JoinAccepted: HandleJoinAccepted(msg); break;
		case JoinRejected: {
			ReadBytes r(msg.payload);
			auto reason = r.Text();
			rejected = true;
			SessionEvent ev;
			ev.type = EventType::JoinRejected;
			ev.text = reason ? *reason : "refusé";
			Emit(std::move(ev));
			break;
		}
		case PeerJoined: HandlePeer(msg, false); break;
		case PeerUpdate: HandlePeer(msg, true); break;
		case PeerLeft: {
			ReadBytes r(msg.payload);
			auto id = r.U16();
			auto reason = r.Text();
			if (id)
				RemovePeer(*id, reason ? *reason : "parti");
			break;
		}
		case StartMission: {
			const auto mission = DecodeMissionState(msg.payload);
			if (!mission)
				break;
			SessionEvent ev;
			ev.type = EventType::MissionStarted;
			ev.mission = *mission;
			Emit(std::move(ev));
			break;
		}
		case Snapshot: {
			const auto snap = DecodeSnapshot(msg.payload);
			if (!snap) {
				++stats.snapshotsDropped;
				break;
			}
			++stats.snapshotsReceived;
			SessionEvent ev;
			ev.type = EventType::SnapshotReceived;
			ev.snapshot = *snap;
			Emit(std::move(ev));
			break;
		}
		case MissionStateUpdate: {
			const auto mission = DecodeMissionState(msg.payload);
			if (!mission)
				break;
			SessionEvent ev;
			ev.type = EventType::MissionStateChanged;
			ev.mission = *mission;
			Emit(std::move(ev));
			break;
		}
		case MissionEnd: {
			const auto result = DecodeMissionResult(msg.payload);
			if (!result)
				break;
			SessionEvent ev;
			ev.type = EventType::MissionEnded;
			ev.result = *result;
			Emit(std::move(ev));
			break;
		}
		case Chat: {
			ReadBytes r(msg.payload);
			auto text = r.Text();
			if (!text)
				break;
			SessionEvent ev;
			ev.type = EventType::ChatReceived;
			ev.playerId = msg.playerId;
			ev.text = *text;
			Emit(std::move(ev));
			break;
		}
		case MessageType::Disconnect: {
			ReadBytes r(msg.payload);
			auto reason = r.Text();
			disconnected = true;
			SessionEvent ev;
			ev.type = EventType::Disconnected;
			ev.text = reason ? *reason : "déconnexion";
			Emit(std::move(ev));
			break;
		}
		case Ping: {
			WriteBytes w;
			w.U64(now);
			(void)SendTcp(Pong, localId, w.Data());
			break;
		}
		default: break;
		}
	}

	void HandleUdp(std::span<const uint8_t> data) {
		++stats.udpDatagramsReceived;
		stats.bytesReceived += data.size();
		if (audio::IsVoicePacket(data)) {
			const auto frame = audio::DecodeVoicePacket(data);
			if (!frame || (localId != 0 && frame->senderId == localId)) {
				++stats.voicePacketsDropped;
				return;
			}
			SessionEvent ev;
			ev.type = EventType::VoiceReceived;
			ev.playerId = frame->senderId;
			ev.voicePacket.assign(data.begin(), data.end());
			Emit(std::move(ev));
			return;
		}
		if (data.size() >= 4 + 2 + 4 + 2 + 2 + 2 && data[0] == kUdpMagic0 && data[1] == kUdpMagic1 && data[2] == kUdpVersion && data[3] == UdpSnapshotChunk) {
			ReadBytes r(data.subspan(4));
			auto sender = r.U16();
			auto seq = r.U32();
			auto index = r.U16();
			auto count = r.U16();
			auto totalLen = r.U16();
			if (!sender || !seq || !index || !count || !totalLen)
				return;
			const std::span<const uint8_t> payload = data.subspan(std::min(data.size(), size_t(4 + 2 + 4 + 2 + 2 + 2)));
			if (*count == 0 || *count > 255 || *index >= *count || *totalLen == 0 || *totalLen > kUdpMaxSnapshotBytes || payload.size() > kUdpChunkBytes)
				return;
			if (hasUdpSnapshot && *seq <= lastUdpSnapshotSeq)
				return; // snapshot plus ancien : ignoré
			auto it = fragments.find(*seq);
			if (it == fragments.end()) {
				if (fragments.size() >= 8) {
					auto oldest = fragments.begin();
					for (auto jt = fragments.begin(); jt != fragments.end(); ++jt)
						if (jt->second.firstMs < oldest->second.firstMs)
							oldest = jt;
					fragments.erase(oldest);
					++stats.snapshotsDropped;
				}
				Fragment frag;
				frag.chunks.resize(*count);
				frag.got.assign(*count, false);
				frag.totalLen = *totalLen;
				frag.firstMs = now;
				it = fragments.emplace(*seq, std::move(frag)).first;
			}
			Fragment &frag = it->second;
			if (frag.chunks.size() != *count || frag.totalLen != *totalLen) {
				fragments.erase(it);
				++stats.snapshotsDropped;
				return;
			}
			if (!frag.got[*index]) {
				const size_t start = size_t(*index) * kUdpChunkBytes;
				if (start + std::min(payload.size(), size_t(*totalLen)) > *totalLen) {
					fragments.erase(it);
					++stats.snapshotsDropped;
					return;
				}
				frag.chunks[*index] = std::vector<uint8_t>(payload.begin(), payload.end());
				frag.got[*index] = true;
				++frag.received;
			}
			if (frag.received == frag.got.size()) {
				std::vector<uint8_t> full;
				full.reserve(frag.totalLen);
				for (const auto &chunk : frag.chunks)
					full.insert(full.end(), chunk.begin(), chunk.end());
				if (full.size() > frag.totalLen)
					full.resize(frag.totalLen);
				fragments.erase(it);
				lastUdpSnapshotSeq = *seq;
				hasUdpSnapshot = true;
				const auto snap = DecodeSnapshot(full);
				if (!snap) {
					++stats.snapshotsDropped;
					return;
				}
				++stats.snapshotsReceived;
				SessionEvent ev;
				ev.type = EventType::SnapshotReceived;
				ev.snapshot = *snap;
				Emit(std::move(ev));
			}
		}
	}

	void ExpireFragments() {
		for (auto it = fragments.begin(); it != fragments.end();) {
			if (now > it->second.firstMs && now - it->second.firstMs > 2000) {
				it = fragments.erase(it);
				++stats.snapshotsDropped;
			} else {
				++it;
			}
		}
	}

	void Run(uint64_t nowMs) {
		now = nowMs;
		if (joined && (helloDue || now - lastHelloMs >= 500)) {
			SendHello();
			helloDue = false;
		}
		if (tcpAlive && !disconnected) {
			uint8_t buf[4096];
			for (;;) {
				const int n = sock.Receive(buf, int(sizeof(buf)));
				if (n > 0) {
					stats.bytesReceived += size_t(n);
					decoder.Feed(std::span<const uint8_t>(buf, size_t(n)));
					continue;
				}
				if (n < 0) {
					tcpAlive = false;
					if (!disconnected) {
						disconnected = true;
						SessionEvent ev;
						ev.type = EventType::Disconnected;
						ev.text = "connexion interrompue";
						Emit(std::move(ev));
					}
				}
				break;
			}
			if (decoder.Corrupted() && !disconnected) {
				tcpAlive = false;
				disconnected = true;
				SessionEvent ev;
				ev.type = EventType::Disconnected;
				ev.text = "flux corrompu";
				Emit(std::move(ev));
			}
			while (!disconnected) {
				auto msg = decoder.Next();
				if (!msg)
					break;
				HandleMessage(*msg);
			}
		}
		if (udp) {
			while (auto dg = udp.Receive())
				HandleUdp(dg->data);
		}
		ExpireFragments();
	}
};

ClientSession::ClientSession(ClientConfig config) : m_impl(std::make_unique<Impl>(this)) { m_impl->config = std::move(config); }

ClientSession::~ClientSession() = default;

Result<std::unique_ptr<ClientSession>, std::string> ClientSession::Connect(ClientConfig config) {
	config.nickname = TruncateName(config.nickname);
	std::unique_ptr<ClientSession> session(new ClientSession(config));
	Impl &impl = *session->m_impl;
	auto addr = sdl3::IpAddress::Resolve(String(config.host));
	if (addr.IsError())
		return Err("adresse " + config.host + " introuvable");
	if (!addr.Value().Wait(2000))
		return Err("résolution de " + config.host + " impossible");
	auto sock = sdl3::TcpSocket::Connect(addr.Value(), config.tcpPort);
	if (sock.IsError())
		return Err("connexion TCP vers " + config.host + ":" + std::to_string(config.tcpPort) + " impossible");
	if (!sock.Value().WaitConnected(2000))
		return Err("connexion TCP refusée (délai dépassé)");
	impl.sock = std::move(sock.Value());
	impl.tcpAlive = true;
	auto udp = sdl3::UdpSocket::Open(0);
	if (udp.IsError())
		return Err("socket UDP indisponible");
	impl.udp = std::move(udp.Value());
	impl.hostAddr = std::move(addr.Value());
	// Demande de connexion.
	WriteBytes w;
	w.U16(kProtocolVersion).Text(config.nickname).U8(config.audioCodec);
	(void)impl.SendTcp(JoinRequest, 0, w.Data());
	return Ok(std::move(session));
}

void ClientSession::Poll(uint64_t nowMs) { m_impl->Run(nowMs); }
bool ClientSession::IsConnected() const noexcept { return m_impl->tcpAlive && !m_impl->disconnected; }
bool ClientSession::IsJoined() const noexcept { return m_impl->joined; }
bool ClientSession::IsRejected() const noexcept { return m_impl->rejected; }
uint16_t ClientSession::LocalPlayerId() const noexcept { return m_impl->localId; }
uint32_t ClientSession::SessionId() const noexcept { return m_impl->sessionId; }
uint32_t ClientSession::MapSeed() const noexcept { return m_impl->mapSeed; }
uint16_t ClientSession::MaxPlayers() const noexcept { return m_impl->maxPlayers; }
uint32_t ClientSession::VoiceBitrate() const noexcept { return m_impl->voiceBitrate; }
uint16_t ClientSession::HostUdpPort() const noexcept { return m_impl->hostUdpPort; }
const ClientConfig &ClientSession::Config() const noexcept { return m_impl->config; }
const std::vector<PeerInfo> &ClientSession::Peers() const noexcept { return m_impl->peers; }
const SessionStats &ClientSession::Stats() const noexcept { return m_impl->stats; }

bool ClientSession::SendReady(bool ready) {
	WriteBytes w;
	w.U8(ready ? 1 : 0);
	return m_impl->SendTcp(Ready, m_impl->localId, w.Data());
}

bool ClientSession::SendInput(net::PlayerInput state, uint64_t nowMs) {
	Impl &impl = *m_impl;
	if (!impl.joined)
		return false;
	impl.now = nowMs;
	state.playerId = impl.localId;
	state.sequence = ++impl.inputSequence;
	const auto bytes = EncodePlayerInput(state);
	return impl.SendTcp(PlayerInput, impl.localId, bytes);
}

bool ClientSession::SendGrabRequest(uint16_t itemId) {
	WriteBytes w;
	w.U16(itemId);
	return m_impl->SendTcp(GrabRequest, m_impl->localId, w.Data());
}

bool ClientSession::SendDropRequest(uint16_t itemId) {
	WriteBytes w;
	w.U16(itemId);
	return m_impl->SendTcp(DropRequest, m_impl->localId, w.Data());
}

bool ClientSession::SendUseRequest(uint16_t itemId) {
	WriteBytes w;
	w.U16(itemId);
	return m_impl->SendTcp(UseRequest, m_impl->localId, w.Data());
}

bool ClientSession::SendChat(const std::string &text) {
	WriteBytes w;
	w.Text(text);
	return m_impl->SendTcp(Chat, m_impl->localId, w.Data());
}

bool ClientSession::SendVoice(std::span<const uint8_t> voicePacket) {
	Impl &impl = *m_impl;
	if (!impl.joined || impl.hostUdpPort == 0 || !impl.udp)
		return false;
	if (!impl.udp.Send(impl.hostAddr, impl.hostUdpPort, voicePacket.data(), int(voicePacket.size()))) {
		++impl.stats.voicePacketsDropped;
		return false;
	}
	++impl.stats.udpDatagramsSent;
	impl.stats.bytesSent += voicePacket.size();
	return true;
}

void ClientSession::Disconnect(const std::string &reason) {
	Impl &impl = *m_impl;
	if (!impl.disconnected && impl.tcpAlive) {
		WriteBytes w;
		w.Text(reason);
		(void)impl.SendTcp(MessageType::Disconnect, impl.localId, w.Data());
		impl.tcpAlive = false;
	}
	impl.disconnected = true;
}

std::vector<SessionEvent> ClientSession::TakeEvents() {
	std::vector<SessionEvent> out = std::move(m_impl->events);
	m_impl->events.clear();
	return out;
}

} // namespace net::session
