// scriptx : interpréteur du langage script en ligne de commande (à la manière de `python3`).
#include <csignal>
#include <cstdio>
#include <string_view>
#include <vector>

#include <unistd.h>

#include "scriptx/cli.hpp"
#include "scriptx/runner.hpp"

namespace {

/// Ctrl+C : interrompt le programme en cours ; à l'invite de la console, rappelle comment sortir.
extern "C" void OnInterrupt(int) {
	if (scriptx::IsRunning()) {
		scriptx::InterruptActive();
		return;
	}
	constexpr std::string_view hint = "\n(Ctrl+D ou :quit pour sortir)\n>>> ";
	[[maybe_unused]] const auto n = ::write(STDOUT_FILENO, hint.data(), hint.size());
}

} // namespace

int main(int argc, char **argv) {
	std::vector<std::string_view> args(argv + 1, argv + argc);
	auto cl = scriptx::ParseCommandLine(args);
	if (!cl) {
		std::fprintf(stderr, "scriptx : %s\n", cl.Error().c_str());
		return scriptx::kExitUsage;
	}
	struct sigaction sa {};
	sa.sa_handler = OnInterrupt;
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = SA_RESTART; // l'invite continue de lire après Ctrl+C
	sigaction(SIGINT, &sa, nullptr);

	scriptx::Io io;
	io.tty = ::isatty(STDIN_FILENO) != 0;
	scriptx::Runner runner(cl.Value(), io);
	return runner.Run();
}
