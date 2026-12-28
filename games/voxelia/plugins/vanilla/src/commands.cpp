// Commandes de console : point de retour, maisonnette, cuisson sans four, voyage entre dimensions.
#include "vanilla.hpp"

namespace vanilla {

namespace {

template <typename F> void Command(std::string_view name, voxel::CommandOptions options, F fn) {
	voxel::Command(name, i18n::Msg(std::format("plugin.vanilla.command.{}.usage", name)), i18n::Msg(std::format("plugin.vanilla.command.{}.description", name)), std::move(options), std::move(fn));
}

/// Cuisson : recettes « cooking » du contenu, un charbon par cuisson.
std::string Cook(Entity sender, const Args &args) {
	if (args.empty())
		return i18n::Msg("plugin.vanilla.msg.cook.usage");
	const Value recipe = content::Get("recipe", args[0]);
	if (recipe.Str("kind") != "cooking")
		return i18n::Msg("plugin.vanilla.msg.cook.not_a_recipe", args[0]);
	const int times = args.size() > 1 ? Floor(ToNumber(args[1]).value_or(1)) : 1;
	const std::string ingredient = Qualify(recipe["ingredients"][0].AsString(), "vanilla"), result = Qualify(recipe.Str("result"), "vanilla");
	int made = 0;
	for (; made < times && entity::CountOf(sender, ingredient) >= 1 && entity::CountOf(sender, "vanilla:coal") >= 1; ++made) {
		entity::Take(sender, ingredient);
		entity::Take(sender, "vanilla:coal");
		entity::Give(sender, result);
	}
	return made == 0 ? i18n::Msg("plugin.vanilla.msg.cook.missing") : i18n::Msg("plugin.vanilla.msg.cook.done", made, ItemMessage(result));
}

} // namespace

void RegisterCommands() {
	Command("sethome", {}, [](Entity sender, const Args &) {
		const Vec3 p = entity::Pos(sender);
		entity::SetProp(sender, "home", List{p.x, p.y, p.z});
		return i18n::Msg("plugin.vanilla.msg.home.saved");
	});
	Command("home", {}, [](Entity sender, const Args &) {
		const Value home = entity::Prop(sender, "home");
		if (!home)
			return i18n::Msg("plugin.vanilla.msg.home.none");
		entity::SetPos(sender, {home[0].AsNumber(), home[1].AsNumber(), home[2].AsNumber()});
		return i18n::Msg("plugin.vanilla.msg.home.back");
	});
	Command("house", {.roles = "creative", .cheat = true}, [](Entity sender, const Args &) {
		const Vec3 at = entity::Pos(sender), f = entity::Forward(sender);
		world::Structure("house", Floor(at.x + f.x * 6), at.Y(), Floor(at.z + f.z * 6));
		return i18n::Msg("plugin.vanilla.msg.house.built");
	});
	Command("cook", {}, Cook);

	// /dimension [nom] : sans nom, la liste.
	Command("dimension", {.roles = "creative", .cheat = true}, [](Entity, const Args &args) {
		if (args.empty())
			return i18n::Msg("plugin.vanilla.msg.dimension.list", " " + Join(content::Ids("dimension"), " "));
		const std::string id = Qualify(args[0], "vanilla");
		return i18n::Msg(player::Travel(id) ? "plugin.vanilla.msg.dimension.travel" : "plugin.vanilla.msg.dimension.unknown", id);
	});
}

} // namespace vanilla
