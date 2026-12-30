// pilot — service local de pilotage des applications par requêtes JSON : ligne de commande et serveur MCP.
#include <csignal>
#include <cstdio>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include <i18n/i18n.hpp>

#include "pilot/bridge.hpp"
#include "pilot/mcp.hpp"

namespace {

constexpr int kFailed = 1, kUsage = 2;

int Usage(std::FILE *out) {
	const std::string text(i18n::Tr("pilot.usage"));
	std::fputs(text.c_str(), out);
	return out == stdout ? 0 : kUsage;
}

int Print(const remote::Outcome &outcome) {
	if (outcome) {
		std::puts(std::string(dataio::WriteJson(*outcome)).c_str());
		return 0;
	}
	const remote::Error &e = outcome.Error();
	std::fprintf(stderr, "%s\n", i18n::Fmt("pilot.error", e.message, remote::ErrorName(e.code)).c_str());
	if (e.data && !e.data->IsNone())
		std::fprintf(stderr, "%s\n", std::string(dataio::WriteJson(e.data)).c_str());
	return kFailed;
}

} // namespace

int main(int argc, char **argv) {
	i18n::SetupOptions setup;
	setup.appName = "pilot";
	setup.source = "fr";
	setup.fallback = "en";
	(void)i18n::Setup(setup);
#if defined(SIGPIPE)
	std::signal(SIGPIPE, SIG_IGN); // client parti : l'écriture échoue, le service se termine de lui-même
#endif
	std::filesystem::path sockets = remote::SocketDirectory();
	std::chrono::milliseconds timeout = std::chrono::seconds(60);
	bool discard = false;
	std::vector<std::string> words, passed;
	for (int i = 1; i < argc; ++i) {
		const std::string arg = argv[i];
		if (arg == "--") { // la suite est pour l'application lancée
			passed.assign(argv + i + 1, argv + argc);
			break;
		}
		if (arg == "-h" || arg == "--help")
			return Usage(stdout);
		if (arg.starts_with("--dir="))
			sockets = std::filesystem::absolute(arg.substr(6));
		else if (arg.starts_with("--timeout="))
			timeout = std::chrono::seconds(std::max(1, std::atoi(arg.c_str() + 10)));
		else if (arg == "--discard")
			discard = true;
		else if (arg.starts_with("--")) {
			std::fprintf(stderr, "%s\n", i18n::Fmt("pilot.unknown.option", arg).c_str());
			return kUsage;
		} else
			words.push_back(arg);
	}
	if (words.empty())
		return Usage(stderr);
	const std::string command = words.front();
	const size_t count = words.size();
	pilot::Bridge bridge(sockets, pilot::BinaryDirectory(argv[0]));

	if (command == "mcp" && count == 1)
		return pilot::RunMcp(bridge);
	if (command == "list" && count == 1)
		return Print(Ok(bridge.Applications()));
	if (command == "launch" && count == 2)
		return Print(bridge.Launch(words[1], passed));
	if (command == "quit" && count == 2)
		return Print(bridge.Quit(words[1], discard));
	if (command == "describe" && (count == 2 || count == 3))
		return Print(bridge.Call(words[1], "api.describe", remote::Object({{"prefix", count == 3 ? words[2] : ""}}), timeout));
	if (command == "screenshot" && count == 3)
		return Print(bridge.Call(words[1], "ui.screenshot", remote::Object({{"path", std::filesystem::absolute(words[2]).string()}, {"overwrite", true}}), timeout));
	if (command == "call" && (count == 3 || count == 4)) {
		std::string text = count == 4 ? words[3] : "{}";
		if (text == "-") // paramètres sur l'entrée standard
			text.assign(std::istreambuf_iterator<char>(std::cin), {});
		const auto params = dataio::ParseJson(StringView(text));
		if (!params) {
			std::fprintf(stderr, "%s\n", std::string(i18n::Tr("pilot.bad.params")).c_str());
			return kUsage;
		}
		return Print(bridge.Call(words[1], words[2], *params, timeout));
	}
	return Usage(stderr);
}
