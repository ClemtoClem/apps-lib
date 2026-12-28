// Règles de survie. Le moteur ne fournit que des mécanismes (faim, air, dégâts, effets, modificateurs) ; chaque
// règle est une fonctionnalité de features/gameplay.json : le joueur la règle par monde, et un autre plugin peut
// la remplacer en la désactivant.
#include "vanilla.hpp"

namespace vanilla {

namespace {

bool On(std::string_view id) { return features::Enabled(id); }
double Param(std::string_view id, std::string_view key, double def) { return features::Num(id, key, def); }

struct Clock {
	double second = 0, starve = 0, regen = 0, heat = 0, eat = 0;
};
struct Clocks {
	std::map<std::string, Clock> players;
};
Clock &ClockOf(Entity p) { return State<Clocks>().players[entity::PlayerName(p)]; }

// ── Effets de statut ────────────────────────────────────────────────────────

/// Modificateurs de déplacement (chaque pas, même en créatif).
void ApplyModifiers(Entity p) {
	player::Modifiers m;
	if (On("vanilla:status_effects")) {
		auto level = [&](std::string_view id) { return entity::EffectLevel(p, id); };
		m.speed = std::max(0.1, 1 + 0.2 * level("speed") - 0.15 * level("slowness"));
		m.jump = 1 + 0.12 * level("jump_boost");
		m.mining = std::max(0.05, (1 + 0.2 * level("haste")) * std::pow(0.3, level("mining_fatigue")));
		if (level("slow_falling") > 0)
			m.gravity = 0.25;
		if (const int levitation = level("levitation"); levitation > 0)
			m.gravity = -0.35 * levitation;
	}
	if (entity::Prop(p, "climbing").Truthy()) // climbing.cpp
		m.gravity = 0;
	player::SetModifiers(m);
}

/// Action des effets, une fois par seconde (niveau = intensité).
void ApplyEffects(Entity p) {
	if (!On("vanilla:status_effects"))
		return;
	auto level = [&](std::string_view id) { return entity::EffectLevel(p, id); };
	if (const int n = level("regeneration"); n > 0)
		player::Heal(0.4 * n);
	if (const int n = level("poison"); n > 0 && (features::Flag("vanilla:status_effects", "poisonCanKill", false) || player::Health() - 0.5 * n >= 1))
		player::Damage(0.5 * n, "magic");
	if (const int n = level("wither"); n > 0)
		player::Damage(0.5 * n, "magic");
	if (const int n = level("hunger"); n > 0) {
		player::SetSaturation(0);
		player::SetHunger(player::Hunger() - 0.1 * n);
	}
	if (const int n = level("saturation"); n > 0)
		player::SetHunger(player::Hunger() + n);
	if (const int n = level("instant_health"); n > 0) {
		player::Heal(4 * n);
		entity::ClearEffect(p, "instant_health");
	}
	if (const int n = level("instant_damage"); n > 0) {
		player::Damage(6 * n, "magic");
		entity::ClearEffect(p, "instant_damage");
	}
}

// ── Règles ──────────────────────────────────────────────────────────────────

/// Fatigue : prise sur la saturation d'abord, puis sur la faim.
void Exhaust(double amount) {
	if (const double s = player::Saturation(); s > 0)
		player::SetSaturation(s - amount);
	else
		player::SetHunger(player::Hunger() - amount);
}

/// Faim ; à zéro, famine.
void Hunger(Entity p, const entity::Body &body, Clock &c, double dt, bool tick) {
	if (!On("vanilla:hunger"))
		return;
	if (tick && !body.flying) {
		const Vec3 v = entity::Velocity(p);
		const bool sprinting = std::hypot(v.x, v.z) > 5.5;
		Exhaust(Param("vanilla:hunger", "decay", 0.04) * (sprinting ? Param("vanilla:hunger", "sprintFactor", 3) : 1));
	}
	c.starve = player::Hunger() <= 0 ? c.starve + dt : 0;
	if (c.starve >= Param("vanilla:hunger", "starveInterval", 4)) {
		c.starve = 0;
		player::Damage(Param("vanilla:hunger", "starveDamage", 1), "starve");
	}
}

/// Régénération naturelle (rassasié).
void Regenerate(Entity p, Clock &c, double dt) {
	constexpr std::string_view kRegen = "vanilla:natural_regen";
	if (!On(kRegen) || player::Hunger() < Param(kRegen, "minHunger", 18) || player::Health() >= entity::MaxHealth(p)) {
		c.regen = 0;
		return;
	}
	c.regen += dt;
	if (c.regen < Param(kRegen, "interval", 4))
		return;
	c.regen = 0;
	player::Heal(Param(kRegen, "heal", 1));
	const double cost = Param(kRegen, "cost", 0.75), s = player::Saturation();
	if (s >= cost)
		player::SetSaturation(s - cost);
	else
		player::SetHunger(player::Hunger() - cost);
}

/// Noyade : l'air baisse la tête sous un liquide, remonte à l'air libre.
void Breathe(Entity p, const entity::Body &body, bool tick) {
	if (!On("vanilla:drowning"))
		return player::SetAir(10);
	if (!tick)
		return;
	if (!body.headInLiquid || entity::EffectLevel(p, "water_breathing") > 0)
		return player::SetAir(player::Air() + Param("vanilla:drowning", "recovery", 2));
	player::SetAir(player::Air() - Param("vanilla:drowning", "airLoss", 1));
	if (player::Air() <= 0)
		player::Damage(Param("vanilla:drowning", "damage", 2), "drown");
}

/// Asphyxie : la tête dans un bloc plein.
void Suffocate(Entity p, const entity::Body &body) {
	const Cell head = CellOf(entity::Pos(p) + Vec3{0, body.half.y * 0.7, 0});
	if (!On("vanilla:suffocation") || !world::Opaque(head.x, head.y, head.z))
		return;
	if (const world::BlockInfo b = world::Info(head.x, head.y, head.z); b.solid && !b.liquid)
		player::Damage(Param("vanilla:suffocation", "damage", 2), "suffocation");
}

bool HotAt(Vec3 p) {
	const world::BlockInfo b = world::Info(p.X(), p.Y(), p.Z());
	return b.tags.Contains("hot") || b.tags.Contains("fire") || b.name.contains("lava") || b.name.ends_with(":fire");
}
/// Brûlures : lave, feu.
void Burn(Entity p, const entity::Body &body, Clock &c, double dt) {
	if (!On("vanilla:lava_damage"))
		return;
	const Vec3 at = entity::Pos(p);
	if (!HotAt(at - Vec3{0, body.half.y * 0.6, 0}) && !HotAt(at + Vec3{0, 0.2, 0})) {
		c.heat = 0;
		return;
	}
	c.heat -= dt;
	if (c.heat > 0)
		return;
	c.heat = Param("vanilla:lava_damage", "interval", 0.5);
	if (entity::EffectLevel(p, "fire_resistance") == 0)
		player::Damage(Param("vanilla:lava_damage", "damage", 2), "lava");
}

void Survive(double dt) {
	const auto players = entity::Players();
	if (players.empty())
		return;
	const Entity p = players[0]; // un joueur à la fois (« perPlayer »)
	Clock &c = ClockOf(p);
	ApplyModifiers(p);
	c.eat = std::max(0.0, c.eat - dt);
	if (player::Dead() || player::Creative())
		return;
	const auto body = entity::GetBody(p);
	if (!body)
		return;
	c.second += dt;
	const bool tick = c.second >= 1;
	if (tick)
		c.second -= 1;
	Hunger(p, *body, c, dt, tick);
	Regenerate(p, c, dt);
	Breathe(p, *body, tick);
	if (tick)
		Suffocate(p, *body);
	Burn(p, *body, c, dt);
	if (tick)
		ApplyEffects(p);
}

void Land(const Event &ev) {
	constexpr std::string_view kFall = "vanilla:fall_damage";
	const Entity actor = ev.Ent("actor");
	if (!On(kFall) || player::Creative() || entity::EffectLevel(actor, "slow_falling") > 0)
		return;
	// Descente d'une échelle : pas une chute.
	if (const Value climbed = entity::Prop(actor, "climbed_at"); climbed && static_cast<double>(game::Tick()) - climbed.AsNumber() < 15)
		return;
	const double safe = Param(kFall, "safeHeight", 3) + entity::EffectLevel(actor, "jump_boost");
	double damage = std::floor((ev.Num("fall") - safe) * Param(kFall, "perBlock", 1));
	const std::string block = ev.Str("block");
	if (block.contains("slime") || block.contains("hay") || block.contains("wool") || content::BlockHasTag(block, "soft"))
		damage = std::floor(damage * Param(kFall, "softFactor", 0.2));
	if (damage >= 1)
		player::Damage(damage, "fall");
}

/// Alimentation : clic droit avec un aliment (« food », « saturation », « effects »).
bool Eat(const Event &ev) {
	constexpr std::string_view kEating = "vanilla:eating";
	const Entity actor = ev.Ent("actor");
	const std::string item = ev.Str("item");
	const Value def = content::Get("item", item);
	if (!def["food"] || !On(kEating))
		return true;
	if (ClockOf(actor).eat > 0)
		return false;
	const bool creative = player::Creative();
	if (!creative && ((player::Hunger() >= 20 && !def.Flag("alwaysEdible")) || entity::Take(actor, item) < 1))
		return true;
	ClockOf(actor).eat = Param(kEating, "cooldown", 0.6);
	const double factor = Param(kEating, "foodFactor", 1);
	player::SetHunger(player::Hunger() + def.Num("food") * factor);
	if (def["saturation"])
		player::SetSaturation(std::min(player::Hunger(), player::Saturation() + def.Num("saturation") * factor));
	for (const Value &fx : def["effects"].Items())
		if (Random() <= fx.Num("chance", 1))
			entity::Effect(actor, fx.Str("id"), fx.Num("seconds", 5), fx.Int("level", 1));
	game::Sound("eat", entity::Pos(actor), 0.8);
	return false;
}

} // namespace

void RegisterSurvival() {
	voxel::System("core_survival", Survive, {.perPlayer = true});
	voxel::On("player_landed", Land);
	voxel::On("item_use", Eat);

	// Lit : point de réapparition.
	voxel::On("player_sleep", [](const Event &ev) {
		if (!On("vanilla:bed_spawn"))
			return;
		player::SetSpawn(ev.At().Center() + Vec3{0, 1.1, 0});
		game::Say(i18n::Msg("plugin.vanilla.msg.bed_spawn"));
	});

	// Expérience des minerais.
	voxel::On("block_broken", [](const Event &ev) {
		if (On("vanilla:experience") && features::Flag("vanilla:experience", "miningXp", true) && !player::Creative() && content::BlockHasTag(ev.Str("block"), "ore"))
			player::AddXp(1 + RandomInt(3));
	});
	voxel::On("player_level_up", [](const Event &ev) { game::Say(i18n::Msg("plugin.vanilla.msg.level_up", ev.Int("level"))); });
}

} // namespace vanilla
