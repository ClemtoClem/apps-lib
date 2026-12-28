// Objets utilisables (« onUse » des définitions JSON) et outils agricoles.
#include <utility>

#include "vanilla.hpp"

namespace vanilla {

namespace {

struct Cast {
	Entity player;
	double left = 0;
};
struct Fishing {
	std::vector<Cast> casts;
};

/// Consomme un objet, sauf en créatif.
void Consume(Entity player, std::string_view item) {
	if (!game::Creative())
		entity::Take(player, item);
}

void GrowTree(Cell ground, std::string_view tree) {
	world::Structure(tree, ground.x, ground.y + 1, ground.z);
	game::Sound("teleport", ground.Center());
}

/// Arc : tire une flèche.
void UseBow(const Event &ev) {
	const Entity player = ev.Ent("player");
	if (!game::Creative() && entity::CountOf(player, "vanilla:arrow") < 1)
		return game::Say(i18n::Msg("plugin.vanilla.msg.bow.no_arrow"));
	Consume(player, "vanilla:arrow");
	const Vec3 eye = player::Eye(), f = entity::Forward(player);
	const Entity arrow = world::Spawn("vanilla:arrow_projectile", eye + f);
	if (!arrow)
		return;
	entity::SetVelocity(arrow, f * 28 + Vec3{0, 1, 0});
	entity::LookToward(arrow, f.x, f.z);
	entity::SetProp(arrow, "owner", player);
	entity::SetProp(arrow, "damage", 6);
	entity::SetProp(arrow, "age", 0);
	game::Sound("bow", eye);
}

/// Briquet : allume la TNT visée, une citrouille-lanterne, ou met le feu devant la face visée.
void UseFlintAndSteel(const Event &ev) {
	const auto hit = Aim(ev.Ent("player"), 5);
	if (!hit)
		return;
	if (hit->name == "vanilla:tnt")
		return IgniteTnt(hit->block);
	if (hit->name == "vanilla:carved_pumpkin") {
		world::Set(hit->block, "vanilla:jack_o_lantern", world::Param(hit->block));
	} else if (world::Get(hit->before) == "vanilla:air") {
		world::Set(hit->before, "vanilla:fire"); // la suite : fire.cpp
		world::ScheduleTick(hit->before, 0.5);
	}
	game::Sound("cook", hit->block.Center());
}

/// Canne à pêche : face à l'eau, un poisson après une courte attente.
void UseFishingRod(const Event &ev) {
	const auto hit = Aim(ev.Ent("player"), 12);
	if (!hit || (hit->name != "vanilla:water" && hit->name != "vanilla:hot_spring_water"))
		return game::Say(i18n::Msg("plugin.vanilla.msg.fishing.aim"));
	game::Sound("splash", hit->block.Center());
	State<Fishing>().casts.push_back({ev.Ent("player"), 2 + Random() * 4});
	game::Say(i18n::Msg("plugin.vanilla.msg.fishing.cast"));
}

void PullFish(Entity player) {
	const double r = Random();
	const std::string_view fish = r > 0.96 ? "vanilla:nautilus_shell" : r > 0.88 ? "vanilla:tropical_fish" : r > 0.6 ? "vanilla:salmon" : "vanilla:cod";
	entity::Give(player, fish);
	entity::AddXp(player, 2);
	game::Say(player, i18n::Msg("plugin.vanilla.msg.fishing.catch", ItemMessage(fish)));
}

/// Graine magique : fait pousser un arbre fabuleux là où l'on vise.
void UseMagicSeed(const Event &ev) {
	static constexpr std::string_view kTrees[] = {"magic_tree", "ethereal_tree", "sacred_oak_tree", "jacaranda_tree", "flowering_tree"};
	if (const auto hit = Aim(ev.Ent("player"), 8)) {
		GrowTree(hit->block, RandomOf(kTrees));
		Consume(ev.Ent("player"), "vanilla:magic_seed");
	}
}

/// Houe : terre labourée.
bool Till(const Event &ev) {
	const std::string block = ev.Str("block");
	const Cell at = ev.At();
	if ((block != "vanilla:grass" && block != "vanilla:dirt" && block != "vanilla:grass_path" && block != "vanilla:coarse_dirt" && block != "vanilla:podzol") || world::Get(at + Cell{0, 1, 0}) != "vanilla:air")
		return true;
	world::Set(at, "vanilla:farmland");
	game::Sound("gravel_place", at.Center());
	return false;
}

/// Poudre d'os : la plante pousse tout de suite (« simulation.randomTick »).
bool Fertilize(const Event &ev) {
	const Cell at = ev.At();
	const Value tick = BlockDef(ev.Str("block"))["simulation"]["randomTick"];
	if (!tick)
		return true;
	if (tick["replaceWith"])
		world::Set(at, tick.Str("replaceWith"));
	if (tick["structure"]) {
		world::Set(at, "vanilla:air");
		world::Structure(tick.Str("structure"), at.x, at.y, at.z);
	}
	Consume(ev.Ent("actor"), "vanilla:bone_meal");
	game::Sound("leaves_place", at.Center());
	return false;
}

} // namespace

void RegisterItems() {
	voxel::Function("use_bow", UseBow);
	voxel::Function("use_flint_and_steel", UseFlintAndSteel);
	voxel::Function("use_fishing_rod", UseFishingRod);
	voxel::Function("use_magic_seed", UseMagicSeed);
	voxel::Function("use_magic_wand", [](const Event &ev) {
		if (const auto hit = Aim(ev.Ent("player"), 30))
			GrowTree(hit->block, "oak_tree");
	});
	voxel::Function("use_xp_bottle", [](const Event &ev) {
		entity::Take(ev.Ent("player"), "vanilla:experience_bottle");
		entity::AddXp(ev.Ent("player"), 8 + RandomInt(8));
	});
	voxel::Function("use_knowledge_book", [](const Event &ev) {
		entity::Take(ev.Ent("player"), "vanilla:book_of_knowledge");
		entity::AddXp(ev.Ent("player"), 40);
		game::Say(i18n::Msg("plugin.vanilla.msg.book.learned"));
	});

	voxel::System("fishing", [](double dt) {
		for (Cast c : std::exchange(State<Fishing>().casts, {})) {
			c.left -= dt;
			if (c.left > 0)
				State<Fishing>().casts.push_back(c);
			else if (entity::Exists(c.player))
				PullFish(c.player);
		}
	});

	voxel::On("block_use", [](const Event &ev) {
		const std::string held = entity::Held(ev.Ent("actor"));
		if (held.ends_with("_hoe"))
			return Till(ev);
		return held != "vanilla:bone_meal" || Fertilize(ev);
	});
}

} // namespace vanilla
