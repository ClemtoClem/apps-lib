// Doubles portes : deux portes pareilles, côte à côte et dans le même sens, s'ouvrent ensemble, charnières à
// l'extérieur. La porte miroir d'un modèle est dans blocks/double_doors.json
// (« door »: {"base": porte d'origine, "side": côté des charnières}).
#include <utility>

#include "vanilla.hpp"

namespace vanilla {

namespace {

struct Twin {
	std::string id;
	int side = 1;
};
struct Doors {
	bool loaded = false, busy = false; ///< busy : bascule de la seconde porte en cours
	std::map<std::string, Twin> mirrors, bases; ///< porte d'origine → miroir, et l'inverse
};

Doors &Load() {
	Doors &d = State<Doors>();
	if (!std::exchange(d.loaded, true))
		for (const std::string &id : content::Ids("block", "door_mirror")) {
			const Value door = BlockDef(id)["door"];
			const std::string base = Qualify(door.Str("base"), "vanilla");
			d.mirrors[base] = {id, door.Int("side", 1)};
			d.bases[id] = {base, door.Int("side", 1)};
		}
	return d;
}

/// Décalage local (dx, 0) tourné selon l'orientation.
Cell Turn(int dx, int orient) {
	switch (Mod(orient, 4)) {
	case 0: return {dx, 0, 0};
	case 1: return {0, 0, dx};
	case 2: return {-dx, 0, 0};
	default: return {0, 0, -dx};
	}
}

void ToMirror(Cell at, const std::string &mirror, int orient) {
	const int turned = (orient + 2) % 4;
	const std::string top = Qualify(BlockDef(mirror)["parts"][0].Str("block"), "vanilla");
	world::Set(at, mirror, turned);
	world::Set(at + Cell{0, 1, 0}, top, turned);
}

} // namespace

void RegisterDoors() {
	voxel::On("block_placed", [](const Event &ev) {
		const std::string block = ev.Str("block");
		const auto &mirrors = Load().mirrors;
		const auto it = mirrors.find(block);
		if (it == mirrors.end() || !features::Enabled("vanilla:double_doors"))
			return;
		const auto &[mirror, side] = it->second;
		const Cell at = ev.At();
		const int orient = world::Param(at);
		const Cell free = Turn(side, orient); // côté opposé aux charnières
		auto same = [&](Cell c) { return world::Get(c) == block && world::Param(c) == orient; };
		// Voisine du côté des charnières : c'est la nouvelle porte qui change de côté.
		if (same(at - free))
			ToMirror(at, mirror, orient);
		// Voisine de l'autre côté : c'est elle qui change, si elle n'a pas déjà sa jumelle.
		else if (same(at + free) && world::Get(at + free + free) != mirror)
			ToMirror(at + free, mirror, orient);
	});

	voxel::On("block_toggled", [](const Event &ev) {
		Doors &doors = Load();
		if (doors.busy || !features::Enabled("vanilla:double_doors"))
			return;
		const std::string from = ev.Str("from");
		auto it = doors.bases.find(from);
		if (it == doors.bases.end() && (it = doors.mirrors.find(from)) == doors.mirrors.end())
			return;
		// L'orientation de la porte fermée dit où est la jumelle.
		int orient = world::Param(ev.At());
		if (ev.Str("to").ends_with("_open"))
			orient -= BlockDef(from)["interact"].Int("turn");
		const Cell twin = ev.At() + Turn(it->second.side, orient);
		if (world::Get(twin) != it->second.id)
			return;
		doors.busy = true;
		world::Toggle(twin.x, twin.y, twin.z);
		doors.busy = false;
	});
}

} // namespace vanilla
