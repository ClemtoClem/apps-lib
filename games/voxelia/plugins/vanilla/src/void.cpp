// Dimension du Néant : sol friable, instabilité qui croît si l'on s'attarde, zones d'effacement, portes
// impossibles, Gomme du Néant, Effaceur.
#include <utility>

#include "dimensions.hpp"

namespace vanilla {

namespace {

constexpr double kForever = 1000000; // secondes

struct Crumbling {
	Cell at;
	std::string dimension;
	double left = 0;
};
struct Room {
	Cell center;
	Entity actor;
	std::string dimension;
};
struct Lingering {
	double x = 0, z = 0;	///< là où le joueur s'attarde
	double seconds = 0;
};
struct Void {
	std::vector<Crumbling> crumbling;
	std::vector<Room> rooms; ///< salles à bâtir, une fois le monde chargé autour du joueur
	std::map<uint64_t, Lingering> lingering;
	double timer = 0;
};

/// Gomme du Néant : efface le bloc visé.
void Erase(const Event &ev) {
	const auto hit = Aim(ev.Ent("player"), 8);
	if (!hit)
		return;
	if (hit->name == "vanilla:bedrock" || content::BlockHasTag(hit->name, "altar") || content::BlockHasTag(hit->name, "portal"))
		return game::Say(i18n::Msg("plugin.vanilla.msg.void.unerasable"));
	world::Set(hit->block, "vanilla:air");
	game::Sound("ghost", hit->block.Center());
}

// ── Porte impossible : une salle immense derrière une porte d'un bloc ───────

std::string RoomKey(std::string_view prefix, Cell c) { return std::format("{}_{}_{}_{}", prefix, c.x, c.y, c.z); }

void BuildRoom(Cell o) {
	const Cell low = o + Cell{-11, 0, -11}, high = o + Cell{11, 9, 11};
	world::Fill(low, high, "vanilla:air");
	world::Fill(low, high, "vanilla:monolith_stone", "hollow"); // les six faces
	for (int dx = -8; dx <= 8; dx += 4)
		for (int dz = -8; dz <= 8; dz += 4)
			world::Set(o + Cell{dx, 9, dz}, "vanilla:void_beacon");
	for (const int dx : {-11, 11})
		for (const int dy : {3, 6})
			for (int dz = -9; dz <= 9; dz += 3)
				world::Set(o + Cell{dx, dy, dz}, "vanilla:void_runes");
	world::Set(o + Cell{0, 1, 9}, "vanilla:void_door");
	world::Set(o + Cell{6, 1, -6}, "vanilla:void_altar");
	world::Drop("vanilla:void_fragment", 3, {o.x + 0.5, o.y + 1.5, o.z + 0.5});
	game::Say(i18n::Msg("plugin.vanilla.msg.room.enter"));
}

void EnterRoom(Entity actor, Cell door) {
	if (const Value back = world::Data(RoomKey("pocket_back", door))) {
		entity::SetPos(actor, {back[0].AsNumber(), back[1].AsNumber(), back[2].AsNumber()});
		return game::Say(i18n::Msg("plugin.vanilla.msg.room.leave"));
	}
	const std::string key = RoomKey("pocket", door);
	const Value known = world::Data(key);
	const Cell room = known ? Cell{known[0].AsInt(), known[1].AsInt(), known[2].AsInt()} : Cell{door.x + 2000, 200, door.z}; // très loin, au-dessus des îles
	if (!known) {
		world::SetData(key, List{room.x, room.y, room.z});
		world::SetData(RoomKey("pocket_back", room + Cell{0, 1, 9}), List{door.x + 0.5, door.y + 1, door.z + 1.5});
		State<Void>().rooms.push_back({room, actor, world::Dimension()});
	}
	entity::SetPos(actor, {room.x + 0.5, room.y + 2.0, room.z + 0.5});
}

void BuildPendingRooms() {
	auto &rooms = State<Void>().rooms;
	if (rooms.empty())
		return;
	const std::string here = world::Dimension();
	for (Room r : std::exchange(rooms, {})) {
		if (r.dimension != here || !entity::Exists(r.actor))
			continue;
		const Cell o = r.center;
		if (world::Loaded(o + Cell{-12, 0, -12}, o + Cell{12, 10, 12}) && world::Loaded(o + Cell{-12, 10, 12}, o + Cell{12, 0, -12}))
			BuildRoom(o);
		else
			rooms.push_back(r);
		entity::SetPos(r.actor, {o.x + 0.5, o.y + 2.0, o.z + 0.5}); // personne ne tombe en attendant
	}
}

// ── Sol friable et instabilité ──────────────────────────────────────────────

void Crumble(double dt) {
	auto &crumbling = State<Void>().crumbling;
	if (crumbling.empty())
		return;
	const std::string here = world::Dimension();
	for (Crumbling c : std::exchange(crumbling, {})) {
		c.left -= dt;
		if (c.dimension != here)
			continue;
		if (c.left > 0) {
			crumbling.push_back(std::move(c));
		} else if (world::Get(c.at) == "vanilla:void_crumble") {
			world::Set(c.at, "vanilla:air");
			game::Sound("sand_dug", c.at.Center());
		}
	}
}

/// Plus on reste au même endroit, plus le Néant le défait. Appelé toutes les deux secondes.
void Unravel(Entity p) {
	const Vec3 at = entity::Pos(p);
	const auto [it, fresh] = State<Void>().lingering.try_emplace(p.bits, Lingering{at.x, at.z, 0});
	Lingering &here = it->second;
	if (std::hypot(here.x - at.x, here.z - at.z) > 20)
		here = {at.x, at.z, 0};
	here.seconds += 2;
	const double t = here.seconds;
	if (t == 26)
		game::Say(p, i18n::Msg("plugin.vanilla.msg.void.closing"));
	if (t > 25 && !Untouchable()) {
		const double reach = 3 + std::min(6, Floor((t - 25) / 8));
		for (int i = 1 + Floor((t - 25) / 10); i > 0; --i) {
			const double a = Random() * 6.283, d = 2 + Random() * reach;
			if (t > 70 || d > 2.5)
				Vanish({Floor(at.x + std::cos(a) * d), at.Y() - 1 - RandomInt(3), Floor(at.z + std::sin(a) * d)}, kForever, "vanilla:air");
		}
		if (t > 40 && Random() < 0.2)
			world::Spawn("vanilla:void_watcher", at + Vec3{10, 1, 0});
	}
	// Zones d'effacement : outils, gestes et jambes perdent leur efficacité.
	if (world::Biome(at.X(), at.Z()) == "vanilla:void_erasure") {
		entity::Effect(p, "mining_fatigue", 3, 2);
		entity::Effect(p, "slowness", 3);
		Notice(p, "erasure", 30, i18n::Msg("plugin.vanilla.msg.void.erasure"));
	}
}

// ── Créatures ───────────────────────────────────────────────────────────────

/// Observateur : vous regarde à distance… jusqu'à ce que vous vous attardiez.
bool Watch(Entity e, const Value &, double dt) {
	static const Value kBlow(Map{{"damage", 4}});
	const Entity target = entity::NearestPlayer(e, 32);
	if (!target)
		return false;
	const Vec3 to = entity::Pos(target) - entity::Pos(e);
	const double d = std::max(0.01, std::hypot(to.x, to.z));
	const auto &lingering = State<Void>().lingering;
	const auto it = lingering.find(target.bits);
	entity::LookToward(e, to.x, to.z);
	if (it != lingering.end() && it->second.seconds > 60 && !Untouchable()) {
		GoToward(e, entity::Pos(target), 3.4);
		Melee(e, target, kBlow, dt);
	} else if (d < 12) {
		entity::Move(e, -to.x / d, -to.z / d, 2.5);
	} else if (d > 20) {
		entity::Move(e, to.x / d, to.z / d, 2);
	} else {
		entity::Stop(e);
	}
	return true;
}

/// L'Effaceur : détruit l'arène autour de lui, anneau après anneau.
bool EraserPowers(Entity e, const Value &, double dt) {
	if (!PowerReady(e, "erase", 3, dt))
		return false;
	const Entity target = entity::NearestPlayer(e, 40);
	if (!target)
		return false;
	const Vec3 p = entity::Pos(target), center = entity::Pos(e);
	const int ring = std::max(3, entity::Prop(e, "ring").AsInt(3));
	for (int i = 0; i < 24; ++i) {
		const double a = i * 0.2618;
		Vanish({Floor(center.x + std::cos(a) * ring), p.Y() - 1, Floor(center.z + std::sin(a) * ring)}, kForever, "vanilla:air");
	}
	entity::SetProp(e, "ring", ring >= 12 ? 3 : ring + 1);
	if (Random() < 0.3) {
		entity::SetPos(e, p + Vec3{6, 3, 0});
		game::Say(target, i18n::Msg("plugin.vanilla.msg.boss.eraser_moves"));
	}
	return false;
}

} // namespace

void RegisterVoid() {
	voxel::Function("use_void_eraser", Erase);

	voxel::On("block_use", [](const Event &ev) {
		if (ev.Str("block") != "vanilla:void_door")
			return true;
		EnterRoom(ev.Ent("actor"), ev.At());
		return false;
	});
	voxel::On("entity_touch_block", [](const Event &ev) {
		auto &crumbling = State<Void>().crumbling;
		if (ev.Str("block") == "vanilla:void_crumble" && ev.Flag("landed") && !std::ranges::contains(crumbling, ev.At(), &Crumbling::at))
			crumbling.push_back({ev.At(), world::Dimension(), 1.5 + Random()});
	});
	voxel::On("dimension_changed", [](const Event &ev) { State<Void>().lingering.erase(ev.Ent("player").bits); });

	voxel::System("void_dimension", [](double dt) {
		Crumble(dt);
		BuildPendingRooms();
		if (!InDimension("void"))
			return;
		Void &v = State<Void>();
		v.timer -= dt;
		if (v.timer > 0)
			return;
		v.timer = 2;
		std::ranges::for_each(entity::Players(), Unravel);
	});

	voxel::Behavior("watch", Watch);
	voxel::Behavior("eraser_powers", EraserPowers);
	OnBossDeath("vanilla:eraser", i18n::Msg("plugin.vanilla.msg.boss.eraser_dead"));
}

} // namespace vanilla
