// Lieu : une arène flottante au-dessus du centre du monde, et la salle d'attente vitrée qui la surplombe.
#include "arena.hpp"

namespace arena {

namespace {

constexpr int kHalf = 20, kFloor = 180, kWall = 9, kLobby = kFloor + 16, kLobbyHalf = 7;

/// Abris symétriques : aucun coin n'est plus favorable qu'un autre.
void Cover(int x, int z, int height, std::string_view block) {
	for (const int sx : {-1, 1})
		for (const int sz : {-1, 1})
			(void)world::Fill({sx * x, kFloor + 1, sz * z}, {sx * (x + 1), kFloor + height, sz * (z + 1)}, block);
}

} // namespace

void Build() {
	Match &m = State<Match>();
	const Cell a{-kHalf - 1, kFloor - 1, -kHalf - 1}, b{kHalf + 1, kLobby + 6, kHalf + 1};
	if (m.built || !world::Loaded(a, b) || !world::Loaded({a.x, a.y, b.z}, {b.x, b.y, a.z}))
		return;
	m.built = true;
	if (world::Get(0, kFloor, 0) == "vanilla:chiseled_stone_bricks") // déjà bâtie : le monde l'a gardée
		return;
	(void)world::Fill({-kHalf, kFloor - 1, -kHalf}, {kHalf, kFloor, kHalf}, "vanilla:stone_bricks");
	(void)world::Fill({-kHalf, kFloor + 1, -kHalf}, {kHalf, kFloor + kWall, kHalf}, "vanilla:stone_bricks", "walls");
	(void)world::Fill({-kHalf + 1, kFloor + 1, -kHalf + 1}, {kHalf - 1, kFloor + kWall, kHalf - 1}, "vanilla:air");
	(void)world::Fill({-3, kFloor, -3}, {3, kFloor, 3}, "vanilla:red_sandstone");
	(void)world::Set(0, kFloor, 0, "vanilla:chiseled_stone_bricks");
	Cover(6, 6, 3, "vanilla:mossy_stone_bricks");
	Cover(12, 4, 2, "vanilla:hay_block");
	Cover(4, 13, 2, "vanilla:hay_block");
	Cover(14, 14, 4, "vanilla:cobble");
	for (int k = -16; k <= 16; k += 8)
		for (const int s : {-kHalf, kHalf}) {
			(void)world::Set(k, kFloor + 5, s, "vanilla:sea_lantern");
			(void)world::Set(s, kFloor + 5, k, "vanilla:sea_lantern");
		}
	// Salle d'attente : on voit le combat à travers le sol.
	(void)world::Fill({-kLobbyHalf, kLobby, -kLobbyHalf}, {kLobbyHalf, kLobby + 5, kLobbyHalf}, "vanilla:glass", "hollow");
	(void)world::Fill({-kLobbyHalf, kLobby, -kLobbyHalf}, {kLobbyHalf, kLobby, kLobbyHalf}, "vanilla:quartz_block", "outline");
	for (const int x : {-kLobbyHalf, kLobbyHalf})
		for (const int z : {-kLobbyHalf, kLobbyHalf})
			(void)world::Fill({x, kLobby + 1, z}, {x, kLobby + 5, z}, "vanilla:sea_lantern");
}

Vec3 LobbySpot() { return {Random() * 6 - 2.5, kLobby + 2.0, Random() * 6 - 2.5}; }

Vec3 FightSpot() {
	Vec3 best{0.5, kFloor + 2.0, 0.5};
	double farthest = -1;
	for (int tries = 0; tries < 24; ++tries) {
		const int x = RandomInt(2 * kHalf - 3) - kHalf + 2, z = RandomInt(2 * kHalf - 3) - kHalf + 2;
		if (world::At(x, kFloor + 1, z) != kAir || world::At(x, kFloor + 2, z) != kAir)
			continue;
		double nearest = 1e9;
		for (const Fighter &f : State<Match>().fighters)
			if (const auto p = entity::FindPos(f.entity); p && p->y < kLobby)
				nearest = std::min(nearest, std::hypot(p->x - x, p->z - z));
		if (nearest > farthest) {
			farthest = nearest;
			best = {x + 0.5, kFloor + 2.0, z + 0.5};
		}
	}
	return best;
}

bool Inside(Cell c) { return std::abs(c.x) <= kHalf + 1 && std::abs(c.z) <= kHalf + 1 && c.y >= kFloor - 2 && c.y <= kLobby + 6; }

} // namespace arena
