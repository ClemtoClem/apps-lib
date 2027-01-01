// Définitions de mute/app/match.hpp
#include "mute/app/match.hpp"

#include "mute/core/save.hpp"

namespace mute {

Match::Match(GameMode mode, MatchOptions options) : m_mode(mode), m_options(std::move(options)) {}

Match::~Match() {
	// Les invités apprennent tout de suite que la partie s'arrête.
	if (m_host) {
		m_host->DisconnectAll();
		m_host->Update(m_now, 0.f); // l'adieu part avant la fermeture
	}
	if (m_client)
		m_client->Disconnect();
}

std::unique_ptr<Match> Match::Solo(const MatchOptions &options) {
	std::unique_ptr<Match> match(new Match(GameMode::Solo, options));
	match->m_solo = std::make_unique<MissionSimulation>();
	match->m_solo->Reset(options.mission, GameMode::Solo);
	(void)match->m_solo->AddPlayer(net::session::kHostPlayerId, options.nickname);
	return match;
}

Result<std::unique_ptr<Match>, std::string> Match::ResumeSolo(const MatchOptions &options, const std::string &path) {
	if (!SaveExists(path))
		return Err(std::string("aucune sauvegarde"));
	std::unique_ptr<Match> match(new Match(GameMode::Solo, options));
	match->m_solo = std::make_unique<MissionSimulation>();
	if (!LoadMission(*match->m_solo, path, GameMode::Solo, net::session::kHostPlayerId))
		return Err(std::string("sauvegarde illisible"));
	return Ok(std::move(match));
}

namespace {

HostRuntimeConfig HostConfigOf(const MatchOptions &options) {
	HostRuntimeConfig config;
	config.mission = options.mission;
	config.travel = true;
	config.announce = options.announce;
	config.jitterPackets = size_t(options.jitterPackets);
	config.session.nickname = options.nickname;
	config.session.tcpPort = options.tcpPort;
	config.session.udpPort = options.udpPort;
	config.session.maxPlayers = uint16_t(options.maxPlayers);
	config.session.voiceBitrate = uint32_t(options.voiceBitrateKbps) * 1000u;
	return config;
}

} // namespace

Result<std::unique_ptr<Match>, std::string> Match::Host(const MatchOptions &options) {
	auto started = HostRuntime::Start(HostConfigOf(options));
	if (started.IsError())
		return Err(started.Error());
	std::unique_ptr<Match> match(new Match(GameMode::Host, options));
	match->m_host = std::move(started.Value());
	return Ok(std::move(match));
}

Result<std::unique_ptr<Match>, std::string> Match::ResumeHost(const MatchOptions &options, const std::string &path) {
	if (!SaveExists(path))
		return Err(std::string("aucune sauvegarde"));
	auto started = HostRuntime::Start(HostConfigOf(options));
	if (started.IsError())
		return Err(started.Error());
	if (!started.Value()->LoadSession(path))
		return Err(std::string("sauvegarde illisible"));
	std::unique_ptr<Match> match(new Match(GameMode::Host, options));
	match->m_host = std::move(started.Value());
	return Ok(std::move(match));
}

Result<std::unique_ptr<Match>, std::string> Match::Connect(const MatchOptions &options) {
	ClientRuntimeConfig config;
	config.client.host = options.address;
	config.client.tcpPort = options.tcpPort;
	config.client.nickname = options.nickname;
	config.jitterPackets = size_t(options.jitterPackets);
	auto started = ClientRuntime::Start(config);
	if (started.IsError())
		return Err(started.Error());
	std::unique_ptr<Match> match(new Match(GameMode::Client, options));
	match->m_client = std::move(started.Value());
	return Ok(std::move(match));
}

Match::Link Match::State() const {
	if (!m_client)
		return Link::Joined;
	if (m_client->Rejected())
		return Link::Rejected;
	if (m_client->Disconnected())
		return Link::Lost;
	return m_client->Joined() ? Link::Joined : Link::Joining;
}

std::string Match::Error() const { return m_client ? m_client->Error() : std::string{}; }
uint16_t Match::Self() const { return m_client ? m_client->LocalId() : net::session::kHostPlayerId; }
int Match::MaxPlayers() const { return m_client ? int(m_client->Session().MaxPlayers()) : m_solo ? 1 : m_options.maxPlayers; }
uint16_t Match::Port() const { return m_host ? m_host->TcpPort() : m_options.tcpPort; }

void Match::Update(uint64_t nowMs, float dt) {
	m_now = nowMs;
	if (m_host)
		m_host->Update(nowMs, dt);
	else if (m_client)
		m_client->Update(nowMs, dt);
	else if (!m_paused)
		m_solo->Step(dt);
}

void Match::SetInput(const PlayerSimInput &input) {
	if (m_host)
		m_host->SetLocalInput(input);
	else if (m_client)
		m_client->PushLocalInput(input);
	else
		m_solo->SetPlayerInput(Self(), input);
}

void Match::SetVoice(float db, bool active) {
	if (m_host)
		m_host->SetLocalVoice(db, active);
	else if (m_client)
		m_client->Sim().SetPlayerVoice(Self(), db, active); // jauge seulement : l'hôte mesure les paquets reçus
	else
		m_solo->SetPlayerVoice(Self(), db, active);
}

void Match::SendVoice(std::span<const uint8_t> packet) {
	if (m_host)
		(void)m_host->SendLocalVoice(packet);
	else if (m_client)
		(void)m_client->SendVoice(packet);
}

void Match::SendChat(const std::string &text) {
	if (m_host)
		(void)m_host->SendChat(text);
	else if (m_client)
		(void)m_client->SendChat(text);
}

std::vector<Member> Match::Roster() const {
	if (m_solo)
		return {{Self(), m_options.nickname, true, true, true}};
	std::vector<Member> out;
	for (const net::session::PeerInfo &p : m_host ? m_host->Session().Peers() : m_client->Roster())
		if (p.playing) // un serveur dédié ne fait pas partie de l'escouade
			out.push_back({p.id, p.name, p.host, p.host || p.ready, p.id == Self()});
	return out;
}

void Match::SetReady(bool ready) {
	if (m_client)
		(void)m_client->SendReady(ready);
}

bool Match::AllReady() const {
	for (const Member &m : Roster())
		if (!m.ready)
			return false;
	return true;
}

bool Match::SetMission(const MissionSetup &mission) {
	if (m_host)
		return m_host->SetMission(mission);
	if (m_client || Started())
		return false;
	return ToLobby(mission);
}

bool Match::Start() {
	if (m_host)
		return m_host->StartMission();
	if (m_client || Started())
		return false;
	m_solo->BeginTransit();
	return true;
}

bool Match::Arrive() {
	if (m_host)
		return m_host->Arrive();
	if (m_client || !Travelling())
		return false;
	m_solo->BeginMission();
	return true;
}

bool Match::ToLobby(const MissionSetup &mission) {
	if (m_host)
		return m_host->AbortMission(mission);
	if (m_client)
		return false;
	m_solo->Reset(mission, GameMode::Solo);
	return m_solo->AddPlayer(Self(), m_options.nickname);
}

void Match::Kick(uint16_t player) {
	if (m_host && player != Self())
		m_host->Kick(player);
}

bool Match::Started() const { return Sim().Mission().phase != net::kPhaseLobby; }
bool Match::Ended() const { return m_client ? m_client->MissionEnded() : Sim().MissionEnded(); }
net::MissionResult Match::Outcome() const { return m_client ? m_client->Outcome() : Sim().Result(); }

const MissionSimulation &Match::Sim() const {
	if (m_host)
		return m_host->Sim();
	return m_client ? m_client->Sim() : *m_solo;
}

std::vector<SimEvent> Match::TakeEvents() {
	if (m_host)
		return m_host->TakeEvents();
	return m_client ? m_client->TakeEvents() : m_solo->TakeEvents();
}
std::vector<VoicePlayback> Match::TakeVoices() {
	if (m_host)
		return m_host->TakeVoicePlayback();
	return m_client ? m_client->TakeVoicePlayback() : std::vector<VoicePlayback>{};
}
std::vector<ChatLine> Match::TakeChat() {
	if (m_host)
		return m_host->TakeChat();
	return m_client ? m_client->TakeChat() : std::vector<ChatLine>{};
}

MissionSetup NextMission(const MissionSetup &current, bool rotate, bool succeeded) {
	MissionSetup next = current;
	next.seed = uint32_t(Dice(current.seed).Next());
	if (rotate)
		next.map = MapId(1 + int(current.map) % (int(MapId::Count) - 1)); // sans le petit dépôt d'entraînement
	if (succeeded)
		next.campaignLevel = uint8_t(std::min(255, int(current.campaignLevel) + 1));
	return next;
}


bool Match::ChestTake(uint16_t box, uint16_t tool) {
	if (m_mode == GameMode::Solo && m_solo)
		return m_solo->ChestTake(Self(), box, tool);
	if (m_mode == GameMode::Host && m_host)
		return m_host->Sim().ChestTake(Self(), box, tool);
	return false;
}

bool Match::Save(const std::string &path) const {
	if (m_mode == GameMode::Solo && m_solo)
		return SaveMission(*m_solo, path, false);
	if (m_mode == GameMode::Host && m_host)
		return m_host->SaveSession(path);
	return false;
}

bool Match::ChestDeposit(uint16_t box) {
	if (m_mode == GameMode::Solo && m_solo)
		return m_solo->ChestDeposit(Self(), box);
	if (m_mode == GameMode::Host && m_host)
		return m_host->Sim().ChestDeposit(Self(), box);
	return false;
}

} // namespace mute
