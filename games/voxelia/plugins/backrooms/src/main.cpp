// Plugin « backrooms » : labyrinthes, ambiance sonore de chaque niveau, lampes à détecteur.
//
// La dimension (world/dimensions/) reçoit les joueurs morts de suffocation (« enterOnDeath ») ; chaque niveau
// est une dimension, reliée aux suivantes par un ascenseur (plugin elevators) ; les portes sous un panneau EXIT
// ramènent au monde ordinaire.
#include <map>

#include "maze.hpp"

namespace backrooms {

namespace {

bool IsBackrooms(std::string_view dimension) { return dimension.starts_with("backrooms:"); }
bool InBackrooms() { return IsBackrooms(world::Dimension()); }

// ── Ambiance : une boucle par niveau, et un bruit de temps en temps ─────────

const game::AmbientOptions kLoop{.channel = "backrooms", .loop = true, .fadeIn = 4, .fadeOut = 5, .music = true};
const game::AmbientOptions kDetail{.channel = "backrooms_detail", .fadeIn = 1, .fadeOut = 2};
constexpr std::string_view kDetails[] = {"backrooms:backrooms_creak", "backrooms:backrooms_ligh_buzz", "backrooms:backrooms_ventilation", "backrooms:backrooms_ventilation_motor",
										 "backrooms:backrooms_drip"};

std::string_view LoopOf(std::string_view biome) {
	static constexpr std::pair<std::string_view, std::string_view> kLoops[] = {{"backrooms:level_lobby", "backrooms:backrooms_amb_city"},
																			   {"backrooms:level_hotel", "backrooms:backrooms_amb_hotel"},
																			   {"backrooms:level_hospital", "backrooms:backrooms_amb_hospital"},
																			   {"backrooms:level_parking", "backrooms:backrooms_amb_parking"},
																			   {"backrooms:level_pool", "backrooms:backrooms_amb_pool"}};
	for (const auto &[level, sound] : kLoops)
		if (level == biome)
			return sound;
	return {};
}

struct Listener {
	std::string level; ///< biome dont l'ambiance joue
	double check = 0, detail = 9;
};
struct Ambience {
	std::map<std::string, Listener> players;
};
Listener &ListenerOf(Entity p) { return State<Ambience>().players[entity::PlayerName(p)]; }

void UpdateAmbience(double dt) {
	const auto players = entity::Players();
	if (players.empty() || !InBackrooms())
		return;
	Listener &l = ListenerOf(players[0]);
	l.check -= dt;
	if (l.check <= 0) {
		l.check = 0.5;
		const Vec3 p = entity::Pos(players[0]);
		if (std::string biome = world::Biome(p.X(), p.Z()); biome != l.level) {
			l.level = std::move(biome);
			if (const auto sound = LoopOf(l.level); !sound.empty())
				game::Ambient(sound, 0.6, kLoop);
			else
				game::StopAmbient(kLoop.channel, kLoop.fadeOut);
		}
	}
	l.detail -= dt;
	if (l.detail <= 0) {
		l.detail = 20 + Random() * 25;
		game::Ambient(RandomOf(kDetails), 0.35, kDetail);
	}
}

void ChangeDimension(const Event &ev) {
	const std::string to = ev.Str("to");
	const bool was = IsBackrooms(ev.Str("from")), is = IsBackrooms(to);
	if (to == "backrooms:backrooms" && !was)
		game::Say(i18n::Msg("plugin.backrooms.msg.arrival"));
	if (is || was)
		ListenerOf(ev.Ent("player")) = {};
	if (was && !is) {
		game::Say(i18n::Msg("plugin.backrooms.msg.departure"));
		game::StopAmbient(kLoop.channel, kLoop.fadeOut);
		game::StopAmbient(kDetail.channel, kDetail.fadeOut);
	}
}

// ── Lampes à détecteur ──────────────────────────────────────────────────────
// « sensor » d'un bloc : {near, radius, sound} l'allume à l'approche d'un joueur, {far, radius} l'éteint quand il
// s'éloigne. Seuls les plafonds proches sont regardés.

struct Sensor {
	std::optional<BlockId> near, far;
	double radius = 6;
	std::string sound;
};
struct Sensors {
	bool loaded = false;
	std::map<BlockId, Sensor> blocks;
	std::vector<Cell> lit;
	double clock = 0;
};

const std::map<BlockId, Sensor> &SensorBlocks() {
	Sensors &s = State<Sensors>();
	if (!s.loaded) {
		s.loaded = true;
		for (const std::string &id : content::Ids("block"))
			if (const Value d = content::Get("block", id)["sensor"])
				s.blocks[world::Id(id)] = {d["near"] ? world::Find(d.Str("near")) : std::nullopt, d["far"] ? world::Find(d.Str("far")) : std::nullopt, d.Num("radius", 6), d.Str("sound")};
	}
	return s.blocks;
}

bool Within(Vec3 p, Cell c, double r) { return (p - Vec3{c.x + 0.5, static_cast<double>(c.y), c.z + 0.5}).LengthSq() <= r * r; }

void LightNear(Vec3 p) {
	const auto &sensors = SensorBlocks();
	for (int y = p.Y(); y < p.Y() + 6; ++y)
		for (int x = p.X() - 6; x <= p.X() + 6; ++x)
			for (int z = p.Z() - 6; z <= p.Z() + 6; ++z) {
				const auto it = sensors.find(world::At(x, y, z));
				const Cell c{x, y, z};
				if (it == sensors.end() || !it->second.near || !Within(p, c, it->second.radius))
					continue;
				world::Set(x, y, z, *it->second.near, world::Param(c));
				State<Sensors>().lit.push_back(c);
				if (!it->second.sound.empty())
					game::Sound(it->second.sound, c.Center(), 0.5);
			}
}

void UpdateSensors(double dt) {
	Sensors &s = State<Sensors>();
	s.clock -= dt;
	if (s.clock > 0 || !InBackrooms())
		return;
	s.clock = 0.4;
	std::vector<Vec3> around;
	for (const Entity p : entity::Players())
		around.push_back(entity::Pos(p));
	std::ranges::for_each(around, LightNear);
	std::erase_if(s.lit, [&](Cell c) {
		const auto it = SensorBlocks().find(world::At(c.x, c.y, c.z));
		if (it == SensorBlocks().end() || !it->second.far)
			return true;
		if (std::ranges::any_of(around, [&](Vec3 p) { return Within(p, c, it->second.radius); }))
			return false;
		world::Set(c.x, c.y, c.z, *it->second.far, world::Param(c));
		return true;
	});
}

} // namespace

static void Init() {
	for (const char *id : {"backrooms:backrooms", "backrooms:level_2", "backrooms:level_4", "backrooms:level_5", "backrooms:level_37"})
		RegisterMaze(id);

	// Gaines des labyrinthes, pour le plugin elevators, qui y met les cabines en service.
	voxel::Service("elevators:shaft", [](std::span<const Value> a) -> Value {
		if (a.size() < 2 || !IsBackrooms(a[0].AsString()))
			return {};
		const auto s = FindShaft(std::string(a[0].AsString()), a[1].AsString());
		return s ? Value(Map{{"x", s->x}, {"y", s->y}, {"z", s->z}, {"bottom", s->bottom}}) : Value();
	});

	voxel::On("dimension_changed", ChangeDimension);
	voxel::System("backrooms_ambience", UpdateAmbience, {.perPlayer = true});
	voxel::System("backrooms_sensors", UpdateSensors);
	voxel::On("portal_used", [](const Event &ev) {
		if (InBackrooms())
			game::Sound("backrooms:backrooms_elevator_ding", entity::Pos(ev.Ent("player")) + Vec3{0, 1, 0});
	});
}

} // namespace backrooms

VOXELIA_PLUGIN(backrooms::Init)
