// Équipements (config.json, « arena.kits ») : {"id", "name": clé i18n, "items": {objet: nombre}, "armor": [objets]}.
#include "arena.hpp"

namespace arena {

namespace {

constexpr std::string_view kForm = "arena:kits";

Value KitOf(const Fighter &f) {
	const Value kits = content::Config("arena.kits");
	for (const Value &k : kits.Items())
		if (k.Str("id") == f.kit)
			return k;
	return kits[0];
}

std::string Choose(Entity p, std::string_view id) {
	Fighter *f = Find(p);
	if (!f)
		return i18n::Msg("plugin.arena.msg.not_here");
	const Value kits = content::Config("arena.kits");
	for (const Value &k : kits.Items())
		if (k.Str("id") == id) {
			f->kit = std::string(id);
			return i18n::Msg(State<Match>().phase == Phase::Fighting ? "plugin.arena.msg.kit.next" : "plugin.arena.msg.kit", i18n::Text(k.Str("name")));
		}
	return i18n::Msg("plugin.arena.msg.kit.unknown", id);
}

} // namespace

void Equip(Fighter &f) {
	const Value kit = KitOf(f);
	entity::SetInventory(f.entity);
	for (const auto &[item, count] : kit["items"].Entries())
		(void)entity::Give(f.entity, item, count.AsInt(1));
	for (const Value &piece : kit["armor"].Items()) {
		(void)entity::Give(f.entity, piece.AsString());
		(void)entity::Equip(f.entity, piece.AsString());
	}
}

void OpenKits(Entity p) {
	const Value kits = content::Config("arena.kits");
	List buttons;
	for (const Value &k : kits.Items())
		buttons.emplace_back(Map{{"id", k.Str("id")}, {"label", i18n::Text(k.Str("name"))}});
	game::OpenUi(p, "form", {{"id", kForm}, {"title", i18n::Msg("plugin.arena.form.title")},
							 {"fields", List{Map{{"id", "_help"}, {"type", "label"}, {"text", i18n::Msg("plugin.arena.form.help")}}}}, {"buttons", std::move(buttons)}});
}

void RegisterKits() {
	voxel::On("form_submit", [](const Event &ev) {
		if (ev.Str("form") == kForm)
			game::Say(ev.Ent("player"), Choose(ev.Ent("player"), ev["v"].Str("_button")));
	});
	voxel::Command("kit", i18n::Msg("plugin.arena.command.kit.usage"), i18n::Msg("plugin.arena.command.kit.description"), {}, [](Entity p, const Args &args) {
		if (!args.empty())
			return Choose(p, args[0]);
		OpenKits(p);
		return std::string();
	});
}

} // namespace arena
