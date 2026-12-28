// Complétion des commandes dans les consoles (voir completion.hpp).
#include "voxelia/commands/completion.hpp"

#include <algorithm>
#include <format>

#include "voxelia/game/game.hpp"

namespace voxelia {

ConsoleCompletion CompleteConsole(Game *game, std::string_view line) {
	ConsoleCompletion out;
	if (line.starts_with('/')) {
		const size_t space = line.find(' ');
		out.start = space == std::string_view::npos ? 0 : line.rfind(' ') + 1;
		const std::string_view word = line.substr(out.start);
		std::vector<std::string> names;
		if (space == std::string_view::npos) {
			if (game && game->Remote()) {
				for (const std::string &id : game->Link()->Commands())
					names.push_back("/" + id);
			} else {
				for (const CommandDef &c : AllCommands())
					names.push_back(std::format("/{}", c.id));
			}
			if (game && game->PluginsHost())
				for (const auto &c : game->PluginsHost()->Commands())
					names.push_back("/" + c.id);
		} else if (game && line.find(' ', space + 1) == std::string_view::npos) { // premier argument
			const std::string_view cmd = line.substr(1, space - 1);
			if (cmd == "help") {
				for (const CommandDef &c : AllCommands())
					names.emplace_back(c.id);
				if (game->PluginsHost())
					for (const auto &c : game->PluginsHost()->Commands())
						names.push_back(c.id);
			} else if (cmd == "gamerule" || cmd == "feature") {
				for (const Feature &f : game->Features().All())
					names.push_back(f.id);
			} else if (cmd == "perm") {
				names = {"list", "allow", "deny", "min", "enable", "disable", "reset"};
			} else if (cmd == "gamemode" || cmd == "gm") {
				names = {"survival", "creative", "visitor"};
			} else if (cmd == "setblock" || cmd == "sphere" || cmd == "replace") {
				for (size_t b = 1; b < game->GetContent().blocks.Count(); ++b)
					names.push_back(game->GetContent().blocks.Get(voxel::BlockId(b)).name);
			} else if (cmd == "giveme" || cmd == "i") {
				for (const auto &[key, _] : game->GetContent().contentDefs)
					if (key.starts_with("item:") || key.starts_with("block:"))
						names.push_back(key.substr(key.find(':') + 1));
			} else if (cmd == "tp" || cmd == "msg" || cmd == "tpa" || cmd == "kick" || cmd == "ban" || cmd == "give" || cmd == "heal" || cmd == "setrole" || cmd == "playerinfo") {
				for (const std::string &n : game->KnownPlayerNames())
					names.push_back(n);
			} else if (cmd == "structure") {
				for (const auto &st : game->GetContent().plugins.Structures())
					names.push_back(st.id);
			} else if (cmd == "summon" || cmd == "dimension") {
				const std::string prefix = cmd == "summon" ? "entity:" : "dimension:";
				for (const auto &[key, _] : game->GetContent().contentDefs)
					if (key.starts_with(prefix))
						names.push_back(key.substr(prefix.size()));
			}
		}
		for (std::string &n : names) // « vanilla: » peut être omis
			if (n.starts_with(word) || (!word.empty() && n.starts_with("vanilla:" + std::string(word))))
				out.candidates.push_back(std::move(n));
	}
	std::ranges::sort(out.candidates);
	out.candidates.erase(std::unique(out.candidates.begin(), out.candidates.end()), out.candidates.end());
	if (!out.candidates.empty()) {
		out.common = out.candidates.front();
		for (const std::string &c : out.candidates)
			while (!c.starts_with(out.common))
				out.common.pop_back();
	}
	return out;
}

} // namespace voxelia
