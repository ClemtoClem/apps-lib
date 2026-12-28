// TNT : clic droit (ou briquet, feu, explosion voisine) pour l'allumer, explosion après la mèche.
#include <utility>

#include "vanilla.hpp"

namespace vanilla {

namespace {
struct Fuse {
	Cell at;
	double left = 0, radius = 0;
};
struct Fuses {
	std::vector<Fuse> burning;
};
constexpr double kChainDelay = 0.3; // mèche d'une TNT allumée par une explosion
} // namespace

void IgniteTnt(Cell at) {
	const Value explosion = BlockDef("vanilla:tnt")["gameplay"]["explosion"];
	State<Fuses>().burning.push_back({at, explosion.Num("delay", 3), explosion.Num("radius", 4)});
	game::Sound("fuse", at.Center());
	game::Say(i18n::Msg("plugin.vanilla.msg.tnt.lit"));
}

void Explode(Vec3 at, double radius, double damage, bool grief) {
	game::Sound("explosion", at);
	for (const Cell c : game::Explode(at, radius, damage, grief))
		State<Fuses>().burning.push_back({c, kChainDelay, radius});
}

void MobExplosion(Vec3 at, double radius, double damage) {
	const Value rule = game::Rule("mobGriefing");
	Explode(at, radius, damage, !rule || rule.Truthy());
}

void RegisterTnt() {
	voxel::On("block_use", [](const Event &ev) {
		if (ev.Str("block") != "vanilla:tnt")
			return true;
		IgniteTnt(ev.At());
		return false; // rien n'est posé
	});

	voxel::System("tnt", [](double dt) {
		for (Fuse f : std::exchange(State<Fuses>().burning, {})) {
			f.left -= dt;
			if (f.left > 0) {
				State<Fuses>().burning.push_back(f);
				continue;
			}
			world::Set(f.at, "vanilla:air");
			Explode(f.at.Center(), f.radius, 8, true);
		}
	});
}

} // namespace vanilla
