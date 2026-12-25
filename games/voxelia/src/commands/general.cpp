// Commandes de tous les jours : aide, discussion, informations.
#include "helpers.hpp"

#include <cmath>

#include "voxelia/common.hpp"

namespace voxelia::commands {

namespace {

std::string HelpEntry(const Game &g, const CommandDef &d) {
	const Permissions &p = g.Rights();
	std::string state;
	if (!p.Enabled(d.id))
		state = " (désactivée)";
	else if (p.BlockedByCheats(d.id))
		state = " (triches désactivées)";
	return std::format("\n  {}\n      {}{}", d.usage, d.description, state);
}

std::string Help(Ctx &c) {
	Game &g = c.game;
	const std::string what = c.Arg(0).starts_with('/') ? c.Arg(0).substr(1) : c.Arg(0);
	const bool all = what == "all" || what == "tout";
	if (!what.empty() && !all) {
		if (const CommandDef *d = FindCommand(what)) {
			std::string out = HelpEntry(g, *d).substr(1);
			if (!d->aliases.empty())
				out += std::format("\n      Autres noms : {}", d->aliases);
			return out + std::format("\n      Rôles autorisés : {}", MaskText(g.Rights().Roles(d->id)));
		}
		if (g.Scripts())
			for (const auto &m : g.Scripts()->Commands())
				if (m.id == what)
					return std::format("  {}\n      {}\n      Rôles autorisés : {}", m.usage.empty() ? "/" + m.id : m.usage, m.description, MaskText(g.Rights().Roles(m.id)));
		// Une catégorie ?
		std::string list;
		for (const CommandDef &d : AllCommands())
			if (String(std::string(d.category)).ToLower() == String(what).ToLower() && g.Rights().Allowed(d.id, c.role))
				list += HelpEntry(g, d);
		return list.empty() ? std::format("commande inconnue : /{} (liste : /help)", what) : std::format("Commandes « {} »", what) + list;
	}
	std::map<std::string_view, std::string> byCategory;
	size_t hidden = 0;
	for (const CommandDef &d : AllCommands()) {
		if (d.server && !g.Control())
			continue;
		if (!all && !g.Rights().Allowed(d.id, c.role)) {
			++hidden;
			continue;
		}
		byCategory[d.category] += HelpEntry(g, d);
	}
	std::string out;
	for (std::string_view cat : {"Général", "Discussion", "Joueur", "Créatif", "Monde", "Construction", "Modération", "Serveur", "Développement"})
		if (const auto it = byCategory.find(cat); it != byCategory.end())
			out += std::format("{}Commandes du jeu — {}{}", out.empty() ? "" : "\n\n", cat, it->second);
	if (g.Scripts()) {
		std::map<std::string, std::string> byMod;
		for (const auto &m : g.Scripts()->Commands())
			if (all || g.Rights().Allowed(m.id, c.role))
				byMod[m.mod] += std::format("\n  {}\n      {}", m.usage.empty() ? "/" + m.id : m.usage, m.description.empty() ? "(sans description)" : m.description);
		for (const auto &[mod, list] : byMod) {
			const voxel::ModInfo *info = g.GetContent().mods.Find(mod);
			out += std::format("\n\nCommandes du mod « {} »{}", info ? info->name : mod, list);
		}
	}
	if (hidden)
		out += std::format("\n\n{} commande(s) réservée(s) à d'autres rôles ou désactivée(s) : /help tout", hidden);
	out += g.Control() ? "\nSans « / » au début, le message part dans la discussion." : "\nSans « / » au début, la ligne est du code script.";
	return out + " Tab complète, les flèches remontent l'historique.";
}

std::string List(Ctx &c) {
	const auto players = c.game.Players();
	std::string out = std::format("{} joueur(s) :", players.size());
	for (const PlayerRef &p : players)
		out += std::format("\n  {}   {}{}", p.name, RoleLabel(p.role), c.game.CommandMemory().afk[p.entity.Bits()] ? "   (absent)" : "");
	return out;
}

std::string Msg(Ctx &c) {
	if (c.args.size() < 2)
		return Usage(c);
	const auto to = c.Targets(c.Arg(0));
	if (to.size() != 1)
		return NoPlayer(c.Arg(0));
	const std::string text = c.From(1);
	c.game.Tell(to[0].entity, std::format("[{} → toi] {}", c.name, text), sdl3::Rgba(210, 150, 255));
	c.game.CommandMemory().lastPrivate[to[0].entity.Bits()] = c.name;
	c.game.CommandMemory().lastPrivate[c.sender.Bits()] = to[0].name;
	return std::format("[toi → {}] {}", to[0].name, text);
}

std::string Reply(Ctx &c) {
	const auto it = c.game.CommandMemory().lastPrivate.find(c.sender.Bits());
	if (it == c.game.CommandMemory().lastPrivate.end())
		return "personne ne t'a écrit";
	if (c.args.empty())
		return Usage(c);
	c.args.insert(c.args.begin(), it->second);
	return Msg(c);
}

std::string Time(Ctx &c) {
	Game &g = c.game;
	const std::string what = c.Arg(0);
	auto show = [&] {
		const int minutes = int(g.TimeOfDay() * 24.f * 60.f);
		return std::format("il est {:02}:{:02}", minutes / 60 % 24, minutes % 60);
	};
	if (what.empty() || what == "query")
		return show();
	if (!g.Rights().Allowed("settime", c.role))
		return "tu ne peux pas changer l'heure";
	const std::string value = what == "set" || what == "add" ? c.Arg(1) : what;
	static constexpr std::pair<std::string_view, float> kNames[] = {{"day", 0.3f}, {"jour", 0.3f}, {"noon", 0.5f}, {"midi", 0.5f}, {"night", 0.85f}, {"nuit", 0.85f},
																	{"midnight", 0.f}, {"minuit", 0.f}, {"sunrise", 0.25f}, {"aube", 0.25f}, {"sunset", 0.76f}, {"soir", 0.76f}};
	for (const auto &[name, t] : kNames)
		if (value == name) {
			g.SetTimeOfDay(t);
			return show();
		}
	float t = 0.f;
	if (const size_t colon = value.find(':'); colon != std::string::npos) // 14:30
		t = (std::strtof(value.c_str(), nullptr) + std::strtof(value.c_str() + colon + 1, nullptr) / 60.f) / 24.f;
	else
		t = std::strtof(value.c_str(), nullptr); // 0 à 1
	g.SetTimeOfDay(what == "add" ? g.TimeOfDay() + t : t);
	return show();
}

std::string WeatherCommand(Ctx &c) {
	Game &g = c.game;
	if (c.args.empty())
		return std::format("météo : {} (intensité {:.0f} %)", WeatherId(g.CurrentWeather()), double(g.WeatherIntensity()) * 100.0);
	const auto kind = ParseWeather(c.Arg(0));
	if (!kind)
		return "météo inconnue : clear, rain, snow";
	if (!g.Rights().Allowed("settime", c.role))
		return "tu ne peux pas changer la météo";
	const float seconds = c.args.size() > 1 ? std::max(0.f, float(c.Number(1, 0))) : 0.f;
	g.SetWeather(*kind, seconds);
	return std::format("météo : {} ({} s)", WeatherId(*kind),
					   int(seconds > 0.f ? seconds : (*kind == WeatherKind::Clear ? 0.f : float(g.GetContent().features.Number("core:weather", "duration", 120)))));
}

std::string LookCommand(Ctx &c) {
	if (c.args.empty())
		return Usage(c);
	const float yaw = float(c.Number(0, 0)) * math::DEG2RAD;
	const float pitch = float(c.Number(1, 0)) * math::DEG2RAD;
	c.game.SetLook(yaw, pitch);
	return std::format("regard : lacet {:.0f}°, tangage {:.0f}°", double(c.Number(0, 0)), double(c.Number(1, 0)));
}

std::string Where(Ctx &c) {
	const math::FVector3 p = c.Position();
	return std::format("position : {}   biome : {}   dimension : {}", Coords(p), c.game.BiomeAt(math::FastFloor(p.x), math::FastFloor(p.z)), c.game.CurrentDimension().id);
}

std::string Mods(Ctx &c) {
	std::string out = "mods :";
	for (const voxel::ModInfo &m : c.game.GetContent().mods.Mods())
		if (m.enabled)
			out += std::format("\n  {}   v{}   {} bloc(s)", m.name, m.version, m.blockCount);
	return out;
}

std::string Me(Ctx &c) {
	if (c.rest.empty())
		return Usage(c);
	c.game.Tell({}, std::format("* {} {}", c.name, c.rest), sdl3::Rgba(200, 200, 160));
	return {};
}

std::string Afk(Ctx &c) {
	bool &afk = c.game.CommandMemory().afk[c.sender.Bits()];
	afk = !afk;
	c.game.Tell({}, std::format("{} {}", c.name, afk ? "s'absente un moment" : "est de retour"), sdl3::Rgba(170, 176, 188));
	return {};
}

std::string Perm(Ctx &c) {
	Permissions &p = c.game.Rights();
	const std::string op = c.Arg(0, "list"), raw = c.Arg(1);
	std::string id = raw.starts_with('/') ? raw.substr(1) : raw;
	if (const CommandDef *d = FindCommand(id))
		id = d->id;
	auto line = [&](std::string_view what) {
		return std::format("{}   {}{}   rôles : {}{}", what, p.Enabled(what) ? "activée" : "désactivée", p.BlockedByCheats(what) ? " (coupée : triches désactivées)" : "",
						   MaskText(p.Roles(what)), p.Modified(what) ? "   (modifiée)" : "");
	};
	if (op == "list") {
		if (!id.empty() && p.Known(id))
			return line(id);
		std::string out = "autorisations :";
		for (const AbilityInfo &a : Abilities())
			out += "\n  " + line(a.id);
		for (const CommandDef &d : AllCommands())
			if (id.empty() || d.category == raw)
				out += "\n  " + line(d.id);
		if (id.empty() && c.game.Scripts())
			for (const auto &m : c.game.Scripts()->Commands())
				out += "\n  " + line(m.id);
		return out;
	}
	if (op == "reset" && (id == "all" || id == "tout")) {
		p.ResetAll();
		(void)p.Save();
		return "toutes les autorisations sont revenues à leur valeur d'origine";
	}
	if (!p.Known(id))
		return std::format("commande ou action inconnue : {}", raw);
	if (op == "enable" || op == "disable") {
		p.SetEnabled(id, op == "enable");
	} else if (op == "reset") {
		p.Reset(id);
	} else if (op == "allow" || op == "deny") {
		const auto role = ParseRole(c.Arg(2));
		if (!role)
			return "rôles : visitor, survival, creative, developer, admin";
		const RoleMask mask = p.Roles(id);
		p.SetRoles(id, op == "allow" ? RoleMask(mask | MaskOf(*role)) : RoleMask(mask & ~MaskOf(*role)));
	} else if (op == "min") { // ce rôle et les plus puissants
		const auto role = ParseRole(c.Arg(2));
		if (!role)
			return "rôles : visitor, survival, creative, developer, admin";
		p.SetRoles(id, RoleMask(kEveryone & ~(MaskOf(*role) - 1)));
	} else {
		return Usage(c);
	}
	(void)p.Save();
	return line(id);
}

std::string Cheats(Ctx &c) {
	const std::string v = c.Arg(0);
	if (v == "on" || v == "off") {
		c.game.Rights().cheats = v == "on";
		c.game.WorldInfo().cheats = v == "on";
		if (c.game.Control())
			(void)c.game.Control()->Run(ServerControl::Op::SetProperty, {"cheats", v == "on" ? "true" : "false"}, c.name);
	}
	return std::format("commandes et triche : {}", c.game.Rights().cheats ? "activées" : "désactivées (les commandes de triche sont coupées)");
}

} // namespace

void AddGeneral(std::vector<CommandDef> &out) {
	const std::string_view G = "Général", D = "Discussion";
	out.insert(out.end(), {
		{"help", "? aide", "/help [commande | catégorie | tout]", "Montre les commandes que tu peux utiliser, ou une seule.", G, kEveryone, false, false, Help},
		{"list", "players who joueurs", "/list", "Montre les joueurs présents et leur rôle.", G, kEveryone, false, false, List},
		{"whoami", "role qui", "/whoami", "Dit ton pseudo et ton rôle.", G, kEveryone, false, false,
		 [](Ctx &c) { return std::format("{} — {} : {}", c.name, RoleLabel(c.role), RoleHelp(c.role)); }},
		{"roles", "", "/roles", "Explique les cinq rôles.", G, kEveryone, false, false,
		 [](Ctx &) {
			 std::string s = "rôles :";
			 for (size_t i = 0; i < kRoleCount; ++i)
				 s += std::format("\n  {}   {} : {}", RoleId(Role(i)), RoleLabel(Role(i)), RoleHelp(Role(i)));
			 return s;
		 }},
		{"pos", "coords where position", "/pos", "Donne ta position, le biome et la dimension.", G, kEveryone, false, false, Where},
		{"look", "regard", "/look lacet tangage", "Oriente le regard en degrés (0 0 : horizon ; 80 : vers le haut).", G, kEveryone, false, false, LookCommand},
		{"time", "heure", "/time [jour | midi | nuit | 14:30 | 0.5]", "Donne l'heure, ou la change.", G, kEveryone, false, false, Time},
		{"settime", "", "/settime heure", "Change l'heure (droit aussi demandé par /time).", "Monde", kBuilders, true, false,
		 [](Ctx &c) {
			 c.args.insert(c.args.begin(), "set");
			 return Time(c);
		 }},
		{"weather", "meteo", "/weather [clear | rain | snow] [secondes]", "Affiche la météo ou la change (pluie, neige, éclaircie).", "Monde", kBuilders, true, false, WeatherCommand},
		{"mods", "", "/mods", "Liste les mods actifs.", G, kEveryone, false, false, Mods},
		{"version", "about ver", "/version", "Donne la version du jeu.", G, kEveryone, false, false, [](Ctx &) { return std::format("Voxelia {}", kVersion); }},
		{"seed", "", "/seed", "Donne la graine du monde.", G, kBuilders, false, false, [](Ctx &c) { return std::format("graine : {}", c.game.World().Config().seed); }},
		{"clear", "cls", "/clear", "Vide le terminal (aussi : Ctrl+L).", G, kEveryone, false, false,
		 [](Ctx &c) {
			 c.game.ClearConsole();
			 return std::string();
		 }},
		{"perm", "permission permissions auth", "/perm list|allow|deny|min|enable|disable|reset [commande] [rôle]", "Règle qui peut utiliser une commande, ou l'active et la désactive.",
		 "Serveur", kAdmins, false, false, Perm},
		{"cheats", "triche", "/cheats [on | off]", "Active ou coupe toutes les commandes de triche.", "Serveur", kAdmins, false, false, Cheats},
		{"me", "", "/me action", "Raconte une action : « * Nom saute de joie ».", D, kEveryone, false, false, Me},
		{"msg", "tell w mp", "/msg joueur message", "Écrit un message privé.", D, kEveryone, false, true, Msg},
		{"reply", "r", "/reply message", "Répond au dernier message privé.", D, kEveryone, false, true, Reply},
		{"afk", "absent", "/afk", "Signale ton absence, ou ton retour.", D, kEveryone, false, true, Afk},
		{"say", "annonce", "/say message", "Annonce un message à tous.", D, kDevelopers, false, false,
		 [](Ctx &c) {
			 if (c.rest.empty())
				 return Usage(c);
			 c.game.Tell({}, std::format("[{}] {}", c.name, c.rest), sdl3::Rgba(255, 210, 120));
			 return std::string();
		 }},
		{"rules", "regles", "/rules", "Affiche les règles du serveur.", G, kEveryone, false, true, [](Ctx &c) { return Server(c, ServerControl::Op::GetProperty, {"rules"}); }},
		{"motd", "accueil", "/motd", "Affiche le message d'accueil.", G, kEveryone, false, true, [](Ctx &c) { return Server(c, ServerControl::Op::GetProperty, {"motd"}); }},
		{"staff", "admins", "/staff", "Montre les administrateurs et développeurs présents.", G, kEveryone, false, true,
		 [](Ctx &c) {
			 std::string s;
			 for (const PlayerRef &p : c.game.Players())
				 if (p.role >= Role::Developer)
					 s += std::format("\n  {}   {}", p.name, RoleLabel(p.role));
			 return s.empty() ? std::string("aucun responsable n'est présent") : "responsables présents :" + s;
		 }},
		{"ping", "", "/ping", "Vérifie que le serveur répond.", G, kEveryone, false, false, [](Ctx &) { return std::string("pong"); }},
	});
}

} // namespace voxelia::commands
