// Façade `Match` et serveur dédié : mêmes gestes, que la partie soit ici ou chez l'hôte.
#include <cpp-maker/test.hpp>

#include <chrono>
#include <memory>
#include <thread>
#include <unistd.h>

#include <sdl3/io/net.hpp>

#include "mute/app/dedicated.hpp"
#include "mute/app/match.hpp"

using namespace mute;

namespace {

uint64_t Now() { return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); }

template <typename Step, typename Done> bool Pump(Step step, Done done, int iterations = 700) {
	for (int i = 0; i < iterations; ++i) {
		step();
		if (done())
			return true;
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	return false;
}

MatchOptions Options(const char *name) {
	MatchOptions o;
	o.nickname = name;
	o.announce = false;
	return o;
}

} // namespace

TEST(Match, SoloGoesFromLobbyToMissionAndBack) {
	MatchOptions o = Options("seul");
	o.mission.seed = 5;
	auto match = Match::Solo(o);
	CHECK(match->State() == Match::Link::Joined);
	CHECK(match->Leads());
	CHECK_EQ(match->Roster().size(), size_t(1));
	CHECK(!match->Started());
	MissionSetup offices;
	offices.map = MapId::Offices;
	CHECK(match->SetMission(offices));
	CHECK(match->Sim().Setup().map == MapId::Offices);
	ASSERT_TRUE(match->Start());
	CHECK(!match->SetMission(offices)); // la mission est partie
	CHECK(match->Travelling());
	CHECK(match->Sim().Mission().quota > 0u); // connu dès le départ
	ASSERT_TRUE(match->Arrive());
	CHECK(!match->Arrive());
	match->Update(1, 0.1f);
	const float elapsed = match->Sim().Mission().elapsedSeconds;
	CHECK(elapsed > 0.f);
	match->SetPaused(true);
	match->Update(2, 0.1f);
	CHECK_NEAR(match->Sim().Mission().elapsedSeconds, elapsed, 1e-6f); // seul, la pause arrête tout
	CHECK(match->ToLobby(NextMission(offices, false)));
	CHECK(!match->Started());
	CHECK_EQ(match->Sim().Players().size(), size_t(1));
}

TEST(Match, HostLeadsAndClientFollows) {
	auto net = sdl3::NetContext::Create();
	ASSERT_TRUE(net.IsOk());
	std::unique_ptr<Match> host;
	MatchOptions o = Options("hote");
	for (int i = 0; i < 20 && !host; ++i) {
		o.tcpPort = uint16_t(51000 + (::getpid() % 100) * 4 + i * 2);
		o.udpPort = uint16_t(o.tcpPort + 1);
		if (auto started = Match::Host(o); started.IsOk())
			host = std::move(started.Value());
	}
	ASSERT_TRUE(host != nullptr);
	MatchOptions guest = Options("invite");
	guest.tcpPort = host->Port();
	auto connected = Match::Connect(guest);
	ASSERT_TRUE(connected.IsOk());
	std::unique_ptr<Match> client = std::move(connected.Value());
	CHECK(!client->Leads());
	const auto step = [&] {
		host->Update(Now(), kSimDt);
		if (client)
			client->Update(Now(), kSimDt);
	};
	ASSERT_TRUE(Pump(step, [&] { return client->State() == Match::Link::Joined && client->Roster().size() == 2; }));
	CHECK(!host->AllReady());
	CHECK(!client->Start()); // seul l'hôte donne le départ
	client->SetReady(true);
	client->SendChat("prêt");
	std::vector<ChatLine> chat;
	ASSERT_TRUE(Pump(step, [&] {
		for (ChatLine &l : host->TakeChat())
			chat.push_back(l);
		return host->AllReady() && !chat.empty();
	}));
	CHECK(chat[0].text == "prêt");
	ASSERT_TRUE(host->Start());
	ASSERT_TRUE(Pump(step, [&] { return client->Travelling(); }));
	ASSERT_TRUE(Pump(step, [&] { return client->Sim().Mission().evacuation > 0.01f; }));
	CHECK(!client->Arrive());
	ASSERT_TRUE(host->Arrive());
	ASSERT_TRUE(Pump(step, [&] { return client->Sim().MissionActive() && client->Sim().Players().size() == 2; }));
	const MissionSetup next = NextMission(host->Sim().Setup(), true);
	CHECK(next.map != MapId::Facility);
	ASSERT_TRUE(host->ToLobby(next));
	ASSERT_TRUE(Pump(step, [&] { return !client->Started() && client->Sim().Setup().map == next.map; }));
	// L'hôte s'en va : le client l'apprend sans attendre un délai.
	host.reset();
	ASSERT_TRUE(Pump([&] { client->Update(Now(), kSimDt); }, [&] { return client->State() == Match::Link::Lost; }));
	CHECK(!client->Error().empty());
}

