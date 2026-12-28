// Dimension fragmentée : blocs et ruines qui changent d'époque, anomalies, coffres-forts temporels
// (passé → clé → présent), Chronophage.
#include "dimensions.hpp"

namespace vanilla {

namespace {

/// Le même bloc à l'époque suivante (vide : il ne change pas).
std::string_view NextAge(std::string_view block) {
	static constexpr std::pair<std::string_view, std::string_view> kAges[] = {{"vanilla:chrono_stone_present", "vanilla:chrono_stone_past"},
																			  {"vanilla:chrono_stone_past", "vanilla:chrono_stone_future"},
																			  {"vanilla:chrono_stone_future", "vanilla:chrono_stone_present"},
																			  {"vanilla:ruined_wall", "vanilla:restored_wall"},
																			  {"vanilla:restored_wall", "vanilla:ruined_wall"}};
	for (const auto &[from, to] : kAges)
		if (from == block)
			return to;
	return {};
}

/// Bâton chronique : fait changer un bloc d'époque.
bool ChangeAge(Cell at, std::string_view block) {
	if (block == "vanilla:time_vault") { // tel qu'il était dans le passé — pour un temps
		Vanish(at, 60, "vanilla:time_vault_past");
		game::Say(i18n::Msg("plugin.vanilla.msg.vault.restored"));
	} else if (const auto next = NextAge(block); !next.empty()) {
		world::Set(at, next);
	} else {
		return false;
	}
	game::Sound("teleport", at.Center());
	return true;
}

/// Coffre-fort du passé : la clé y est encore, une fois.
void SearchPastVault(Entity actor, Cell at) {
	const std::string key = std::format("vault_{}_{}_{}", at.x, at.y, at.z);
	if (world::Data(key).Truthy())
		return game::Say(i18n::Msg("plugin.vanilla.msg.vault.past_empty"));
	world::SetData(key, true);
	entity::Give(actor, "vanilla:temporal_key");
	game::Say(i18n::Msg("plugin.vanilla.msg.vault.key"));
}

void OpenVault(Entity actor, Cell at) {
	static constexpr std::pair<std::string_view, int> kLoot[] = {{"vanilla:diamond", 2}, {"vanilla:time_fragment", 3}, {"vanilla:emerald", 4}, {"vanilla:gold_ingot", 6}};
	if (entity::Held(actor) != "vanilla:temporal_key")
		return game::Say(i18n::Msg("plugin.vanilla.msg.vault.sealed"));
	entity::Take(actor, "vanilla:temporal_key");
	world::Set(at, "vanilla:time_vault_open");
	for (const auto &[item, count] : kLoot)
		world::Drop(item, count, {at.x + 0.5, at.y + 1.2, at.z + 0.5});
	game::Sound("chest_open", at.Center());
	game::Say(i18n::Msg("plugin.vanilla.msg.vault.opened"));
}

/// Fragment temporel : répare les ruines alentour (leur forme passée).
void RepairRuins(Entity player) {
	const Vec3 p = entity::Pos(player);
	const Cell at = CellOf(p);
	const int fixed = world::Replace(at - Cell{5, 3, 5}, at + Cell{5, 5, 5}, "vanilla:ruined_wall", "vanilla:restored_wall");
	if (fixed == 0)
		return game::Say(i18n::Msg("plugin.vanilla.msg.chrono.no_ruin"));
	if (!Untouchable())
		entity::Take(player, "vanilla:time_fragment");
	game::Sound("level_up", p);
	game::Say(i18n::Msg("plugin.vanilla.msg.chrono.restored", fixed));
}

/// Chronophage : fait disparaître des pans de l'arène autour de sa cible pour quelques secondes.
bool Aging(Entity e, const Value &, double dt) {
	if (!PowerReady(e, "aging", 5, dt))
		return false;
	const Entity target = entity::NearestPlayer(e, 40);
	if (!target)
		return false;
	const Cell under = CellOf(entity::Pos(target)) - Cell{0, 1, 0};
	bool gone = false;
	for (int dx = -4; dx <= 4; ++dx)
		for (int dz = -4; dz <= 4; ++dz)
			if (dx * dx + dz * dz > 2 && Random() < 0.35)
				gone = Vanish(under + Cell{dx, 0, dz}, 4, "vanilla:air") || gone;
	if (gone)
		game::Say(target, i18n::Msg("plugin.vanilla.msg.boss.chronophage_devours"));
	entity::Effect(target, "slowness", 3, 2);
	return false;
}

} // namespace

void RegisterFragmented() {
	voxel::On("block_use", [](const Event &ev) {
		const std::string block = ev.Str("block");
		const Entity actor = ev.Ent("actor");
		if (entity::Held(actor) == "vanilla:chrono_staff" && ChangeAge(ev.At(), block))
			return false;
		if (block == "vanilla:time_vault_past")
			SearchPastVault(actor, ev.At());
		else if (block == "vanilla:time_vault" || block == "vanilla:sealed_chest")
			OpenVault(actor, ev.At());
		else
			return true;
		return false;
	});

	voxel::On("item_use", [](const Event &ev) {
		if (ev.Str("item") != "vanilla:time_fragment")
			return true;
		RepairRuins(ev.Ent("actor"));
		return false;
	});

	// Anomalies : le temps y va plus vite, moins vite, ou s'arrête (« anomaly » du bloc).
	voxel::On("entity_touch_block", [](const Event &ev) {
		if (const Value anomaly = BlockDef(ev.Str("block"))["anomaly"])
			entity::Effect(ev.Ent("e"), anomaly.Str("effect"), anomaly.Num("seconds", 5), anomaly.Int("level", 1));
	});

	voxel::Behavior("chronophage_aging", Aging);
	OnBossDeath("vanilla:chronophage", i18n::Msg("plugin.vanilla.msg.boss.chronophage_dead"));
}

} // namespace vanilla
