// Journal des blocs, sanctions et commandes des modérateurs.
#include "warden_plugin.hpp"

namespace guard {

namespace {

void Note(std::string_view action, const Event &ev) {
	if (const std::string who = entity::PlayerName(ev.Ent("actor")); !who.empty())
		warden::Log(who, action, ev.Str("block"), ev.At());
}

std::string Lines(const std::vector<warden::Entry> &entries) {
	std::string out;
	for (const warden::Entry &e : entries) {
		const bool block = e.action == "place" || e.action == "break";
		out += std::format("\n{}  {}  {}  {}", e.when, e.who, i18n::Msg("plugin.warden.action." + e.action), block ? content::Text("block", e.detail) : e.detail);
	}
	return out;
}

/// À partir d'un certain nombre d'avertissements : muet, puis expulsé.
void Punish(const Event &ev) {
	const std::string name = ev.Str("name");
	const int count = ev.Int("count"), mute = voxel::Setting("warnings_mute").AsInt(3), kick = voxel::Setting("warnings_kick").AsInt(5);
	const double minutes = voxel::Setting("mute_minutes").AsNumber(10);
	for (const Entity p : entity::Players())
		if (entity::PlayerName(p) == name)
			game::Say(p, i18n::Msg("plugin.warden.msg.warned", ev.Str("reason"), count));
	if (kick > 0 && count >= kick) {
		warden::Forgive(name); // le compte repart : la sanction est donnée
		warden::Log(name, "kick", ev.Str("reason"));
		(void)voxel::After(0.5, [name] { (void)server::Kick(name, i18n::Msg("plugin.warden.msg.kicked")); }); // hors du message en cours
	} else if (mute > 0 && count >= mute) {
		warden::Log(name, "mute", ev.Str("reason"));
		(void)server::Mute(name, minutes);
	}
}

std::string Warden(Entity p, const Args &args) {
	const std::string action = args.empty() ? "log" : args[0], who = args.size() > 1 ? args[1] : "";
	if (action == "log") {
		const auto entries = warden::History(who);
		return entries.empty() ? i18n::Msg("plugin.warden.msg.log.none") : i18n::Msg("plugin.warden.msg.log") + Lines(entries);
	}
	if (action == "block") {
		const auto hit = entity::Target(p);
		if (!hit)
			return i18n::Msg("plugin.warden.msg.block.aim");
		auto entries = warden::Around(hit->block);
		if (entries.empty()) // un bloc cassé ne se vise plus : on regarde aussi la place libre devant
			entries = warden::Around(hit->before);
		return entries.empty() ? i18n::Msg("plugin.warden.msg.block.none") : i18n::Msg("plugin.warden.msg.log") + Lines(entries);
	}
	if (action == "forgive" && !who.empty()) {
		warden::Forgive(who);
		(void)server::Unmute(who);
		return i18n::Msg("plugin.warden.msg.forgiven", who);
	}
	return i18n::Msg("plugin.warden.command.warden.usage");
}

} // namespace

void RegisterBlocks() {
	voxel::On("block_placed", [](const Event &ev) { Note("place", ev); });
	voxel::On("block_broken", [](const Event &ev) { Note("break", ev); });
}

void RegisterStaff() {
	voxel::On("player_warned", Punish);
	voxel::Command("warn", i18n::Msg("plugin.warden.command.warn.usage"), i18n::Msg("plugin.warden.command.warn.description"), {.roles = "admin"}, [](Entity, const Args &args) {
		if (args.size() < 2)
			return i18n::Msg("plugin.warden.command.warn.usage");
		const int count = warden::Warn(args[0], Join(std::span(args).subspan(1), " "));
		return i18n::Msg("plugin.warden.msg.warn.done", args[0], count);
	});
	voxel::Command("warden", i18n::Msg("plugin.warden.command.warden.usage"), i18n::Msg("plugin.warden.command.warden.description"), {.roles = "admin"}, Warden);
}

} // namespace guard
