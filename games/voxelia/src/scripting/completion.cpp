// Complétion des scripts et des commandes (voir completion.hpp).
#include <algorithm>
#include <filesystem>
#include <format>

#include <script/script.hpp>
#include <stdlib/stdlib.hpp>

#include "voxelia/game/game.hpp"
#include "voxelia/scripting/completion.hpp"
#include "voxelia/scripting/script_host.hpp"

namespace voxelia {

namespace {

namespace fs = std::filesystem;

/// Table d'un module de la bibliothèque standard (« json », « array »…) pour la complétion,
/// même s'il n'a pas encore été importé par un script ; nil si ce n'en est pas un.
script::Value StdlibModuleTable(std::string_view name) {
	static script::Interpreter probe;
	static const std::shared_ptr<stdlib::Session> session = [] {
		stdlib::Options o;
		o.profile = stdlib::Profile::Sandboxed;
		o.storage = fs::temp_directory_path() / "voxelia-completion"; // jamais écrit : seulement ses noms de fonctions
		return stdlib::Install(probe, o);
	}();
	if (!stdlib::Allowed(session->options, name))
		return {};
	auto r = probe.Run(std::format("[import \"{}\"]", name), "<complétion>");  // i18n: nom de source interne
	return r && r.Value().IsList() && !r.Value().AsList()->empty() ? (*r.Value().AsList())[0] : script::Value();
}

} // namespace

std::vector<std::string> Completions(Game *game, std::string_view prefix) {
	static script::Interpreter fallback;
	script::Interpreter &vm = game && game->Scripts() ? game->Scripts()->Vm() : fallback;
	std::vector<std::string> names;
	std::string_view last = prefix;
	if (const size_t dot = prefix.rfind('.'); dot != std::string_view::npos) {
		const std::string_view module = prefix.substr(0, dot);
		last = prefix.substr(dot + 1);
		const std::string_view leaf = module.substr(module.rfind('.') == std::string_view::npos ? 0 : module.rfind('.') + 1);
		script::Value v = vm.GetGlobal(leaf);
		if (!v.IsMap())
			v = StdlibModuleTable(leaf); // `const json = import "json"` pas encore exécuté
		if (v.IsMap())
			for (const auto &[k, _] : *v.AsMap())
				names.push_back(k);
	} else {
		if (prefix.empty())
			return {};
		names = vm.GlobalNames();
		for (const char *kw : {"let", "fn", "if", "else", "while", "for", "in", "return", "break", "continue", "and", "or", "not", "nil", "true",
							   "false", "voxel", "world", "entity", "game", "content", "sql", "math", "import", "const", "class"})
			names.emplace_back(kw);
		for (const std::string_view m : stdlib::SandboxedModules())
			names.emplace_back(m);
		names.emplace_back("storage");
	}
	std::ranges::sort(names);
	names.erase(std::unique(names.begin(), names.end()), names.end());
	std::vector<std::string> starts, contains;
	for (std::string &n : names) {
		if (n.starts_with(last))
			starts.push_back(std::move(n));
		else if (!last.empty() && n.find(last) != std::string::npos)
			contains.push_back(std::move(n));
	}
	starts.insert(starts.end(), contains.begin(), contains.end());
	if (starts.size() > 60)
		starts.resize(60);
	return starts;
}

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
			if (game && game->Scripts())
				for (const auto &c : game->Scripts()->Commands())
					names.push_back("/" + c.id);
		} else if (game && line.find(' ', space + 1) == std::string_view::npos) { // premier argument
			const std::string_view cmd = line.substr(1, space - 1);
			if (cmd == "help") {
				for (const CommandDef &c : AllCommands())
					names.emplace_back(c.id);
				if (game->Scripts())
					for (const auto &c : game->Scripts()->Commands())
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
				for (const auto &st : game->GetContent().mods.Structures())
					names.push_back(st.id);
			} else if (cmd == "summon" || cmd == "dimension") {
				const std::string prefix = cmd == "summon" ? "entity:" : "dimension:";
				for (const auto &[key, _] : game->GetContent().contentDefs)
					if (key.starts_with(prefix))
						names.push_back(key.substr(prefix.size()));
			}
		}
		for (std::string &n : names) // « core: » peut être omis
			if (n.starts_with(word) || (!word.empty() && n.starts_with("core:" + std::string(word))))
				out.candidates.push_back(std::move(n));
	} else {
		const size_t sep = line.find_last_of(" (,[{=+-*/<>!\n\t");
		out.start = sep == std::string_view::npos ? 0 : sep + 1;
		const std::string_view word = line.substr(out.start);
		const size_t dot = word.rfind('.');
		const std::string head(dot == std::string_view::npos ? std::string_view() : word.substr(0, dot + 1));
		for (const std::string &n : Completions(game, word))
			if ((head + n).starts_with(word))
				out.candidates.push_back(head + n);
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
