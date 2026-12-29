// Animaux de ferme, compagnons et faune, d'après le mod Luanti « Animalia » (ElCeejo) : lait, tonte, teinture,
// ponte, reproduction, apprivoisement, monte, chasse, vol et bancs de poissons. S'y ajoutent le cerf, le sanglier, la
// chouette et le naturaliste.
//
// Ce que permet chaque espèce est écrit dans la section « husbandry » de son entité :
//   {"food": […], "tame": 0.3, "breed": true, "milk": true, "sit": true, "guard": true,
//    "shear": {"bare": image, "regrow": s}, "lays": {"item", "every", "only"}, "ride": {"speed", "gallop", "jump", "seat"}}
#include <string>

#include <voxelia/plugins/sdk.hpp>

using namespace voxelia::sdk;

namespace {

constexpr double kChildScale = 0.45, kLoveTime = 30, kBreedRest = 240;

Value Husbandry(Entity e) { return content::Get("entity", entity::Kind(e))["husbandry"]; }
std::string Message(std::string_view key) { return std::format("plugin.menagerie.msg.{}", key); }
bool Child(Entity e) { return entity::Prop(e, "growing").AsNumber() > 0; }
std::string Owner(Entity e) { return entity::Prop(e, "owner").ToString(); }
bool Owned(Entity e) { return !entity::Prop(e, "owner").IsNil(); }

Entity OwnerNear(Entity e, double range) {
	if (!Owned(e))
		return {};
	const std::string name = Owner(e);
	const Vec3 at = entity::Pos(e);
	for (const Entity p : entity::Players())
		if (entity::PlayerName(p) == name && (entity::Pos(p) - at).LengthSq() < range * range)
			return p;
	return {};
}

/// Compte à rebours rangé dans l'entité ; vrai au moment où il s'achève.
bool Elapsed(Entity e, std::string_view key, double dt) {
	const double left = entity::Prop(e, key).AsNumber();
	if (left <= 0)
		return false;
	entity::SetProp(e, key, left > dt ? Value(left - dt) : Value());
	return left <= dt;
}

/// Va vers `target` en le regardant ; rend la distance horizontale.
double Approach(Entity e, Vec3 target, double speed) {
	const Vec3 d = target - entity::Pos(e);
	const double distance = std::max(0.01, std::hypot(d.x, d.z));
	entity::Move(e, d.x / distance, d.z / distance, speed);
	entity::LookToward(e, d.x, d.z);
	return distance;
}

void Hearts(Entity e, std::string_view block = "vanilla:red_wool") {
	const Vec3 p = entity::Pos(e);
	world::Particles({p.X(), p.Y() + 1, p.Z()}, block, {.count = 8, .speed = 1, .size = 0.09, .life = 0.8});
}

// ── Soins : petits, ponte, laine, suivi du maître ───────────────────────────

void Birth(Entity mother, Entity father) {
	for (const Entity e : {mother, father}) {
		entity::SetProp(e, "love", {});
		entity::SetProp(e, "rest", kBreedRest);
	}
	const Vec3 at = entity::Pos(mother);
	const auto body = entity::GetBody(mother);
	const Entity child = world::Spawn(entity::Kind(mother), {at.x, at.y - (body ? body->half.y : 0.5), at.z});
	if (!child)
		return;
	if (const std::string skin = Random() < 0.5 ? entity::Skin(mother) : entity::Skin(father); !skin.empty())
		entity::SetSkin(child, skin);
	if (entity::Skin(child).ends_with("_saddled") || entity::Skin(child).ends_with("/shorn"))
		entity::SetSkin(child, content::Get("entity", entity::Kind(mother))["assets"]["skins"][0].AsString());
	entity::SetProp(child, "growing", voxel::Setting("growth_time").AsNumber(300));
	entity::SetScale(child, kChildScale);
	if (Owned(mother))
		entity::SetProp(child, "owner", Owner(mother));
	Hearts(child);
}

/// Deux adultes nourris se rejoignent.
bool Court(Entity e, double dt) {
	if (entity::Prop(e, "love").AsNumber() <= 0)
		return false;
	(void)Elapsed(e, "love", dt);
	for (const Entity other : world::Near(entity::Pos(e), 10, entity::Kind(e))) {
		if (other == e || entity::Prop(other, "love").AsNumber() <= 0)
			continue;
		if (Approach(e, entity::Pos(other), 1.6) < 1.6)
			Birth(e, other);
		return true;
	}
	return false;
}

void Lay(Entity e, const Value &lays, double dt) {
	if (!lays || Child(e) || (lays["only"] && !entity::Skin(e).contains(lays.Str("only"))))
		return;
	if (entity::Prop(e, "laying").IsNil() || Elapsed(e, "laying", dt)) {
		if (!entity::Prop(e, "laid").IsNil()) {
			(void)world::Drop(lays.Str("item"), 1, entity::Pos(e));
			game::Sound("pickup", entity::Pos(e), 0.4);
		}
		entity::SetProp(e, "laid", true);
		entity::SetProp(e, "laying", lays.Num("every", 300) * (0.7 + 0.6 * Random()));
	}
}

bool Tend(Entity e, const Value &, double dt) {
	const Value care = Husbandry(e);
	if (const double growing = entity::Prop(e, "growing").AsNumber(); growing > 0) {
		const double whole = std::max(1.0, voxel::Setting("growth_time").AsNumber(300));
		if (Elapsed(e, "growing", dt))
			entity::SetScale(e, 1);
		else if (std::floor(growing) != std::floor(growing - dt)) // une fois par seconde
			entity::SetScale(e, 1 - (1 - kChildScale) * std::clamp(growing / whole, 0.0, 1.0));
	}
	(void)Elapsed(e, "rest", dt);
	Lay(e, care["lays"], dt);
	if (Elapsed(e, "fleece", dt))
		entity::SetSkin(e, entity::Prop(e, "coat").AsString());

	if (entity::Prop(e, "sitting").Truthy()) {
		entity::Stop(e);
		entity::Animate(e, "sit", true);
		return true;
	}
	if (Court(e, dt))
		return true;
	// Un appât en main attire toutes les espèces ; le compagnon, lui, ne quitte pas son maître.
	if (const Entity near = entity::NearestPlayer(e, voxel::Setting("lure_range").AsNumber(9)); near && care["food"].Contains(entity::Held(near))) {
		if (Approach(e, entity::Pos(near), 1.9) < 2)
			entity::Stop(e);
		return true;
	}
	if (care.Flag("sit"))
		if (const Entity owner = OwnerNear(e, 48)) {
			const Vec3 to = entity::Pos(owner);
			const double d = (to - entity::Pos(e)).LengthSq();
			if (d > 24 * 24 && entity::GetBody(owner).value_or(entity::Body{}).onGround) {
				entity::SetPos(e, to);
				return true;
			}
			if (d > 5 * 5) {
				(void)Approach(e, to, d > 100 ? 5 : 2.6);
				return true;
			}
		}
	return false;
}

// ── Mains du joueur ─────────────────────────────────────────────────────────

void Spend(Entity p, std::string_view item) {
	if (!game::Creative())
		(void)entity::Take(p, item);
}

bool Feed(Entity e, Entity p, const std::string &item, const Value &care) {
	if (!care["food"].Contains(item))
		return false;
	Spend(p, item);
	game::Sound("eat", entity::Pos(e), 0.6);
	entity::Animate(e, "eat");
	entity::Heal(e, 4);
	if (const double chance = care.Num("tame"); chance > 0 && !Owned(e)) {
		if (Random() < chance) {
			entity::SetProp(e, "owner", entity::PlayerName(p));
			Hearts(e);
			game::Say(p, i18n::Msg(Message("tamed")));
		} else {
			world::Particles({entity::Pos(e).X(), entity::Pos(e).Y() + 1, entity::Pos(e).Z()}, "vanilla:gray_concrete", {.count = 5, .speed = 0.8, .size = 0.08, .life = 0.6});
		}
		return true;
	}
	if (Child(e)) { // bien nourri, il grandit plus vite
		entity::SetProp(e, "growing", std::max(0.5, entity::Prop(e, "growing").AsNumber() * 0.8));
	} else if (care.Flag("breed") && entity::Prop(e, "rest").IsNil()) {
		entity::SetProp(e, "love", kLoveTime);
		Hearts(e);
	}
	return true;
}

bool Milk(Entity e, Entity p, const std::string &item, const Value &care) {
	if (!care.Flag("milk") || item != "vanilla:bucket" || Child(e))
		return false;
	(void)entity::Take(p, item);
	(void)entity::Give(p, "vanilla:milk_bucket");
	game::Sound("splash", entity::Pos(e), 0.5);
	return true;
}

/// Tonte et teinture : l'image du mouton est la couleur de sa laine.
bool Fleece(Entity e, Entity p, const std::string &item, const Value &care) {
	const Value &shear = care["shear"];
	if (!shear || Child(e))
		return false;
	const std::string skin = entity::Skin(e).empty() ? content::Get("entity", entity::Kind(e))["assets"]["skins"][0].ToString() : entity::Skin(e);
	const bool bare = skin == shear.Str("bare");
	if (item == "vanilla:shears" && !bare) {
		const std::string colour = skin.substr(skin.rfind('/') + 1);
		(void)world::Drop(std::format("vanilla:{}_wool", colour), 1 + RandomInt(3), entity::Pos(e) + Vec3{0, 0.5, 0});
		entity::SetProp(e, "coat", skin);
		entity::SetProp(e, "fleece", shear.Num("regrow", 240));
		entity::SetSkin(e, shear.Str("bare"));
		game::Sound("cloth", entity::Pos(e));
		return true;
	}
	if (constexpr std::string_view kDye = "_dye"; item.ends_with(kDye) && !bare) {
		const std::string colour = item.substr(item.find(':') + 1, item.size() - item.find(':') - 1 - kDye.size());
		const std::string dyed = skin.substr(0, skin.rfind('/') + 1) + colour;
		if (dyed != skin) {
			Spend(p, item);
			entity::SetSkin(e, dyed);
		}
		return true;
	}
	return false;
}

bool Saddle(Entity e, Entity p, const std::string &item, const Value &care) {
	const Value &ride = care["ride"];
	if (!ride || Child(e))
		return false;
	const std::string skin = entity::Skin(e);
	const bool saddled = skin.ends_with("_saddled");
	if (item == "vanilla:saddle" && !saddled) {
		if (!Owned(e)) {
			entity::Animate(e, "rear");
			game::Say(p, i18n::Msg(Message("wild")));
			return true;
		}
		Spend(p, item);
		entity::SetSkin(e, skin + "_saddled");
		game::Sound("equip", entity::Pos(e));
		return true;
	}
	if (!saddled || !entity::Riders(e).empty())
		return false;
	if (entity::Sneaking(p)) { // reprendre la selle
		entity::SetSkin(e, skin.substr(0, skin.size() - std::string_view("_saddled").size()));
		(void)entity::Give(p, "vanilla:saddle");
		return true;
	}
	if (entity::Mount(p, e, Vec3::From(ride["seat"])))
		game::Say(p, i18n::Msg(Message("riding")));
	return true;
}

bool Touch(const Event &ev) {
	if (ev.Str("button") == "left")
		return true;
	const Entity e = ev.Ent("entity"), p = ev.Ent("player");
	const std::string item = ev.Str("held");
	const Value care = Husbandry(e);
	if (Feed(e, p, item, care) || Milk(e, p, item, care) || Fleece(e, p, item, care) || Saddle(e, p, item, care))
		return false;
	if (care.Flag("sit") && Owned(e) && Owner(e) == entity::PlayerName(p)) {
		const bool sit = !entity::Prop(e, "sitting").Truthy();
		entity::SetProp(e, "sitting", sit ? Value(true) : Value());
		entity::Animate(e, sit ? "sit" : "", sit);
		return false;
	}
	return true;
}

// ── Monte ───────────────────────────────────────────────────────────────────

bool Ride(Entity e, const Value &, double dt) {
	const auto riders = entity::Riders(e);
	if (riders.empty())
		return false;
	const Value ride = Husbandry(e)["ride"];
	const player::Input input = player::GetInput(riders.front());
	const double wanted = input.forward * (input.forward < 0 ? 2 : input.sprint ? ride.Num("gallop", 11) : ride.Num("speed", 6));
	const double yaw = entity::Yaw(e) + input.right * 2.4 * dt;
	entity::SetYaw(e, yaw);
	const Vec3 v = entity::Velocity(e), ahead{std::sin(yaw), 0, -std::cos(yaw)};
	const double pace = v.x * ahead.x + v.z * ahead.z, next = pace + std::clamp(wanted - pace, -16 * dt, 9 * dt);
	const auto body = entity::GetBody(e);
	const double up = input.jump && body && body->onGround ? ride.Num("jump", 10) : v.y;
	entity::SetVelocity(e, {ahead.x * next, up, ahead.z * next});
	return true;
}

// ── Chasse et ruses ─────────────────────────────────────────────────────────

/// Poursuit celui qui l'a frappé, ce que frappe son maître (« guard »), ou une proie de « targets ».
bool Hunt(Entity e, const Value &params, double dt) {
	const double range = params.Num("range", 12);
	const Vec3 at = entity::Pos(e);
	Entity prey = Entity::From(entity::Prop(e, "angry_at"));
	if (!entity::Exists(prey) || (entity::Pos(prey) - at).LengthSq() > range * range * 2 || entity::PlayerName(prey) == Owner(e))
		prey = {};
	if (!prey && Child(e))
		return false;
	if (!prey && !Owned(e) && entity::Prop(e, "fed").AsNumber() <= 0)
		for (const Value &kind : params["targets"].Items())
			if (const auto found = world::Near(at, range, kind.AsString()); !found.empty()) {
				prey = found.front();
				break;
			}
	(void)Elapsed(e, "fed", dt);
	(void)Elapsed(e, "bite", dt);
	if (!prey)
		return false;
	const Vec3 to = entity::Pos(prey);
	const double distance = Approach(e, to, params.Num("speed", 3.5));
	if (content::Get("entity", entity::Kind(e))["physics"].Flag("flies")) {
		const Vec3 v = entity::Velocity(e);
		entity::SetVelocity(e, {v.x, std::clamp((to.y - at.y) * 2, -5.0, 5.0), v.z});
	}
	if (distance < 1.5 && std::abs(to.y - at.y) < 1.6 && entity::Prop(e, "bite").IsNil()) {
		entity::Animate(e, "attack");
		entity::Damage(prey, params.Num("damage", 2), e);
		entity::SetProp(e, "bite", 1);
		if (!entity::Exists(prey))
			entity::SetProp(e, "fed", 180); // repu
	}
	return true;
}

/// L'opossum fait le mort devant un joueur debout.
bool PlayDead(Entity e, const Value &params, double) {
	const Entity p = entity::NearestPlayer(e, params.Num("range", 4));
	const bool dead = p && !entity::Sneaking(p);
	if (dead != entity::Prop(e, "feint").Truthy()) {
		entity::SetProp(e, "feint", dead ? Value(true) : Value());
		entity::Animate(e, dead ? "feint" : "", dead);
	}
	if (dead)
		entity::Stop(e);
	return dead;
}

/// L'animal farouche fuit le joueur qui approche debout ; accroupi, on peut s'approcher de près.
bool Skittish(Entity e, const Value &params, double) {
	const double range = params["range"] ? params.Num("range") : voxel::Setting("flee_distance").AsNumber(7), sneakRange = params.Num("sneakRange", 2.2);
	const Vec3 p = entity::Pos(e);
	for (const Entity player : entity::Players()) {
		const Vec3 at = entity::Pos(player);
		if (std::hypot(p.x - at.x, p.z - at.z) >= (entity::Sneaking(player) ? sneakRange : range))
			continue;
		(void)Approach(e, p + (p - at), params["speed"] ? params.Num("speed") : voxel::Setting("flee_speed").AsNumber(4)); // droit à l'opposé
		return true;
	}
	return false;
}

/// Le rat ronge les cultures mûres (étiquette « ripe » d'un plugin de culture).
bool Nibble(Entity e, const Value &, double dt) {
	if (Random() > dt * 0.05)
		return false;
	const Vec3 p = entity::Pos(e);
	const Cell c{p.X(), p.Y(), p.Z()};
	if (world::Info(c.x, c.y, c.z).tags.Contains("ripe")) {
		entity::Animate(e, "eat");
		(void)world::Set(c, "vanilla:air");
	}
	return false;
}

// ── Vol et nage ─────────────────────────────────────────────────────────────

double Turned(double yaw, double wanted, double most) { return yaw + std::clamp(std::remainder(wanted - yaw, 6.283185307), -most, most); }

/// Vol libre : tourne en douceur, garde sa hauteur au-dessus du sol et, en bande, la direction des voisins.
bool Flutter(Entity e, const Value &params, double dt) {
	const Vec3 p = entity::Pos(e);
	if (params.Flag("night") && !game::Night() && entity::NearestPlayer(e, 90)) { // rentre dormir
		entity::Remove(e);
		return true;
	}
	double heading = entity::Prop(e, "heading").AsNumber(entity::Yaw(e));
	if (Random() < dt * 0.5)
		heading += (Random() - 0.5) * 2.4;
	if (params.Flag("flock"))
		if (const auto near = world::Near(p, 8, entity::Kind(e)); near.size() > 1) {
			Vec3 middle{};
			for (const Entity other : near)
				middle = middle + entity::Pos(other) * (1.0 / static_cast<double>(near.size()));
			if ((middle - p).LengthSq() > 9)
				heading = std::atan2(middle.x - p.x, -(middle.z - p.z));
		}
	const double yaw = Turned(entity::Yaw(e), heading, 2.2 * dt), speed = params.Num("speed", 3.2);
	const Vec3 ahead{std::sin(yaw), 0, -std::cos(yaw)};
	const Cell front{Floor(p.x + ahead.x * 2), p.Y(), Floor(p.z + ahead.z * 2)};
	const bool blocked = world::Info(front.x, front.y, front.z).solid;
	if (blocked)
		heading = yaw + (Random() < 0.5 ? 1.6 : -1.6);
	const auto ground = world::Surface(p.X(), p.Z());
	const double floor = ground && *ground < p.y ? *ground : p.y - 3, wanted = floor + 5 + 2 * std::sin(static_cast<double>(e.bits % 17) + p.x * 0.1);
	entity::SetProp(e, "heading", heading);
	entity::SetYaw(e, yaw);
	entity::SetVelocity(e, {ahead.x * speed, blocked ? 2.5 : std::clamp(wanted - p.y, -1.6, 1.6), ahead.z * speed});
	return true;
}

bool InWater(Vec3 p) { return world::Info(p.X(), p.Y(), p.Z()).liquid; }

/// Banc de poissons : chacun suit la bande sans quitter l'eau ; hors de l'eau, il se débat.
bool Shoal(Entity e, const Value &, double dt) {
	const Vec3 p = entity::Pos(e);
	if (!InWater(p)) {
		entity::Animate(e, "flop", true);
		if (const auto body = entity::GetBody(e); body && body->onGround && Random() < dt * 3)
			entity::SetVelocity(e, {(Random() - 0.5) * 3, 4, (Random() - 0.5) * 3});
		if (Random() < dt * 0.3)
			entity::Damage(e, 1);
		return true;
	}
	entity::Animate(e, "");
	double heading = entity::Prop(e, "heading").AsNumber(entity::Yaw(e)) + (Random() - 0.5) * 3 * dt;
	double depth = std::sin(p.x * 0.3 + p.z * 0.2 + static_cast<double>(e.bits % 11)) * 0.4;
	if (const Entity player = entity::NearestPlayer(e, 3)) // s'écarte du nageur
		heading = std::atan2(p.x - entity::Pos(player).x, -(p.z - entity::Pos(player).z));
	else if (const auto near = world::Near(p, 6, entity::Kind(e)); near.size() > 1 && near.front() != e)
		heading = Turned(heading, entity::Yaw(near.front()), 1.2 * dt);
	const double yaw = Turned(entity::Yaw(e), heading, 3 * dt);
	const Vec3 ahead{std::sin(yaw), 0, -std::cos(yaw)};
	if (!InWater(p + ahead * 1.2))
		heading = yaw + 1.8;
	if (!InWater(p + Vec3{0, 0.8, 0}))
		depth = -0.6;
	entity::SetProp(e, "heading", heading);
	entity::SetYaw(e, yaw);
	entity::SetVelocity(e, {ahead.x * 1.6, depth, ahead.z * 1.6});
	return true;
}

// ── Commande ────────────────────────────────────────────────────────────────

/// Pose les animaux en ligne devant le joueur, dès que le terrain est chargé.
void Release(const std::string &id, int count, Entity sender, Vec3 f) {
	const Vec3 at = entity::Pos(sender);
	const auto place = [&](int i) {
		const double side = (i - (count - 1) / 2.0) * 1.8;
		return Vec3{at.x + f.x * 6 - f.z * side, at.y, at.z + f.z * 6 + f.x * side};
	};
	for (int i = 0; i < count; ++i)
		if (const Vec3 to = place(i); !world::Loaded(to.X(), to.Y(), to.Z())) {
			(void)voxel::After(0.5, [=] {
				if (entity::Exists(sender))
					Release(id, count, sender, f);
			});
			return;
		}
	const bool flies = content::Get("entity", id)["physics"].Flag("flies");
	for (int i = 0; i < count; ++i) {
		const Vec3 to = place(i);
		const auto top = world::Surface(to.X(), to.Z());
		(void)world::Spawn(id, {to.x, flies ? at.y + 1 : top ? *top + 1.0 : at.y, to.z});
	}
}

std::string NameOf(std::string_view species) { return i18n::Msg(std::format("entity.menagerie.{}.name", species)); }

/// Espèces présentes autour du joueur, et météo.
std::string Info(Entity sender, const std::vector<std::string> &names) {
	std::string found;
	for (const std::string &name : names)
		if (const size_t count = world::Near(entity::Pos(sender), 128, "menagerie:" + name).size())
			found += "\n  " + i18n::Msg(Message("info.species"), NameOf(name), name, count);
	return i18n::Msg(Message("info.title")) + (found.empty() ? "\n  " + i18n::Msg(Message("info.none")) : found) + "\n  " +
		   i18n::Msg(Message("info.weather"), i18n::Msg("game.weather." + world::Weather()), Floor(world::WeatherIntensity() * 100));
}

std::string Command(Entity sender, const Args &args) {
	std::vector<std::string> names;
	for (const std::string &id : content::Ids("entity"))
		if (id.starts_with("menagerie:"))
			names.push_back(id.substr(id.find(':') + 1));
	if (!args.empty() && args[0] == "info")
		return Info(sender, names);
	if (args.empty() || !std::ranges::contains(names, args[0]))
		return i18n::Msg(Message("species"), Join(names, ", "));
	const int count = args.size() > 1 ? static_cast<int>(std::clamp(ToNumber(args[1]).value_or(1), 1.0, 12.0)) : 1;
	Release("menagerie:" + args[0], count, sender, entity::Forward(sender));
	return i18n::Msg(Message("spawned"), count, NameOf(args[0]));
}

void Init() {
	voxel::Behavior("menagerie:tend", Tend);
	voxel::Behavior("menagerie:ride", Ride);
	voxel::Behavior("menagerie:hunt", Hunt);
	voxel::Behavior("menagerie:play_dead", PlayDead);
	voxel::Behavior("menagerie:skittish", Skittish);
	voxel::Behavior("menagerie:nibble", Nibble);
	voxel::Behavior("menagerie:flutter", Flutter);
	voxel::Behavior("menagerie:shoal", Shoal);
	for (const std::string &id : content::Ids("entity"))
		if (content::Get("entity", id)["husbandry"])
			voxel::Interact(id, Touch);
	voxel::On("entity_damaged", [](const Event &ev) {
		const Entity e = ev.Ent("entity"), source = ev.Ent("source");
		if (!source || !entity::Exists(e))
			return;
		if (entity::HasTag(e, "poisonous"))
			entity::Effect(source, "poison", 5);
		// Le gardien défend son maître et l'aide à l'attaque.
		for (const Entity p : {e, source})
			if (const std::string name = entity::PlayerName(p); !name.empty())
				for (const Entity ally : world::Near(entity::Pos(p), 20, "menagerie:wolf"))
					if (const Entity foe = p == e ? source : e; ally != foe && Owner(ally) == name && Owner(foe) != name)
						entity::SetProp(ally, "angry_at", foe);
	});
	voxel::Command("menagerie", i18n::Msg("plugin.menagerie.command.menagerie.usage"), i18n::Msg("plugin.menagerie.command.menagerie.description"), {.roles = "creative"}, Command);
}

} // namespace

VOXELIA_PLUGIN(Init)
