// Définitions de mute/net/game_runtime.cpp
#include "mute/net/game_runtime.hpp"

#include <algorithm>
#include <array>

#include <net/lan.hpp>

#include "mute/core/save.hpp"

namespace mute {

namespace {

constexpr float kSnapshotEvery = 0.05f, kReliableEvery = 2.f, kLobbyEvery = 1.f;
constexpr uint64_t kInputEveryMs = 33;
/// Appuis brefs : répétés dans deux envois, une perte UDP ne les efface pas.
constexpr uint16_t kPressFlags = net::kInputInteract | net::kInputDrop | net::kInputJump | net::kInputGrab | net::kInputLetGo | net::kInputSlotSelect;

ChatLine LineOf(const net::session::SessionEvent &ev, uint64_t nowMs) { return {ev.playerId, ev.text, nowMs}; }

} // namespace

struct HostRuntime::Impl {
	HostRuntimeConfig config;
	std::unique_ptr<net::session::HostSession> session;
	std::unique_ptr<net::lan::Announcer> announcer; ///< absent si le port est refusé : la partie reste joignable par adresse
	MissionSimulation sim;
	VoiceReceiver voice;
	std::vector<VoicePlayback> playback;
	std::vector<ChatLine> chat;
	std::vector<SimEvent> events;
	uint32_t sequence = 0;
	float snapshotIn = 0.f, reliableIn = 0.f, lobbyIn = 0.f;
	bool resultSent = false;
	bool travelling = false;

