// Commandes de tous les jours : aide, discussion, informations.
#include "helpers.hpp"

#include <cmath>

#include "voxelia/common.hpp"

namespace voxelia::commands {

namespace {

constexpr std::string_view kCategories[] = {"general", "chat", "player", "creative", "world", "construction", "moderation", "server", "development"};

std::string HelpEntry(const Game &g, const CommandDef &d) {
	const Permissions &p = g.Rights();
	std::string state;
	if (!p.Enabled(d.id))
		state = " " + i18n::Msg("command.help.disabled");
	else if (p.BlockedByCheats(d.id))
		state = " " + i18n::Msg("command.help.cheats_disabled");
	return std::format("\n  {}\n      {}{}", CommandUsage(d), CommandDescription(d), state);
}

/// Catégorie tapée : son id, ou son nom dans la langue courante.
bool IsCategory(std::string_view id, std::string_view typed) {
	const String want = String(std::string(typed)).ToLower();
	return want == String(std::string(id)) || want == String(i18n::Localize(CommandCategoryLabel(id))).ToLower();
}

std::string Help(Ctx &c) {
	Game &g = c.game;
	const std::string what = c.Arg(0).starts_with('/') ? c.Arg(0).substr(1) : c.Arg(0);
	const bool all = what == "all" || what == "tout";
	if (!what.empty() && !all) {
		if (const CommandDef *d = FindCommand(what)) {
			std::string out = HelpEntry(g, *d).substr(1);
			if (!d->aliases.empty())
				out += "\n      " + i18n::Msg("command.help.aliases", d->aliases);
			return out + "\n      " + i18n::Msg("command.help.roles", MaskText(g.Rights().Roles(d->id)));
		}
		if (g.PluginsHost())
			for (const auto &m : g.PluginsHost()->Commands())
				if (m.id == what)
					return std::format("  {}\n      {}\n      {}", m.usage.empty() ? "/" + m.id : m.usage, m.description, i18n::Msg("command.help.roles", MaskText(g.Rights().Roles(m.id))));
		// Une catégorie ?
		for (const std::string_view cat : kCategories) {
			if (!IsCategory(cat, what))
				continue;
			std::string list;
			for (const CommandDef &d : AllCommands())
				if (d.category == cat && g.Rights().Allowed(d.id, c.role))
					list += HelpEntry(g, d);
			if (!list.empty())
				return i18n::Msg("command.help.category", CommandCategoryLabel(cat)) + list;
		}
		return i18n::Msg("command.common.unknown", what);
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
	for (std::string_view cat : kCategories)
		if (const auto it = byCategory.find(cat); it != byCategory.end())
			out += (out.empty() ? "" : "\n\n") + i18n::Msg("command.help.game_section", CommandCategoryLabel(cat)) + it->second;
	if (g.PluginsHost()) {
		std::map<std::string, std::string> byPlugin;
		for (const auto &m : g.PluginsHost()->Commands())
			if (all || g.Rights().Allowed(m.id, c.role))
				byPlugin[m.plugin] += std::format("\n  {}\n      {}", m.usage.empty() ? "/" + m.id : m.usage, m.description.empty() ? i18n::Msg("command.help.no_description") : m.description);
		for (const auto &[plugin, list] : byPlugin) {
			const voxel::PluginInfo *info = g.GetContent().plugins.Find(plugin);
			out += "\n\n" + i18n::Msg("command.help.mod_section", info ? PluginName(*info) : plugin) + list;
		}
	}
	if (hidden)
		out += "\n\n" + i18n::Msg("command.help.hidden", hidden);
	return out + "\n" + i18n::Msg(g.Control() ? "command.help.footer_server" : "command.help.footer_local");
}

std::string List(Ctx &c) {
	const auto players = c.game.Players();
	std::string out = i18n::Msg("command.list.header", players.size());
	for (const PlayerRef &p : players)
		out += std::format("\n  {}   {}{}", p.name, RoleText(p.role), c.game.CommandMemory().afk[p.entity.Bits()] ? "   " + i18n::Msg("command.list.away") : "");
	return out;
}

std::string Msg(Ctx &c) {
	if (c.args.size() < 2)
		return Usage(c);
	const auto to = c.Targets(c.Arg(0));
	if (to.size() != 1)
		return NoPlayer(c.Arg(0));
	const std::string text = c.From(1);
	c.game.Tell(to[0].entity, i18n::Msg("command.msg.received", c.name, text), sdl3::Rgba(210, 150, 255));
	c.game.CommandMemory().lastPrivate[to[0].entity.Bits()] = c.name;
	c.game.CommandMemory().lastPrivate[c.sender.Bits()] = to[0].name;
	return i18n::Msg("command.msg.sent", to[0].name, text);
}

std::string Reply(Ctx &c) {
	const auto it = c.game.CommandMemory().lastPrivate.find(c.sender.Bits());
	if (it == c.game.CommandMemory().lastPrivate.end())
		return i18n::Msg("command.reply.nobody");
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
		return i18n::Msg("command.time.now", minutes / 60 % 24, minutes % 60);
	};
	if (what.empty() || what == "query")
		return show();
	if (!g.Rights().Allowed("settime", c.role))
		return i18n::Msg("command.time.denied");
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
		return i18n::Msg("command.weather.current", WeatherId(g.CurrentWeather()), double(g.WeatherIntensity()) * 100.0);
	const auto kind = ParseWeather(c.Arg(0));
	if (!kind)
		return i18n::Msg("command.weather.unknown", "clear, rain, snow");
	if (!g.Rights().Allowed("settime", c.role))
		return i18n::Msg("command.weather.denied");
	const float seconds = c.args.size() > 1 ? std::max(0.f, float(c.Number(1, 0))) : 0.f;
	g.SetWeather(*kind, seconds);
	return i18n::Msg("command.weather.changed", WeatherId(*kind),
					 int(seconds > 0.f ? seconds : (*kind == WeatherKind::Clear ? 0.f : float(g.GetContent().features.Number("vanilla:weather", "duration", 120)))));
}

std::string SeasonCommand(Ctx &c) {
	Game &g = c.game;
	const auto name = [&] { return i18n::Msg(std::format("game.season.{}", SeasonId(g.Season()))); };
	if (!g.SeasonsOn())
		return i18n::Msg("command.season.off");
	if (c.args.empty())
		return i18n::Msg("command.season.current", name(), int((g.SeasonDate() - float(g.Season())) * 100.f), double(g.SnowPack()));
	if (!g.Rights().Allowed("settime", c.role))
		return i18n::Msg("command.season.denied");
	float date = 0.f;
	if (const auto season = ParseSeason(c.Arg(0)))
		date = float(*season) + 0.5f; // au cœur de la saison
	else if (char *end = nullptr; (date = std::strtof(c.Arg(0).c_str(), &end), end == c.Arg(0).c_str()) || date < 0.f || date >= 4.f)
		return i18n::Msg("command.season.unknown", "spring, summer, autumn, winter");
	g.SetSeason(date);
	return i18n::Msg("command.season.changed", name());
}

std::string LookCommand(Ctx &c) {
	if (c.args.empty())
		return Usage(c);
	const float yaw = float(c.Number(0, 0)) * math::DEG2RAD;
	const float pitch = float(c.Number(1, 0)) * math::DEG2RAD;
	c.game.WithPlayer(c.sender, [&] { c.game.SetLook(yaw, pitch); }); // en réseau, le regard de qui l'écrit
	return i18n::Msg("command.look.reply", double(c.Number(0, 0)), double(c.Number(1, 0)));
}

std::string Where(Ctx &c) {
	const math::FVector3 p = c.Position();
	return i18n::Msg("command.pos.reply", Coords(p), c.game.BiomeAt(math::FastFloor(p.x), math::FastFloor(p.z)), c.game.CurrentDimension().id);
}

std::string Plugins(Ctx &c) {
	std::string out = i18n::Msg("command.plugins.header");
	for (const voxel::PluginInfo &m : c.game.GetContent().plugins.Plugins())
		if (m.enabled)
			out += std::format("\n  {}   v{}   {}", PluginName(m), m.version, i18n::Msg("command.plugins.blocks", m.blockCount));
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
	c.game.Tell({}, i18n::Msg(afk ? "command.afk.away" : "command.afk.back", c.name), sdl3::Rgba(170, 176, 188));
	return {};
}

std::string Perm(Ctx &c) {
	Permissions &p = c.game.Rights();
	const std::string op = c.Arg(0, "list"), raw = c.Arg(1);
	std::string id = raw.starts_with('/') ? raw.substr(1) : raw;
	if (const CommandDef *d = FindCommand(id))
		id = d->id;
	auto line = [&](std::string_view what) {
		return std::format("{}   {}{}   {}{}", what, i18n::Msg(p.Enabled(what) ? "command.perm.enabled" : "command.perm.disabled"),
						   p.BlockedByCheats(what) ? " " + i18n::Msg("command.perm.blocked") : "", i18n::Msg("command.perm.roles", MaskText(p.Roles(what))),
						   p.Modified(what) ? "   " + i18n::Msg("command.perm.modified") : "");
	};
	if (op == "list") {
		if (!id.empty() && p.Known(id))
			return line(id);
		std::string out = i18n::Msg("command.perm.header");
		for (const AbilityInfo &a : Abilities())
			out += "\n  " + line(a.id);
		for (const CommandDef &d : AllCommands())
			if (id.empty() || IsCategory(d.category, raw))
				out += "\n  " + line(d.id);
		if (id.empty() && c.game.PluginsHost())
			for (const auto &m : c.game.PluginsHost()->Commands())
				out += "\n  " + line(m.id);
		return out;
	}
	if (op == "reset" && (id == "all" || id == "tout")) {
		p.ResetAll();
		(void)p.Save();
		return i18n::Msg("command.perm.reset_all");
	}
	if (!p.Known(id))
		return i18n::Msg("command.perm.unknown", raw);
	if (op == "enable" || op == "disable") {
		p.SetEnabled(id, op == "enable");
	} else if (op == "reset") {
		p.Reset(id);
	} else if (op == "allow" || op == "deny") {
		const auto role = ParseRole(c.Arg(2));
		if (!role)
			return i18n::Msg("command.perm.roles", "visitor, survival, creative, developer, admin");
		const RoleMask mask = p.Roles(id);
		p.SetRoles(id, op == "allow" ? RoleMask(mask | MaskOf(*role)) : RoleMask(mask & ~MaskOf(*role)));
	} else if (op == "min") { // ce rôle et les plus puissants
		const auto role = ParseRole(c.Arg(2));
		if (!role)
			return i18n::Msg("command.perm.roles", "visitor, survival, creative, developer, admin");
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
	return i18n::Msg(c.game.Rights().cheats ? "command.cheats.enabled" : "command.cheats.disabled");
}

} // namespace

void AddGeneral(std::vector<CommandDef> &out) {
	const std::string_view G = "general", D = "chat";
	out.insert(out.end(), {
		{"help", "? aide", G, kEveryone, false, false, Help},
		{"list", "players who joueurs", G, kEveryone, false, false, List},
		{"whoami", "role qui", G, kEveryone, false, false,
		 [](Ctx &c) { return i18n::Msg("command.whoami.reply", c.name, RoleText(c.role), RoleHelpText(c.role)); }},
		{"roles", "", G, kEveryone, false, false,
		 [](Ctx &) {
			 std::string s = i18n::Msg("command.roles.header");
			 for (size_t i = 0; i < kRoleCount; ++i)
				 s += "\n  " + i18n::Msg("command.roles.entry", RoleId(Role(i)), RoleText(Role(i)), RoleHelpText(Role(i)));
			 return s;
		 }},
		{"pos", "coords where position", G, kEveryone, false, false, Where},
		{"look", "regard", G, kEveryone, false, false, LookCommand},
		{"time", "heure", G, kEveryone, false, false, Time},
		{"settime", "", "world", kBuilders, true, false,
		 [](Ctx &c) {
			 c.args.insert(c.args.begin(), "set");
			 return Time(c);
		 }},
		{"weather", "meteo", "world", kBuilders, true, false, WeatherCommand},
		{"season", "saison", "world", kBuilders, true, false, SeasonCommand},
		{"plugins", "", G, kEveryone, false, false, Plugins},
		{"version", "about ver", G, kEveryone, false, false, [](Ctx &) { return std::format("Voxelia {}", kVersion); }},
		{"seed", "", G, kBuilders, false, false, [](Ctx &c) { return i18n::Msg("command.seed.reply", c.game.World().Config().seed); }},
		{"clear", "cls", G, kEveryone, false, false,
		 [](Ctx &c) {
			 c.game.ClearConsole();
			 return std::string();
		 }},
		{"perm", "permission permissions auth", "server", kAdmins, false, false, Perm},
		{"cheats", "triche", "server", kAdmins, false, false, Cheats},
		{"me", "", D, kEveryone, false, false, Me},
		{"msg", "tell w mp", D, kEveryone, false, true, Msg},
		{"reply", "r", D, kEveryone, false, true, Reply},
		{"afk", "absent", D, kEveryone, false, true, Afk},
		{"say", "annonce", D, kDevelopers, false, false,
		 [](Ctx &c) {
			 if (c.rest.empty())
				 return Usage(c);
			 c.game.Tell({}, std::format("[{}] {}", c.name, c.rest), sdl3::Rgba(255, 210, 120));
			 return std::string();
		 }},
		{"rules", "regles", G, kEveryone, false, true, [](Ctx &c) { return Server(c, ServerControl::Op::GetProperty, {"rules"}); }},
		{"motd", "accueil", G, kEveryone, false, true, [](Ctx &c) { return Server(c, ServerControl::Op::GetProperty, {"motd"}); }},
		{"staff", "admins", G, kEveryone, false, true,
		 [](Ctx &c) {
			 std::string s;
			 for (const PlayerRef &p : c.game.Players())
				 if (p.role >= Role::Developer)
					 s += std::format("\n  {}   {}", p.name, RoleText(p.role));
			 return s.empty() ? i18n::Msg("command.staff.none") : i18n::Msg("command.staff.header") + s;
		 }},
		{"ping", "", G, kEveryone, false, false, [](Ctx &) { return i18n::Msg("command.ping.reply"); }},
	});
}

} // namespace voxelia::commands
