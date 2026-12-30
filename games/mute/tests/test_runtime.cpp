// Tests d'intégration de MUTE : boucle hôte/client réelle (lobby, entrées, snapshots, voix),
// et serveur dédié sans fenêtre.
#include <cpp-maker/test.hpp>

#include <chrono>
#include <cmath>
#include <memory>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

#include <net/audio_transport.hpp>
#include <sdl3/io/net.hpp>

#include "mute/core/level.hpp"
#include "mute/core/world.hpp"
#include "mute/net/game_runtime.hpp"

using namespace mute;

namespace {

uint64_t Now() {
	return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

template <typename Pred> bool Pump(HostRuntime &host, ClientRuntime &client, uint64_t &clock, Pred done, int iterations = 500) {
	for (int i = 0; i < iterations; ++i) {
		clock = Now();
		host.Update(clock, kSimDt);
		client.Update(clock, kSimDt);
		if (done())
			return true;
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	return false;
}

std::unique_ptr<HostRuntime> StartHost(HostRuntimeConfig config, uint16_t ports) {
	config.announce = false;
	const uint16_t base = uint16_t(ports + (::getpid() % 100) * 4);
	for (int attempt = 0; attempt < 20; ++attempt) {
		config.session.tcpPort = uint16_t(base + attempt * 2);
		config.session.udpPort = uint16_t(base + attempt * 2 + 1);
		if (auto started = HostRuntime::Start(config); started.IsOk())
			return std::move(started.Value());
	}
	return nullptr;
}

std::unique_ptr<ClientRuntime> Join(const HostRuntime &host, const char *name) {
	ClientRuntimeConfig config;
	config.client.tcpPort = host.TcpPort();
	config.client.nickname = name;
	auto started = ClientRuntime::Start(config);
	return started.IsOk() ? std::move(started.Value()) : nullptr;
}

} // namespace

TEST(Runtime, HostAndClientMissionLoopback) {
	auto net = sdl3::NetContext::Create();
	ASSERT_TRUE(net.IsOk());
	HostRuntimeConfig hcfg;
	hcfg.session.nickname = "hote";
	hcfg.mission.seed = 77;
	auto host = StartHost(hcfg, 49600);
	ASSERT_TRUE(host != nullptr);
	auto client = Join(*host, "client");
	ASSERT_TRUE(client != nullptr);
	uint64_t clock = 0;
	ASSERT_TRUE(Pump(*host, *client, clock, [&] { return client->Joined() && host->Session().Peers().size() == 2; }));
	CHECK_EQ(client->LocalId(), uint16_t(2));
	CHECK_EQ(client->Roster().size(), size_t(2));

	// L'hôte change de mission au salon : le client reconstruit le même bâtiment.
	MissionSetup setup;
	setup.map = MapId::Offices;
	setup.difficulty = Difficulty::Hard;
	setup.seed = 4242;
	ASSERT_TRUE(host->SetMission(setup));
	ASSERT_TRUE(Pump(*host, *client, clock, [&] { return client->Sim().Setup().map == MapId::Offices; }));
	CHECK_EQ(client->Sim().Setup().seed, 4242u);
	CHECK(client->Sim().Setup().difficulty == Difficulty::Hard);
	// Même lieu, règles d'un joueur : le client les reçoit, car il prédit son robot avec.
	setup.difficulty = Difficulty::Custom;
	setup.custom.name = "Très silencieux";
	setup.custom.rules.robot[size_t(RobotTrait::Speed)] = 65.f;
	setup.custom.rules[Rule::Hearing] = 0.4f;
	ASSERT_TRUE(host->SetMission(setup));
	ASSERT_TRUE(Pump(*host, *client, clock, [&] { return client->Sim().Setup().difficulty == Difficulty::Custom; }));
	CHECK(client->Sim().Setup().custom == host->Sim().Setup().custom);
	setup.custom.rules[Rule::Hearing] = 0.6f; // seul un réglage change
	ASSERT_TRUE(host->SetMission(setup));
	ASSERT_TRUE(Pump(*host, *client, clock, [&] { return client->Sim().ActiveRules() == host->Sim().ActiveRules(); }));
	CHECK_NEAR(client->Sim().ActiveRules()[Rule::Hearing], 0.6f, 1e-5f);
	CHECK_EQ(client->Sim().Level().statics.size(), host->Sim().Level().statics.size());
	CHECK_EQ(client->Sim().Level().loots.size(), host->Sim().Level().loots.size());
	CHECK(client->SendReady(true));
	ASSERT_TRUE(Pump(*host, *client, clock, [&] { return host->Session().AllReady(); }));

	host->Sim().SetDirector(false);
	ASSERT_TRUE(host->StartMission());
	ASSERT_TRUE(Pump(*host, *client, clock, [&] { return client->MissionStarted() && client->HasSnapshot(); }));
	CHECK(host->Sim().MissionActive());
	CHECK_EQ(client->Sim().Players().size(), size_t(2));
	CHECK_EQ(client->Sim().Items().size(), host->Sim().Items().size());

	// Le client avance : son robot est prédit aussitôt, l'hôte calcule la même course.
	const FVector3 start = client->Sim().Player(2)->feet;
	PlayerSimInput in;
	in.moveForward = 1.f;
	in.yaw = host->Sim().Player(2)->yaw;
	for (int i = 0; i < 60; ++i) {
		client->PushLocalInput(in);
		clock = Now();
		client->Update(clock, kSimDt);
		host->Update(clock, kSimDt);
		std::this_thread::sleep_for(std::chrono::milliseconds(16));
	}
	client->PushLocalInput({});
	CHECK(client->Sim().Player(2)->feet.Distance(start) > 1.f);
	ASSERT_TRUE(Pump(*host, *client, clock, [&] { return host->Sim().Player(2)->velocity.Length() < 0.05f && client->Sim().Player(2)->velocity.Length() < 0.05f; }));
	(void)Pump(*host, *client, clock, [] { return false; }, 100);
	CHECK(client->Sim().Player(2)->feet.Distance(host->Sim().Player(2)->feet) < 0.35f);

	// Un appui bref (lampe) atteint l'hôte.
	in = {};
	in.flags = net::kInputLamp;
	client->PushLocalInput(in);
	ASSERT_TRUE(Pump(*host, *client, clock, [&] { return host->Sim().Player(2)->lamp; }));

	// Voix du client : routée vers l'hôte, et entendue dans la simulation.
	VoiceSender sender;
	sender.Configure(48000, 320);
	sender.SetSender(2);
	std::vector<float> mono(960);
	for (size_t i = 0; i < mono.size(); ++i)
		mono[i] = 0.3f * std::sin(6.2831853f * 300.f * float(i) / 48000.f);
	std::vector<VoicePacketOut> packets;
	for (uint64_t i = 0; i < 4; ++i)
		sender.Push(mono, true, false, clock + i * 20, packets);
	ASSERT_TRUE(packets.size() >= 2);
	for (const VoicePacketOut &p : packets)
		CHECK(client->SendVoice(p.bytes));
	ASSERT_TRUE(Pump(*host, *client, clock, [&] { return host->Sim().Player(2)->speaking; }));
	CHECK(host->Sim().Player(2)->voiceDb < 0.f);
	bool played = false;
	ASSERT_TRUE(Pump(*host, *client, clock, [&] { return played = played || !host->TakeVoicePlayback().empty(); }));

	CHECK(client->SendChat("bonjour"));
	ASSERT_TRUE(Pump(*host, *client, clock, [&] { return !host->TakeChat().empty(); }));

	// Fin de mission puis retour au salon, sans se reconnecter.
	host->Sim().Teleport(1, host->Sim().Level().playerSpawns[0]);
	setup.seed = 5;
	ASSERT_TRUE(host->AbortMission(setup));
	ASSERT_TRUE(Pump(*host, *client, clock, [&] { return !client->MissionStarted() && client->Sim().Setup().seed == 5; }));
	ASSERT_TRUE(host->StartMission());
	ASSERT_TRUE(Pump(*host, *client, clock, [&] { return client->MissionStarted() && client->HasSnapshot() && client->Sim().Player(2).has_value(); }));

	client->Disconnect("fin");
	ASSERT_TRUE(Pump(*host, *client, clock, [&] { return host->Session().Peers().size() == 1; }));
	CHECK(!host->Sim().HasPlayer(2));
}

TEST(Runtime, DedicatedHostWaitsForItsSquad) {
	auto net = sdl3::NetContext::Create();
	ASSERT_TRUE(net.IsOk());
	HostRuntimeConfig hcfg;
	hcfg.dedicated = true;
	hcfg.session.nickname = "serveur";
	auto host = StartHost(hcfg, 50200);
	ASSERT_TRUE(host != nullptr);
	CHECK(host->Dedicated());
	CHECK(host->Sim().Players().empty());
	CHECK(!host->Session().AllReady()); // personne : la mission ne part pas

	auto client = Join(*host, "joueur");
	ASSERT_TRUE(client != nullptr);
	uint64_t clock = 0;
	ASSERT_TRUE(Pump(*host, *client, clock, [&] { return client->Joined() && host->Sim().HasPlayer(2); }));
	CHECK(!host->Sim().HasPlayer(1)); // le serveur n'est pas un joueur
	CHECK(client->SendReady(true));
	ASSERT_TRUE(Pump(*host, *client, clock, [&] { return host->Session().AllReady(); }));
	host->Sim().SetDirector(false);
	CHECK(host->StartMission());
	ASSERT_TRUE(Pump(*host, *client, clock, [&] { return client->HasSnapshot() && client->Sim().Mission().elapsedSeconds > 0.05f; }));
}
