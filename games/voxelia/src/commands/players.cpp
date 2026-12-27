// Commandes sur les joueurs : mode, vie, objets, déplacements.
#include "helpers.hpp"

#include <cmath>

namespace voxelia::commands {

namespace {

std::string GameMode(Ctx &c) {
	static constexpr std::pair<std::string_view, int> kModes[] = {{"survival", 0}, {"s", 0}, {"0", 0}, {"survie", 0}, {"creative", 1}, {"c", 1}, {"1", 1}, {"créatif", 1},  // i18n: modes acceptés en saisie
																  {"creatif", 1}, {"spectator", 2}, {"visitor", 2}, {"visiteur", 2}, {"sp", 2}, {"3", 2}, {"2", 2}};
	int mode = -1;
	std::string target = c.Arg(1);
	const std::string word = c.label == "gms" ? "s" : c.label == "gmc" ? "c" : c.label == "gmsp" ? "sp" : c.Arg(0);
	if (c.label == "gms" || c.label == "gmc" || c.label == "gmsp")
		target = c.Arg(0);
	for (const auto &[name, m] : kModes)
		if (word == name)
			mode = m;
	if (mode < 0)
		return Usage(c);
	if (!target.empty() && target != c.name && target != "@s" && c.role < Role::Admin)
		return i18n::Msg("command.gamemode.admin_only");
	return ForTargets(c, target, i18n::Msg(mode == 0 ? "command.gamemode.survival" : mode == 1 ? "command.gamemode.creative" : "command.gamemode.visitor"), [&](const PlayerRef &) { c.game.SetPlayerMode(mode); });
}

std::string Give(Ctx &c, std::string_view target, size_t at) {
	const ItemId item = c.game.GetContent().FindItem(c.Arg(at));
	if (!item)
		return i18n::Msg("command.give.unknown_item", c.Arg(at));
	const int count = std::clamp(int(c.Number(at + 1, 1)), 1, 6400);
	return ForTargets(c, target, std::format("{} × {}", count, c.game.GetContent().ItemMessage(item)), [&](const PlayerRef &p) {
		if (const int rest = c.game.Give(item, count); rest > 0)
			if (const auto *t = c.game.Ecs().Get<voxel::Transform>(p.entity))
				c.game.DropItem(item, rest, t->position);
	});
}

std::string ClearInventory(Ctx &c) {
	if (!c.Arg(0).empty() && c.Arg(0) != c.name && c.role < Role::Admin)
		return i18n::Msg("command.clearinv.admin_only");
	const ItemId only = c.Arg(1).empty() ? 0 : c.game.GetContent().FindItem(c.Arg(1));
	return ForTargets(c, c.Arg(0), i18n::Msg("command.clearinv.done"), [&](const PlayerRef &) {
		if (only) {
			c.game.Take(only, int(c.Number(2, 1e6)));
			return;
		}
		const std::vector<ItemStack> empty(41);
		c.game.SetInventory(empty);
	});
}

std::string Teleport(Ctx &c) {
	Game &g = c.game;
	math::FVector3 at;
	if (c.args.size() == 1) { // /tp joueur
		const auto to = c.Targets(c.Arg(0));
		if (to.size() != 1 || c.Console())
			return NoPlayer(c.Arg(0));
		MoveTo(g, c.sender, g.Ecs().Get<voxel::Transform>(to[0].entity)->position);
		return i18n::Msg("command.tp.to_player", to[0].name);
	}
	if (c.args.size() == 2) { // /tp joueur joueur
		if (c.role < Role::Developer)
			return i18n::Msg("command.tp.others_denied");
		const auto to = c.Targets(c.Arg(1));
		if (to.size() != 1)
			return NoPlayer(c.Arg(1));
		const math::FVector3 dest = g.Ecs().Get<voxel::Transform>(to[0].entity)->position;
		return ForTargets(c, c.Arg(0), i18n::Msg("command.tp.to_player", to[0].name), [&](const PlayerRef &p) { MoveTo(g, p.entity, dest); });
	}
	if (c.args.size() == 3 && c.Coordinates(0, at)) {
		if (c.Console())
			return Usage(c);
		MoveTo(g, c.sender, at);
		return i18n::Msg("command.tp.to_position", Coords(at));
	}
	if (c.args.size() >= 4 && c.Coordinates(1, at)) {
		if (c.role < Role::Developer)
			return i18n::Msg("command.tp.others_denied");
		return ForTargets(c, c.Arg(0), i18n::Msg("command.tp.to_position", Coords(at)), [&](const PlayerRef &p) { MoveTo(g, p.entity, at); });
	}
	return Usage(c);
}

std::string TpAsk(Ctx &c) {
	const auto to = c.Targets(c.Arg(0));
	if (to.size() != 1 || to[0].entity == c.sender)
		return NoPlayer(c.Arg(0));
	const bool here = c.label == "tpahere";
	c.game.CommandMemory().teleport[to[0].entity.Bits()] = {c.sender.Bits(), here};
	c.game.Tell(to[0].entity, i18n::Msg(here ? "command.tpa.ask_here" : "command.tpa.ask", c.name), sdl3::Rgba(150, 210, 255));
	return i18n::Msg("command.tpa.sent", to[0].name);
}

std::string TpAnswer(Ctx &c) {
	auto &asked = c.game.CommandMemory().teleport;
	const auto it = asked.find(c.sender.Bits());
	if (it == asked.end())
		return i18n::Msg("command.tpaccept.none");
	const auto [fromBits, here] = it->second;
	asked.erase(it);
	const ecs::Entity from = ecs::Entity::FromBits(fromBits);
	if (!c.game.IsPlayer(from))
		return i18n::Msg("command.tpaccept.player_left");
	if (c.label == "tpdeny") {
		c.game.Tell(from, i18n::Msg("command.tpaccept.denied_by", c.name));
		return i18n::Msg("command.tpaccept.denied");
	}
	const ecs::Entity who = here ? c.sender : from, to = here ? from : c.sender;
	MoveTo(c.game, who, c.game.Ecs().Get<voxel::Transform>(to)->position);
	c.game.Tell(from, i18n::Msg("command.tpaccept.accepted_by", c.name));
	return i18n::Msg("command.tpaccept.accepted");
}

std::string Top(Ctx &c) {
	const math::FVector3 p = c.Position();
	const int x = math::FastFloor(p.x), z = math::FastFloor(p.z);
	MoveTo(c.game, c.sender, {p.x, float(c.game.World().SurfaceHeight(x, z)) + 2.f, p.z});
	return i18n::Msg("command.top.done");
}

std::string Jump(Ctx &c) {
	bool ok = false;
	c.game.WithPlayer(c.sender, [&] {
		if (const auto hit = c.game.World().Raycast(c.game.PlayerEye(), c.game.Camera().Forward(), 128.f)) {
			MoveTo(c.game, c.sender, hit->block.ToFloat() + math::FVector3{0.5f, 2.f, 0.5f});
			ok = true;
		}
	});
	return i18n::Msg(ok ? "command.jump.done" : "command.common.no_target_block");
}

std::string Up(Ctx &c) {
	const math::FVector3 p = c.Position();
	const float n = std::clamp(float(c.Number(0, 5)), 1.f, 200.f);
	bool ok = false;
	const voxel::BlockId glass = BlockNamed(c.game, "glass", ok);
	const math::FVector3 at{p.x, p.y + n, p.z};
	if (ok)
		c.game.World().SetBlock(math::FastFloor(at.x), math::FastFloor(at.y - 1.2f), math::FastFloor(at.z), glass);
	MoveTo(c.game, c.sender, at);
	return i18n::Msg("command.up.done", int(n));
}

std::string Effect(Ctx &c) {
	const std::string op = c.Arg(0);
	if (op == "clear")
		return ForTargets(c, c.Arg(1), i18n::Msg("command.effect.cleared"), [&](const PlayerRef &p) { c.game.RemoveEffect(p.entity, c.Arg(2)); });
	const size_t at = op == "give" ? 1 : 0;
	if (c.args.size() < at + 2)
		return Usage(c);
	const float seconds = std::clamp(float(c.Number(at + 2, 30)), 1.f, 100'000.f);
	const int level = std::clamp(int(c.Number(at + 3, 1)), 1, 10);
	return ForTargets(c, c.Arg(at), i18n::Msg("command.effect.given", c.Arg(at + 1), level, int(seconds)),
					  [&](const PlayerRef &p) { c.game.AddEffect(p.entity, c.Arg(at + 1), seconds, level); });
}

std::string Xp(Ctx &c) {
	const std::string op = c.Arg(0, "query");
	if (op == "query") {
		std::string s;
		c.game.WithPlayer(c.Arg(1).empty() ? c.sender : c.Targets(c.Arg(1)).empty() ? ecs::Entity{} : c.Targets(c.Arg(1))[0].entity,
						  [&] { s = i18n::Msg("command.xp.status", c.game.Xp(), c.game.XpLevel()); });
		return s.empty() ? NoPlayer(c.Arg(1)) : s;
	}
	const int n = int(c.Number(1, 0));
	return ForTargets(c, c.Arg(2), i18n::Msg("command.xp.changed", op, n), [&](const PlayerRef &) {
		if (op == "set")
			c.game.SetXp(n);
		else
			c.game.SetXp(c.game.Xp() + n);
	});
}

std::string Toggle(Ctx &c, std::string_view key, bool (Game::*get)() const, void (Game::*set)(bool)) {
	const std::string v = c.Arg(1, c.Arg(0) == "on" || c.Arg(0) == "off" ? c.Arg(0) : "");
	const std::string target = c.Arg(0) == "on" || c.Arg(0) == "off" ? std::string() : c.Arg(0);
	if (!target.empty() && target != c.name && c.role < Role::Admin)
		return i18n::Msg("command.common.admin_only_others");
	bool last = false;
	const std::string r = ForTargets(c, target, i18n::Msg(key), [&](const PlayerRef &) {
		last = v.empty() ? !(c.game.*get)() : v == "on";
		(c.game.*set)(last);
	});
	return i18n::Msg(last ? "command.common.switched_on" : "command.common.switched_off", r);
}

std::string Info(Ctx &c) {
	const auto to = c.Targets(c.Arg(0));
	if (to.empty())
		return c.game.Control() ? Server(c, ServerControl::Op::AccountInfo, {c.Arg(0)}) : NoPlayer(c.Arg(0));
	std::string s;
	for (const PlayerRef &p : to)
		c.game.WithPlayer(p.entity, [&] {
			const auto *h = c.game.Ecs().Get<voxel::Health>(p.entity);
			const auto *t = c.game.Ecs().Get<voxel::Transform>(p.entity);
			static constexpr const char *kModes[] = {"command.playerinfo.survival", "command.playerinfo.creative", "command.playerinfo.visitor"};
			s += (s.empty() ? "" : "\n") + i18n::Msg("command.playerinfo.summary", p.name, RoleText(p.role), i18n::Msg(kModes[c.game.PlayerMode()]), h ? h->current : 0.f, h ? h->max : 0.f,
													 c.game.Hunger(), c.game.XpLevel(), t ? Coords(t->position) : "?");
			if (c.game.God())
				s += "   " + i18n::Msg("command.playerinfo.god");
			if (c.game.Frozen())
				s += "   " + i18n::Msg("command.playerinfo.frozen");
		});
	return s;
}

std::string InvSee(Ctx &c) {
	const auto to = c.Targets(c.Arg(0));
	if (to.size() != 1)
		return NoPlayer(c.Arg(0));
	std::string s = i18n::Msg("command.invsee.header", to[0].name);
	c.game.WithPlayer(to[0].entity, [&] {
		const auto inv = c.game.InventorySnapshot();
		for (size_t i = 0; i < inv.size(); ++i)
			if (!inv[i].Empty())
				s += std::format("\n  {:>2}   {} × {}", i, inv[i].count, c.game.GetContent().ItemMessage(inv[i].id));
	});
	return s;
}

std::string SpawnPoint(Ctx &c) {
	math::FVector3 at = c.Position();
	if (c.args.size() >= 4 && !c.Coordinates(1, at))
		return Usage(c);
	if (!c.Arg(0).empty() && c.Arg(0) != c.name && c.role < Role::Admin)
		return i18n::Msg("command.common.admin_only_others");
	return ForTargets(c, c.Arg(0), i18n::Msg("command.spawnpoint.done", Coords(at)), [&](const PlayerRef &) { c.game.SetSpawnPoint(at); });
}

} // namespace

void AddPlayers(std::vector<CommandDef> &out) {
	const std::string_view J = "player", C = "creative", M = "moderation";
	out.insert(out.end(), {
		{"kill", "suicide", J, kPlayers, false, false,
		 [](Ctx &c) {
			 if (c.args.empty() || c.Arg(0) == "@s")
				 return ForTargets(c, "@s", i18n::Msg("command.kill.done"), [&](const PlayerRef &) { c.game.DamagePlayer(1e9f, "void"); });
			 if (c.role < Role::Developer)
				 return i18n::Msg("command.kill.others_denied");
			 if (c.Arg(0).starts_with("@e")) {
				 const auto list = c.Entities(c.Arg(0));
				 for (const ecs::Entity e : list)
					 c.game.KillEntity(e);
				 return i18n::Msg("command.kill.entities", list.size());
			 }
			 return ForTargets(c, c.Arg(0), i18n::Msg("command.kill.done"), [&](const PlayerRef &) { c.game.DamagePlayer(1e9f, "void"); });
		 }},
		{"spawn", "hub", J, kPlayers, false, false,
		 [](Ctx &c) {
			 if (!c.args.empty()) // ancien usage : /spawn type [nombre]
				 return i18n::Msg("command.spawn.use_summon");
			 MoveTo(c.game, c.sender, c.game.SpawnPoint());
			 return i18n::Msg("command.spawn.done");
		 }},
		{"back", "", J, kBuilders, true, false,
		 [](Ctx &c) {
			 const auto it = c.game.CommandMemory().back.find(c.sender.Bits());
			 if (it == c.game.CommandMemory().back.end())
				 return i18n::Msg("command.back.none");
			 MoveTo(c.game, c.sender, math::FVector3(it->second));
			 return i18n::Msg("command.back.done");
		 }},
		{"tpa", "tpahere", J, kPlayers, false, true, TpAsk},
		{"tpaccept", "tpdeny", J, kPlayers, false, true, TpAnswer},
		{"tp", "teleport", C, kBuilders, true, false, Teleport},
		{"tphere", "s tpici", M, kAdmins, false, false,
		 [](Ctx &c) {
			 const math::FVector3 at = c.Position();
			 return c.args.empty() ? Usage(c) : ForTargets(c, c.Arg(0), i18n::Msg("command.tphere.done"), [&](const PlayerRef &p) { MoveTo(c.game, p.entity, at); });
		 }},
		{"top", "", C, kBuilders, true, false, Top},
		{"jump", "j jumpto", C, kBuilders, true, false, Jump},
		{"up", "", C, kBuilders, true, false, Up},
		{"gamemode", "gm gms gmc gmsp mode", C, kBuilders, true, false, GameMode},
		{"fly", "vol", C, kBuilders, true, false, [](Ctx &c) { return Toggle(c, "command.fly.label", &Game::Flying, &Game::SetFlying); }},
		{"god", "invincible", C, kDevelopers, true, false, [](Ctx &c) { return Toggle(c, "command.god.label", &Game::God, &Game::SetGod); }},
		{"speed", "vitesse", C, kBuilders, true, false,
		 [](Ctx &c) {
			 const float v = std::clamp(float(c.Number(0, 1)), 0.f, 10.f);
			 return ForTargets(c, c.Arg(1), i18n::Msg("command.speed.done", v), [&](const PlayerRef &) {
				 c.game.SetSpeedScale(v);
			 });
		 }},
		{"heal", "soigner", C, kBuilders, true, false,
		 [](Ctx &c) { return ForTargets(c, c.Arg(0), i18n::Msg("command.heal.done"), [&](const PlayerRef &) { c.game.HealPlayer(1e6f); }); }},
		{"feed", "manger", C, kBuilders, true, false,
		 [](Ctx &c) {
			 return ForTargets(c, c.Arg(0), i18n::Msg("command.feed.done"), [&](const PlayerRef &) {
				 c.game.SetHunger(20.f);
				 c.game.SetSaturation(20.f);
			 });
		 }},
		{"damage", "", M, kAdmins, true, false,
		 [](Ctx &c) {
			 return c.args.size() < 2 ? Usage(c) : ForTargets(c, c.Arg(0), i18n::Msg("command.damage.done"), [&](const PlayerRef &) { c.game.DamagePlayer(float(c.Number(1, 1)), "generic"); });
		 }},
		{"giveme", "i item", C, kBuilders, true, false, [](Ctx &c) { return c.args.empty() ? Usage(c) : Give(c, "@s", 0); }},
		{"give", "", C, kDevelopers, true, false, [](Ctx &c) { return c.args.size() < 2 ? Usage(c) : Give(c, c.Arg(0), 1); }},
		{"clearinv", "ci clearinventory", C, kPlayers, false, false, ClearInventory},
		{"trash", "pulverize jeter", J, kPlayers, false, false,
		 [](Ctx &c) {
			 std::string s = i18n::Msg("command.hand.empty");
			 c.game.WithPlayer(c.sender, [&] {
				 if (const ItemStack h = c.game.Held(); !h.Empty()) {
					 c.game.Take(h.id, h.count);
					 s = i18n::Msg("command.trash.done", h.count, c.game.GetContent().ItemMessage(h.id));
				 }
			 });
			 return s;
		 }},
		{"hand", "main", J, kEveryone, false, false,
		 [](Ctx &c) {
			 std::string s = i18n::Msg("command.hand.empty");
			 c.game.WithPlayer(c.sender, [&] {
				 if (const ItemStack &h = c.game.Held(); !h.Empty())
					 s = std::format("{} × {}   ({})", h.count, c.game.GetContent().ItemMessage(h.id), c.game.GetContent().ItemName(h.id));
			 });
			 return s;
		 }},
		{"more", "stack pile", C, kBuilders, true, false,
		 [](Ctx &c) {
			 c.game.WithPlayer(c.sender, [&] {
				 if (const ItemStack h = c.game.Held(); !h.Empty())
					 c.game.Give(h.id, std::max(0, c.game.GetContent().MaxStack(h.id) - h.count));
			 });
			 return i18n::Msg("command.more.done");
		 }},
		{"effect", "effet", C, kDevelopers, true, false, Effect},
		{"xp", "experience", C, kDevelopers, true, false, Xp},
		{"emote", "geste", J, kPlayers, false, false,
		 [](Ctx &c) {
			 const auto g = voxel::ParseAvatarGesture(c.Arg(0, "wave"));
			 if (!g)
				 return Usage(c);
			 c.game.WithPlayer(c.sender, [&] { c.game.PlayGesture(*g); });
			 return std::string();
		 }},
		{"stand", "", J, kPlayers, false, false,
		 [](Ctx &c) {
			 c.game.WithPlayer(c.sender, [&] { c.game.StandUp(); });
			 return std::string();
		 }},
		{"spawnpoint", "setspawn", C, kBuilders, true, false, SpawnPoint},
		{"playerinfo", "whois info", M, kDevelopers, false, false, Info},
		{"invsee", "", M, kAdmins, false, false, InvSee},
		{"freeze", "unfreeze immobiliser", M, kAdmins, false, false,
		 [](Ctx &c) { return c.args.empty() ? Usage(c) : Toggle(c, "command.freeze.label", &Game::Frozen, &Game::SetFrozen); }},
		{"tpall", "", M, kAdmins, false, true,
		 [](Ctx &c) {
			 const math::FVector3 at = c.Position();
			 return ForTargets(c, "@a", i18n::Msg("command.tpall.done"), [&](const PlayerRef &p) { MoveTo(c.game, p.entity, at); });
		 }},
	});
}

} // namespace voxelia::commands
