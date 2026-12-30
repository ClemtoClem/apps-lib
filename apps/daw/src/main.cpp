// DAW — station de travail audio.
//
//   daw [projet.sounddb | son.wav …] [--demo] [--play] [--view=song|beat|pianoroll|automation|mixer|analysis]
//       [--dialog=export|audio|shortcuts|guide|about] [--lang=fr|en|ja|zh-CN] [--theme=midnight|light|contrast]
//       [--silent]      sans périphérique audio
//       [--isolated]    ne lit ni n'écrit les préférences
//       [--remote[=dossier]]  accepte les requêtes JSON des programmes de l'utilisateur (voir apps/pilot)
//       [options des applications : --frames N, --screenshot P.png…]
//       [--plugins=dossier]   autre dossier de plugins audio
//   daw --test-plugins[=id,…]     essaie les plugins compilés, sans fenêtre
//   daw [projet.sounddb | --demo] --export=sortie.wav [--stems]     rendu hors ligne, sans fenêtre
#include <cstdio>
#include <set>
#include <string>

#include <i18n/i18n.hpp>

#include "daw/app.hpp"
#include "daw/demo.hpp"
#include "daw/plugins/host.hpp"
#include "daw/settings.hpp"
#include "daw/storage.hpp"

namespace {

void SetupLanguage(const daw::LaunchOptions &options) {
	i18n::SetupOptions setup;
	setup.appName = "daw";
	setup.source = "fr";
	setup.fallback = "en";
	setup.language = options.language;
	setup.preferred = i18n::SystemLanguages();
	(void)i18n::Setup(setup);
}

/// Un greffon non chargé ne fait pas échouer l'export, mais son absence change le son : la dire.
void WarnMissingPlugins(const daw::Project &project) {
	std::set<std::string_view> missing;
	for (const auto &track : project.tracks)
		if (!audio::InstrumentInfo(track.instrument.kind).available)
			missing.insert(audio::InstrumentId(track.instrument.kind));
	for (const auto &channel : project.channels)
		for (const auto &effect : channel.effects)
			if (!audio::EffectInfo(effect.kind).available)
				missing.insert(audio::EffectId(effect.kind));
	for (const std::string_view id : missing)
		std::fprintf(stderr, "%s\n", i18n::Fmt("daw.message.export.missing", std::string(id)).c_str());
}

int ExportWithoutWindow(const daw::LaunchOptions &options, daw::ExportOptions target) {
	SetupLanguage(options);
	daw::PluginHost plugins(options.plugins.empty() ? daw::PluginDirectory() : options.plugins);
	plugins.Scan(daw::Settings::Load(daw::ConfigFile("settings.json")).disabledPlugins);
	(void)plugins.LoadReady();
	daw::Project project = daw::MakeDemo();
	if (!options.files.empty()) {
		auto loaded = daw::LoadProject(options.files.front());
		if (!loaded) {
			std::fprintf(stderr, "%s\n", i18n::Fmt("daw.message.open.failed", options.files.front().string(), loaded.Error()).c_str());
			return 1;
		}
		project = std::move(*loaded);
	}
	WarnMissingPlugins(project);
	const auto done = daw::ExportProject(project, target);
	if (!done) {
		std::fprintf(stderr, "%s\n", i18n::Fmt("daw.message.export.failed", done.Error()).c_str());
		return 1;
	}
	for (const auto &file : done->files)
		std::printf("%s\n", file.string().c_str());
	return 0;
}

} // namespace

int main(int argc, char **argv) {
	bool test = false;
	std::vector<std::string> tested;
	app::AppConfig config;
	daw::LaunchOptions options;
	daw::ExportOptions target;
	for (const std::string &arg : config.ParseArgs(argc, argv)) {
		const auto value = [&](std::string_view name) { return arg.starts_with(name) ? arg.substr(name.size()) : std::string(); };
		if (arg == "--demo")
			options.demo = true;
		else if (arg == "--play")
			options.play = true;
		else if (arg == "--silent")
			options.silent = true;
		else if (arg == "--isolated")
			options.isolated = true;
		else if (arg == "--remote")
			options.remote = true;
		else if (arg.starts_with("--remote=")) {
			options.remote = true;
			options.remoteFolder = value("--remote=");
		} else if (arg == "--stems")
			target.stems = true;
		else if (arg.starts_with("--view="))
			options.view = value("--view=");
		else if (arg.starts_with("--dialog="))
			options.dialog = value("--dialog=");
		else if (arg.starts_with("--lang="))
			options.language = value("--lang=");
		else if (arg.starts_with("--theme="))
			options.theme = value("--theme=");
		else if (arg.starts_with("--plugins="))
			options.plugins = value("--plugins=");
		else if (arg == "--test-plugins")
			test = true;
		else if (arg.starts_with("--test-plugins=")) {
			test = true;
			std::string list = value("--test-plugins=");
			for (size_t comma; !list.empty(); list = comma == std::string::npos ? std::string() : list.substr(comma + 1)) {
				comma = list.find(',');
				tested.push_back(list.substr(0, comma));
			}
		} else if (arg.starts_with("--export="))
			target.path = value("--export=");
		else if (!arg.empty() && arg.front() != '-')
			options.files.emplace_back(arg);
	}
	if (test) {
		SetupLanguage(options);
		return daw::TestPlugins(options.plugins.empty() ? daw::PluginDirectory() : options.plugins, tested);
	}
	if (!target.path.empty())
		return ExportWithoutWindow(options, target);
	return daw::RunDaw(std::move(config), std::move(options));
}
