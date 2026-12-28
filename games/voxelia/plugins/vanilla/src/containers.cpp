// Rangements : coffres, tonneaux, armoires… Tout bloc dont la définition porte « container » :
//
//   "container": {"slots": 27, "columns": 9, "title": "Coffre", "openSound": …, "closeSound": …}
//
// Clic droit : il s'ouvre (accroupi : on peut poser un bloc contre lui). Son contenu est gardé avec le monde,
// tombe au sol quand on le casse, et un bloc neuf est toujours vide.
#include "vanilla.hpp"

namespace vanilla {

namespace {

constexpr double kReach = 8; // plus loin, la fenêtre se ferme

struct Opened {
	std::string id, title, closeSound;
	Entity player;
	Cell at;
	int columns = 9, slots = 27;
};
struct Containers {
	std::map<std::string, Opened> opened; ///< par nom de joueur
};

std::string KeyOf(Cell c) { return std::format("box:{},{},{}", c.x, c.y, c.z); }
bool IsBox(const Event &ev) { return ev.Str("id").starts_with("box:"); }
Value ContainerAt(Cell c) { return BlockDef(world::Get(c))["container"]; }

void Show(const Opened &o, const Value &items) {
	game::OpenUi(o.player, "slots", {{"id", o.id}, {"title", o.title}, {"columns", o.columns}, {"slots", o.slots}, {"items", items ? items : Value(List{})}});
}

} // namespace

void RegisterContainers() {
	voxel::On("block_use", [](const Event &ev) {
		const Entity actor = ev.Ent("actor");
		const Cell at = ev.Root();
		const Value box = ContainerAt(at);
		if (!box || !features::Enabled("vanilla:containers") || entity::Sneaking(actor))
			return true;
		const Opened o{KeyOf(at), TitleMessage(world::Get(at), box.Str("title")), box.Str("closeSound"), actor, at, box.Int("columns", 9), box.Int("slots", 27)};
		State<Containers>().opened[entity::PlayerName(actor)] = o;
		if (box["openSound"])
			game::Sound(box.Str("openSound"), at.Center(), 0.7);
		Show(o, world::Data(o.id));
		return false;
	});

	voxel::On("slots_changed", [](const Event &ev) {
		if (!IsBox(ev))
			return;
		world::SetData(ev.Str("id"), ev["items"]);
		// Un autre joueur regarde le même rangement : il voit le changement.
		const auto opened = State<Containers>().opened;
		for (const auto &[name, o] : opened)
			if (o.id == ev.Str("id") && o.player != ev.Ent("player"))
				Show(o, ev["items"]);
	});

	voxel::On("slots_closed", [](const Event &ev) {
		if (!IsBox(ev))
			return;
		world::SetData(ev.Str("id"), ev["items"]);
		auto &opened = State<Containers>().opened;
		const auto it = opened.find(entity::PlayerName(ev.Ent("player")));
		if (it == opened.end() || it->second.id != ev.Str("id"))
			return;
		if (!it->second.closeSound.empty())
			game::Sound(it->second.closeSound, it->second.at.Center(), 0.7);
		opened.erase(it);
	});

	// Cassé : le contenu tombe, même en créatif.
	voxel::On("block_broken", [](const Event &ev) {
		const std::string key = KeyOf(ev.At());
		if (!BlockDef(ev.Str("block"))["container"])
			return;
		const Value items = world::Data(key);
		for (const Value &it : items.Items())
			world::Drop(it[1].AsString(), it[2].AsInt(), ev.At().Center() - Vec3{0, 0.1, 0});
		world::SetData(key, {});
	});

	// Posé : vide (l'ancien contenu d'un rangement détruit par une explosion est perdu).
	voxel::On("block_placed", [](const Event &ev) {
		if (BlockDef(ev.Str("block"))["container"])
			world::SetData(KeyOf(ev.At()), {});
	});

	// Rangement détruit pendant qu'il est ouvert, ou joueur parti : la fenêtre se ferme.
	voxel::System("containers", [](double) {
		std::vector<Entity> close;
		std::erase_if(State<Containers>().opened, [&](const auto &entry) {
			const Opened &o = entry.second;
			if (!entity::Exists(o.player))
				return true;
			if (ContainerAt(o.at) && DistanceSq(entity::Pos(o.player), o.at.Center()) <= kReach * kReach)
				return false;
			close.push_back(o.player);
			return true;
		});
		std::ranges::for_each(close, game::CloseUi);
	});
}

} // namespace vanilla