	void Load(const MissionSetup &mission);
	void Handle(net::session::SessionEvent &ev, uint64_t nowMs);
	void Broadcast(uint64_t nowMs, float dt);
	void Announce();
};

HostRuntime::HostRuntime(const HostRuntimeConfig &config) : m_impl(std::make_unique<Impl>()) { m_impl->config = config; }
HostRuntime::~HostRuntime() = default;

Result<std::unique_ptr<HostRuntime>, std::string> HostRuntime::Start(const HostRuntimeConfig &config) {
	net::session::SessionConfig sc = config.session;
	sc.voiceRange = config.voiceRange;
	sc.hostPlays = !config.dedicated;
	sc.mapSeed = config.mission.seed;
	auto session = net::session::HostSession::Start(sc);
	if (session.IsError())
		return Err(session.Error());
	std::unique_ptr<HostRuntime> rt(new HostRuntime(config));
	Impl &im = *rt->m_impl;
	im.session = std::move(session.Value());
	im.voice.Configure(im.config.jitterPackets);
	if (config.announce)
		if (auto announcer = net::lan::Announcer::Open(); announcer.IsOk())
			im.announcer = std::move(announcer.Value());
	im.Load(config.mission);
	return Ok(std::move(rt));
}

void HostRuntime::Impl::Load(const MissionSetup &mission) {
	config.mission = mission;
	sim.Reset(mission, config.dedicated ? GameMode::Dedicated : GameMode::Host);
	for (const net::session::PeerInfo &peer : session->Peers())
		if (peer.id != net::session::kHostPlayerId || !config.dedicated)
			(void)sim.AddPlayer(peer.id, peer.name);
	resultSent = travelling = false;
	lobbyIn = 0.f;
}

void HostRuntime::Impl::Handle(net::session::SessionEvent &ev, uint64_t nowMs) {
	using net::session::EventType;
	switch (ev.type) {
	case EventType::PeerJoined:
		(void)sim.AddPlayer(ev.playerId, ev.text.empty() ? "Unite-" + std::to_string(ev.playerId) : ev.text);
		voice.RemoveSender(ev.playerId);
		if (sim.MissionActive()) { // arrivé en cours de mission
			(void)session->SendStartMission(sim.Mission());
			(void)session->BroadcastSnapshot(sim.MakeSnapshot(++sequence, nowMs), true);
		} else {
			(void)session->BroadcastMissionState(sim.Mission());
		}
		break;
	case EventType::PeerLeft:
		sim.RemovePlayer(ev.playerId);
		voice.RemoveSender(ev.playerId);
		break;
	case EventType::InputReceived: sim.ApplyNetInput(ev.playerId, ev.input); break;
	case EventType::VoiceReceived: voice.Push(ev.playerId, ev.voicePacket, nowMs); break;
	case EventType::ChatReceived: chat.push_back(LineOf(ev, nowMs)); break;
	default: break;
	}
}

void HostRuntime::Impl::Broadcast(uint64_t nowMs, float dt) {
	if (announcer) {
		net::lan::Advert advert;
		advert.app = kLanApp;
		advert.name = config.session.nickname;
		advert.info = std::string(MapName(config.mission.map)) + "/" + DifficultyName(config.mission.difficulty);
		advert.sessionId = session->SessionId();
		advert.tcpPort = session->TcpPort();
		advert.players = uint8_t(std::min<size_t>(sim.Players().size(), 255));
		advert.maxPlayers = uint8_t(std::min<uint16_t>(config.session.maxPlayers, 255));
		advert.started = sim.Mission().phase != net::kPhaseLobby;
		announcer->Update(advert, nowMs);
	}
	if (!sim.MissionActive()) {
		// Au salon et en route, l'état est rappelé chaque seconde : un instantané UDP en retard ne trompe personne longtemps.
		if (!sim.MissionEnded() && (lobbyIn -= dt) <= 0.f) {
			lobbyIn = kLobbyEvery;
			(void)session->BroadcastMissionState(sim.Mission());
		}
		return;
	}
	reliableIn -= dt;
	if ((snapshotIn -= dt) > 0.f)
		return;
	snapshotIn = std::max(0.f, snapshotIn + kSnapshotEvery);
	const bool reliable = reliableIn <= 0.f;
	if (reliable)
		reliableIn = kReliableEvery;
	(void)session->BroadcastSnapshot(sim.MakeSnapshot(++sequence, nowMs), reliable);
}

void HostRuntime::Update(uint64_t nowMs, float dt) {
	Impl &im = *m_impl;
	im.session->Poll(nowMs);
	for (net::session::SessionEvent &ev : im.session->TakeEvents())
		im.Handle(ev, nowMs);
	// La voix des clients compte comme du bruit dans le bâtiment.
	for (const net::session::PeerInfo &peer : im.session->Peers()) {
		if (peer.id == net::session::kHostPlayerId)
			continue;
		float rms = -120.f;
		const bool active = im.voice.IsActive(peer.id, nowMs, &rms);
		im.sim.SetPlayerVoice(peer.id, active ? rms : -120.f, active);
	}
	im.voice.Poll(nowMs, im.playback);

	im.sim.Step(dt);
	if (im.travelling && !im.sim.Travelling())
		im.Announce();
	for (SimEvent &ev : im.sim.TakeEvents())
		im.events.push_back(std::move(ev));
	if (im.sim.MissionEnded() && !im.resultSent) {
		im.resultSent = true;
		(void)im.session->BroadcastSnapshot(im.sim.MakeSnapshot(++im.sequence, nowMs), true);
		(void)im.session->BroadcastMissionEnd(im.sim.Result());
	}
	if (!im.config.dedicated)
		if (const auto me = im.sim.Player(net::session::kHostPlayerId))
			im.session->SetLocalPlayer(me->feet, im.config.voiceRange);
	im.Broadcast(nowMs, dt);
}

void HostRuntime::SetLocalInput(const PlayerSimInput &input) {
	if (m_impl->config.dedicated)
		return;
	m_impl->sim.SetPlayerInput(net::session::kHostPlayerId, input);
}

void HostRuntime::SetLocalVoice(float voiceDb, bool active) {
	if (m_impl->config.dedicated)
		return;
	m_impl->sim.SetPlayerVoice(net::session::kHostPlayerId, voiceDb, active);
}

bool HostRuntime::SendLocalVoice(std::span<const uint8_t> voicePacket) {
	if (m_impl->config.dedicated)
		return false;
	return m_impl->session->SendVoice(voicePacket);
}

bool HostRuntime::StartMission() {
	Impl &im = *m_impl;
	if (im.sim.Mission().phase != net::kPhaseLobby)
		return false;
	if (im.config.travel) {
		im.sim.BeginTransit();
		im.travelling = true;
		im.lobbyIn = kLobbyEvery;
		return im.session->SendStartMission(im.sim.Mission());
	}
	im.sim.BeginMission();
	im.Announce();
	return true;
}

bool HostRuntime::Arrive() {
	if (!m_impl->sim.Travelling())
		return false;
	m_impl->sim.BeginMission();
	m_impl->Announce();
	return true;
}

/// La mission commence : tout le monde reçoit l'état complet, sans attendre l'UDP.
void HostRuntime::Impl::Announce() {
	travelling = false;
	snapshotIn = 0.f;
	reliableIn = kReliableEvery;
	(void)session->SendStartMission(sim.Mission());
	(void)session->BroadcastSnapshot(sim.MakeSnapshot(++sequence, 0), true);
}

bool HostRuntime::SetMission(const MissionSetup &mission) {
	Impl &im = *m_impl;
	if (im.sim.Mission().phase != net::kPhaseLobby)
		return false;
	im.Load(mission);
	(void)im.session->BroadcastMissionState(im.sim.Mission());
	return true;
}

bool HostRuntime::ReturnToLobby(const MissionSetup &mission) {
	return MissionEnded() && AbortMission(mission);
}

bool HostRuntime::AbortMission(const MissionSetup &mission) {
	Impl &im = *m_impl;
	if (im.sim.Mission().phase == net::kPhaseLobby)
		return false;
	im.Load(mission);
	im.events.clear();
	(void)im.session->BroadcastMissionState(im.sim.Mission());
	return true;
}

bool HostRuntime::SendChat(const std::string &text) {
	Impl &im = *m_impl;
	ChatLine line;
	line.playerId = net::session::kHostPlayerId;
	line.text = text;
	im.chat.push_back(line);
	return im.session->SendChat(0, text);
}

bool HostRuntime::SaveSession(const std::string &path) const { return SaveMission(m_impl->sim, path, true); }

bool HostRuntime::LoadSession(const std::string &path) {
	Impl &im = *m_impl;
	SavedGameData data;
	if (!ReadSave(path, data))
		return false;
	im.config.mission = data.info.setup;
	const uint16_t local = im.config.dedicated ? 0 : net::session::kHostPlayerId;
	if (!LoadMission(im.sim, path, im.config.dedicated ? GameMode::Dedicated : GameMode::Host, local))
		return false;
	if (!im.config.dedicated && !im.sim.HasPlayer(net::session::kHostPlayerId)) // sauvegarde de serveur reprise en hôte joueur
		(void)im.sim.AddPlayer(net::session::kHostPlayerId, im.config.session.nickname.empty() ? "Hote" : im.config.session.nickname);
	im.events.clear();
	im.voice = VoiceReceiver{};
	im.voice.Configure(im.config.jitterPackets);
	im.resultSent = false;
	im.snapshotIn = 0.f;
	im.reliableIn = kReliableEvery;
	(void)im.session->BroadcastMissionState(im.sim.Mission());
	if (im.sim.MissionActive() || im.sim.MissionEnded())
		(void)im.session->BroadcastSnapshot(im.sim.MakeSnapshot(++im.sequence, 0), true);
	return true;
}

void HostRuntime::Kick(uint16_t playerId, const std::string &reason) { m_impl->session->Kick(playerId, reason); }
void HostRuntime::DisconnectAll(const std::string &reason) {
	for (const net::session::PeerInfo &p : m_impl->session->Peers())
		if (!p.host)
			m_impl->session->Kick(p.id, reason);
}

HostRuntimeConfig HostRuntime::Config() const { return m_impl->config; }
bool HostRuntime::Dedicated() const noexcept { return m_impl->config.dedicated; }
MissionSimulation &HostRuntime::Sim() noexcept { return m_impl->sim; }
const MissionSimulation &HostRuntime::Sim() const noexcept { return m_impl->sim; }
net::session::HostSession &HostRuntime::Session() noexcept { return *m_impl->session; }
const net::session::HostSession &HostRuntime::Session() const noexcept { return *m_impl->session; }
uint16_t HostRuntime::TcpPort() const noexcept { return m_impl->session->TcpPort(); }
uint16_t HostRuntime::UdpPort() const noexcept { return m_impl->session->UdpPort(); }
uint32_t HostRuntime::SessionId() const noexcept { return m_impl->session->SessionId(); }
bool HostRuntime::MissionStarted() const noexcept { return m_impl->sim.Mission().phase != net::kPhaseLobby; }
bool HostRuntime::MissionEnded() const noexcept { return m_impl->sim.MissionEnded(); }
net::MissionResult HostRuntime::Outcome() const noexcept { return m_impl->sim.Result(); }

std::vector<SimEvent> HostRuntime::TakeEvents() {
	std::vector<SimEvent> out = std::move(m_impl->events);
	m_impl->events.clear();
	return out;
}

std::vector<VoicePlayback> HostRuntime::TakeVoicePlayback() {
	std::vector<VoicePlayback> out = std::move(m_impl->playback);
	m_impl->playback.clear();
	return out;
}

std::vector<ChatLine> HostRuntime::TakeChat() {
	std::vector<ChatLine> out = std::move(m_impl->chat);
	m_impl->chat.clear();
	return out;
}

// ── Client ───────────────────────────────────────────────────────────────────

struct ClientRuntime::Impl {
	ClientRuntimeConfig config;
	std::unique_ptr<net::session::ClientSession> session;
	MissionSimulation sim;
	VoiceReceiver voice;
	std::vector<VoicePlayback> playback;
	std::vector<ChatLine> chat;
	net::MissionResult result;
	std::string error;
	bool joined = false, rejected = false, disconnected = false, ended = false, hasSnapshot = false;
	uint16_t localId = 0;
	uint32_t sessionId = 0, sequence = 0, lastSnapshot = 0;
	uint16_t hostUdpPort = 0;
	uint64_t lastSnapshotMs = 0, nextInputMs = 0;
	std::optional<PlayerSimInput> input;
	std::array<uint8_t, 16> repeat{}; ///< envois restants pour chaque appui bref

