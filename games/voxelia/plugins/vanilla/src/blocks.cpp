// Casse des blocs : éclats, butin au sol, miettes pendant le minage.
//
// Le moteur casse le bloc et prévient (block_hit, block_broken) ; le reste se règle par monde :
//   vanilla:break_particles  nombre, taille, vitesse et durée des éclats
//   vanilla:block_drops      le bloc tombe en petit cube à ramasser (ou va droit dans l'inventaire)
#include "vanilla.hpp"

namespace vanilla {

namespace {

double Chip(std::string_view key, double def) { return features::Num("vanilla:break_particles", key, def); }
bool DropRule(std::string_view key) { return features::Flag("vanilla:block_drops", key, false); }

struct Loot {
	std::string item;
	int count = 1;
};

/// Une entrée de « drops » : « objet », [objet, n] ou {item, count, chance}.
std::optional<Loot> Roll(const Value &rule) {
	if (rule.IsString())
		return Loot{std::string(rule.AsString())};
	if (rule.IsList())
		return Loot{std::string(rule[0].AsString()), rule[1].AsInt(1)};
	return Random() < rule.Num("chance", 1) ? std::optional(Loot{rule.Str("item"), rule.Int("count", 1)}) : std::nullopt;
}

/// Butin d'un bloc : « drops » de sa définition, sinon le bloc lui-même ; étiquette « no_drop » : rien.
std::vector<Loot> LootOf(std::string_view block, const std::string &item) {
	const Value def = BlockDef(block);
	if (def["tags"].Contains("no_drop"))
		return {};
	const Value &rule = def["gameplay"]["drops"];
	if (!rule)
		return {{item}};
	std::vector<Loot> out;
	auto add = [&](const Value &r) {
		if (auto loot = Roll(r))
			out.push_back(std::move(*loot));
	};
	if (rule.IsList())
		std::ranges::for_each(rule.Items(), add);
	else
		add(rule);
	return out;
}

} // namespace

void RegisterBlocks() {
	voxel::On("block_hit", [](const Event &ev) {
		if (features::Enabled("vanilla:break_particles"))
			world::Particles(ev.At(), ev.Str("block"), {.count = Floor(Chip("hitCount", 4)), .speed = Chip("speed", 1.6) * 0.8, .size = Chip("size", 0.11) * 0.8, .life = Chip("life", 0.8) * 0.7});
	});

	voxel::On("block_broken", [](const Event &ev) {
		const std::string block = ev.Str("block");
		if (features::Enabled("vanilla:break_particles"))
			world::Particles(ev.At(), block, {.count = Floor(Chip("count", 36)), .speed = Chip("speed", 1.6), .size = Chip("size", 0.11), .life = Chip("life", 0.8)});
		if (!features::Enabled("vanilla:block_drops") || (player::Creative() && !DropRule("creative")))
			return;
		const Entity actor = ev.Ent("actor");
		for (const Loot &l : LootOf(block, ev.Str("item"))) {
			if (actor && DropRule("toInventory"))
				entity::Give(actor, l.item, l.count);
			else
				world::Drop(l.item, l.count, ev.At().Center() - Vec3{0, 0.1, 0});
		}
	});
}

} // namespace vanilla
