// Comportements des créatures : poursuite, tir, explosion, défense, fuite… Les paramètres viennent des
// définitions JSON (entities/*.json) :
//   {"id": "vanilla:chase", "range": 24, "speed": 2.3, "damage": 3, "effect": "poison"}
#include "vanilla.hpp"

namespace vanilla {

namespace {

/// Joueur visible et vulnérable.
Entity Prey(Entity e, double range) { return Untouchable() ? Entity{} : entity::NearestPlayer(e, range); }

/// Dernière entité qui l'a frappée, si elle existe encore.
Entity AngryAt(Entity e) {
	const Entity angry = Entity::From(entity::Prop(e, "angry_at"));
	return entity::Exists(angry) ? angry : Entity{};
}

/// Cible : celle qui l'a frappée, sinon le joueur le plus proche, sinon une proie de « targets ».
Entity PickTarget(Entity e, const Value &params) {
	if (const Entity angry = AngryAt(e))
		return angry;
	if (params.Flag("onlyProvoked") || (params.Flag("nightOnly") && !game::Night()))
		return {};
	if (const Entity player = Prey(e, params.Num("range")))
		return player;
	for (const Value &kind : params["targets"].Items())
		if (const auto prey = world::Near(entity::Pos(e), params.Num("range"), kind.AsString()); !prey.empty())
			return prey.front();
	return {};
}

struct Shot {
	std::string_view projectile = "vanilla:arrow_projectile";
	double damage = 1, speed = 10;
	Value effect = {};
};
void ShootAt(Entity e, Entity target, const Shot &shot) {
	const Vec3 from = entity::Pos(e) + Vec3{0, 1.4, 0}, d = entity::Pos(target) + Vec3{0, 1, 0} - from;
	const double distance = std::max(0.01, std::sqrt(d.LengthSq()));
	const Entity arrow = world::Spawn(shot.projectile, {from.x + d.x / distance * 0.8, from.y, from.z + d.z / distance * 0.8});
	if (!arrow)
		return;
	const Vec3 v = d * (shot.speed / distance);
	entity::SetVelocity(arrow, {v.x, v.y + distance * 0.06, v.z}); // vise plus haut : la flèche retombe
	entity::LookToward(arrow, d.x, d.z);
	entity::SetProp(arrow, "owner", e);
	entity::SetProp(arrow, "damage", shot.damage);
	entity::SetProp(arrow, "effect", shot.effect);
	entity::SetProp(arrow, "age", 0);
	game::Sound("bow", from);
}

bool Chase(Entity e, const Value &params, double dt) {
	const Entity target = PickTarget(e, params);
	if (!target)
		return false;
	if (GoToward(e, entity::Pos(target), params.Num("speed", 2)) < 1.2)
		entity::Stop(e);
	Melee(e, target, params, dt);
	return true; // les comportements suivants (errance) attendent
}

/// Garde : attaque les créatures hostiles proches, et ce qui le frappe.
bool Defend(Entity e, const Value &params, double dt) {
	Entity target = AngryAt(e);
	if (!target) {
		const Vec3 p = entity::Pos(e);
		double best = params.Num("range") * params.Num("range");
		for (const Entity other : world::Near(p, params.Num("range"), "#hostile"))
			if (const double d = DistanceSq(p, entity::Pos(other)); d < best) {
				best = d;
				target = other;
			}
	}
	if (!target)
		return false;
	if (params.Flag("ranged")) {
		if (Timer(e, "shoot_cd", dt) <= 0) {
			ShootAt(e, target, {.damage = 0.5, .speed = 12});
			entity::SetProp(e, "shoot_cd", params.Num("interval", 1));
		}
		return false;
	}
	GoToward(e, entity::Pos(target), params.Num("speed", 2));
	Melee(e, target, params, dt);
	return true;
}

/// Archer : garde ses distances.
bool KeepDistance(Entity e, const Value &params, double) {
	const Entity target = entity::NearestPlayer(e, params.Num("range"));
	if (!target)
		return false;
	const Vec3 away = entity::Pos(e) - entity::Pos(target);
	const double d = std::max(0.01, std::hypot(away.x, away.z)), wanted = params.Num("distance", 8), speed = params.Num("speed", 2);
	entity::LookToward(e, -away.x, -away.z);
	if (d < wanted - 1)
		entity::Move(e, away.x / d, away.z / d, speed);
	else if (d > wanted + 2)
		entity::Move(e, -away.x / d, -away.z / d, speed);
	else
		entity::Stop(e);
	return false;
}

/// Vol d'un projectile : touche la première entité proche, sinon disparaît une fois planté ou trop vieux.
bool Projectile(Entity e, const Value &, double dt) {
	const double age = entity::Prop(e, "age").AsNumber() + dt;
	entity::SetProp(e, "age", age);
	const Vec3 p = entity::Pos(e), v = entity::Velocity(e);
	const Entity owner = Entity::From(entity::Prop(e, "owner"));
	for (const Entity other : world::Near(p, 1.3)) {
		const std::string kind = entity::Kind(other);
		if (other == e || other == owner || kind.ends_with("_projectile") || kind == "voxel:item")
			continue;
		entity::Damage(other, entity::Prop(e, "damage").AsNumber(1), owner);
		if (const Value effect = entity::Prop(e, "effect"))
			entity::Effect(other, effect.AsString(), 10);
		game::Sound("arrow_hit", p);
		entity::Remove(e);
		return true;
	}
	if (age > 12 || (age > 0.3 && std::abs(v.x) + std::abs(v.z) < 0.2)) {
		if (entity::Kind(e) == "vanilla:potion_projectile")
			game::Sound("potion_break", p);
		entity::Remove(e);
	}
	return true;
}

/// S'approche, siffle, puis explose.
bool Creeper(Entity e, const Value &params, double dt) {
	const Entity target = Prey(e, params.Num("range"));
	double fuse = entity::Prop(e, "fuse").AsNumber();
	if (!target) {
		if (fuse > 0)
			entity::SetProp(e, "fuse", 0);
		return false;
	}
	if (GoToward(e, entity::Pos(target), params.Num("speed", 2)) < 2.4) {
		if (fuse == 0)
			game::Sound("fuse", entity::Pos(e));
		fuse += dt;
		entity::Stop(e);
	} else {
		fuse = std::max(0.0, fuse - dt);
	}
	entity::SetProp(e, "fuse", fuse);
	if (fuse >= params.Num("fuseTime", 1.5)) {
		MobExplosion(entity::Pos(e) + Vec3{0, 0.8, 0}, params.Num("radius", 3), 14);
		entity::Remove(e);
	}
	return true;
}

/// Fantôme : vole vers le joueur la nuit, se dissipe au lever du jour.
bool Haunt(Entity e, const Value &params, double dt) {
	if (!game::Night()) {
		entity::Remove(e);
		return true;
	}
	const Entity target = Prey(e, params.Num("range"));
	if (!target) {
		entity::Stop(e);
		return true;
	}
	const Vec3 at = entity::Pos(target);
	GoToward(e, at, params.Num("speed", 2));
	const Vec3 v = entity::Velocity(e);
	entity::SetVelocity(e, {v.x, std::clamp(at.y + 1.4 - entity::Pos(e).y, -1.5, 1.5), v.z});
	Melee(e, target, params, dt);
	return true;
}

// ── Animaux (fonctionnalité vanilla:passive_behaviors) ─────────────────────────

bool Passive() { return features::Enabled("vanilla:passive_behaviors"); }

/// Fuite : loin de celui qui l'a frappée (quelques secondes), ou du joueur trop proche (« range ») sauf accroupi.
bool Flee(Entity e, const Value &params, double dt) {
	if (!Passive())
		return false;
	Entity threat = Timer(e, "scared", dt) > 0 ? AngryAt(e) : Entity{};
	if (!threat && params["range"])
		if (const Entity player = entity::NearestPlayer(e, params.Num("range")); player && !entity::Sneaking(player))
			threat = player;
	if (!threat)
		return false;
	const Vec3 away = entity::Pos(e) - entity::Pos(threat);
	const double d = std::max(0.01, std::hypot(away.x, away.z));
	entity::Move(e, away.x / d, away.z / d, params.Num("speed", 2.5));
	entity::LookToward(e, away.x, away.z);
	return true;
}

/// Suivi : vers le joueur qui tient l'appât (« item »), jusqu'à deux blocs.
bool Follow(Entity e, const Value &params, double) {
	if (!Passive() || !params["item"])
		return false;
	const Entity player = entity::NearestPlayer(e, params.Num("range", 8));
	if (!player || entity::Held(player) != params.Str("item"))
		return false;
	if (GoToward(e, entity::Pos(player), params.Num("speed", 2)) < 2)
		entity::Stop(e);
	return true;
}

/// À l'arrêt, se tourne vers le joueur proche.
bool LookAtPlayer(Entity e, const Value &, double) {
	const Vec3 v = entity::Velocity(e);
	if (std::abs(v.x) + std::abs(v.z) > 0.3 || !Passive())
		return false;
	if (const Entity player = entity::NearestPlayer(e, 6)) {
		const Vec3 d = entity::Pos(player) - entity::Pos(e);
		entity::LookToward(e, d.x, d.z);
	}
	return false;
}

/// Se déplace par bonds (lapins, slimes).
bool Hop(Entity e, const Value &, double) {
	const Vec3 v = entity::Velocity(e);
	if (std::abs(v.x) + std::abs(v.z) <= 0.2 || !Passive())
		return false;
	if (const auto body = entity::GetBody(e); body && body->onGround)
		entity::SetVelocity(e, {v.x * 1.3, 5.5, v.z * 1.3});
	return false;
}

/// L'Enderman frappé se téléporte.
void TeleportAway(Entity e) {
	const Vec3 p = entity::Pos(e);
	const double x = p.x + (Random() - 0.5) * 16, z = p.z + (Random() - 0.5) * 16;
	if (const auto y = world::Surface(Floor(x), Floor(z))) {
		game::Sound("teleport", p);
		entity::SetPos(e, {x, *y + 2.0, z});
	}
}

} // namespace

void RegisterCreatures() {
	voxel::Behavior("chase", Chase);
	voxel::Behavior("defend", Defend);
	voxel::Behavior("keep_distance", KeepDistance);
	voxel::Behavior("projectile", Projectile);
	voxel::Behavior("creeper", Creeper);
	voxel::Behavior("haunt", Haunt);
	voxel::Behavior("flee", Flee);
	voxel::Behavior("follow", Follow);
	voxel::Behavior("look_at_player", LookAtPlayer);
	voxel::Behavior("hop", Hop);

	voxel::Behavior("shoot", [](Entity e, const Value &params, double dt) {
		if (Timer(e, "shoot_cd", dt) > 0)
			return false;
		if (const Entity target = Prey(e, params.Num("range"))) {
			ShootAt(e, target, {.damage = params.Num("damage", 1), .speed = params.Num("speed", 12), .effect = params["effect"]});
			entity::SetProp(e, "shoot_cd", params.Num("interval", 2));
		}
		return false;
	});
	voxel::Behavior("throw_potion", [](Entity e, const Value &params, double dt) {
		if (Timer(e, "potion_cd", dt) > 0)
			return false;
		if (const Entity target = Prey(e, params.Num("range"))) {
			entity::Animate(e, "attack");
			ShootAt(e, target, {.projectile = "vanilla:potion_projectile", .effect = params["effect"]});
			entity::SetProp(e, "potion_cd", params.Num("interval", 3));
		}
		return false;
	});

	// Morts-vivants : brûlent au soleil, à découvert.
	voxel::Behavior("burn_in_daylight", [](Entity e, const Value &, double dt) {
		if (game::Night() || Timer(e, "burn_cd", dt) > 0)
			return false;
		entity::SetProp(e, "burn_cd", 1);
		const Vec3 p = entity::Pos(e);
		if (const auto top = world::Surface(p.X(), p.Z()); top && p.y >= *top - 0.5)
			entity::Damage(e, 1);
		return false;
	});
	voxel::Behavior("teleport_when_hurt", [](Entity, const Value &, double) { return false; }); // voir entity_damaged

	// Riposte : une créature frappée garde rancune.
	voxel::On("entity_damaged", [](const Event &ev) {
		const Entity target = ev.Ent("target"), source = ev.Ent("source");
		if (entity::Exists(source) && !entity::Kind(source).ends_with("_projectile"))
			entity::SetProp(target, "angry_at", source);
		entity::SetProp(target, "scared", features::Num("vanilla:passive_behaviors", "fleeTime", 4));
		if (entity::Kind(target) == "vanilla:enderman" && Random() < 0.6)
			TeleportAway(target);
	});

	// Butin et expérience à la mort : gérés par le moteur (« drops », « xp »).
	voxel::On("entity_died", [](const Event &ev) {
		if (ev.Str("kind") == "voxel:player" && game::Rule("announceDeaths").Truthy())
			game::Say(i18n::Msg("plugin.vanilla.msg.player_died"));
	});
}

} // namespace vanilla
