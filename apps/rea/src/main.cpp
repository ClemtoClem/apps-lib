// rea — station de rétro-ingénierie multi-formats.
//
//   rea [fichier] [--arch=…] [--base=0x…] [--length=…] [--lang=fr|en]
//       [--remote[=dossier]]   API JSON locale pour programmes et IA (apps/pilot)
//       [--report=sortie.md|.json] [--format=md|json]   analyse hors interface
//       [options applications : --frames N, --screenshot P.png…]
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include <i18n/i18n.hpp>

#include "reaapp/app.hpp"

int main(int argc, char **argv) {
	app::AppConfig config;
	config.title = "REA";
	config.width = 1500;
	config.height = 900;
	config.minWidth = 900;
	config.minHeight = 560;
	config.customFrame = true;
	config.icon = ui::icons::Codepoint(ui::icons::MaterialIcons::CODE);
	const auto positional = config.ParseArgs(argc, argv);

	reaapp::LaunchOptions options;
	std::string reportPath;
	std::string reportFormat;
	for (const std::string &arg : positional) {
		const auto value = [&](std::string_view prefix) { return arg.starts_with(prefix) ? arg.substr(prefix.size()) : std::string(); };
		if (arg.starts_with("--arch=")) {
			if (const auto parsed = rea::ArchFromName(value("--arch=")))
				options.arch = *parsed;
		} else if (arg.starts_with("--base=")) {
			options.base = std::strtoull(value("--base=").c_str(), nullptr, 0);
		} else if (arg.starts_with("--length=")) {
			options.length = size_t(std::strtoull(value("--length=").c_str(), nullptr, 0));
		} else if (arg == "--remote") {
			options.remote = true;
		} else if (arg.starts_with("--remote=")) {
			options.remote = true;
			options.remoteFolder = value("--remote=");
		} else if (arg.starts_with("--lang=")) {
			options.language = value("--lang=");
		} else if (arg.starts_with("--report=")) {
			reportPath = value("--report=");
		} else if (arg.starts_with("--format=")) {
			reportFormat = value("--format=");
		} else if (!arg.empty() && arg.front() != '-' && options.open.empty()) {
			options.open = arg;
		}
	}

	if (!reportPath.empty()) {
		if (options.open.empty()) {
			std::fputs("rea: aucune entrée à analyser pour --report\n", stderr);
			return 2;
		}
		const auto written = reaapp::RunHeadlessReport(options.open, reportPath, reportFormat);
		if (written.IsError()) {
			std::fprintf(stderr, "rea: %s\n", std::string(written.Error().View()).c_str());
			return 1;
		}
		std::printf("%s (%zu octets)\n", reportPath.c_str(), written.Value());
		return 0;
	}

	i18n::SetupOptions setup;
	setup.appName = "rea";
	setup.source = "fr";
	setup.fallback = "en";
	setup.preferred = ui::SystemLanguages();
	if (!options.language.empty())
		setup.language = options.language;
	(void)i18n::Setup(setup);
	config.title = i18n::Fmt("window.title", rea::ArchName(options.arch));
	return reaapp::ReaApp(std::move(options)).Run(config);
}
