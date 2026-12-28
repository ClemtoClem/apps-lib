// Dimension du noyau : chaleur selon la profondeur, minerais instables, machines antiques, énergie du noyau
// (donnée « energy », de 0 à 100), cavernes sans lumière, Titan magmatique.
#include "dimensions.hpp"

namespace vanilla {

namespace {

struct Timers {
	double effects = 0, energy = 0;
};

double Energy() {
	const Value v = world::Data("energy");
	return v ? v.AsNumber() : 100;
}
double AddEnergy(double amount) {
	const double energy = std::clamp(Energy() + amount, 0.0, 100.0);
	world::SetData("energy", energy);
	return energy;
}

bool HoldsLight(Entity player) {
	const std::string held = entity::Held(player);
	return !held.empty() && (content::Get("item", held).Num("light") > 0 || BlockDef(held)["graphics"].Num("light") > 0);
}

void Repair(Entity actor, Cell at) {
	if (entity::Held(actor) != "vanilla:repair_kit")
		return game::Say(i18n::Msg("plugin.vanilla.msg.machine.broken"));
	if (!Untouchable())
		entity::Take(actor, "vanilla:repair_kit");
	world::Set(at, "vanilla:ancient_machine");
	const double energy = AddEnergy(20);
	const int seals = world::Replace(at - Cell{8, 3, 8}, at + Cell{8, 5, 8}, "vanilla:core_seal", "vanilla:air");
	game::Sound("level_up", at.Center());
	game::Say(i18n::Msg("plugin.vanilla.msg.machine.repaired", Floor(energy)));
	if (seals > 0)
		game::Say(i18n::Msg("plugin.vanilla.msg.machine.seals_open"));
}

void ExtractEnergy(Entity actor, Cell at) {
	world::Set(at, "vanilla:ancient_machine_broken");
	entity::Give(actor, "vanilla:core_energy_cell");
	game::Sound("fuse", at.Center());
	game::Say(i18n::Msg("plugin.vanilla.msg.core.cell_taken", Floor(AddEnergy(-15))));
}

/// Le noyau perd son énergie, lentement.
void DrainEnergy() {
	const double before = Energy(), after = AddEnergy(-0.25);
	auto fell = [&](double level) { return before > level && after <= level; };
	if (fell(50))
		game::Say(i18n::Msg("plugin.vanilla.msg.core.half"));
	if (fell(20))
		game::Say(i18n::Msg("plugin.vanilla.msg.core.flickers"));
	if (fell(0))
		game::Say(i18n::Msg("plugin.vanilla.msg.core.dead"));
}

void HeatAndDark(Entity p, double energy) {
	const Vec3 at = entity::Pos(p);
	// Plus on descend, plus il fait chaud (un noyau mourant est instable).
	const double heat = std::clamp((40 - at.y) / 70, 0.0, 1.0) * (1.5 - energy / 200);
	if (heat > 0.3 && !Untouchable() && entity::EffectLevel(p, "fire_resistance") == 0 && ArmorWithTag(p, "heat_resistant") < 2) {
		entity::Damage(p, heat * 3);
		Notice(p, "heat", 30, i18n::Msg("plugin.vanilla.msg.core.heat"));
	}
	// Cavernes sans lumière (et noyau éteint) : l'obscurité, sauf lumière en main.
	if ((energy < 10 || world::Biome(at.X(), at.Z()) == "vanilla:core_dark_caves") && !HoldsLight(p)) {
		entity::Effect(p, "darkness", 2);
		Notice(p, "dark", 40, i18n::Msg("plugin.vanilla.msg.core.dark"));
	}
}

/// Titan magmatique : éruptions autour de sa cible.
bool Eruption(Entity e, const Value &, double dt) {
	if (!PowerReady(e, "eruption", 6, dt))
		return false;
	const Entity target = entity::NearestPlayer(e, 40);
	if (!target)
		return false;
	const Vec3 p = entity::Pos(target);
	for (int i = 0; i < 5; ++i) {
		const int x = p.X() + RandomInt(11) - 5, z = p.Z() + RandomInt(11) - 5;
		if (const auto y = GroundBetween(x, z, p.Y() + 4, p.Y() - 6))
			Vanish({x, *y, z}, 8, "vanilla:magma_vent");
	}
	for (const Entity victim : world::Near(p, 5, "player")) {
		entity::Damage(victim, 4, e);
		entity::Impulse(victim, {0, 7, 0});
	}
	if (Random() < 0.5)
		world::Spawn("vanilla:magma_crawler", p + Vec3{2, 1, 2});
	game::Sound("explosion", p);
	return false;
}

} // namespace

void RegisterCore() {
	voxel::On("block_use", [](const Event &ev) {
		const std::string block = ev.Str("block");
		if (block == "vanilla:ancient_machine_broken")
			Repair(ev.Ent("actor"), ev.At());
		else if (block == "vanilla:ancient_machine" && entity::Held(ev.Ent("actor")) == "vanilla:energy_extractor")
			ExtractEnergy(ev.Ent("actor"), ev.At());
		else
			return true;
		return false;
	});

	voxel::On("block_broken", [](const Event &ev) {
		if (!InDimension("core") || Untouchable())
			return;
		const std::string block = ev.Str("block");
		const Entity actor = ev.Ent("actor");
		if (block == "vanilla:unstable_ore" && !entity::Sneaking(actor)) {
			game::Say(i18n::Msg("plugin.vanilla.msg.ore.unstable"));
			MobExplosion(ev.At().Center(), 2.5, 8);
		}
		if (content::BlockHasTag(block, "molten") && !content::Get("item", entity::Held(actor))["tags"].Contains("heat_resistant")) {
			entity::Damage(actor, 3);
			game::Say(i18n::Msg("plugin.vanilla.msg.ore.too_hot"));
		}
	});

	voxel::System("core_dimension", [](double dt) {
		if (!InDimension("core"))
			return;
		Timers &t = State<Timers>();
		t.energy -= dt;
		if (t.energy <= 0) {
			t.energy = 10;
			DrainEnergy();
		}
		t.effects -= dt;
		if (t.effects > 0)
			return;
		t.effects = 1;
		const double energy = Energy();
		for (const Entity p : entity::Players())
			HeatAndDark(p, energy);
	});

	voxel::Behavior("titan_eruption", Eruption);
	OnBossDeath("vanilla:magma_titan", i18n::Msg("plugin.vanilla.msg.boss.titan_dead"), [] { AddEnergy(40); });
}

} // namespace vanilla
