// Défis : des objets à réunir, une récompense, une seule fois par île.
//
//   "challenges": [{"id": …, "title": clé i18n, "need": {objet: nombre}, "reward": {objet: nombre}, "plugin": facultatif}]
#include "skyblock.hpp"

namespace skyblock {

namespace {

constexpr std::string_view kForm = "skyblock:challenges";

/// « 16 × Planches, 4 × Verre », dans la langue du lecteur.
std::string Describe(const Value &items) {
	std::string out;
	for (const auto &[item, count] : items.Entries()) {
		const std::string_view kind = content::Get("item", item) ? "item" : "block";
		out += std::format("{}{} × {}", out.empty() ? "" : ", ", count.AsInt(), content::Text(kind, item));
	}
	return out;
}

bool Done(const Island &i, const Value &c) { return std::ranges::contains(i.done, c.Str("id")); }
bool Ready(Entity p, const Value &c) {
	return std::ranges::all_of(c["need"].Entries(), [&](const auto &n) { return entity::CountOf(p, n.first) >= n.second.AsInt(); });
}

void Open(Entity p, const Island &i) {
	const Value all = content::Config("skyblock.challenges");
	List fields, buttons;
	for (const Value &c : all.Items()) {
		if (!Offered(c))
			continue;
		const std::string id = c.Str("id"), title = i18n::Text(c.Str("title"));
		const std::string text = Done(i, c) ? i18n::Msg("plugin.skyblock.form.done", title) : i18n::Msg("plugin.skyblock.form.challenge", title, Describe(c["need"]), Describe(c["reward"]));
		fields.emplace_back(Map{{"id", id}, {"type", "label"}, {"text", text}});
		if (!Done(i, c) && Ready(p, c))
			buttons.emplace_back(Map{{"id", id}, {"label", title}});
	}
	if (buttons.empty())
		fields.emplace_back(Map{{"id", "_none"}, {"type", "label"}, {"text", i18n::Msg("plugin.skyblock.form.none_ready")}});
	game::OpenUi(p, "form", {{"id", kForm}, {"title", i18n::Msg("plugin.skyblock.form.title")}, {"fields", std::move(fields)}, {"buttons", std::move(buttons)}});
}

void Complete(Entity p, std::string_view id) {
	Island *mine = Of(entity::PlayerName(p));
	if (!mine)
		return;
	const Value all = content::Config("skyblock.challenges");
	for (const Value &c : all.Items()) {
		if (c.Str("id") != id || !Offered(c) || Done(*mine, c))
			continue;
		if (!Ready(p, c)) // le formulaire a pu rester ouvert pendant que l'inventaire changeait
			return game::Say(p, i18n::Msg("plugin.skyblock.msg.missing", Describe(c["need"])));
		for (const auto &[item, count] : c["need"].Entries())
			(void)entity::Take(p, item, count.AsInt());
		for (const auto &[item, count] : c["reward"].Entries())
			if (const int kept = entity::Give(p, item, count.AsInt()); kept < count.AsInt()) // inventaire plein : à ses pieds
				(void)world::Drop(item, count.AsInt() - kept, entity::Pos(p));
		mine->done.push_back(std::string(id));
		SaveIslands();
		game::Title(p, i18n::Text(c.Str("title")), i18n::Msg("plugin.skyblock.msg.completed"), 3);
		game::Sound("achievement", entity::Pos(p));
		return;
	}
}

} // namespace

bool Offered(const Value &c) { return !c["plugin"] || voxel::HasPlugin(c.Str("plugin")); }

void RegisterChallenges() {
	voxel::Command("challenges", "/challenges", i18n::Msg("plugin.skyblock.command.challenges.description"), {}, [](Entity p, const Args &) {
		if (!Active())
			return i18n::Msg("plugin.skyblock.msg.other_world");
		const Island *mine = Of(entity::PlayerName(p));
		if (!mine)
			return i18n::Msg("plugin.skyblock.msg.no_island");
		Open(p, *mine);
		return std::string();
	});
	voxel::On("form_submit", [](const Event &ev) {
		if (ev.Str("form") == kForm && Active())
			Complete(ev.Ent("player"), ev["v"].Str("_button"));
	});
}

} // namespace skyblock
