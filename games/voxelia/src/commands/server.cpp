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
		return i18n::Msg("command.common.usage", i18n::Msg("command.setrole.syntax"));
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
	const std::string_view M = "moderation", S = "server";
	out.insert(out.end(), {
		{"kick", "expulser", M, kAdmins, false, true, Reason<Op::Kick>},
		{"kickall", "", M, kAdmins, false, true, [](Ctx &c) { return Server(c, Op::KickAll, {c.rest}); }},
		{"ban", "bannir", M, kAdmins, false, true, Reason<Op::Ban>},
		{"tempban", "xtempban", M, kAdmins, false, true, TempBan},
		{"banip", "ban-ip", M, kAdmins, false, true, Reason<Op::BanIp>},
		{"pardon", "unban", M, kAdmins, false, true, Need<Op::Pardon, 1>},
		{"pardonip", "pardon-ip unbanip", M, kAdmins, false, true, Need<Op::PardonIp, 1>},
		{"banlist", "bans", M, kAdmins, false, true, Pass<Op::BanList>},
		{"mute", "", M, kAdmins, false, true, Need<Op::Mute, 1>},
		{"unmute", "", M, kAdmins, false, true, Need<Op::Unmute, 1>},
		{"whitelist", "wl", M, kAdmins, false, true, Whitelist},
		{"setrole", "op deop rank", M, kAdmins, false, true, SetRole},
		{"accounts", "comptes", M, kAdmins, false, true, Pass<Op::Accounts>},
		{"history", "", M, kAdmins, false, true, Pass<Op::History>},
		{"rolepassword", "", S, kAdmins, false, true, Need<Op::RolePassword, 1>},
		{"password", "passwd", "general", kEveryone, false, true,
		 [](Ctx &c) { return c.args.empty() ? Usage(c) : Server(c, Op::SetPassword, {c.name, c.Arg(0)}); }},
		{"setpassword", "", M, kAdmins, false, true, Need<Op::SetPassword, 2>},
		{"stop", "shutdown", S, kAdmins, false, true, Pass<Op::Stop>},
		{"restart", "", S, kAdmins, false, true, Pass<Op::Restart>},
		{"cancelstop", "", S, kAdmins, false, true, Pass<Op::CancelStop>},
		{"backup", "sauvegarde", S, kAdmins, false, true, Pass<Op::Backup>},
		{"backups", "", S, kAdmins, false, true, Pass<Op::Backups>},
		{"property", "set config", S, kAdmins, false, true, Property},
		{"serverinfo", "tps uptime", S, kEveryone, false, true, Pass<Op::Stats>},
		{"save", "save-all saveall", S, kAdmins, false, false,
		 [](Ctx &c) {
			 if (c.game.Control())
				 return Server(c, Op::Save, {});
			 c.game.Save();
			 return i18n::Msg("command.save.done");
		 }},
	});
}

} // namespace voxelia::commands
