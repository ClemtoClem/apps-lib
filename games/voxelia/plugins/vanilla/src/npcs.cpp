// Personnages non joueurs : commerce et conseils, au clic droit (« onInteract » de leur définition). Les échanges
// sont décrits par « trades » : [{"give": [objet, n], "get": [objet, n]}] — ce que le joueur donne, ce qu'il reçoit.
#include "vanilla.hpp"

namespace vanilla {

namespace {

constexpr std::string_view kTradeForm = "vanilla:trade", kGuardForm = "vanilla:guard";

struct Trading {
	std::map<std::string, std::string> kinds; ///< par nom de joueur : genre du marchand
};

struct Offer {
	std::string give, get;
	int giveCount = 1, getCount = 1;
};
std::vector<Offer> OffersOf(const std::string &kind) {
	std::vector<Offer> out;
	const Value def = content::Get("entity", kind);
	for (const Value &t : def["trades"].Items())
		out.push_back({std::string(t["give"][0].AsString()), std::string(t["get"][0].AsString()), t["give"][1].AsInt(1), t["get"][1].AsInt(1)});
	return out;
}

void OpenTrade(Entity player, const std::string &kind) {
	List options, labels;
	for (const Offer &o : OffersOf(kind)) {
		options.push_back(NumberToString(static_cast<double>(options.size())));
		labels.push_back(i18n::Msg("plugin.vanilla.msg.trade.offer", o.giveCount, ItemMessage(o.give), o.getCount, ItemMessage(o.get)));
	}
	if (options.empty())
		return;
	State<Trading>().kinds[entity::PlayerName(player)] = kind;
	game::OpenUi(player, "form", {{"id", kTradeForm},
								  {"title", NameMessage("entity", kind)},
								  {"description", content::Text("entity", kind, "profession")},
								  {"submit", i18n::Msg("plugin.vanilla.msg.trade.submit")},
								  {"cancel", i18n::Msg("plugin.vanilla.msg.trade.close")},
								  {"fields", List{Map{{"id", "offer"}, {"type", "choice"}, {"label", i18n::Msg("plugin.vanilla.msg.trade.choose")}, {"options", options}, {"labels", labels}}}}});
}

/// Clic droit sur un marchand.
bool Trade(const Event &ev) {
	const Entity npc = ev.Ent("entity");
	game::Sound("villager_idle", entity::Pos(npc));
	OpenTrade(ev.Ent("player"), entity::Kind(npc));
	return false;
}

void Exchange(Entity player, const std::string &kind, size_t index) {
	const auto offers = OffersOf(kind);
	if (index >= offers.size())
		return;
	const Offer &o = offers[index];
	if (!game::Creative()) {
		if (entity::CountOf(player, o.give) < o.giveCount)
			return game::Say(player, i18n::Msg("plugin.vanilla.msg.trade.missing", o.giveCount, ItemMessage(o.give)));
		entity::Take(player, o.give, o.giveCount);
	}
	entity::Give(player, o.get, o.getCount);
	game::Say(player, i18n::Msg("plugin.vanilla.msg.trade.done", o.getCount, ItemMessage(o.get)));
}

/// Garde : conseils selon l'heure et le danger alentour.
bool TalkToGuard(const Event &ev) {
	const Vec3 p = entity::Pos(ev.Ent("entity"));
	const size_t monsters = world::Near(p, 32, "#hostile").size();
	const std::string text = monsters > 0 ? i18n::Msg("plugin.vanilla.msg.guard.monsters", monsters) : i18n::Msg(game::Night() ? "plugin.vanilla.msg.guard.night" : "plugin.vanilla.msg.guard.calm");
	game::Sound("guard_idle", p);
	game::OpenUi(ev.Ent("player"), "form", {{"id", kGuardForm},
											{"title", i18n::Msg("plugin.vanilla.msg.guard.title")},
											{"description", text},
											{"submit", i18n::Msg("plugin.vanilla.msg.guard.on_it")},
											{"cancel", i18n::Msg("plugin.vanilla.msg.guard.thanks")}});
	return false;
}

} // namespace

void RegisterNpcs() {
	voxel::Function("npc_trade", Trade);
	voxel::Function("merchant_trade", Trade); // ancien nom (mondes et plugins d'avant la refonte)
	voxel::Function("guard_talk", TalkToGuard);

	voxel::On("form_submit", [](const Event &ev) {
		if (ev.Str("form") != kTradeForm)
			return;
		const Entity player = ev.Ent("player");
		const std::string kind = State<Trading>().kinds[entity::PlayerName(player)];
		Exchange(player, kind, static_cast<size_t>(std::max(0, ev["v"].Int("offer"))));
		OpenTrade(player, kind); // la fenêtre reste ouverte pour l'échange suivant
	});
}

} // namespace vanilla
