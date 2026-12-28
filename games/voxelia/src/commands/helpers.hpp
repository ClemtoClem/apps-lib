#pragma once
// Outils des listes de commandes.
#include <algorithm>
#include <deque>
#include <format>
#include <map>
#include <string>
#include <vector>

#include <core/string.hpp>
#include <dataio/json.hpp>
#include <i18n/i18n.hpp>

#include "voxelia/commands/commands.hpp"
#include "voxelia/game/game.hpp"

namespace voxelia::commands {

using Ctx = CommandContext;

struct Memory {
	std::map<uint64_t, std::string> lastPrivate;		  // dernier correspondant (/reply)
	std::map<uint64_t, math::FVector3> back;			  // position avant téléportation (/back)
	std::map<uint64_t, std::pair<uint64_t, bool>> teleport; // demande reçue : (de qui, vers lui)
	std::map<uint64_t, bool> afk;
	struct Change {
		math::IVec3 cell;
		voxel::BlockId id;
		uint8_t orient;
	};
	std::map<uint64_t, std::deque<std::vector<Change>>> undo; // dernières constructions de chacun
	int64_t startTick = 0;
};

inline std::string Usage(const Ctx &c) {
	const CommandDef *d = FindCommand(c.label);
	return d ? i18n::Msg("command.common.usage", CommandUsage(*d)) : i18n::Msg("command.common.missing_arguments");
}

inline std::string NoPlayer(std::string_view who) { return i18n::Msg("command.common.no_player", who.empty() ? i18n::Msg("command.common.nobody") : std::string(who)); }

/// Texte d'un plugin (nom, description) : traduit par le lecteur si le catalogue a la clé, sinon tel quel.
inline std::string PluginText(const std::string &key, const std::string &text) { return i18n::I18n().Contains(key) ? i18n::Msg(key) : text; }
inline std::string PluginName(const voxel::PluginInfo &plugin) { return PluginText("plugin." + plugin.id + ".name", plugin.name); }

/// Agit sur chaque joueur désigné ; rend un compte rendu.
template <typename Fn> std::string ForTargets(Ctx &c, std::string_view token, std::string_view done, Fn &&fn) {
	const std::vector<PlayerRef> targets = c.Targets(token);
	if (targets.empty())
		return c.Console() && token.empty() ? Usage(c) : NoPlayer(token);
	std::string names;
	for (const PlayerRef &p : targets) {
		c.game.WithPlayer(p.entity, [&] { fn(p); });
		names += (names.empty() ? "" : ", ") + p.name;
	}
	return i18n::Msg("command.common.targets", done, names);
}

/// Change de place, en retenant l'ancienne (/back).
inline void MoveTo(Game &g, ecs::Entity e, const math::FVector3 &at) {
	if (const auto *t = g.Ecs().Get<voxel::Transform>(e))
		g.CommandMemory().back[e.Bits()] = t->position;
	g.WithPlayer(e, [&] { g.Teleport(at); });
}

inline std::string Server(Ctx &c, ServerControl::Op op, std::vector<std::string> args) {
	if (!c.game.Control())
		return i18n::Msg("command.common.server_only");
	return c.game.Control()->Run(op, args, c.name);
}

inline std::string Coords(const math::FVector3 &p) { return std::format("{:.1f} {:.1f} {:.1f}", p.x, p.y, p.z); }

inline voxel::BlockId BlockNamed(Game &g, std::string_view name, bool &ok) {
	ok = true;
	if (name == "air" || name == "vanilla:air" || name == "0")
		return voxel::kAir;
	const voxel::BlockId id = g.GetContent().blocks.Find(name);
	ok = id != voxel::kAir;
	return id;
}

} // namespace voxelia::commands
