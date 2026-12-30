/// Commandes en arrière-plan : ordre, sortie ligne par ligne, échec, arrêt.
#include "test.hpp"

#include <chrono>
#include <string>
#include <thread>

#include <sdl3/io/command_runner.hpp>

namespace {

sdl3::CommandRunner::Command Shell(const char *title, const char *script) {
	sdl3::CommandRunner::Command c;
	c.title = title;
	c.options.args = {"/bin/sh", "-c", script};
	return c;
}

/// Suit l'exécution ; faux si elle n'a pas fini en dix secondes.
bool Finish(sdl3::CommandRunner &runner) {
	const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
	while (std::chrono::steady_clock::now() < end) {
		if (runner.Poll())
			return true;
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	return false;
}

} // namespace

TEST(CommandRunner, RunsInOrderWithoutColours) {
	sdl3::CommandRunner runner;
	CHECK(runner.Start({Shell("un", "printf '\\033[31mrouge\\033[0m\\r\\nsuite'"), Shell("deux", "echo fin")}));
	CHECK(!runner.Start({Shell("trois", "true")})); // une seule exécution à la fois
	REQUIRE(Finish(runner));
	CHECK(runner.Succeeded() && !runner.Running());
	CHECK_EQ(runner.LastOutput(), std::string("$ un\nrouge\nsuite\n$ deux\nfin\n"));
	CHECK(!runner.Poll()); // la fin n'est annoncée qu'une fois
}

TEST(CommandRunner, StopsAtTheFirstFailure) {
	sdl3::CommandRunner runner;
	runner.Print("avant");
	CHECK(runner.Start({Shell("échec", "echo raté; exit 3"), Shell("jamais", "echo non")}));
	REQUIRE(Finish(runner));
	CHECK(!runner.Succeeded());
	CHECK_EQ(runner.LastOutput(), std::string("$ échec\nraté\n"));
	CHECK_EQ(runner.Lines().size(), size_t{3});
	const uint64_t revision = runner.Revision();
	runner.Clear();
	CHECK(runner.Lines().empty() && runner.Revision() != revision);

	sdl3::CommandRunner::Command missing;
	missing.title = "absent";
	missing.options.args = {"/nulle/part/commande"};
	CHECK(runner.Start({missing}));
	REQUIRE(Finish(runner));
	CHECK(!runner.Succeeded());
}

TEST(CommandRunner, CancelEndsALongCommand) {
	sdl3::CommandRunner runner;
	CHECK(runner.Start({Shell("long", "exec sleep 30"), Shell("jamais", "echo non")}));
	std::this_thread::sleep_for(std::chrono::milliseconds(50));
	const auto start = std::chrono::steady_clock::now();
	runner.Cancel();
	CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
	REQUIRE(Finish(runner));
	CHECK(!runner.Succeeded());
	CHECK_EQ(runner.LastOutput(), std::string("$ long\n"));
}