TEST(Match, DedicatedServerStartsWhenEveryoneIsReady) {
	auto net = sdl3::NetContext::Create();
	ASSERT_TRUE(net.IsOk());
	std::unique_ptr<DedicatedServer> server;
	DedicatedOptions o;
	o.rotate = true;
	for (int i = 0; i < 20 && !server; ++i) {
		o.tcpPort = uint16_t(52000 + (::getpid() % 100) * 4 + i * 2);
		o.udpPort = uint16_t(o.tcpPort + 1);
		if (auto started = DedicatedServer::Start(o); started.IsOk())
			server = std::move(started.Value());
	}
	ASSERT_TRUE(server != nullptr);
	MatchOptions guest = Options("invite");
	guest.tcpPort = o.tcpPort;
	auto connected = Match::Connect(guest);
	ASSERT_TRUE(connected.IsOk());
	std::unique_ptr<Match> client = std::move(connected.Value());
	std::vector<ServerNote> notes;
	const auto step = [&] {
		server->Update(Now());
		if (client)
			client->Update(Now(), kSimDt);
		for (ServerNote &n : server->TakeNotes())
			notes.push_back(n);
	};
	ASSERT_TRUE(Pump(step, [&] { return client->State() == Match::Link::Joined; }));
	CHECK(!server->Host().MissionStarted()); // personne n'est prêt
	CHECK(Pump(step, [&] { return client->Roster().size() == 1 && client->Roster()[0].self; })); // le serveur n'est pas un équipier
	client->SetReady(true);
	ASSERT_TRUE(Pump(step, [&] { return client->Started(); }));
	client.reset(); // escouade partie : autre lieu proposé
	ASSERT_TRUE(Pump(step, [&] { return !server->Host().MissionStarted(); }));
	ASSERT_EQ(notes.size(), size_t(4));
	CHECK(notes[1].kind == ServerNote::Kind::Departure);
	CHECK(notes[2].kind == ServerNote::Kind::Abandoned);
	CHECK(notes[3].kind == ServerNote::Kind::Proposed && notes[3].mission.map != notes[0].mission.map);
}

TEST(Match, TransitEndsByItself) {
	MissionSimulation sim;
	sim.Reset(MissionSetup{}, GameMode::Solo);
	sim.AddPlayer(1, "a");
	sim.BeginTransit();
	const FVector3 feet = sim.Player(1)->feet;
	PlayerSimInput run;
	run.moveForward = 1.f;
	sim.SetPlayerInput(1, run);
	for (float t = 0.f; t < kTransitSeconds - 1.f; t += 0.1f)
		sim.Step(0.1f);
	CHECK(sim.Travelling());
	CHECK_NEAR(sim.Player(1)->feet.Distance(feet), 0.f, 1e-4f); // assis dans le camion
	CHECK_NEAR(sim.Mission().elapsedSeconds, 0.f, 1e-6f);
	for (int i = 0; i < 15; ++i)
		sim.Step(0.1f);
	CHECK(sim.MissionActive());
}
