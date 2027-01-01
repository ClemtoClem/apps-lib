// Définitions de mute/app/dedicated.hpp
#include "mute/app/dedicated.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <thread>
#include <utility>
#include <vector>

#include <sdl3/io/net.hpp>

#include "mute/app/match.hpp"
#include "mute/core/bot.hpp"

namespace mute {

namespace {

constexpr uint64_t kDebriefMs = 20000; ///< temps laissé à l'escouade pour lire le bilan
constexpr uint64_t kStatusMs = 10000;

std::atomic<bool> g_stop{false};
void OnSignal(int) { g_stop.store(true); }

uint64_t NowMs() { return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); }

void Print(const ServerNote &n) {
	using Kind = ServerNote::Kind;
	switch (n.kind) {
	case Kind::Proposed: std::printf("[mute-server] mission proposée : %s, difficulté %s, graine %u\n", MapName(n.mission.map), DifficultyName(n.mission.difficulty), unsigned(n.mission.seed)); break;
	case Kind::Departure: std::printf("[mute-server] départ : %u joueurs, quota %u\n", unsigned(n.players), unsigned(n.quota)); break;
	case Kind::Success:
	case Kind::Failure:
		std::printf("[mute-server] mission %s : %u / %u en %.0f s\n", n.kind == Kind::Success ? "réussie" : "échouée", unsigned(n.collected), unsigned(n.quota), double(n.seconds));
		break;
	case Kind::Abandoned: std::printf("[mute-server] mission abandonnée\n"); break;
	case Kind::Chat: std::printf("[mute-server] %s\n", n.text.c_str()); break;
	}
}

} // namespace

// ── DedicatedServer ──────────────────────────────────────────────────────────

Result<std::unique_ptr<DedicatedServer>, std::string> DedicatedServer::Start(const DedicatedOptions &options) {
	HostRuntimeConfig cfg;
	cfg.dedicated = true;
	cfg.travel = true;
	cfg.mission = options.mission;
	cfg.voiceRange = options.voiceRange;
	cfg.session.nickname = options.name;
	cfg.session.tcpPort = options.tcpPort;
	cfg.session.udpPort = options.udpPort;
	cfg.session.maxPlayers = options.maxPlayers;
	auto runtime = HostRuntime::Start(cfg);
	if (runtime.IsError())
		return Err(runtime.Error());
	if (!options.loadPath.empty() && !runtime.Value()->LoadSession(options.loadPath))
		return Err(std::string("sauvegarde de session illisible"));
	std::unique_ptr<DedicatedServer> server(new DedicatedServer(options));
	server->m_host = std::move(runtime.Value());

	server->Note(ServerNote::Kind::Proposed);
	return Ok(std::move(server));
}

DedicatedServer::~DedicatedServer() {
	if (!m_host)
		return;
	(void)SaveSession();
	m_host->DisconnectAll("arrêt du serveur");
	m_host->Update(m_last, 0.f);
}

bool DedicatedServer::SaveSession() const {
	if (!m_host || m_options.savePath.empty())
		return false;
	return m_host->SaveSession(m_options.savePath);
}

void DedicatedServer::Note(ServerNote::Kind kind, std::string text) {
	const net::MissionState &m = m_host->Sim().Mission();
	m_notes.push_back({kind, m_host->Config().mission, uint32_t(m_host->Sim().Players().size()), m.collected, m.quota, m.elapsedSeconds, std::move(text)});
}

void DedicatedServer::Propose(const MissionSetup &mission) {
	if (m_host->AbortMission(mission)) {

		Note(ServerNote::Kind::Proposed);
	}
	m_endedAt = 0;
	m_savedAt = 0;
}

std::vector<ServerNote> DedicatedServer::TakeNotes() { return std::exchange(m_notes, {}); }

void DedicatedServer::Update(uint64_t nowMs) {
	HostRuntime &host = *m_host;
	host.Update(nowMs, m_last == 0 ? 0.f : std::min(0.25f, float(nowMs - m_last) / 1000.f));
	m_last = nowMs;
	(void)host.TakeEvents();
	(void)host.TakeVoicePlayback();
	for (const ChatLine &line : host.TakeChat()) {
		std::string who = std::to_string(line.playerId);
		for (const net::session::PeerInfo &peer : host.Session().Peers())
			if (peer.id == line.playerId)
				who = peer.name;
		Note(ServerNote::Kind::Chat, "<" + who + "> " + line.text);
	}
	const uint8_t phase = host.Sim().Mission().phase;
	const bool empty = host.Sim().Players().empty();
	const bool won = host.MissionEnded() && host.Outcome().success != 0;
	if (!m_options.savePath.empty() && host.Sim().MissionActive() && !host.MissionEnded() && (m_savedAt == 0 || nowMs >= m_savedAt + 15000)) {
		m_savedAt = nowMs;
		(void)SaveSession();
	}
	const MissionSetup next = NextMission(host.Config().mission, m_options.rotate, won || phase == net::kPhaseLobby);
	if (phase == net::kPhaseLobby) {
		if (!empty && host.Session().AllReady() && host.StartMission())
			Note(ServerNote::Kind::Departure);
	} else if (host.MissionEnded()) {
		if (m_endedAt == 0) {
			m_endedAt = nowMs;
			Note(phase == net::kPhaseSuccess ? ServerNote::Kind::Success : ServerNote::Kind::Failure);
		}
		// Bilan lu, ou plus personne : on repart au salon.
		if (empty || nowMs > m_endedAt + kDebriefMs)
			Propose(next);
	} else if (empty) {
		Note(ServerNote::Kind::Abandoned);
		Propose(next);
	}
}

