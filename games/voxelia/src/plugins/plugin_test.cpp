// Voxelia — essai de plugins dans un monde jetable (`voxelia --test-plugins a,b [--exec "/commande"] [--exec "wait 10"]`).
#include <charconv>
#include <chrono>
#include <cstdio>
#include <deque>
#include <set>
#include <thread>

#include <core/string.hpp>
#include <i18n/i18n.hpp>
#include <ui/ui.hpp>

#include "voxelia/app/terminal.hpp"
#include "voxelia/game/game.hpp"
#include "voxelia/plugins/plugin_toolchain.hpp"

namespace voxelia {

int TestPlugins(const std::filesystem::path &pluginsDir, const std::vector<std::string> &ids, std::string_view language, std::span<const std::string> steps) {
	namespace fs = std::filesystem;
	i18n::SetupOptions setup;
	setup.appName = "voxelia";
	setup.source = "fr";
	setup.fallback = "en";
	(void)i18n::Setup(setup);

	// Seulement ces plugins, `vanilla` et leurs dépendances : l'essai ne dépend pas des autres.
	voxel::PluginManager all;
	(void)all.Discover(pluginsDir);
	voxel::PluginSelection selection = Content::Selection();
	std::set<std::string> wanted, games;
	for (std::deque<std::string> queue(ids.begin(), ids.end()); !queue.empty(); queue.pop_front())
		if (const voxel::PluginInfo *m = all.Find(queue.front()); m && wanted.insert(m->id).second) {
			queue.insert(queue.end(), m->dependencies.begin(), m->dependencies.end());
			selection.server = selection.server || m->serverOnly;
			if (m->kind == voxel::PluginKind::Game)
				games.insert(selection.game = m->id);
		}
	selection.required.insert(ids.begin(), ids.end()); // une bibliothèque s'essaie seule
	for (const voxel::PluginInfo &m : all.Plugins())
		if (!wanted.contains(m.id))
			selection.disabled.insert(m.id);
	int errors = 0;
	const auto fail = [&errors](std::string_view message) {
		std::printf("[!] %s\n", i18n::Localize(message).c_str());
		++errors;
	};
	for (const std::string &id : ids)
		if (!all.Find(id))
			fail(i18n::Msg("plugin.test.unknown", id));
	if (games.size() > 1)
		fail(i18n::Msg("plugin.test.two_games", games.size()));

	jobs::ThreadPool &pool = jobs::ThreadPool::Global();
	Content content;
	if (!content.Load(pluginsDir, selection, pool))
		return 1;
	for (const Content::PluginProblem &p : Content::CheckPlugins(content.plugins.Plugins()))
		if (wanted.contains(p.plugin))
			fail(p.message);
	content.ApplyLanguage(std::string(language.empty() ? std::string_view("fr") : language));
	Settings settings;
	PluginSettingsStore pluginSettings;
	sdl3::Canvas canvas;
	sdl3::EventsManager events;
	ui::Context ui{canvas, events};
	std::error_code ec;
	std::string dir = (fs::temp_directory_path(ec) / "voxelia-plugin-test-XXXXXX").string();
	if (!mkdtemp(dir.data()))
		return 1;
	{
		Game game(content, settings, pluginSettings, pool, nullptr, ui);
		WorldSettings world;
		world.gameMode = 0;
		if (const voxel::PluginInfo *played = games.empty() ? nullptr : all.Find(*games.begin())) // un jeu s'essaie sur son terrain
			if (const auto g = std::ranges::find(played->generators, false, &voxel::PluginGenerator::hidden); g != played->generators.end())
				UsePluginGenerator(world, *g);
		GameOptions options;
		options.persistent = false;
		if (!game.Open(fs::path(dir) / "worlds" / "test", world, options)) {
			fail("Game::Open");
		} else {
			// Le monde se charge en arrière-plan, en temps réel : le temps du jeu ne doit pas filer sans lui.
			const auto simulate = [&game](double seconds) {
				for (double t = 0; t < seconds; t += 0.05) {
					game.Update(PlayerInput{}, 0.05f);
					if (game.World().Stats().pendingLoads > 0)
						std::this_thread::sleep_for(std::chrono::milliseconds(2));
				}
			};
			const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
			do
				simulate(0.05);
			while ((game.World().LoadedChunkCount() == 0 || game.World().Stats().pendingLoads > 0) && std::chrono::steady_clock::now() < deadline);
			simulate(20);
			for (const std::string &step : steps) { // commandes, et « wait N » : N secondes de jeu
				if (double seconds = 1; step.starts_with("wait")) {
					const size_t digits = std::min(step.find_first_of("0123456789"), step.size());
					std::from_chars(step.data() + digits, step.data() + step.size(), seconds);
					simulate(std::min(seconds, 600.0));
					continue;
				}
				const std::string answer = game.RunCommand(game.Player(), "test", Role::Admin, step);
				std::printf("> %s\n%s\n", step.c_str(), i18n::Localize(answer).c_str());
				simulate(0.1);
			}
			const PluginHost &host = *game.PluginsHost();
			for (const std::string &line : game.ConsoleLines())
				if (IsErrorMessage(line) || MessageKey(line).contains("disabled"))
					fail(line);
			std::puts(i18n::Fmt("plugin.test.summary", host.PluginCount(), host.HookCount(), host.SystemCount(), host.CommandCount(), host.BehaviorCount()).c_str());
		}
	}
	fs::remove_all(dir, ec);
	std::puts(i18n::Fmt(errors ? "plugin.test.failed" : "plugin.test.passed", errors).c_str());
	return errors ? 1 : 0;
}

} // namespace voxelia
