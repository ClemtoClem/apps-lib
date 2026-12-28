// Apparences du joueur : images du dossier textures/skins (64×32 ou 64×64), trouvées toutes seules par le moteur ;
// un plugin peut en déclarer d'autres avec `voxel::Skin`. Celle du joueur est enregistrée avec lui.
#include "vanilla.hpp"

namespace vanilla {

namespace {

std::vector<std::string> Featured() { return Strings(content::Config("skins.featured")); }

/// « 42 » → vanilla:skins/skin.42 ; « prince » → vanilla:skins/skin_prince ; « steve » → vanilla:entities/steve.
std::string SkinId(const std::string &name) {
	if (name.contains(':'))
		return name;
	if (name == "steve" || name == "alex")
		return "vanilla:entities/" + name;
	const bool numeric = !name.empty() && name.find_first_not_of("0123456789") == std::string::npos;
	return (numeric ? "vanilla:skins/skin." : "vanilla:skins/skin_") + name;
}

} // namespace

void RegisterSkins() {
	voxel::Command("skin", i18n::Msg("plugin.vanilla.command.skin.usage"), i18n::Msg("plugin.vanilla.command.skin.description"), {}, [](Entity sender, const Args &args) {
		if (args.empty())
			return i18n::Msg("plugin.vanilla.msg.skin.list", Join(Featured(), ", "));
		const std::string id = SkinId(args[0]);
		return entity::SetSkin(sender, id) ? i18n::Msg("plugin.vanilla.msg.skin.current", id) : i18n::Msg("plugin.vanilla.msg.skin.unsupported");
	});

	voxel::Command("skinnext", i18n::Msg("plugin.vanilla.command.skinnext.usage"), i18n::Msg("plugin.vanilla.command.skinnext.description"), {}, [](Entity sender, const Args &) {
		const auto skins = Featured();
		if (skins.empty())
			return i18n::Msg("plugin.vanilla.msg.skin.unsupported");
		const auto it = std::ranges::find(skins, entity::Skin(sender));
		const std::string &next = it == skins.end() || it + 1 == skins.end() ? skins.front() : it[1];
		entity::SetSkin(sender, next);
		return i18n::Msg("plugin.vanilla.msg.skin.current", next);
	});
}

} // namespace vanilla
