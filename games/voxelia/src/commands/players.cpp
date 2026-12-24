// Commandes sur les joueurs : mode, vie, objets, déplacements.
#include "helpers.hpp"

#include <cmath>

namespace voxelia::commands {

namespace {

std::string GameMode(Ctx &c) {
	static constexpr std::pair<std::string_view, int> kModes[] = {{"survival", 0}, {"s", 0}, {"0", 0}, {"survie", 0}, {"creative", 1}, {"c", 1}, {"1", 1}, {"créatif", 1},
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
		return "seul un administrateur change le mode des autres";
	return ForTargets(c, target, mode == 0 ? "mode survie" : mode == 1 ? "mode créatif" : "mode visiteur", [&](const PlayerRef &) { c.game.SetPlayerMode(mode); });
}

std::string Give(Ctx &c, std::string_view target, size_t at) {
	const ItemId item = c.game.GetContent().FindItem(c.Arg(at));
	if (!item)
		return std::format("objet inconnu : {}", c.Arg(at));
	const int count = std::clamp(int(c.Number(at + 1, 1)), 1, 6400);
	return ForTargets(c, target, std::format("{} × {}", count, c.game.GetContent().ItemLabel(item)), [&](const PlayerRef &p) {
		if (const int rest = c.game.Give(item, count); rest > 0)
			if (const auto *t = c.game.Ecs().Get<voxel::Transform>(p.entity))
				c.game.DropItem(item, rest, t->position);
	});
}

std::string ClearInventory(Ctx &c) {
	if (!c.Arg(0).empty() && c.Arg(0) != c.name && c.role < Role::Admin)
		return "seul un administrateur vide l'inventaire des autres";
	const ItemId only = c.Arg(1).empty() ? 0 : c.game.GetContent().FindItem(c.Arg(1));
	return ForTargets(c, c.Arg(0), "inventaire vidé", [&](const PlayerRef &) {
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
		return std::format("téléporté vers {}", to[0].name);
	}
	if (c.args.size() == 2) { // /tp joueur joueur
		if (c.role < Role::Developer)
			return "seuls les développeurs et administrateurs déplacent les autres";
		const auto to = c.Targets(c.Arg(1));
		if (to.size() != 1)
			return NoPlayer(c.Arg(1));
		const math::FVector3 dest = g.Ecs().Get<voxel::Transform>(to[0].entity)->position;
		return ForTargets(c, c.Arg(0), std::format("téléporté vers {}", to[0].name), [&](const PlayerRef &p) { MoveTo(g, p.entity, dest); });
	}
	if (c.args.size() == 3 && c.Coordinates(0, at)) {
		if (c.Console())
			return Usage(c);
		MoveTo(g, c.sender, at);
		return std::format("téléporté en {}", Coords(at));
	}
	if (c.args.size() >= 4 && c.Coordinates(1, at)) {
		if (c.role < Role::Developer)
			return "seuls les développeurs et administrateurs déplacent les autres";
		return ForTargets(c, c.Arg(0), std::format("téléporté en {}", Coords(at)), [&](const PlayerRef &p) { MoveTo(g, p.entity, at); });
	}
	return Usage(c);
}

std::string TpAsk(Ctx &c) {
	const auto to = c.Targets(c.Arg(0));
	if (to.size() != 1 || to[0].entity == c.sender)
		return NoPlayer(c.Arg(0));
	const bool here = c.label == "tpahere";
	c.game.CommandMemory().teleport[to[0].entity.Bits()] = {c.sender.Bits(), here};
	c.game.Tell(to[0].entity, here ? std::format("{} te demande de venir : /tpaccept ou /tpdeny", c.name) : std::format("{} demande à venir vers toi : /tpaccept ou /tpdeny", c.name),
				sdl3::Rgba(150, 210, 255));
	return std::format("demande envoyée à {}", to[0].name);
}

std::string TpAnswer(Ctx &c) {
	auto &asked = c.game.CommandMemory().teleport;
	const auto it = asked.find(c.sender.Bits());
	if (it == asked.end())
		return "aucune demande en attente";
	const auto [fromBits, here] = it->second;
	asked.erase(it);
	const ecs::Entity from = ecs::Entity::FromBits(fromBits);
	if (!c.game.IsPlayer(from))
		return "ce joueur est parti";
	if (c.label == "tpdeny") {
		c.game.Tell(from, std::format("{} refuse", c.name));
		return "demande refusée";
	}
	const ecs::Entity who = here ? c.sender : from, to = here ? from : c.sender;
	MoveTo(c.game, who, c.game.Ecs().Get<voxel::Transform>(to)->position);
	c.game.Tell(from, std::format("{} accepte", c.name));
	return "demande acceptée";
}

std::string Top(Ctx &c) {
	const math::FVector3 p = c.Position();
	const int x = math::FastFloor(p.x), z = math::FastFloor(p.z);
	MoveTo(c.game, c.sender, {p.x, float(c.game.World().SurfaceHeight(x, z)) + 2.f, p.z});
	return "te voilà à la surface";
}

std::string Jump(Ctx &c) {
	bool ok = false;
	c.game.WithPlayer(c.sender, [&] {
		if (const auto hit = c.game.World().Raycast(c.game.PlayerEye(), c.game.Camera().Forward(), 128.f)) {
			MoveTo(c.game, c.sender, hit->block.ToFloat() + math::FVector3{0.5f, 2.f, 0.5f});
			ok = true;
		}
	});
	return ok ? "hop" : "aucun bloc visé";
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
	return std::format("monté de {} blocs", int(n));
}

std::string Effect(Ctx &c) {
	const std::string op = c.Arg(0);
	if (op == "clear")
		return ForTargets(c, c.Arg(1), "effets retirés", [&](const PlayerRef &p) { c.game.RemoveEffect(p.entity, c.Arg(2)); });
	const size_t at = op == "give" ? 1 : 0;
	if (c.args.size() < at + 2)
		return Usage(c);
	const float seconds = std::clamp(float(c.Number(at + 2, 30)), 1.f, 100'000.f);
	const int level = std::clamp(int(c.Number(at + 3, 1)), 1, 10);
	return ForTargets(c, c.Arg(at), std::format("effet {} {} pendant {} s", c.Arg(at + 1), level, int(seconds)),
					  [&](const PlayerRef &p) { c.game.AddEffect(p.entity, c.Arg(at + 1), seconds, level); });
}

std::string Xp(Ctx &c) {
	const std::string op = c.Arg(0, "query");
	if (op == "query") {
		std::string s;
		c.game.WithPlayer(c.Arg(1).empty() ? c.sender : c.Targets(c.Arg(1)).empty() ? ecs::Entity{} : c.Targets(c.Arg(1))[0].entity,
						  [&] { s = std::format("{} points, niveau {}", c.game.Xp(), c.game.XpLevel()); });
		return s.empty() ? NoPlayer(c.Arg(1)) : s;
	}
	const int n = int(c.Number(1, 0));
	return ForTargets(c, c.Arg(2), std::format("expérience : {} {}", op, n), [&](const PlayerRef &) {
		if (op == "set")
			c.game.SetXp(n);
		else
			c.game.SetXp(c.game.Xp() + n);
	});
}

std::string Toggle(Ctx &c, std::string_view label, bool (Game::*get)() const, void (Game::*set)(bool)) {
	const std::string v = c.Arg(1, c.Arg(0) == "on" || c.Arg(0) == "off" ? c.Arg(0) : "");
	const std::string target = c.Arg(0) == "on" || c.Arg(0) == "off" ? std::string() : c.Arg(0);
	if (!target.empty() && target != c.name && c.role < Role::Admin)
		return "seul un administrateur fait cela pour les autres";
	bool last = false;
	const std::string r = ForTargets(c, target, label, [&](const PlayerRef &) {
		last = v.empty() ? !(c.game.*get)() : v == "on";
		(c.game.*set)(last);
	});
	return r + (last ? " (activé)" : " (coupé)");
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
			static constexpr const char *kModes[] = {"survie", "créatif", "visiteur"};
			s += std::format("{}{}   {}   mode {}\n  vie {:.0f}/{:.0f}   faim {:.0f}   niveau {}\n  position {}{}{}", s.empty() ? "" : "\n", p.name, RoleLabel(p.role),
							 kModes[c.game.PlayerMode()], h ? h->current : 0.f, h ? h->max : 0.f, c.game.Hunger(), c.game.XpLevel(), t ? Coords(t->position) : "?",
							 c.game.God() ? "   invincible" : "", c.game.Frozen() ? "   immobilisé" : "");
		});
	return s;
}

std::string InvSee(Ctx &c) {
	const auto to = c.Targets(c.Arg(0));
	if (to.size() != 1)
		return NoPlayer(c.Arg(0));
	std::string s = std::format("inventaire de {} :", to[0].name);
	c.game.WithPlayer(to[0].entity, [&] {
		const auto inv = c.game.InventorySnapshot();
		for (size_t i = 0; i < inv.size(); ++i)
			if (!inv[i].Empty())
				s += std::format("\n  {:>2}   {} × {}", i, inv[i].count, c.game.GetContent().ItemLabel(inv[i].id));
	});
	return s;
}

std::string SpawnPoint(Ctx &c) {
	math::FVector3 at = c.Position();
	if (c.args.size() >= 4 && !c.Coordinates(1, at))
		return Usage(c);
	if (!c.Arg(0).empty() && c.Arg(0) != c.name && c.role < Role::Admin)
		return "seul un administrateur fait cela pour les autres";
	return ForTargets(c, c.Arg(0), std::format("réapparition en {}", Coords(at)), [&](const PlayerRef &) { c.game.SetSpawnPoint(at); });
}

} // namespace

void AddPlayers(std::vector<CommandDef> &out) {
	const std::string_view J = "Joueur", C = "Créatif", M = "Modération";
	out.insert(out.end(), {
		{"kill", "suicide", "/kill [joueur | @e[type=…]]", "Te tue ; un administrateur peut viser un joueur ou des créatures.", J, kPlayers, false, false,
		 [](Ctx &c) {
			 if (c.args.empty() || c.Arg(0) == "@s")
				 return ForTargets(c, "@s", "tué", [&](const PlayerRef &) { c.game.DamagePlayer(1e9f, "void"); });
			 if (c.role < Role::Developer)
				 return std::string("seuls les développeurs et administrateurs visent les autres");
			 if (c.Arg(0).starts_with("@e")) {
				 const auto list = c.Entities(c.Arg(0));
				 for (const ecs::Entity e : list)
					 c.game.KillEntity(e);
				 return std::format("{} créature(s) ou objet(s) supprimé(s)", list.size());
			 }
			 return ForTargets(c, c.Arg(0), "tué", [&](const PlayerRef &) { c.game.DamagePlayer(1e9f, "void"); });
		 }},
		{"spawn", "hub", "/spawn", "Te ramène au point de départ du monde.", J, kPlayers, false, false,
		 [](Ctx &c) {
			 if (!c.args.empty()) // ancien usage : /spawn type [nombre]
				 return std::string("pour faire apparaître une créature : /summon type [nombre]");
			 MoveTo(c.game, c.sender, c.game.SpawnPoint());
			 return std::string("retour au point de départ");
		 }},
		{"back", "", "/back", "Te ramène là où tu étais avant la dernière téléportation.", J, kBuilders, true, false,
		 [](Ctx &c) {
			 const auto it = c.game.CommandMemory().back.find(c.sender.Bits());
			 if (it == c.game.CommandMemory().back.end())
				 return std::string("aucune position retenue");
			 MoveTo(c.game, c.sender, math::FVector3(it->second));
			 return std::string("retour en arrière");
		 }},
		{"tpa", "tpahere", "/tpa joueur   ou   /tpahere joueur", "Demande à rejoindre un joueur, ou à ce qu'il vienne.", J, kPlayers, false, true, TpAsk},
		{"tpaccept", "tpdeny", "/tpaccept   ou   /tpdeny", "Accepte ou refuse une demande de téléportation.", J, kPlayers, false, true, TpAnswer},
		{"tp", "teleport", "/tp [joueur] (joueur | x y z)", "Téléporte vers des coordonnées ou un joueur. « ~ » : par rapport à toi.", C, kBuilders, true, false, Teleport},
		{"tphere", "s tpici", "/tphere joueur", "Fait venir un joueur à toi.", M, kAdmins, false, false,
		 [](Ctx &c) {
			 const math::FVector3 at = c.Position();
			 return c.args.empty() ? Usage(c) : ForTargets(c, c.Arg(0), "amené ici", [&](const PlayerRef &p) { MoveTo(c.game, p.entity, at); });
		 }},
		{"top", "", "/top", "Te remonte à la surface.", C, kBuilders, true, false, Top},
		{"jump", "j jumpto", "/jump", "Te téléporte sur le bloc que tu regardes.", C, kBuilders, true, false, Jump},
		{"up", "", "/up [blocs]", "Te monte de quelques blocs, sur une plaque de verre.", C, kBuilders, true, false, Up},
		{"gamemode", "gm gms gmc gmsp mode", "/gamemode survie|créatif|visiteur [joueur]", "Change le mode de jeu.", C, kBuilders, true, false, GameMode},
		{"fly", "vol", "/fly [joueur] [on|off]", "Active ou coupe le vol.", C, kBuilders, true, false, [](Ctx &c) { return Toggle(c, "vol", &Game::Flying, &Game::SetFlying); }},
		{"god", "invincible", "/god [joueur] [on|off]", "Rend invincible.", C, kDevelopers, true, false, [](Ctx &c) { return Toggle(c, "invincibilité", &Game::God, &Game::SetGod); }},
		{"speed", "vitesse", "/speed valeur [joueur]", "Multiplie la vitesse de marche (1 : normale).", C, kBuilders, true, false,
		 [](Ctx &c) {
			 const float v = std::clamp(float(c.Number(0, 1)), 0.f, 10.f);
			 return ForTargets(c, c.Arg(1), std::format("vitesse × {}", v), [&](const PlayerRef &) {
				 c.game.SetSpeedScale(v);
			 });
		 }},
		{"heal", "soigner", "/heal [joueur]", "Rend toute la vie.", C, kBuilders, true, false,
		 [](Ctx &c) { return ForTargets(c, c.Arg(0), "soigné", [&](const PlayerRef &) { c.game.HealPlayer(1e6f); }); }},
		{"feed", "manger", "/feed [joueur]", "Remplit la faim.", C, kBuilders, true, false,
		 [](Ctx &c) {
			 return ForTargets(c, c.Arg(0), "rassasié", [&](const PlayerRef &) {
				 c.game.SetHunger(20.f);
				 c.game.SetSaturation(20.f);
			 });
		 }},
		{"damage", "", "/damage joueur points", "Inflige des dégâts.", M, kAdmins, true, false,
		 [](Ctx &c) {
			 return c.args.size() < 2 ? Usage(c) : ForTargets(c, c.Arg(0), "blessé", [&](const PlayerRef &) { c.game.DamagePlayer(float(c.Number(1, 1)), "generic"); });
		 }},
		{"giveme", "i item", "/giveme objet [nombre]", "Te donne un objet.", C, kBuilders, true, false, [](Ctx &c) { return c.args.empty() ? Usage(c) : Give(c, "@s", 0); }},
		{"give", "", "/give joueur objet [nombre]", "Donne un objet à un joueur.", C, kDevelopers, true, false, [](Ctx &c) { return c.args.size() < 2 ? Usage(c) : Give(c, c.Arg(0), 1); }},
		{"clearinv", "ci clearinventory", "/clearinv [joueur] [objet] [nombre]", "Vide l'inventaire, ou en retire un objet.", C, kPlayers, false, false, ClearInventory},
		{"trash", "pulverize jeter", "/trash", "Détruit l'objet tenu en main.", J, kPlayers, false, false,
		 [](Ctx &c) {
			 std::string s = "main vide";
			 c.game.WithPlayer(c.sender, [&] {
				 if (const ItemStack h = c.game.Held(); !h.Empty()) {
					 c.game.Take(h.id, h.count);
					 s = std::format("détruit : {} × {}", h.count, c.game.GetContent().ItemLabel(h.id));
				 }
			 });
			 return s;
		 }},
		{"hand", "main", "/hand", "Dit ce que tu tiens.", J, kEveryone, false, false,
		 [](Ctx &c) {
			 std::string s = "main vide";
			 c.game.WithPlayer(c.sender, [&] {
				 if (const ItemStack &h = c.game.Held(); !h.Empty())
					 s = std::format("{} × {}   ({})", h.count, c.game.GetContent().ItemLabel(h.id), c.game.GetContent().ItemName(h.id));
			 });
			 return s;
		 }},
		{"more", "stack pile", "/more", "Complète la pile que tu tiens.", C, kBuilders, true, false,
		 [](Ctx &c) {
			 c.game.WithPlayer(c.sender, [&] {
				 if (const ItemStack h = c.game.Held(); !h.Empty())
					 c.game.Give(h.id, std::max(0, c.game.GetContent().MaxStack(h.id) - h.count));
			 });
			 return std::string("pile complétée");
		 }},
		{"effect", "effet", "/effect give joueur effet [secondes] [niveau]   ou   /effect clear joueur [effet]", "Donne ou retire un effet (vitesse, poison, vision nocturne…).", C,
		 kDevelopers, true, false, Effect},
		{"xp", "experience", "/xp query|add|set [nombre] [joueur]", "Lit ou change l'expérience.", C, kDevelopers, true, false, Xp},
		{"emote", "geste", "/emote wave|wave_both|wave_small", "Fait un geste de la main.", J, kPlayers, false, false,
		 [](Ctx &c) {
			 const auto g = voxel::ParseAvatarGesture(c.Arg(0, "wave"));
			 if (!g)
				 return Usage(c);
			 c.game.WithPlayer(c.sender, [&] { c.game.PlayGesture(*g); });
			 return std::string();
		 }},
		{"stand", "", "/stand", "Te relève d'une chaise ou d'un lit.", J, kPlayers, false, false,
		 [](Ctx &c) {
			 c.game.WithPlayer(c.sender, [&] { c.game.StandUp(); });
			 return std::string();
		 }},
		{"spawnpoint", "setspawn", "/spawnpoint [joueur] [x y z]", "Fixe ton point de réapparition.", C, kBuilders, true, false, SpawnPoint},
		{"playerinfo", "whois info", "/playerinfo joueur", "Montre l'état d'un joueur.", M, kDevelopers, false, false, Info},
		{"invsee", "", "/invsee joueur", "Montre l'inventaire d'un joueur.", M, kAdmins, false, false, InvSee},
		{"freeze", "unfreeze immobiliser", "/freeze joueur [on|off]", "Immobilise un joueur, ou le libère.", M, kAdmins, false, false,
		 [](Ctx &c) { return c.args.empty() ? Usage(c) : Toggle(c, "immobilisation", &Game::Frozen, &Game::SetFrozen); }},
		{"tpall", "", "/tpall", "Fait venir tous les joueurs à toi.", M, kAdmins, false, true,
		 [](Ctx &c) {
			 const math::FVector3 at = c.Position();
			 return ForTargets(c, "@a", "amenés ici", [&](const PlayerRef &p) { MoveTo(c.game, p.entity, at); });
		 }},
	});
}

} // namespace voxelia::commands