	void Handle(net::session::SessionEvent &ev, uint64_t nowMs);
	void Mission(const net::MissionState &mission);
	void SendInput(uint64_t nowMs);
};

ClientRuntime::ClientRuntime(const ClientRuntimeConfig &config) : m_impl(std::make_unique<Impl>()) { m_impl->config = config; }
ClientRuntime::~ClientRuntime() = default;

Result<std::unique_ptr<ClientRuntime>, std::string> ClientRuntime::Start(const ClientRuntimeConfig &config) {
	auto session = net::session::ClientSession::Connect(config.client);
	if (session.IsError())
		return Err(session.Error());
	std::unique_ptr<ClientRuntime> rt(new ClientRuntime(config));
	Impl &im = *rt->m_impl;
	im.session = std::move(session.Value());
	im.voice.Configure(config.jitterPackets);
	im.sim.Reset(MissionSetup{}, GameMode::Client);
	return Ok(std::move(rt));
}

void ClientRuntime::Impl::Mission(const net::MissionState &mission) {
	sim.ApplyMission(mission);
	if (mission.phase == net::kPhaseLobby)
		ended = hasSnapshot = false;
}

void ClientRuntime::Impl::Handle(net::session::SessionEvent &ev, uint64_t nowMs) {
	using net::session::EventType;
	switch (ev.type) {
	case EventType::Connected:
		localId = ev.playerId;
		sessionId = ev.sessionId;
		hostUdpPort = ev.hostUdpPort;
		joined = true;
		break;
	case EventType::JoinRejected:
		rejected = true;
		error = ev.text;
		break;
	case EventType::PeerLeft: voice.RemoveSender(ev.playerId); break;
	case EventType::MissionStarted:
	case EventType::MissionStateChanged: Mission(ev.mission); break;
	case EventType::SnapshotReceived:
		// UDP peut livrer en désordre, et un instantané fiable (TCP) arriver après un plus récent.
		if (ev.snapshot.sequence <= lastSnapshot)
			break;
		lastSnapshot = ev.snapshot.sequence;
		lastSnapshotMs = nowMs;
		hasSnapshot = true;
		sim.ApplySnapshot(ev.snapshot, localId);
		break;
	case EventType::MissionEnded:
		result = ev.result;
		ended = true;
		break;
	case EventType::VoiceReceived: voice.Push(ev.playerId, ev.voicePacket, nowMs); break;
	case EventType::ChatReceived: chat.push_back(LineOf(ev, nowMs)); break;
	case EventType::Disconnected:
		if (!disconnected)
			error = ev.text;
		disconnected = true;
		break;
	default: break;
	}
}

void ClientRuntime::Impl::SendInput(uint64_t nowMs) {
	if (!input || !joined || disconnected || !sim.MissionActive() || nowMs < nextInputMs)
		return;
	nextInputMs = nowMs + kInputEveryMs;
	net::PlayerInput out;
	out.playerId = localId;
	out.sequence = ++sequence;
	out.moveRight = input->moveRight;
	out.moveForward = input->moveForward;
	out.yaw = input->yaw;
	out.pitch = input->pitch;
	out.flags = input->flags;
	out.slot = input->slot;
	for (size_t bit = 0; bit < repeat.size(); ++bit)
		if (repeat[bit] > 0) {
			--repeat[bit];
			out.flags = uint16_t(out.flags | (1u << bit));
		}
	(void)session->SendInput(out, nowMs);
	sim.RememberInput(localId, out.sequence);
}

void ClientRuntime::Update(uint64_t nowMs, float dt) {
	Impl &im = *m_impl;
	im.session->Poll(nowMs);
	for (net::session::SessionEvent &ev : im.session->TakeEvents())
		im.Handle(ev, nowMs);
	im.voice.Poll(nowMs, im.playback);
	im.sim.Step(dt);
	im.SendInput(nowMs);
}

void ClientRuntime::PushLocalInput(const PlayerSimInput &input) {
	Impl &im = *m_impl;
	const uint16_t before = im.input ? im.input->flags : uint16_t(0);
	const uint16_t pressed = uint16_t(input.flags & ~before & kPressFlags);
	for (size_t bit = 0; bit < im.repeat.size(); ++bit)
		if ((pressed >> bit) & 1u)
			im.repeat[bit] = 2;
	im.input = input;
	im.input->sequence = 0;
	if (im.localId != 0)
		im.sim.SetPlayerInput(im.localId, *im.input);
}

bool ClientRuntime::SendReady(bool ready) { return m_impl->session->SendReady(ready); }
bool ClientRuntime::SendVoice(std::span<const uint8_t> voicePacket) { return m_impl->session->SendVoice(voicePacket); }
bool ClientRuntime::SendChat(const std::string &text) { return m_impl->session->SendChat(text); }
void ClientRuntime::Disconnect(const std::string &reason) { m_impl->session->Disconnect(reason); }

bool ClientRuntime::Joined() const noexcept { return m_impl->joined; }
bool ClientRuntime::Rejected() const noexcept { return m_impl->rejected; }
bool ClientRuntime::Disconnected() const noexcept { return m_impl->disconnected; }
bool ClientRuntime::MissionStarted() const noexcept { return m_impl->sim.Mission().phase != net::kPhaseLobby; }
bool ClientRuntime::MissionEnded() const noexcept { return m_impl->ended; }
const std::string &ClientRuntime::Error() const noexcept { return m_impl->error; }
uint16_t ClientRuntime::LocalId() const noexcept { return m_impl->localId; }
uint32_t ClientRuntime::SessionId() const noexcept { return m_impl->sessionId; }
uint16_t ClientRuntime::HostUdpPort() const noexcept { return m_impl->hostUdpPort; }
uint64_t ClientRuntime::LastSnapshotMs() const noexcept { return m_impl->lastSnapshotMs; }
bool ClientRuntime::HasSnapshot() const noexcept { return m_impl->hasSnapshot; }
const std::vector<net::session::PeerInfo> &ClientRuntime::Roster() const noexcept { return m_impl->session->Peers(); }
net::MissionResult ClientRuntime::Outcome() const noexcept { return m_impl->result; }
MissionSimulation &ClientRuntime::Sim() noexcept { return m_impl->sim; }
const MissionSimulation &ClientRuntime::Sim() const noexcept { return m_impl->sim; }
net::session::ClientSession &ClientRuntime::Session() noexcept { return *m_impl->session; }
const net::session::ClientSession &ClientRuntime::Session() const noexcept { return *m_impl->session; }

std::vector<SimEvent> ClientRuntime::TakeEvents() { return m_impl->sim.TakeEvents(); }

std::vector<VoicePlayback> ClientRuntime::TakeVoicePlayback() {
	std::vector<VoicePlayback> out = std::move(m_impl->playback);
	m_impl->playback.clear();
	return out;
}

std::vector<ChatLine> ClientRuntime::TakeChat() {
	std::vector<ChatLine> out = std::move(m_impl->chat);
	m_impl->chat.clear();
	return out;
}

} // namespace mute
