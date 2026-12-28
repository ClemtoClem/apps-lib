// Générateur « Archipel » : la même île de départ tous les 160 blocs, et deux îlots à rejoindre.
#include <voxelia/plugins/gen.hpp>

#include "skyblock.hpp"

namespace skyblock {

namespace {

/// Disque dont le dessous finit en pointe ; `top` sur `depth` blocs, puis `under`.
void Lump(Cell c, int radius, BlockId top, BlockId middle, BlockId under) {
	for (int dx = -radius; dx <= radius; ++dx)
		for (int dz = -radius; dz <= radius; ++dz) {
			const double edge = radius + 0.4 - std::hypot(dx, dz) - 0.8 * gen::Random(c.x + dx, 0, c.z + dz);
			if (edge <= 0)
				continue;
			const int x = c.x + dx, z = c.z + dz, bottom = c.y - 1 - Floor(edge * 1.3 + gen::Random(x, 1, z) * 2);
			gen::Fill({x, bottom, z}, {x, c.y, z}, under);
			gen::Fill({x, std::max(bottom, c.y - 2), z}, {x, c.y, z}, middle);
			gen::Set(x, c.y, z, top);
		}
}

void Tree(Cell base) {
	const BlockId log = world::Id("vanilla:oak_log"), leaves = world::Id("vanilla:oak_leaves");
	for (int dy = 3; dy <= 6; ++dy) {
		const int r = dy < 5 ? 2 : 1;
		for (int dx = -r; dx <= r; ++dx)
			for (int dz = -r; dz <= r; ++dz)
				if (std::abs(dx) != r || std::abs(dz) != r || r == 1)
					gen::Set(base.x + dx, base.y + dy, base.z + dz, leaves);
	}
	gen::Fill(base, base + Cell{0, 4, 0}, log);
}

void Generate() {
	const GenChunk &c = gen::Chunk();
	if (c.y > kGround + 16 || c.y + gen::kSize < kGround - 20)
		return;
	const auto first = [](int v) { return Floor(double(v - 40) / kSpacing + 0.5); };
	const auto last = [](int v) { return Floor(double(v + gen::kSize + 40) / kSpacing + 0.5); };
	const BlockId grass = world::Id("vanilla:grass"), dirt = world::Id("vanilla:dirt"), stone = world::Id("vanilla:stone"), sand = world::Id("vanilla:sand"), sandstone = world::Id("vanilla:sandstone"),
				  ice = world::Id("vanilla:packed_ice"), snow = world::Id("vanilla:snow");
	for (int gx = first(c.x); gx <= last(c.x); ++gx)
		for (int gz = first(c.z); gz <= last(c.z); ++gz) {
			const Cell at{gx * kSpacing, kGround, gz * kSpacing};
			Lump(at, kRadius, grass, dirt, stone);
			gen::Set(at.x, at.y, at.z, world::Id("vanilla:oak_log")); // premier bloc du cœur
			Tree(at + Cell{-4, 1, -3});
			// Îlot de sable à l'est, îlot de glace au nord : la première matière à aller chercher.
			const Cell desert = at + Cell{24, -2, 3}, cold = at + Cell{-5, 3, -27};
			Lump(desert, 3, sand, sand, sandstone);
			gen::Fill(desert + Cell{1, 1, 0}, desert + Cell{1, 2, 0}, world::Id("vanilla:cactus"));
			gen::Set(desert.x - 1, desert.y + 1, desert.z + 1, world::Id("vanilla:dead_bush"));
			Lump(cold, 3, snow, ice, ice);
		}
}

} // namespace

/// Spirale carrée : 0 au centre, puis chaque anneau dans l'ordre.
Cell CenterOf(int index) {
	int x = 0, z = 0, dx = 1, dz = 0, run = 1, left = 1, turns = 0;
	for (int i = 0; i < index; ++i) {
		x += dx, z += dz;
		if (--left == 0) {
			std::swap(dx, dz);
			dx = -dx;
			if (++turns % 2 == 0)
				++run;
			left = run;
		}
	}
	return {x * kSpacing, kGround, z * kSpacing};
}

void RegisterArchipelago() {
	voxel::Generator("archipelago", Generate, {.spawn = [] { return Cell{2, kGround + 2, 0}; }, .biome = [](int, int) { return std::optional<std::string>("vanilla:plains"); }});
}

} // namespace skyblock
