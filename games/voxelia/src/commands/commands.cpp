// Registre des commandes et outils communs (voir commands.hpp).
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <unordered_map>

#include <core/string.hpp>
#include <i18n/i18n.hpp>

#include "voxelia/commands/commands.hpp"
#include "voxelia/game/game.hpp"

namespace voxelia {

std::vector<std::string> SplitWords(std::string_view line) {
	std::vector<std::string> out;
	std::string word;
	bool quoted = false, any = false;
	for (const char c : line) {
		if (c == '"') {
			quoted = !quoted;
			any = true;
		} else if (!quoted && (c == ' ' || c == '\t')) {
			if (any || !word.empty())
				out.push_back(std::move(word));
			word.clear();
			any = false;
		} else {
			word += c;
		}
	}
	if (any || !word.empty())
		out.push_back(std::move(word));
	return out;
}

std::string CommandUsage(const CommandDef &command) { return i18n::Msg(std::format("command.{}.usage", command.id)); }
std::string CommandDescription(const CommandDef &command) { return i18n::Msg(std::format("command.{}.description", command.id)); }
std::string CommandCategoryLabel(std::string_view category) { return i18n::Msg(std::format("command.category.{}", category)); }

const std::vector<CommandDef> &AllCommands() {
	static const std::vector<CommandDef> all = [] {
		std::vector<CommandDef> list;
		commands::AddGeneral(list);
		commands::AddPlayers(list);
		commands::AddWorld(list);
		commands::AddServer(list);
		commands::AddDeveloper(list);
		std::ranges::sort(list, {}, &CommandDef::id);
		return list;
	}();
	return all;
}

const CommandDef *FindCommand(std::string_view name) {
	// Index construit une fois : évite un parcours linéaire à chaque commande, complétion ou aide.
	static const std::unordered_map<std::string_view, const CommandDef *> index = [] {
		std::unordered_map<std::string_view, const CommandDef *> out;
		for (const CommandDef &c : AllCommands()) {
			out.emplace(c.id, &c);
			for (size_t at = 0; at < c.aliases.size();) {
				const size_t end = std::min(c.aliases.find(' ', at), c.aliases.size());
				if (end > at)
					out.emplace(c.aliases.substr(at, end - at), &c);
				at = end + 1;
			}
		}
		return out;
	}();
	const auto it = index.find(name);
	return it == index.end() ? nullptr : it->second;
}

void DeclareCommands(Permissions &permissions) {
	for (const CommandDef &c : AllCommands())
		permissions.Declare(std::string(c.id), c.roles, c.cheat);
	for (const AbilityInfo &a : Abilities())
		permissions.Declare(std::string(a.id), a.roles);
}

double CommandContext::Number(size_t i, double fallback) const {
	if (i >= args.size())
		return fallback;
	char *end = nullptr;
	const double v = std::strtod(args[i].c_str(), &end);
	return end != args[i].c_str() && std::isfinite(v) ? v : fallback;
}

std::string CommandContext::From(size_t i) const {
	std::string out;
	for (; i < args.size(); ++i)
		out += (out.empty() ? "" : " ") + args[i];
	return out;
}

math::FVector3 CommandContext::Position() const {
	if (const auto *t = game.Ecs().Get<voxel::Transform>(sender))
		return t->position;
	return game.SpawnPoint();
}

std::vector<PlayerRef> CommandContext::Targets(std::string_view token) const {
	const std::vector<PlayerRef> all = game.Players();
	std::vector<PlayerRef> out;
	if (token.empty() || token == "@s") {
		std::ranges::copy_if(all, std::back_inserter(out), [&](const PlayerRef &p) { return p.entity == sender; });
	} else if (token == "@a" || token == "*") {
		out = all;
	} else if (token == "@r" && !all.empty()) {
		out.push_back(all[size_t(std::rand()) % all.size()]);
	} else if (token == "@p") {
		float best = 1e30f;
		const math::FVector3 at = Position();
		for (const PlayerRef &p : all)
			if (const auto *t = game.Ecs().Get<voxel::Transform>(p.entity); t && (t->position - at).LengthSq() < best) {
				best = (t->position - at).LengthSq();
				out.assign(1, p);
			}
	} else {
		const std::string want = std::string(String(std::string(token)).ToLower());
		for (const PlayerRef &p : all)
			if (std::string(String(p.name).ToLower()) == want)
				return {p};
		for (const PlayerRef &p : all) // début du pseudo
			if (std::string(String(p.name).ToLower()).starts_with(want))
				out.push_back(p);
		if (out.size() > 1)
			out.clear(); // ambigu
	}
	return out;
}

std::vector<ecs::Entity> CommandContext::Entities(std::string_view token) const {
	std::string kind;
	float radius = 128.f;
	size_t limit = SIZE_MAX;
	if (token.starts_with("@e")) {
		if (const size_t open = token.find('['); open != std::string_view::npos && token.ends_with(']'))
			for (const String &part : String(std::string(token.substr(open + 1, token.size() - open - 2))).Split(',')) {
				const std::string p(part);
				const size_t eq = p.find('=');
				const std::string key = p.substr(0, eq), value = eq == std::string::npos ? std::string() : p.substr(eq + 1);
				if (key == "type")
					kind = value;
				else if (key == "r" || key == "distance")
					radius = std::clamp(std::strtof(value.c_str(), nullptr), 1.f, 512.f);
				else if (key == "limit")
					limit = size_t(std::max(1L, std::strtol(value.c_str(), nullptr, 10)));
			}
	} else {
		kind = std::string(token);
	}
	const bool category = kind.empty() || kind == "creature" || kind == "item" || kind.starts_with('#') || kind == "*";
	if (!category && kind.find(':') == std::string::npos)
		kind = "vanilla:" + kind;
	if (kind == "vanilla:item")
		kind = "item";
	std::vector<ecs::Entity> found, out;
	game.World().QueryEntities(Position(), radius, found);
	for (const ecs::Entity e : found)
		if (out.size() < limit && !game.IsPlayer(e) && game.EntityMatches(e, kind))
			out.push_back(e);
	return out;
}

bool CommandContext::Coordinates(size_t i, math::FVector3 &out) const {
	if (i + 3 > args.size())
		return false;
	const math::FVector3 base = Position();
	for (int a = 0; a < 3; ++a) {
		const std::string &w = args[i + size_t(a)];
		const bool relative = w.starts_with('~');
		const std::string digits = relative ? w.substr(1) : w;
		char *end = nullptr;
		const float v = digits.empty() ? 0.f : std::strtof(digits.c_str(), &end);
		if ((!digits.empty() && (end == digits.c_str() || *end != '\0')) || (digits.empty() && !relative) || !std::isfinite(v))
			return false;
		out[a] = std::clamp((relative ? base[a] : 0.f) + v, -30'000'000.f, 30'000'000.f);
	}
	return true;
}

bool CommandContext::Cell(size_t i, math::IVec3 &out) const {
	math::FVector3 p;
	if (!Coordinates(i, p))
		return false;
	out = math::FloorToInt(p);
	return true;
}

size_t PasswordAt(std::string_view line) {
	size_t at = line.find_first_not_of(" \t/");
	if (at == std::string_view::npos)
		return std::string_view::npos;
	auto skipWord = [&] {
		const size_t end = std::min(line.find_first_of(" \t", at), line.size());
		const std::string_view word = line.substr(at, end - at);
		at = std::min(line.find_first_not_of(" \t", end), line.size());
		return word;
	};
	const CommandDef *d = FindCommand(skipWord());
	if (!d || (d->id != "password" && d->id != "setpassword" && d->id != "rolepassword"))
		return std::string_view::npos;
	if (d->id != "password")
		(void)skipWord(); // joueur ou rôle
	return at;
}

std::string HidePassword(std::string_view line) {
	const size_t at = PasswordAt(line);
	return at == std::string_view::npos || at >= line.size() ? std::string(line) : std::string(line.substr(0, at)) + "••••";
}

} // namespace voxelia
