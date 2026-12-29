// Terres sauvages : les biomes, leurs blocs et leurs structures sont dans `world/` et `blocks/`.
// Ce fichier ajoute le voyage (« /wild »), la roche au magma qui brûle et le trésor des ruines.
#include <cmath>
#include <numbers>
#include <string>
#include <string_view>

#include <voxelia/plugins/sdk.hpp>

using namespace voxelia::sdk;

namespace {

constexpr std::string_view kBiomes[] = {"coral_forest", "crystal_forest", "cursed_lands", "baobab_savanna", "forsaken_desert", "forsaken_tundra", "frosted_icesheet"};
constexpr int kFarthest = 6400;

/// Colonne entourée de son biome sur 40 blocs : on arrive dedans, pas sur sa lisière.
bool Inside(const std::string &biome, int x, int z) {
	for (const auto &[dx, dz] : {std::pair{0, 0}, {40, 0}, {-40, 0}, {0, 40}, {0, -40}})
		if (world::Biome(x + dx, z + dz) != biome)
			return false;
	return true;
}

/// Colonne la plus proche d'un biome, en cercles de plus en plus larges.
std::optional<Cell> Nearest(const std::string &biome, Vec3 from) {
	for (int r = 0; r <= kFarthest; r += 64) {
		const int steps = std::max(1, r / 16);
		for (int i = 0; i < steps; ++i) {
			const double turn = 2 * std::numbers::pi * i / steps;
			const int x = Floor(from.x + std::cos(turn) * r), z = Floor(from.z + std::sin(turn) * r);
			if (Inside(biome, x, z))
				return Cell{x, world::Climate(x, z).Int("height"), z};
		}
	}
	return std::nullopt;
}

std::string Visit(Entity sender, const Args &args) {
	std::string all;
	for (const std::string_view b : kBiomes)
		all += (all.empty() ? "" : ", ") + std::string(b);
	if (args.empty() || std::ranges::find(kBiomes, args[0]) == std::end(kBiomes))
		return i18n::Msg("plugin.wilds.msg.which", all);
	const auto found = Nearest("wilds:" + args[0], entity::Pos(sender));
	if (!found)
		return i18n::Msg("plugin.wilds.msg.none", args[0], kFarthest);
	// Le sol n'est pas encore chargé : au-dessus, puis posé dès qu'il existe.
	entity::SetPos(sender, {found->x + 0.5, found->y + 30.0, found->z + 0.5});
	auto land = [=, tries = 0](auto &again) mutable -> void {
		if (const auto top = world::Loaded(*found) ? world::Surface(found->x, found->z) : std::nullopt)
			entity::SetPos(sender, {found->x + 0.5, *top + 1.0, found->z + 0.5});
		else if (++tries < 40)
			(void)voxel::After(0.25, [again]() mutable { again(again); });
	};
	land(land);
	return i18n::Msg("plugin.wilds.msg.arrived", i18n::Msg("biome.wilds." + args[0] + ".name"), found->x, found->z);
}

void OpenRuinChest(Cell at) {
	struct Loot {
		std::string_view item;
		int most;
		double chance;
	};
	static constexpr Loot kLoot[] = {{"vanilla:gold_ingot", 4, 0.7}, {"vanilla:iron_ingot", 6, 0.8}, {"vanilla:diamond", 2, 0.25}, {"vanilla:emerald", 3, 0.3}, {"vanilla:bread", 4, 0.7}, {"wilds:crystal_block_purple", 4, 0.4}, {"wilds:pyrite_lantern", 2, 0.4}};
	world::Set(at, "vanilla:chest");
	for (const Loot &l : kLoot)
		if (Random() < l.chance)
			(void)world::Drop(l.item, 1 + RandomInt(l.most), {at.x + 0.5, at.y + 1.2, at.z + 0.5});
	game::Sound("chest_open", at.Center());
	game::Say(i18n::Msg("plugin.wilds.msg.treasure"));
}

void Init() {
	voxel::Command("wild", i18n::Msg("plugin.wilds.command.wild.usage"), i18n::Msg("plugin.wilds.command.wild.description"), {.roles = "creative"}, Visit);
	voxel::On("block_use", [](const Event &ev) {
		if (ev.Str("block") != "wilds:ruin_chest")
			return true;
		OpenRuinChest(ev.At());
		return false;
	});
	(void)voxel::Every(0.5, [] {
		const double damage = voxel::Setting("magma_damage").AsNumber(1);
		if (damage <= 0)
			return;
		for (const Entity p : entity::Players()) {
			const Vec3 at = entity::Pos(p);
			if (world::Get({Floor(at.x), Floor(at.y - 0.1), Floor(at.z)}) == "wilds:volcanic_rock_with_magma")
				entity::Damage(p, damage);
		}
	});
}

} // namespace

VOXELIA_PLUGIN(Init)
