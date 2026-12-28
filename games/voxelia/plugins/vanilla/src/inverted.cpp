// Dimension inversée : gravité variable (failles, bottes, sceptre), Gardien du Zénith.
#include "dimensions.hpp"

namespace vanilla {

namespace {

void FlipGravity(Entity e, std::string_view message = {}) {
	entity::SetGravity(e, -entity::Gravity(e));
	game::Sound("ghost", entity::Pos(e) + Vec3{0, 1, 0});
	if (!message.empty())
		game::Say(e, message);
}

/// Bottes d'inversion : accroupi + saut → au plafond ; accroupi 2 s → retour au sol.
void InversionBoots(Entity p, double dt) {
	if (!Wears(p, "vanilla:inversion_boots") || Timer(p, "boots_cd", dt) > 0)
		return;
	const auto body = entity::GetBody(p);
	if (!body)
		return;
	auto turn = [&](double gravity) {
		entity::SetGravity(p, gravity);
		entity::SetProp(p, "boots_cd", 0.8);
		entity::SetProp(p, "boots_hold", 0);
	};
	if (body->gravity > 0 && body->sneaking && body->jumping)
		return turn(-1);
	const double hold = body->gravity < 0 && body->sneaking ? entity::Prop(p, "boots_hold").AsNumber() + dt : 0;
	entity::SetProp(p, "boots_hold", hold);
	if (hold > 2)
		turn(1);
}

/// Garde-fou : tomber vers le haut sans fin ramène la gravité vers le bas.
void SkyLimit(Entity p) {
	if (entity::Pos(p).y <= 240 || entity::Gravity(p) >= 0)
		return;
	entity::SetGravity(p, 1);
	Notice(p, "sky_limit", 10, i18n::Msg("plugin.vanilla.msg.gravity.sky_limit"));
}

} // namespace

void RegisterInverted() {
	voxel::Function("use_gravity_staff", [](const Event &ev) { FlipGravity(ev.Ent("player")); });

	voxel::System("inverted_gravity", [](double dt) {
		for (const Entity p : entity::Players()) {
			InversionBoots(p, dt);
			SkyLimit(p);
		}
	}, {.perPlayer = true});

	// Faille instable : inverse périodiquement la gravité alentour.
	voxel::Behavior("rift_pulse", [](Entity e, const Value &, double dt) {
		if (PowerReady(e, "pulse", 6 + Random() * 6, dt))
			for (const Entity player : world::Near(entity::Pos(e), 12, "player"))
				FlipGravity(player, i18n::Msg("plugin.vanilla.msg.gravity.rift"));
		return true;
	});

	// Gardien du Zénith : retourne la gravité de sa cible et entraîne quelques débris.
	voxel::Behavior("zenith_gravity", [](Entity e, const Value &, double dt) {
		if (!PowerReady(e, "flip", 7, dt))
			return false;
		const Entity target = entity::NearestPlayer(e, 40);
		if (!target)
			return false;
		FlipGravity(target, i18n::Msg("plugin.vanilla.msg.gravity.zenith"));
		const Cell at = CellOf(entity::Pos(target));
		for (int i = 0; i < 4; ++i)
			world::Set(at + Cell{RandomInt(9) - 4, 8, RandomInt(9) - 4}, "vanilla:sand");
		return false;
	});
	OnBossDeath("vanilla:zenith_guardian", i18n::Msg("plugin.vanilla.msg.boss.zenith_dead"));
}

} // namespace vanilla
