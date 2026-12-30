#include <cpp-maker/test.hpp>

#include <sdl3/io/net.hpp>
#include <thread>

#include "net/lan.hpp"

using namespace net::lan;

namespace {
Advert Sample() {
	Advert a;
	a.app = "test/1";
	a.name = "Équipe de nuit";
	a.info = "museum";
	a.sessionId = 0xCAFE;
	a.tcpPort = 48700;
	a.players = 2;
	a.maxPlayers = 4;
	return a;
}
} // namespace

TEST(Lan, AdvertSurvivesARoundTripAndRejectsGarbage) {
	const Advert a = Sample();
	const auto bytes = Encode(a);
	const auto back = Decode(bytes);
	ASSERT_TRUE(bool(back));
	CHECK_EQ(back->name, a.name);
	CHECK_EQ(back->info, a.info);
	CHECK_EQ(back->sessionId, a.sessionId);
	CHECK_EQ(int(back->players), 2);
	CHECK(!back->started);
	for (size_t n = 0; n < bytes.size(); ++n) // tronquée, une annonce est ignorée
		CHECK(!Decode({bytes.data(), n}));
	Advert longName = a;
	longName.name = std::string(63, 'x') + "é\n\x01";
	const auto cut = Decode(Encode(longName));
	ASSERT_TRUE(bool(cut));
	CHECK_EQ(cut->name, std::string(63, 'x')); // ni caractère coupé en deux, ni caractère de contrôle
	Advert noPort = a;
	noPort.tcpPort = 0;
	CHECK(!Decode(Encode(noPort)));
}

TEST(Lan, ScannerSeesAndForgetsAGame) {
	auto net = sdl3::NetContext::Create();
	ASSERT_TRUE(net.IsOk());
	const uint16_t port = 48790;
	auto scanner = Scanner::Open("test/1", port);
	if (scanner.IsError())
		SKIP("port UDP occupé");
	auto announcer = Announcer::Open(port);
	ASSERT_TRUE(announcer.IsOk());
	Advert other = Sample();
	other.app = "autre/1";
	other.sessionId = 1;
	auto foreign = Announcer::Open(port);
	ASSERT_TRUE(foreign.IsOk());
	uint64_t now = 1000;
	for (int i = 0; i < 200 && scanner.Value()->Games().empty(); ++i, now += 10) {
		foreign.Value()->Update(other, now);
		announcer.Value()->Update(Sample(), now);
		(void)scanner.Value()->Poll(now);
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	ASSERT_EQ(scanner.Value()->Games().size(), size_t(1));
	CHECK_EQ(scanner.Value()->Games()[0].advert.name, Sample().name);
	CHECK(!scanner.Value()->Games()[0].address.empty());
	std::this_thread::sleep_for(std::chrono::milliseconds(30));
	(void)scanner.Value()->Poll(now);
	CHECK(scanner.Value()->Poll(now + kExpiresMs + 1)); // l'hôte s'est tu
	CHECK(scanner.Value()->Games().empty());
}
