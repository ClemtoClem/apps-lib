// Commandes d'administration d'un serveur.
#include "helpers.hpp"

namespace voxelia::commands {

namespace {
using Op = ServerControl::Op;

/// Passe les mots de la commande tels quels.
template <Op op> std::string Pass(Ctx &c) { return Server(c, op, c.args); }
template <Op op, size_t need> std::string Need(Ctx &c) { return c.args.size() < need ? Usage(c) : Server(c, op, c.args); }
/// Premier mot à part, le reste en un seul texte (raison).
template <Op op> std::string Reason(Ctx &c) { return c.args.empty() ? Usage(c) : Server(c, op, {c.Arg(0), c.From(1)}); }

std::string TempBan(Ctx &c) {
	if (c.args.size() < 2)
		return Usage(c);
	// 30s, 10m, 2h, 7d
	const std::string t = c.Arg(1);
	double minutes = std::strtod(t.c_str(), nullptr);
	if (t.ends_with('s'))
		minutes /= 60.0;
	else if (t.ends_with('h'))
		minutes *= 60.0;
	else if (t.ends_with('d') || t.ends_with('j'))
		minutes *= 1440.0;
	return Server(c, Op::Ban, {c.Arg(0), c.From(2), std::format("{}", minutes)});
}

std::string SetRole(Ctx &c) {
	const std::string role = c.label == "op" ? "admin" : c.label == "deop" ? "survival" : c.Arg(1);
	if (c.args.empty() || !ParseRole(role))
		return "usage : /setrole joueur visitor|survival|creative|developer|admin";
	return Server(c, Op::SetRole, {c.Arg(0), role});
}

std::string Whitelist(Ctx &c) {
	const std::string op = c.Arg(0, "list");
	if (op == "on" || op == "off")
		return Server(c, op == "on" ? Op::WhitelistOn : Op::WhitelistOff, {});
	if (op == "add" || op == "remove")
		return c.args.size() < 2 ? Usage(c) : Server(c, op == "add" ? Op::WhitelistAdd : Op::WhitelistRemove, {c.Arg(1)});
	return Server(c, Op::WhitelistList, {});
}

std::string Property(Ctx &c) {
	if (c.args.empty())
		return Server(c, Op::Properties, {});
	if (c.args.size() == 1)
		return Server(c, Op::GetProperty, {c.Arg(0)});
	return Server(c, Op::SetProperty, {c.Arg(0), c.From(1)});
}

} // namespace

void AddServer(std::vector<CommandDef> &out) {
	const std::string_view M = "Modération", S = "Serveur";
	out.insert(out.end(), {
		{"kick", "expulser", "/kick joueur [raison]", "Expulse un joueur (il peut revenir).", M, kAdmins, false, true, Reason<Op::Kick>},
		{"kickall", "", "/kickall [raison]", "Expulse tous les joueurs sauf toi.", M, kAdmins, false, true, [](Ctx &c) { return Server(c, Op::KickAll, {c.rest}); }},
		{"ban", "bannir", "/ban joueur [raison]", "Interdit l'accès à un joueur.", M, kAdmins, false, true, Reason<Op::Ban>},
		{"tempban", "xtempban", "/tempban joueur durée [raison]", "Interdit l'accès un moment : 30m, 2h, 7j.", M, kAdmins, false, true, TempBan},
		{"banip", "ban-ip", "/banip adresse|joueur [raison]", "Interdit l'accès à une adresse.", M, kAdmins, false, true, Reason<Op::BanIp>},
		{"pardon", "unban", "/pardon joueur", "Lève une interdiction.", M, kAdmins, false, true, Need<Op::Pardon, 1>},
		{"pardonip", "pardon-ip unbanip", "/pardonip adresse", "Lève l'interdiction d'une adresse.", M, kAdmins, false, true, Need<Op::PardonIp, 1>},
		{"banlist", "bans", "/banlist", "Liste les joueurs et adresses interdits.", M, kAdmins, false, true, Pass<Op::BanList>},
		{"mute", "", "/mute joueur [minutes]", "Empêche un joueur d'écrire.", M, kAdmins, false, true, Need<Op::Mute, 1>},
		{"unmute", "", "/unmute joueur", "Le laisse écrire de nouveau.", M, kAdmins, false, true, Need<Op::Unmute, 1>},
		{"whitelist", "wl", "/whitelist on|off|add|remove|list [joueur]", "Réserve le serveur à une liste de joueurs.", M, kAdmins, false, true, Whitelist},
		{"setrole", "op deop rank", "/setrole joueur rôle   (ou /op, /deop)", "Donne un rôle à un joueur.", M, kAdmins, false, true, SetRole},
		{"accounts", "comptes", "/accounts", "Liste les comptes connus du serveur.", M, kAdmins, false, true, Pass<Op::Accounts>},
		{"history", "", "/history [nombre]", "Montre les dernières actions d'administration.", M, kAdmins, false, true, Pass<Op::History>},
		{"rolepassword", "", "/rolepassword rôle [mot de passe]", "Fixe le mot de passe d'un rôle (vide : le retire).", S, kAdmins, false, true, Need<Op::RolePassword, 1>},
		{"password", "passwd", "/password nouveau", "Change ton mot de passe.", "Général", kEveryone, false, true,
		 [](Ctx &c) { return c.args.empty() ? Usage(c) : Server(c, Op::SetPassword, {c.name, c.Arg(0)}); }},
		{"setpassword", "", "/setpassword joueur mot", "Change le mot de passe d'un joueur.", M, kAdmins, false, true, Need<Op::SetPassword, 2>},
		{"stop", "shutdown", "/stop [secondes] [raison]", "Arrête le serveur, avec un compte à rebours.", S, kAdmins, false, true, Pass<Op::Stop>},
		{"restart", "", "/restart [secondes]", "Redémarre le serveur.", S, kAdmins, false, true, Pass<Op::Restart>},
		{"cancelstop", "", "/cancelstop", "Annule l'arrêt prévu.", S, kAdmins, false, true, Pass<Op::CancelStop>},
		{"backup", "sauvegarde", "/backup [nom]", "Fait une sauvegarde du monde.", S, kAdmins, false, true, Pass<Op::Backup>},
		{"backups", "", "/backups", "Liste les sauvegardes.", S, kAdmins, false, true, Pass<Op::Backups>},
		{"property", "set config", "/property [nom] [valeur]", "Lit ou change un réglage du serveur.", S, kAdmins, false, true, Property},
		{"serverinfo", "tps uptime", "/serverinfo", "Montre l'état du serveur : vitesse, mémoire, joueurs.", S, kEveryone, false, true, Pass<Op::Stats>},
		{"save", "save-all saveall", "/save", "Enregistre le monde.", S, kAdmins, false, false,
		 [](Ctx &c) {
			 if (c.game.Control())
				 return Server(c, Op::Save, {});
			 c.game.Save();
			 return std::string("monde enregistré");
		 }},
	});
}

} // namespace voxelia::commands
