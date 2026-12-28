// Portails : un bloc dont la définition porte « portal » mène dans une autre dimension.
//
//   "portal": {"dimension": "vanilla:inverted", "delay": 1.2}     secondes à attendre dedans
//   "portal": {"dimension": "@return", …}                      là d'où l'on vient
//   "portal": {"dimension": "@main", …}                        le monde ordinaire
//
// À la première arrivée, un portail de retour est bâti (« arrival » de la dimension).
#include <utility>

#include "vanilla.hpp"

namespace vanilla {

namespace {

struct Traveller {
	double inside = 0;	 ///< temps passé dans le portail
	bool locked = false; ///< il faut sortir du portail avant d'en reprendre un
};
struct Portals {
	std::map<std::string, Traveller> players;
	Value journey;		   ///< d'où l'on part : {dim, x, y, z}
	std::string afterlife; ///< dimension qui accueille le joueur mort
};

Value PortalAt(Vec3 p) { return BlockDef(world::Get(CellOf(p)))["portal"]; }

/// Départ vers `target` ; le point de départ est gardé pour le retour.
bool Leave(Entity e, const std::string &target) {
	if (target == "@return")
		if (const Value back = world::Data("return_to"))
			return entity::Travel(e, back.Str("dim"), Vec3::From(back));
	if (target.starts_with('@'))
		return entity::Travel(e, world::DefaultDimension());
	const Vec3 p = entity::Pos(e);
	State<Portals>().journey = Map{{"dim", world::Dimension()}, {"x", p.x}, {"y", p.y + 0.2}, {"z", p.z}};
	if (entity::Travel(e, target))
		return true;
	State<Portals>().journey = {};
	return false;
}

void Update(Entity e, double dt) {
	const Vec3 p = entity::Pos(e);
	Traveller &t = State<Portals>().players[entity::PlayerName(e)];
	Value portal = PortalAt(p);
	if (!portal)
		portal = PortalAt(p - Vec3{0, 0.8, 0});
	if (!portal) {
		t = {};
		return;
	}
	if (t.locked)
		return;
	if (t.inside == 0)
		game::Sound("teleport", p);
	t.inside += dt;
	if (t.inside < portal.Num("delay", 1))
		return;
	t = {.inside = 0, .locked = true};
	const std::string target = portal.Str("dimension");
	voxel::Emit("portal_used", {{"player", e}, {"to", target}});
	if (!Leave(e, target))
		game::Say(i18n::Msg("plugin.vanilla.msg.portal.inert"));
}

/// Cadre et portail de retour à côté du point d'arrivée.
void BuildReturn(Entity e, const std::string &frame, const std::string &portal) {
	const Vec3 p = entity::Pos(e);
	const Cell at{p.X() + 3, Floor(p.y - 0.9), p.Z()};
	for (int dx = -1; dx <= 2; ++dx)
		for (int dy = 0; dy <= 4; ++dy) {
			const bool edge = dx == -1 || dx == 2 || dy == 0 || dy == 4;
			world::Set(at + Cell{dx, dy - 1, 0}, edge ? frame : portal);
		}
	for (int dx = -4; dx <= 2; ++dx) // de quoi marcher jusqu'au portail
		for (int dz = -1; dz <= 1; ++dz)
			if (const Cell c = at + Cell{dx, -1, dz}; world::Get(c) == "vanilla:air")
				world::Set(c, frame);
}

} // namespace

void RegisterPortals() {
	// Voyage demandé par un autre plugin : « @return » (portail de retour) ramènera ici.
	voxel::Service("vanilla:travel", [](std::span<const Value> a) { return Value(a.size() > 1 && Leave(Entity::From(a[0]), std::string(a[1].AsString()))); });

	voxel::System("portals", [](double dt) {
		for (const Entity e : entity::Players())
			Update(e, dt);
	}, {.perPlayer = true});

	voxel::On("dimension_changed", [](const Event &ev) {
		Portals &s = State<Portals>();
		const Entity player = ev.Ent("player");
		s.players[entity::PlayerName(player)] = {.inside = 0, .locked = true};
		if (s.journey)
			world::SetData("return_to", std::exchange(s.journey, {}));
		const std::string to = ev.Str("to");
		const Value arrival = content::Get("dimension", to)["arrival"];
		if (!arrival || world::Data("portal_built"))
			return;
		world::SetData("portal_built", true);
		BuildReturn(player, Qualify(arrival.Str("frame"), PluginOf(to)), Qualify(arrival.Str("portal"), PluginOf(to)));
	});

	// Mourir ailleurs : une dimension dont « enterOnDeath » contient la cause de la mort accueille le joueur.
	voxel::On("entity_died", [](const Event &ev) {
		if (ev.Str("kind") != "voxel:player" && ev.Str("kind") != "vanilla:player")
			return;
		for (const std::string &id : content::Ids("dimension"))
			if (id != world::Dimension() && content::Get("dimension", id)["enterOnDeath"].Contains(ev.Str("cause")))
				State<Portals>().afterlife = id;
	});
	voxel::On("player_respawn", [](const Event &) {
		Portals &s = State<Portals>();
		if (s.afterlife.empty())
			return;
		s.journey = {};
		player::Travel(std::exchange(s.afterlife, {}));
	});
}

} // namespace vanilla
