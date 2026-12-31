// Tests des sessions réseau : sérialisation des snapshots, boucle hôte + clients en boucle
// locale, lobby, entrées, snapshots UDP fragmentés, voix routée par proximité et radio.
#include <cpp-maker/test.hpp>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

#include <net/audio_transport.hpp>
#include <net/session.hpp>
#include <net/snapshot.hpp>
#include <sdl3/io/net.hpp>

using namespace net;
using namespace net::session;

namespace {

uint64_t NowMs() {
	return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

struct HostBundle {
	std::unique_ptr<HostSession> host;
	uint16_t tcpPort = 0;
	uint16_t udpPort = 0;
};

HostBundle StartHostWithFreePorts(uint16_t maxPlayers = 4) {
	const uint16_t base = uint16_t(49000 + (::getpid() % 300) * 4);
	for (int attempt = 0; attempt < 20; ++attempt) {
		SessionConfig cfg;
		cfg.nickname = "HOTE";
		cfg.tcpPort = uint16_t(base + attempt * 2);
		cfg.udpPort = uint16_t(base + attempt * 2 + 1);
		cfg.maxPlayers = maxPlayers;
		cfg.voiceRange = 10.f;
		if (auto started = HostSession::Start(cfg); started.IsOk()) {
			const uint16_t tp = cfg.tcpPort, up = cfg.udpPort;
			return {std::move(started.Value()), tp, up};
		}
	}
	return {};
}

std::unique_ptr<ClientSession> ConnectClient(uint16_t tcpPort, const std::string &name) {
	ClientConfig cfg;
	cfg.host = "127.0.0.1";
	cfg.tcpPort = tcpPort;
	cfg.nickname = name;
	auto c = ClientSession::Connect(cfg);
	if (c.IsError()) {
		std::printf("  connexion %s : %s\n", name.c_str(), c.Error().c_str());
		return nullptr;
	}
	return std::move(c.Value());
}

template <typename Pred> bool Pump(HostSession &host, std::vector<ClientSession *> clients, uint64_t &clock, Pred done, int iterations = 500) {
	for (int i = 0; i < iterations; ++i) {
		clock = NowMs();
		host.Poll(clock);
		for (ClientSession *c : clients)
			if (c)
				c->Poll(clock);
		if (done())
			return true;
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	return false;
}

GameSnapshot MakeSnapshot(uint32_t sequence, uint64_t timeMs) {
	GameSnapshot snap;
	snap.sequence = sequence;
	snap.timeMs = timeMs;
	snap.mission.phase = kPhaseDeployed;
	snap.mission.seed = 4242;
	snap.mission.quota = 5000;
	snap.mission.collected = 1200;
	snap.mission.elapsedSeconds = 42.5f;
	PlayerState host;
	host.id = 1;
	host.name = "HOTE";
	host.position = {0.f, 1.f, 0.f};
	host.flags = kPlayerAlive;
	snap.players.push_back(host);
	PlayerState alice;
	alice.id = 2;
	alice.name = "alice";
	alice.position = {3.f, 1.f, 0.f};
	alice.heldItem = 5;
	alice.pockets = {41, 0, 43, 0};
	alice.slot = 2;
	alice.carriedValue = 320;
	alice.flags = kPlayerAlive;
	snap.players.push_back(alice);
	PlayerState bob;
	bob.id = 3;
	bob.name = "bob";
	bob.position = {40.f, 1.f, 0.f};
	bob.flags = kPlayerAlive | kPlayerSpeaking;
	snap.players.push_back(bob);
	// Assez d'objets pour dépasser la taille d'un datagramme et forcer la fragmentation.
	for (uint16_t i = 1; i <= 40; ++i) {
		ItemState item;
		item.id = i;
		item.kind = uint8_t(i % 5);
		item.position = {float(i), 0.5f, -float(i) * 0.5f};
		item.velocity = {0.f, 0.1f * float(i), 0.f};
		item.integrity = uint16_t(1000 - i * 10);
		item.value = i * 150;
		item.state = kItemWorld;
		snap.items.push_back(item);
	}
	EnemyState enemy;
	enemy.id = 1;
	enemy.position = {12.f, 0.f, -3.f};
	enemy.investigateTarget = {6.f, 0.f, -2.f};
	enemy.kind = 4;
	enemy.state = 1;
	enemy.alert = 0.6f;
	snap.enemies.push_back(enemy);
	snap.objects.push_back({12, 1, 128});
	snap.fixtures.push_back({301, {4.f, 0.f, -2.5f}, 3, 1, 2});
	WorldEvent scream;
	scream.serial = 77;
	scream.type = 9;
	scream.subject = 1;
	scream.position = {1.f, 2.f, 3.f};
	scream.intensity = 96.f;
	snap.events.push_back(scream);
	snap.mission.map = 3;
	snap.mission.difficulty = 2;
	return snap;
}

} // namespace

TEST(Snapshot, SerializationRoundTripAndValidation) {
	const GameSnapshot snap = MakeSnapshot(7, 123456);
	const std::vector<uint8_t> bytes = EncodeSnapshot(snap);
	CHECK(bytes.size() > 1100); // plusieurs fragments UDP
	const auto back = DecodeSnapshot(bytes);
	ASSERT_TRUE(back.IsSome());
	CHECK_EQ(back->sequence, snap.sequence);
	CHECK_EQ(back->timeMs, snap.timeMs);
	CHECK_EQ(back->mission.quota, uint32_t(5000));
	CHECK_NEAR(back->mission.elapsedSeconds, 42.5f, 1e-4f);
	ASSERT_EQ(back->players.size(), size_t(3));
	CHECK_EQ(back->players[1].name, std::string("alice"));
	CHECK_NEAR(back->players[1].position.x, 3.f, 1e-5f);
	CHECK_EQ(back->players[1].heldItem, uint16_t(5));
	CHECK(back->players[1].pockets == snap.players[1].pockets);
	CHECK_EQ(int(back->players[1].slot), 2);
	CHECK_EQ(back->players[2].flags, uint8_t(kPlayerAlive | kPlayerSpeaking));
	ASSERT_EQ(back->items.size(), size_t(40));
	CHECK_EQ(back->items[39].value, uint32_t(6000));
	CHECK_EQ(back->items[39].integrity, uint16_t(600));
	CHECK_NEAR(back->items[5].position.z, -3.f, 1e-5f);
	ASSERT_EQ(back->enemies.size(), size_t(1));
	CHECK_EQ(back->enemies[0].state, uint8_t(1));
	CHECK_EQ(back->enemies[0].kind, uint8_t(4));
	CHECK_EQ(back->mission.map, uint8_t(3));
	CHECK_EQ(back->mission.difficulty, uint8_t(2));
	ASSERT_EQ(back->objects.size(), size_t(1));
	CHECK_EQ(back->objects[0].progress, uint8_t(128));
	ASSERT_EQ(back->fixtures.size(), size_t(1));
	CHECK_EQ(back->fixtures[0].id, uint16_t(301));
	CHECK_NEAR(back->fixtures[0].position.z, -2.5f, 1e-5f);
	CHECK_EQ(back->fixtures[0].turn, uint8_t(3));
	CHECK_EQ(back->fixtures[0].holder, uint16_t(2));
	ASSERT_EQ(back->events.size(), size_t(1));
	CHECK_EQ(back->events[0].serial, uint32_t(77));
	CHECK_NEAR(back->events[0].intensity, 96.f, 1e-5f);
	CHECK_NEAR(back->enemies[0].alert, 0.6f, 1e-5f);
	// Tronqué / vide : refusé sans plantage.
	CHECK(DecodeSnapshot(std::span(bytes).first(bytes.size() - 3)).IsNone());
	CHECK(DecodeSnapshot({}).IsNone());
	std::vector<uint8_t> huge = bytes;
	huge.resize(40);
	CHECK(DecodeSnapshot(huge).IsNone());

	PlayerInput input;
	input.playerId = 2;
	input.sequence = 99;
	input.moveForward = 0.75f;
	input.moveRight = -0.25f;
	input.yaw = 1.2f;
	input.pitch = -0.3f;
	input.flags = kInputGrab | kInputVoiceActive;
	input.slot = 2;
	const auto inBytes = EncodePlayerInput(input);
	const auto inBack = DecodePlayerInput(inBytes);
	ASSERT_TRUE(inBack.IsSome());
	CHECK_EQ(inBack->playerId, uint16_t(2));
	CHECK_EQ(inBack->sequence, uint32_t(99));
	CHECK_NEAR(inBack->moveForward, 0.75f, 1e-5f);
	CHECK_EQ(int(inBack->slot), 2);
	CHECK(inBack->Has(kInputGrab) && inBack->Has(kInputVoiceActive));
	CHECK(DecodePlayerInput(std::span(inBytes).first(5)).IsNone());

	MissionResult result;
	result.success = 1;
	result.quota = 5000;
	result.collected = 6200;
	result.extractedItems = 3;
	result.brokenItems = 1;
	result.noiseEvents = 12;
	result.elapsedSeconds = 210.f;
	result.players = {{1, "HOTE", 4000, 0, 2, 3, 0, 1, 120.f, true}, {2, "alice", 2200, 450, 1, 9, 1, 0, 88.f, false}};
	const auto rBack = DecodeMissionResult(EncodeMissionResult(result));
	ASSERT_TRUE(rBack.IsSome());
	CHECK_EQ(rBack->collected, uint32_t(6200));
	ASSERT_EQ(rBack->players.size(), size_t(2));
	CHECK_EQ(rBack->players[1].brokenValue, uint32_t(450));
	CHECK(!rBack->players[1].alive);
}

TEST(Session, HostAndClientsLobbySnapshotsAndVoice) {
	auto ctx = sdl3::NetContext::Create();
	ASSERT_TRUE(ctx.IsOk());
	HostBundle bundle = StartHostWithFreePorts(4);
	ASSERT_TRUE(bundle.host != nullptr);
	HostSession &host = *bundle.host;
	auto alice = ConnectClient(bundle.tcpPort, "alice");
	auto bob = ConnectClient(bundle.tcpPort, "bob");
	ASSERT_TRUE(alice != nullptr && bob != nullptr);
	std::vector<ClientSession *> clients = {alice.get(), bob.get()};
	uint64_t clock = 0;

	bool connected = Pump(host, clients, clock, [&] { return alice->IsJoined() && bob->IsJoined() && host.Peers().size() == 3; });
	ASSERT_TRUE(connected);
	CHECK_EQ(alice->LocalPlayerId(), uint16_t(2));
	CHECK_EQ(bob->LocalPlayerId(), uint16_t(3));
	CHECK_EQ(alice->SessionId(), host.SessionId());
	CHECK_EQ(alice->HostUdpPort(), bundle.udpPort);
	CHECK_EQ(alice->MapSeed(), uint32_t(1337));
	CHECK_EQ(alice->MaxPlayers(), uint16_t(4));
	CHECK_EQ(alice->Peers().size(), size_t(3));
	CHECK(host.HasPeer(2) && host.HasPeer(3));

	// Évènements de connexion et roster.
	auto hostEvents = host.TakeEvents();
	bool sawAlice = false, sawBob = false;
	for (const auto &ev : hostEvents)
		if (ev.type == EventType::PeerJoined) {
			sawAlice |= ev.playerId == 2 && ev.text == "alice";
			sawBob |= ev.playerId == 3 && ev.text == "bob";
		}
	CHECK(sawAlice && sawBob);
	auto aliceEvents = alice->TakeEvents();
	bool sawConnected = false;
	for (const auto &ev : aliceEvents)
		if (ev.type == EventType::Connected) {
			sawConnected = true;
			CHECK_EQ(ev.sessionId, host.SessionId());
			CHECK(ev.peers.size() >= 2); // hôte + Alice à l'instant de son arrivée
			CHECK(ev.peers[0].host);
		}
	CHECK(sawConnected);
	(void)bob->TakeEvents();

	// Prêt : l'hôte voit ReadyChanged et les clients reçoivent PeerUpdated.
	CHECK(alice->SendReady(true));
	CHECK(bob->SendReady(true));
	ASSERT_TRUE(Pump(host, clients, clock, [&] { return host.AllReady(); }));
	auto evs = host.TakeEvents();
	bool readyAlice = false, readyBob = false;
	for (const auto &ev : evs)
		if (ev.type == EventType::ReadyChanged) {
			readyAlice |= ev.playerId == 2 && ev.flag;
			readyBob |= ev.playerId == 3 && ev.flag;
		}
	CHECK(readyAlice && readyBob);
	// Le client Alice a reçu la mise à jour de Bob.
	bool bobReadySeen = false;
	for (int i = 0; i < 200 && !bobReadySeen; ++i) {
		clock = NowMs();
		host.Poll(clock);
		for (ClientSession *c : clients)
			c->Poll(clock);
		for (const auto &ev : alice->TakeEvents())
			if (ev.type == EventType::PeerUpdated && ev.playerId == 3 && ev.flag)
				bobReadySeen = true;
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	CHECK(bobReadySeen);

	// Démarrage de mission.
	MissionState mission;
	mission.phase = kPhaseDeployed;
	mission.seed = 1337;
	mission.quota = 5000;
	mission.timeLimitSeconds = 480.f;
	CHECK(host.SendStartMission(mission));
	ASSERT_TRUE(Pump(host, clients, clock, [&] {
		for (const auto &ev : alice->TakeEvents())
			if (ev.type == EventType::MissionStarted && ev.mission.quota == 5000)
				return true;
		return false;
	}));
	auto bobEvs = bob->TakeEvents();
	bool bobStarted = false;
	for (const auto &ev : bobEvs)
		bobStarted |= ev.type == EventType::MissionStarted && ev.mission.seed == 1337;
	CHECK(bobStarted);

	// Entrée d'Alice : reçue par l'hôte avec son id imposé.
	PlayerInput in;
	in.moveForward = 1.f;
	in.moveRight = 0.25f;
	in.yaw = 0.5f;
	in.flags = kInputSprint;
	CHECK(alice->SendInput(in, clock));
	ASSERT_TRUE(Pump(host, clients, clock, [&] {
		for (const auto &ev : host.TakeEvents())
			if (ev.type == EventType::InputReceived) {
				CHECK_EQ(ev.playerId, uint16_t(2));
				CHECK_EQ(ev.input.playerId, uint16_t(2));
				CHECK_NEAR(ev.input.moveForward, 1.f, 1e-5f);
				CHECK_NEAR(ev.input.moveRight, 0.25f, 1e-5f);
				CHECK(ev.input.Has(kInputSprint));
				return true;
			}
		return false;
	}));

	// Interactions et chat.
	CHECK(alice->SendGrabRequest(7));
	CHECK(alice->SendDropRequest(8));
	CHECK(alice->SendUseRequest(9));
	bool grab = false, drop = false, use = false;
	ASSERT_TRUE(Pump(host, clients, clock, [&] {
		for (const auto &ev : host.TakeEvents()) {
			grab |= ev.type == EventType::GrabRequested && ev.playerId == 2 && ev.itemId == 7;
			drop |= ev.type == EventType::DropRequested && ev.playerId == 2 && ev.itemId == 8;
			use |= ev.type == EventType::UseRequested && ev.playerId == 2 && ev.itemId == 9;
		}
		return grab && drop && use;
	}));
	CHECK(alice->SendChat("salut l'equipe"));
	CHECK(host.SendChat(0, "deploiement"));
	bool hostChat = false, bobChat = false, hostBroadcast = false;
	ASSERT_TRUE(Pump(host, clients, clock, [&] {
		for (const auto &ev : host.TakeEvents())
			if (ev.type == EventType::ChatReceived && ev.playerId == 2 && ev.text == "salut l'equipe")
				hostChat = true;
		for (const auto &ev : bob->TakeEvents())
			if (ev.type == EventType::ChatReceived && ev.playerId == 2 && ev.text == "salut l'equipe")
				bobChat = true;
		for (const auto &ev : alice->TakeEvents())
			if (ev.type == EventType::ChatReceived && ev.playerId == 1 && ev.text == "deploiement")
				hostBroadcast = true;
		return hostChat && bobChat && hostBroadcast;
	}));
	CHECK(hostChat && bobChat && hostBroadcast);

	// Snapshot rapide UDP fragmenté (plus de 1100 octets → plusieurs datagrammes).
	GameSnapshot snap = MakeSnapshot(100, UINT64_C(1700000000000));
	host.SetLocalPlayer({0.f, 1.f, 0.f}, 10.f);
	ASSERT_TRUE(Pump(host, clients, clock, [&] {
		return host.BroadcastSnapshot(snap, false);
	}));
	bool aliceSnap = false, bobSnap = false;
	ASSERT_TRUE(Pump(host, clients, clock, [&] {
		for (const auto &ev : alice->TakeEvents())
			if (ev.type == EventType::SnapshotReceived && ev.snapshot.sequence == 100) {
				CHECK_EQ(ev.snapshot.items.size(), size_t(40));
				CHECK_EQ(ev.snapshot.players.size(), size_t(3));
				CHECK_EQ(ev.snapshot.mission.quota, uint32_t(5000));
				CHECK_EQ(ev.snapshot.items[39].id, uint16_t(40));
				aliceSnap = true;
			}
		for (const auto &ev : bob->TakeEvents())
			if (ev.type == EventType::SnapshotReceived && ev.snapshot.sequence == 100)
				bobSnap = true;
		return aliceSnap && bobSnap;
	}));
	CHECK(aliceSnap && bobSnap);
	CHECK(host.Stats().snapshotsSent >= 1);
	CHECK(alice->Stats().snapshotsReceived >= 1);
	CHECK(alice->Stats().udpDatagramsReceived >= 2);

	// Snapshot fiable TCP.
	snap.sequence = 101;
	host.BroadcastSnapshot(snap, true);
	bool reliableSeen = false;
	ASSERT_TRUE(Pump(host, clients, clock, [&] {
		for (const auto &ev : alice->TakeEvents())
			if (ev.type == EventType::SnapshotReceived && ev.snapshot.sequence == 101)
				reliableSeen = true;
		return reliableSeen;
	}));
	CHECK(reliableSeen);

	// Voix : Alice (2) est à portée de l'hôte (1) et de Bob ? Bob est à 40 m → hors portée.
	// Les positions viennent du snapshot (Alice à 3 m, Bob à 40 m, hôte à 0).
	CHECK(alice->SendVoice([] {
		net::audio::VoicePacketizer p(2, net::audio::VoiceCodec::AdpcmIma, 320);
		std::vector<float> samples(320, 0.f);
		for (size_t i = 0; i < samples.size(); ++i)
			samples[i] = 0.2f * std::sin(float(i) * 0.1f);
		return p.Packetize(samples, 1700000000100, false);
	}()));
	bool hostVoice = false, bobVoice = false;
	ASSERT_TRUE(Pump(host, clients, clock, [&] {
		for (const auto &ev : host.TakeEvents())
			if (ev.type == EventType::VoiceReceived && ev.playerId == 2 && !ev.voicePacket.empty())
				hostVoice = true;
		for (const auto &ev : bob->TakeEvents())
			if (ev.type == EventType::VoiceReceived)
				bobVoice = true;
		return hostVoice;
	}));
	// Laisse le temps à un éventuel transfert vers Bob.
	Pump(host, clients, clock, [] { return false; }, 30);
	for (const auto &ev : bob->TakeEvents())
		bobVoice |= ev.type == EventType::VoiceReceived;
	CHECK(hostVoice);
	CHECK(!bobVoice); // trop loin : le serveur ne route pas

	// Rapproche Bob (id 3) d'Alice puis rediffuse le snapshot : la voix de proximité passe.
	snap.sequence = 102;
	for (PlayerState &p : snap.players)
		if (p.id == 3)
			p.position = {4.f, 1.f, 0.f};
	host.BroadcastSnapshot(snap, true);
	Pump(host, clients, clock, [&] {
		bool ok = false;
		for (const auto &ev : alice->TakeEvents())
			ok |= ev.type == EventType::SnapshotReceived && ev.snapshot.sequence == 102;
		return ok;
	}, 200);
	CHECK(alice->SendVoice([] {
		net::audio::VoicePacketizer p(2, net::audio::VoiceCodec::Pcm16, 160);
		return p.Packetize(std::vector<float>(160, 0.1f), 1700000000200, false);
	}()));
	bool bobGotVoice = false;
	ASSERT_TRUE(Pump(host, clients, clock, [&] {
		for (const auto &ev : bob->TakeEvents())
			if (ev.type == EventType::VoiceReceived && ev.playerId == 2) {
				const auto frame = net::audio::DecodeVoicePacket(ev.voicePacket);
				CHECK(frame.IsSome());
				bobGotVoice = true;
			}
		return bobGotVoice;
	}));
	CHECK(bobGotVoice);
	CHECK(host.Stats().voicePacketsRouted >= 1);

	// Voix radio : Bob reçoit même à distance.
	snap.sequence = 103;
	for (PlayerState &p : snap.players)
		if (p.id == 3)
			p.position = {60.f, 1.f, 0.f};
	host.BroadcastSnapshot(snap, true);
	Pump(host, clients, clock, [] { return false; }, 100);
	CHECK(alice->SendVoice([] {
		net::audio::VoicePacketizer p(2, net::audio::VoiceCodec::AdpcmIma, 320);
		return p.Packetize(std::vector<float>(320, 0.05f), 1700000000300, true);
	}()));
	bool bobRadio = false;
	ASSERT_TRUE(Pump(host, clients, clock, [&] {
		for (const auto &ev : bob->TakeEvents())
			if (ev.type == EventType::VoiceReceived && ev.playerId == 2) {
				const auto frame = net::audio::DecodeVoicePacket(ev.voicePacket);
				CHECK(frame.IsSome());
				CHECK(frame->Radio());
				bobRadio = true;
			}
		return bobRadio;
	}));
	CHECK(bobRadio);

	// Voix de l'hôte (id 1) vers les clients.
	CHECK(host.SendVoice([] {
		net::audio::VoicePacketizer p(1, net::audio::VoiceCodec::AdpcmIma, 320);
		return p.Packetize(std::vector<float>(320, 0.05f), 1700000000400, false);
	}()));
	bool aliceHostVoice = false;
	ASSERT_TRUE(Pump(host, clients, clock, [&] {
		for (const auto &ev : alice->TakeEvents())
			if (ev.type == EventType::VoiceReceived && ev.playerId == 1) {
				aliceHostVoice = true;
			}
		return aliceHostVoice;
	}));
	CHECK(aliceHostVoice);

	// Fin de mission et déconnexion de Bob.
	MissionResult result;
	result.success = 1;
	result.quota = 5000;
	result.collected = 6200;
	result.extractedItems = 3;
	result.elapsedSeconds = 200.f;
	CHECK(host.BroadcastMissionEnd(result));
	bool bobEnd = false;
	ASSERT_TRUE(Pump(host, clients, clock, [&] {
		for (const auto &ev : bob->TakeEvents())
			if (ev.type == EventType::MissionEnded && ev.result.success == 1 && ev.result.collected == 6200)
				bobEnd = true;
		return bobEnd;
	}));
	CHECK(bobEnd);
	bob->Disconnect("fin de partie");
	ASSERT_TRUE(Pump(host, clients, clock, [&] { return host.Peers().size() == 2; }));
	auto leftEvents = host.TakeEvents();
	bool left = false;
	for (const auto &ev : leftEvents)
		if (ev.type == EventType::PeerLeft && ev.playerId == 3)
			left = true;
	CHECK(left);
	CHECK(!host.HasPeer(3));
}

TEST(Session, RejectsWhenFullAndBadVersion) {
	auto ctx = sdl3::NetContext::Create();
	ASSERT_TRUE(ctx.IsOk());
	HostBundle bundle = StartHostWithFreePorts(2); // hôte + 1 client
	ASSERT_TRUE(bundle.host != nullptr);
	auto first = ConnectClient(bundle.tcpPort, "premier");
	ASSERT_TRUE(first != nullptr);
	uint64_t clock = 0;
	ASSERT_TRUE(Pump(*bundle.host, {first.get()}, clock, [&] { return first->IsJoined(); }));
	auto second = ConnectClient(bundle.tcpPort, "second");
	ASSERT_TRUE(second != nullptr);
	bool rejected = false;
	ASSERT_TRUE(Pump(*bundle.host, {first.get(), second.get()}, clock, [&] {
		for (const auto &ev : second->TakeEvents())
			if (ev.type == EventType::JoinRejected && ev.text.find("complète") != std::string::npos)
				rejected = true;
		return rejected;
	}));
	CHECK(rejected);
	CHECK(second->IsRejected());
	CHECK(!second->IsJoined());
	CHECK_EQ(bundle.host->Peers().size(), size_t(2));
	CHECK(bundle.host->IsFull());
}
