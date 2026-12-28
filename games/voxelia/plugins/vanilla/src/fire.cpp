// Feu (fonctionnalité vanilla:fire_spread, réglable par monde) : le moteur ne fournit que les ticks de blocs ; la
// combustion, la propagation et l'extinction sont décidées ici. L'âge d'un feu est le paramètre de son bloc.
#include "vanilla.hpp"

namespace vanilla {

namespace {

bool FireOn() { return features::Enabled("vanilla:fire_spread"); }
double Rule(std::string_view key, double def) { return features::Num("vanilla:fire_spread", key, def); }

struct Flammables {
	std::string tags; ///< réglage « flammable » dont vient le cache
	std::map<std::string, bool, std::less<>> blocks;
};

/// Bloc inflammable : une de ses étiquettes figure dans le réglage « flammable ».
bool Flammable(const std::string &block) {
	if (block == "vanilla:air" || block == "vanilla:fire")
		return false;
	Flammables &f = State<Flammables>();
	if (std::string tags(features::Param("vanilla:fire_spread", "flammable").AsString()); tags != f.tags)
		f = {std::move(tags), {}};
	const auto [it, added] = f.blocks.try_emplace(block, false);
	if (added) {
		const Value own = BlockDef(block)["tags"];
		it->second = std::ranges::any_of(Split(f.tags, ','), [&](const std::string &t) { return own.Contains(Trim(t)); });
	}
	return it->second;
}

bool NearFlammable(Cell c) {
	return std::ranges::any_of(kNeighbours, [&](Cell d) { return Flammable(world::Get(c + d)); });
}

/// Pose un feu neuf et programme son prochain tick (le feu se consume à son rythme).
void PlaceFire(Cell c) {
	world::Set(c, "vanilla:fire", 0);
	world::ScheduleTick(c, 0.6 + Random() * 0.8);
}

/// Un feu naît dans une case libre voisine d'un combustible.
void Spread(Cell c) {
	if (world::Get(c) == "vanilla:air" && NearFlammable(c))
		PlaceFire(c);
}

void Burn(Cell at) {
	if (!FireOn())
		return;
	for (const Cell d : kNeighbours) // l'eau éteint
		if (world::Get(at + d).contains("water")) {
			world::Set(at, "vanilla:air");
			game::Sound("extinguish", at.Center(), 0.6);
			return;
		}
	const bool fuel = NearFlammable(at);
	for (const Cell d : kNeighbours) {
		const std::string block = world::Get(at + d);
		if (block == "vanilla:tnt")
			IgniteTnt(at + d);
		else if (Flammable(block) && Random() < Rule("burn", 0.2))
			PlaceFire(at + d);
	}
	if (Random() < Rule("spread", 0.35)) // plutôt vers le haut : la chaleur monte
		Spread(at + Cell{RandomInt(3) - 1, RandomInt(4) - 1, RandomInt(3) - 1});
	// Sans combustible, le feu s'éteint vite ; sinon après « lifetime » ticks.
	const int age = world::Param(at) + 1;
	if (age > (fuel ? Rule("lifetime", 6) : 2) + RandomInt(3)) {
		world::Set(at, "vanilla:air");
		return;
	}
	world::Set(at, "vanilla:fire", age);
	world::ScheduleTick(at, 0.8 + Random() * 1.2);
}

} // namespace

void RegisterFire() {
	voxel::BlockTick("vanilla:fire", Burn);

	// La lave enflamme les blocs inflammables proches (au-dessus surtout).
	voxel::BlockTick("vanilla:lava", [](Cell at) {
		if (Random() < 0.3 && FireOn() && features::Flag("vanilla:fire_spread", "lavaIgnites", true))
			Spread(at + Cell{RandomInt(5) - 2, 1 + RandomInt(2), RandomInt(5) - 2});
	});
}

} // namespace vanilla