int RunDedicatedServer(const DedicatedOptions &options) {
	auto net = sdl3::NetContext::Create();
	if (net.IsError()) {
		std::fprintf(stderr, "[mute-server] SDL_net indisponible\n");
		return 1;
	}
	auto started = DedicatedServer::Start(options);
	if (started.IsError()) {
		std::fprintf(stderr, "[mute-server] démarrage impossible : %s\n", started.Error().c_str());
		return 1;
	}
	DedicatedServer &server = *started.Value();
	std::signal(SIGINT, OnSignal);
	std::signal(SIGTERM, OnSignal);
	std::printf("[mute-server] « %s » TCP %u / UDP %u, %u joueurs au plus\n", options.name.c_str(), unsigned(server.Host().TcpPort()), unsigned(server.Host().UdpPort()), unsigned(options.maxPlayers));
	std::fflush(stdout);
	uint64_t statusAt = NowMs() + kStatusMs;
	while (!g_stop.load()) {
		const uint64_t now = NowMs();
		server.Update(now);
		for (const ServerNote &note : server.TakeNotes()) {
			Print(note);
			std::fflush(stdout);
		}
		if (now >= statusAt) {
			statusAt = now + kStatusMs;
			const MissionSimulation &sim = server.Host().Sim();
			std::printf("[mute-server] phase %u, %zu joueurs, collecte %u / %u, %zu créatures\n", unsigned(sim.Mission().phase), sim.Players().size(), unsigned(sim.Mission().collected),
						unsigned(sim.Mission().quota), sim.Monsters().size());
			std::fflush(stdout);
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(8));
	}
	std::printf("[mute-server] arrêt\n");
	return 0;
}

int RunSimulations(const MissionSetup &mission, int runs, int players, bool allMaps) {
	struct Job {
		MissionSetup setup;
		SimulationReport report;
	};
	runs = std::clamp(runs, 1, 200);
	players = std::clamp(players, 1, int(kMaxSquad));
	std::vector<Job> jobs;
	for (int m = 0; m < int(MapId::Count); ++m)
		for (int i = 0; i < runs && (allMaps || MapId(m) == mission.map); ++i) {
			Job job{mission, {}};
			job.setup.map = MapId(m);
			job.setup.seed = mission.seed + uint32_t(i);
			jobs.push_back(job);
		}
	std::atomic<size_t> next{0};
	{
		std::vector<std::jthread> workers;
		for (unsigned i = 0; i < std::max(1u, std::thread::hardware_concurrency() - 1u); ++i)
			workers.emplace_back([&] {
				for (size_t j = next++; j < jobs.size(); j = next++)
					jobs[j].report = SimulateMission(jobs[j].setup, players);
			});
	}
	std::printf("difficulté %s, %d robots, %d missions par lieu\n%-12s %8s %7s %7s %7s %7s %8s %6s\n", mission.difficulty == Difficulty::Custom ? mission.custom.name.c_str() : DifficultyName(mission.difficulty), players, runs, "lieu", "réussite", "durée", "quota", "chutes",
				"chasses", "tension", "répit");
	for (size_t i = 0; i < jobs.size(); i += size_t(runs)) {
		SimulationReport sum;
		int wins = 0;
		float share = 0.f;
		for (size_t k = i; k < i + size_t(runs); ++k) {
			const SimulationReport &r = jobs[k].report;
			wins += r.success;
			sum.seconds += r.seconds;
			sum.downs += r.downs;
			sum.hunts += r.hunts;
			sum.tension += r.tension;
			sum.longestCalm += r.longestCalm;
			share += float(r.collected) / float(std::max(1u, r.quota));
		}
		const double n = runs;
		std::printf("%-12s %5d/%-2d %5.0f s %6.0f%% %7.1f %7.1f %8.2f %4.0f s\n", MapName(jobs[i].setup.map), wins, runs, double(sum.seconds) / n, 100.0 * double(share) / n, sum.downs / n, sum.hunts / n,
					double(sum.tension) / n, double(sum.longestCalm) / n);
	}
	return 0;
}

} // namespace mute
