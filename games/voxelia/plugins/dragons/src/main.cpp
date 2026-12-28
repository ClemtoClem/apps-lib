// Dragons, d'après le mod Luanti « Draconis » (ElCeejo) : nids, vol, souffle, œufs, élevage et monte.
//
// Chaque genre décrit ses pouvoirs dans la section « dragon » de son entité. Un dragon est sauvage (il dort sur son
// nid, patrouille, attaque) ou lié à un joueur (il le suit, le défend et, adulte, le porte).
#include <string>

#include <voxelia/plugins/sdk.hpp>

using namespace voxelia::sdk;

namespace {

constexpr double kTau = 6.283185307;

std::string Message(std::string_view key) { return std::format("plugin.dragons.msg.{}", key); }
const Value &DragonOf(const Value &def) { return def["dragon"]; }
Value Dragon(Entity e) { return DragonOf(content::Get("entity", entity::Kind(e))); }
bool Owned(Entity e) { return !entity::Prop(e, "owner").IsNil(); }
bool OwnedBy(Entity e, Entity p) { return Owned(e) && entity::Prop(e, "owner").ToString() == entity::PlayerName(p); }

Entity OwnerNear(Entity e, double range) {
	for (const Entity p : entity::Players())
		if (OwnedBy(e, p) && (entity::Pos(p) - entity::Pos(e)).LengthSq() < range * range)
			return p;
	return {};
}

Vec3 Heading(double yaw) { return {std::sin(yaw), 0, -std::cos(yaw)}; }
double Turned(double yaw, double wanted, double most) { return yaw + std::clamp(std::remainder(wanted - yaw, kTau), -most, most); }
double YawTo(Vec3 from, Vec3 to) { return std::atan2(to.x - from.x, -(to.z - from.z)); }
Vec3 Unit(Vec3 v) { return v * (1 / std::max(0.01, std::sqrt(v.LengthSq()))); }

/// Compte à rebours rangé dans l'entité ; vrai tant qu'il court.
bool Waiting(Entity e, std::string_view key, double dt) {
	const double left = entity::Prop(e, key).AsNumber();
	if (left <= 0)
		return false;
	entity::SetProp(e, key, left > dt ? Value(left - dt) : Value());
	return true;
}

/// Taille de 0 (nouveau-né) à 1 (adulte).
double Grown(Entity e) { return 1 - std::clamp(entity::Prop(e, "growing").AsNumber() / std::max(1.0, voxel::Setting("growth_time").AsNumber(1200)), 0.0, 1.0); }
void ApplyGrowth(Entity e, const Value &dragon) {
	const double baby = dragon.Num("baby", 0.15);
	entity::SetScale(e, baby + (1 - baby) * Grown(e));
}

// ── Vol ─────────────────────────────────────────────────────────────────────

bool Airborne(Entity e) { return entity::Prop(e, "airborne").Truthy(); }
void TakeOff(Entity e) {
	if (Airborne(e))
		return;
	entity::SetProp(e, "airborne", true);
	entity::SetGravity(e, 0);
	const Vec3 v = entity::Velocity(e);
	entity::SetVelocity(e, {v.x, 6, v.z});
	game::Sound("dragons:flap", entity::Pos(e));
}
void Land(Entity e) {
	if (!Airborne(e))
		return;
	entity::SetProp(e, "airborne", {});
	entity::SetGravity(e, 1);
	entity::Animate(e, "land");
}

/// Vole dans la direction `d` à `speed`, le corps tourné vers elle.
void Fly(Entity e, Vec3 d, double speed, double dt, bool breathing) {
	const Vec3 v = entity::Velocity(e), wanted = d * speed;
	const double k = std::min(1.0, dt * 3);
	entity::SetVelocity(e, v + (wanted - v) * k);
	if (std::hypot(d.x, d.z) > 0.1)
		entity::SetYaw(e, Turned(entity::Yaw(e), std::atan2(d.x, -d.z), 2.2 * dt));
	const bool forward = std::hypot(v.x, v.z) > 2.5;
	entity::Animate(e, breathing ? (forward ? "fly_breathe" : "hover_breathe") : forward ? "fly" : "hover", true);
	if (Random() < dt * 0.8)
		game::Sound("dragons:flap", entity::Pos(e), 0.6);
}

// ── Souffle ─────────────────────────────────────────────────────────────────

/// Marque du souffle sur un bloc : brûle ou gèle la pierre, la terre et le bois ; allume un feu ou prend l'eau en glace.
void Scar(Cell at, bool fire) {
	if (!voxel::Setting("scars").Truthy() || !world::Loaded(at))
		return;
	const auto block = world::Info(at.x, at.y, at.z);
	const std::string element = fire ? "fire" : "ice";
	if (!fire && block.name == "vanilla:water")
		(void)world::Set(at, "vanilla:packed_ice");
	else if (block.name == "vanilla:stone" || block.name == "vanilla:cobblestone")
		(void)world::Set(at, std::format("dragons:{}_stone", element));
	else if (block.tags.Contains("soil") || block.name == "vanilla:grass" || block.name == "vanilla:dirt")
		(void)world::Set(at, std::format("dragons:{}_soil", element));
	else if (block.tags.Contains("logs"))
		(void)world::Set(at, std::format("dragons:{}_log", element));
	const Cell above{at.x, at.y + 1, at.z};
	if (fire && block.solid && Random() < 0.3 && world::Get(above) == "vanilla:air")
		(void)world::Set(above, "vanilla:fire");
}

void Breathe(Entity e, const Value &dragon, Vec3 direction, double dt, Entity rider = {}) {
	const bool fire = dragon.Str("element") == "fire";
	const double scale = std::max(0.2, entity::Scale(e)), reach = 24 * scale;
	const Vec3 ahead = Heading(entity::Yaw(e)), mouth = entity::Pos(e) + ahead * (5.5 * scale) + Vec3{0, 1.2 * scale, 0}, d = Unit(direction);
	if (!Waiting(e, "breath_sound", dt)) {
		game::Sound(fire ? "dragons:breath_fire" : "dragons:breath_ice", mouth, 1);
		entity::SetProp(e, "breath_sound", 1.6);
	}
	for (int i = 0; i < 3; ++i) { // jet : dense à la gueule, plus large au loin
		const Vec3 p = mouth + d * (Random() * reach * 0.8);
		world::Particles({p.X(), p.Y(), p.Z()}, fire ? "vanilla:magma" : "vanilla:packed_ice", {.count = 4, .speed = 2, .size = 0.16, .life = 0.5});
	}
	if (Waiting(e, "breath_hit", dt))
		return;
	entity::SetProp(e, "breath_hit", 0.35);
	for (const Entity other : world::Near(mouth + d * (reach / 2), reach / 2 + 2)) {
		if (other == e || other == rider || entity::Kind(other) == "voxel:item" || (Owned(e) && OwnedBy(e, other)))
			continue;
		const Vec3 to = entity::Pos(other) - mouth;
		const double along = to.x * d.x + to.y * d.y + to.z * d.z;
		if (along < 0 || along > reach || (to - d * along).LengthSq() > 2.5 + along * 0.3)
			continue;
		entity::Damage(other, dragon.Num("damage", 5) * scale, e);
		if (!fire && entity::Exists(other))
			entity::Effect(other, "slowness", 3);
	}
	if (const auto hit = world::Raycast(mouth, d, reach))
		for (int i = 0; i < 5; ++i)
			Scar({hit->block.x + RandomInt(5) - 2, hit->block.y - RandomInt(2), hit->block.z + RandomInt(5) - 2}, fire);
}

// ── Monte ───────────────────────────────────────────────────────────────────

bool Ride(Entity e, const Value &, double dt) {
	const auto riders = entity::Riders(e);
	if (riders.empty())
		return false;
	const Entity rider = riders.front();
	const Value dragon = Dragon(e);
	const player::Input input = player::GetInput(rider);
	const Vec3 look = entity::Forward(rider);
	const auto body = entity::GetBody(e);
	const bool ground = body && body->onGround, breathing = input.sprint && dragon["element"];
	if (breathing)
		Breathe(e, dragon, look, dt, rider);
	if (!Airborne(e)) {
		if (input.jump) {
			TakeOff(e);
			entity::Animate(e, "takeoff");
			return true;
		}
		const double yaw = Turned(entity::Yaw(e), std::atan2(look.x, -look.z), 2 * dt), speed = input.forward * 5;
		const Vec3 a = Heading(yaw), v = entity::Velocity(e);
		if (input.forward != 0)
			entity::SetYaw(e, yaw);
		entity::SetVelocity(e, {a.x * speed, v.y, a.z * speed});
		entity::Animate(e, breathing ? "breathe" : "", breathing);
		return true;
	}
	const Vec3 side{-look.z, 0, look.x};
	Vec3 d = look * input.forward + side * (input.right * 0.6);
	if (input.jump)
		d.y += 0.7;
	Fly(e, d, dragon.Num("fly", 15), dt, breathing);
	if (ground && !input.jump && look.y < 0.1)
		Land(e);
	return true;
}

// ── Dragon lié à un joueur ──────────────────────────────────────────────────

/// Grandit, reste ou suit son maître (en vol s'il est loin), et attaque ce qu'il attaque.
bool Bond(Entity e, const Value &, double dt) {
	if (!Owned(e))
		return false;
	const Value dragon = Dragon(e);
	const Vec3 at = entity::Pos(e);
	if (const double left = entity::Prop(e, "growing").AsNumber(); left > 0) {
		(void)Waiting(e, "growing", dt);
		if (std::floor(left) != std::floor(left - dt))
			ApplyGrowth(e, dragon);
		if (Random() < dt * 0.05)
			game::Sound("dragons:baby", at, 0.6);
	}
	(void)Waiting(e, "strike", dt);
	const double size = std::max(0.2, entity::Scale(e));
	if (const Entity foe = Entity::From(entity::Prop(e, "angry_at")); entity::Exists(foe) && !OwnedBy(e, foe) && Grown(e) > 0.3 && (entity::Pos(foe) - at).LengthSq() < 900) {
		const Vec3 to = entity::Pos(foe) - at;
		const double flat = std::hypot(to.x, to.z);
		entity::SetYaw(e, Turned(entity::Yaw(e), YawTo(at, entity::Pos(foe)), 3 * dt));
		if (dragon["element"] && flat < 16) {
			Breathe(e, dragon, to, dt);
			entity::Animate(e, "breathe", true);
			entity::Stop(e);
		} else {
			entity::Move(e, to.x / std::max(0.1, flat), to.z / std::max(0.1, flat), 5);
			if (flat < 3 * size + 1 && entity::Prop(e, "strike").IsNil()) {
				entity::Animate(e, "slam");
				entity::Damage(foe, dragon.Num("slam", 10) * size, e);
				entity::SetProp(e, "strike", 1.2);
			}
		}
		return true;
	}
	if (entity::Prop(e, "stay").Truthy()) {
		Land(e);
		entity::Stop(e);
		entity::Animate(e, game::Night() ? "sleep" : "sit", true);
		return true;
	}
	const Entity owner = OwnerNear(e, 160);
	if (!owner) {
		Land(e);
		entity::Stop(e);
		return true;
	}
	const Vec3 to = entity::Pos(owner) - at;
	const double flat = std::hypot(to.x, to.z), close = 3 + 5 * size;
	const auto body = entity::GetBody(owner);
	const bool high = !body || body->flying || to.y > 6 || flat > 30;
	if (high && !Airborne(e) && flat > close)
		TakeOff(e);
	if (Airborne(e)) {
		if (flat < close && !high) {
			const auto own = entity::GetBody(e);
			Fly(e, {0, -0.3, 0}, 12, dt, false);
			if (own && own->onGround)
				Land(e);
		} else {
			Fly(e, flat > close ? Unit(to + Vec3{0, 3, 0}) : Vec3{0, std::clamp(to.y * 0.2, -0.4, 0.4), 0}, flat > 40 ? 18 : 9, dt, false);
		}
		return true;
	}
	entity::Animate(e, "");
	if (flat > close) {
		entity::Move(e, to.x / flat, to.z / flat, flat > 14 ? 6 : 3);
		entity::LookToward(e, to.x, to.z);
	} else {
		entity::Stop(e);
	}
	return true;
}

// ── Dragon sauvage ──────────────────────────────────────────────────────────

/// Nid : une cuvette de terre et de pierre marquées par l'élément, des os et un œuf.
void BuildNest(Entity e, const Value &nest, const Value &colours) {
	const Vec3 p = entity::Pos(e);
	const auto body = entity::GetBody(e);
	const int ground = Floor(p.y - (body ? body->half.y : 1) - 0.5);
	const std::string soil = nest[0].ToString(), stone = nest[1].ToString(), bones = nest[2].ToString();
	for (int dx = -7; dx <= 7; ++dx)
		for (int dz = -7; dz <= 7; ++dz) {
			const double r = std::hypot(dx, dz) + Random() * 0.8;
			if (r > 7.4)
				continue;
			const int x = p.X() + dx, z = p.Z() + dz;
			const auto top = world::Surface(x, z);
			if (!top || std::abs(*top - ground) > 6)
				continue;
			(void)world::Set(x, *top, z, Random() < 0.6 ? soil : stone);
			if (r > 5.4) // rebord
				(void)world::Set(x, *top + 1, z, Random() < 0.75 ? stone : bones);
			else if (r > 3 && Random() < 0.06)
				(void)world::Set(x, *top + 1, z, bones);
		}
	if (Random() < 0.6)
		if (const auto top = world::Surface(p.X() + 2, p.Z() + 2))
			(void)world::Set(p.X() + 2, *top + 1, p.Z() + 2, nest[3].ToString() + RandomOf(colours.Items()).ToString());
}

Entity Intruder(Entity e, const Value &dragon) {
	const Vec3 at = entity::Pos(e);
	if (const Entity foe = Entity::From(entity::Prop(e, "angry_at")); entity::Exists(foe) && (entity::Pos(foe) - at).LengthSq() < 64 * 64)
		return foe;
	if (game::Mode() != "survival" || game::Difficulty() == "peaceful")
		return {};
	const double range = dragon.Num("range", 16);
	const Entity p = entity::NearestPlayer(e, range);
	// À pas de loup, on approche un dragon qui dort.
	return p && (!entity::Prop(e, "asleep").Truthy() || !entity::Sneaking(p) || (entity::Pos(p) - at).LengthSq() < 36) ? p : Entity{};
}

bool Reign(Entity e, const Value &, double dt) {
	const Value dragon = Dragon(e);
	const Vec3 at = entity::Pos(e);
	const auto body = entity::GetBody(e);
	const bool ground = body && body->onGround;
	if (ground && entity::Prop(e, "home").IsNil()) { // premier contact avec le sol : il est chez lui
		entity::SetProp(e, "home", List{at.x, at.y, at.z});
		if (dragon["nest"] && voxel::Setting("nests").Truthy())
			BuildNest(e, dragon["nest"], dragon["colours"]);
	}
	(void)Waiting(e, "strike", dt);
	if (const Entity foe = Intruder(e, dragon)) {
		if (entity::Prop(e, "asleep").Truthy() || entity::Prop(e, "roused").IsNil()) {
			entity::SetProp(e, "asleep", {});
			entity::SetProp(e, "roused", true);
			game::Sound(dragon.Str("element") == "ice" ? "dragons:roar_ice" : "dragons:roar_fire", at);
			entity::Animate(e, "roar");
		}
		const Vec3 to = entity::Pos(foe) - at;
		const double flat = std::max(0.1, std::hypot(to.x, to.z)), reach = 5 * entity::Scale(e);
		if (flat > 30 || to.y > 7)
			TakeOff(e);
		if (Airborne(e)) {
			const bool breath = dragon["element"] && flat < 22;
			const Vec3 station = entity::Pos(foe) + Vec3{0, 8, 0} - at; // tourne au-dessus de sa proie
			Fly(e, Unit(station + Vec3{-to.z, 0, to.x} * 0.5) * (flat < 10 ? 0.4 : 1.0), 11, dt, breath);
			if (breath)
				Breathe(e, dragon, to, dt);
			else if (!dragon["element"] && flat < 4) // la vouivre pique
				Land(e);
			if (flat < 9 && Random() < dt * 0.2)
				Land(e);
			return true;
		}
		entity::SetYaw(e, Turned(entity::Yaw(e), YawTo(at, entity::Pos(foe)), 2.5 * dt));
		if (flat < reach && std::abs(to.y) < 5) {
			entity::Stop(e);
			if (entity::Prop(e, "strike").IsNil()) {
				entity::Animate(e, "slam");
				game::Sound(dragon["element"] ? "dragons:slam" : "dragons:bite", at);
				entity::Damage(foe, dragon.Num("slam", 12), e);
				if (dragon["effect"] && entity::Exists(foe))
					entity::Effect(foe, dragon.Str("effect"), 5);
				entity::SetProp(e, "strike", 1.8);
			}
		} else if (dragon["element"] && flat < 18) {
			entity::Stop(e);
			entity::Animate(e, "breathe", true);
			Breathe(e, dragon, to, dt);
		} else {
			entity::Animate(e, "");
			entity::Move(e, to.x / flat, to.z / flat, 5);
		}
		return true;
	}
	entity::SetProp(e, "roused", {});

	// Rien à défendre : repos sur le nid, rondes en plein jour.
	const Vec3 home = entity::Prop(e, "home") ? Vec3::From(entity::Prop(e, "home")) : at;
	const double away = std::hypot(home.x - at.x, home.z - at.z);
	if (Airborne(e)) {
		if (!Waiting(e, "patrol", dt)) { // rentre se poser
			Fly(e, away > 5 ? Unit(home - at) : Vec3{0, -0.45, 0}, away > 12 ? 11 : 6, dt, false);
			if (ground)
				Land(e);
			return true;
		}
		const double angle = std::atan2(at.z - home.z, at.x - home.x) + 0.35;
		const Vec3 next = home + Vec3{std::cos(angle) * 34, 24, std::sin(angle) * 34};
		Fly(e, Unit(next - at), 11, dt, false);
		return true;
	}
	entity::Stop(e);
	const bool sleeps = dragon.Flag("diurnal") ? game::Night() : !game::Night() ? entity::Prop(e, "nap").Truthy() : true;
	entity::SetProp(e, "asleep", sleeps ? Value(true) : Value());
	entity::Animate(e, sleeps ? "sleep" : "", sleeps);
	if (Random() < dt * 0.02)
		entity::SetProp(e, "nap", entity::Prop(e, "nap").Truthy() ? Value() : Value(true));
	if (!sleeps && Random() < dt * 0.04) {
		entity::SetProp(e, "patrol", 45);
		TakeOff(e);
	}
	return true;
}

// ── Œufs ────────────────────────────────────────────────────────────────────

bool RightClimate(Cell c, bool fire) {
	for (int dx = -1; dx <= 1; ++dx)
		for (int dy = -1; dy <= 1; ++dy)
			for (int dz = -1; dz <= 1; ++dz) {
				const std::string block = world::Get(c.x + dx, c.y + dy, c.z + dz);
				if (fire ? block.contains("fire") && !block.starts_with("dragons:") ? true : block.contains("lava") || block.contains("magma") || block.contains("campfire")
						 : block.ends_with("_ice") || block == "vanilla:ice" || block.contains("snow_block"))
					return true;
			}
	return false;
}

bool TouchEgg(const Event &ev) {
	if (ev.Str("button") == "left")
		return true;
	const Entity p = ev.Ent("player");
	const Cell c = ev.At();
	const std::string block = ev.Str("block");					// dragons:egg_fire_red
	const std::string look = block.substr(block.find("egg_") + 4); // fire_red
	const bool fire = look.starts_with("fire");
	if (!RightClimate(c, fire)) {
		game::Say(p, i18n::Msg(Message(fire ? "cold" : "warm")));
		return false;
	}
	(void)world::Set(c, "vanilla:air");
	const Entity egg = world::Spawn("dragons:hatching_egg", {c.x + 0.5, double(c.y), c.z + 0.5});
	if (!egg)
		return false;
	entity::SetSkin(egg, "dragons:entities/hatching_egg/" + look);
	entity::SetProp(egg, "look", look);
	entity::SetProp(egg, "owner", entity::PlayerName(p));
	entity::SetProp(egg, "hatching", 12);
	entity::Animate(egg, "hatch", true);
	game::Say(p, i18n::Msg(Message("hatching")));
	return false;
}

bool Hatch(Entity e, const Value &, double dt) {
	const std::string look = entity::Prop(e, "look").ToString(), element = look.substr(0, look.find('_'));
	entity::Stop(e);
	if (Waiting(e, "hatching", dt) || element.empty())
		return true;
	const Vec3 at = entity::Pos(e);
	const Value owner = entity::Prop(e, "owner");
	entity::Remove(e);
	const Entity child = world::Spawn(std::format("dragons:{}_dragon", element), at);
	if (!child)
		return true;
	entity::SetSkin(child, std::format("dragons:entities/{}_dragon/{}", element, look.substr(look.find('_') + 1)));
	entity::SetProp(child, "owner", owner);
	entity::SetProp(child, "growing", voxel::Setting("growth_time").AsNumber(1200));
	ApplyGrowth(child, Dragon(child));
	game::Sound("dragons:baby", at);
	if (const Entity p = OwnerNear(child, 64))
		game::Say(p, i18n::Msg(Message("born")));
	return true;
}

// ── Mains du joueur et commandes ────────────────────────────────────────────

bool Touch(const Event &ev) {
	if (ev.Str("button") == "left")
		return true;
	const Entity e = ev.Ent("entity"), p = ev.Ent("player");
	const Value dragon = Dragon(e);
	const std::string item = ev.Str("held");
	if (dragon["food"].Contains(item)) {
		if (!Owned(e) && !dragon["tame"])
			return true;
		if (!game::Creative())
			(void)entity::Take(p, item);
		game::Sound("eat", entity::Pos(e), 0.7);
		entity::Heal(e, 12);
		if (!Owned(e) && Random() < dragon.Num("tame")) {
			entity::SetProp(e, "owner", entity::PlayerName(p));
			entity::SetProp(e, "angry_at", {});
			game::Say(p, i18n::Msg(Message("tamed")));
		} else if (const double left = entity::Prop(e, "growing").AsNumber(); left > 0) {
			entity::SetProp(e, "growing", std::max(0.5, left - 0.04 * voxel::Setting("growth_time").AsNumber(1200)));
			ApplyGrowth(e, dragon);
		}
		return false;
	}
	if (!OwnedBy(e, p))
		return true;
	if (entity::Sneaking(p)) {
		const bool stay = !entity::Prop(e, "stay").Truthy();
		entity::SetProp(e, "stay", stay ? Value(true) : Value());
		game::Say(p, i18n::Msg(Message(stay ? "stay" : "follow")));
	} else if (Grown(e) < 0.45) {
		game::Say(p, i18n::Msg(Message("too_young"), Floor(Grown(e) * 100)));
	} else if (entity::Riders(e).empty() && entity::Mount(p, e, Vec3::From(dragon["seat"]) * entity::Scale(e))) {
		entity::SetProp(e, "stay", {});
		game::Say(p, i18n::Msg(Message("riding")));
	}
	return false;
}

/// Lie-dragon : le plus proche des dragons du joueur le rejoint.
bool Call(const Event &ev) {
	const Entity p = ev.Ent("player");
	const Vec3 at = entity::Pos(p);
	Entity best{};
	for (const Entity e : world::Near(at, 400, "#dragon"))
		if (OwnedBy(e, p) && (!best || (entity::Pos(e) - at).LengthSq() < (entity::Pos(best) - at).LengthSq()))
			best = e;
	if (!best) {
		game::Say(p, i18n::Msg(Message("none")));
		return false;
	}
	const Vec3 f = entity::Forward(p);
	entity::SetProp(best, "stay", {});
	entity::SetPos(best, at + Vec3{f.x * 6, 3, f.z * 6});
	game::Sound("dragons:roar", at);
	return false;
}

std::string Command(Entity sender, const Args &args) {
	const std::string kind = args.empty() ? "fire_dragon" : args[0], mode = args.size() > 1 ? args[1] : "";
	const std::string id = "dragons:" + kind;
	if (!content::Get("entity", id)["dragon"])
		return i18n::Msg("plugin.dragons.command.dragon.usage");
	const Vec3 f = entity::Forward(sender);
	const auto place = [=](auto &&again) -> void {
		if (!entity::Exists(sender))
			return;
		const Vec3 at = entity::Pos(sender) + Vec3{f.x * 14, 0, f.z * 14};
		if (!world::Loaded(at.X(), at.Y(), at.Z())) {
			(void)voxel::After(0.5, [=] { again(again); });
			return;
		}
		const auto top = world::Surface(at.X(), at.Z());
		const Entity e = world::Spawn(id, {at.x, top ? *top + 1.0 : at.y, at.z});
		if (!e || (mode != "mine" && mode != "baby"))
			return;
		entity::SetProp(e, "owner", entity::PlayerName(sender));
		if (mode == "baby") {
			entity::SetProp(e, "growing", voxel::Setting("growth_time").AsNumber(1200));
			ApplyGrowth(e, Dragon(e));
		}
	};
	place(place);
	return i18n::Msg(Message("spawned"), i18n::Msg(std::format("entity.dragons.{}.name", kind)));
}

void Init() {
	voxel::Behavior("dragons:ride", Ride);
	voxel::Behavior("dragons:bond", Bond);
	voxel::Behavior("dragons:reign", Reign);
	voxel::Behavior("dragons:hatch", Hatch);
	voxel::Function("dragons:call", Call);
	voxel::Interact("#dragon_egg", TouchEgg);
	for (const std::string &id : content::Ids("entity"))
		if (content::Get("entity", id)["dragon"])
			voxel::Interact(id, Touch);
	voxel::On("entity_damaged", [](const Event &ev) { // le dragon lié défend son maître et l'aide à l'attaque
		const Entity e = ev.Ent("entity"), source = ev.Ent("source");
		if (!source || !entity::Exists(e))
			return;
		for (const Entity p : {e, source})
			if (!entity::PlayerName(p).empty())
				for (const Entity ally : world::Near(entity::Pos(p), 40, "#dragon"))
					if (const Entity foe = p == e ? source : e; ally != foe && OwnedBy(ally, p) && !OwnedBy(foe, p))
						entity::SetProp(ally, "angry_at", foe);
	});
	voxel::Command("dragon", i18n::Msg("plugin.dragons.command.dragon.usage"), i18n::Msg("plugin.dragons.command.dragon.description"), {.roles = "creative"}, Command);
}

} // namespace

VOXELIA_PLUGIN(Init)
