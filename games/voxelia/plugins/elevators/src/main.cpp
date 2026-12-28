// Plugin « elevators » : ascenseurs construits bloc par bloc (elevator.hpp, README.md).
#include "elevator.hpp"

namespace elevators {

namespace {

struct Cached {
	Settings settings;
	double timer = 0;
};

void Update(double dt) {
	Cached &c = State<Cached>();
	if ((c.timer -= dt) <= 0) {
		c.timer = 1;
		ReloadSettings();
	}
	LoadDimension();
	PrepareGenerated(dt);
	for (auto &[id, e] : All()) {
		Tick(e, dt);
		if (!DimensionLoaded()) // transfert : le joueur est déjà dans l'autre dimension
			break;
	}
}

void Init() {
	ReloadSettings();
	RegisterSwitchboard();
	RegisterControls();
	RegisterDestinations();
	voxel::System("elevators", Update);
}

} // namespace

const Settings &Config() { return State<Cached>().settings; }

int OddSize(double v, int fallback) {
	int n = Floor(v);
	if (n < kShaftMin || n > kShaftMax)
		n = fallback;
	return std::max(kShaftMin, n % 2 == 0 ? n - 1 : n);
}

void ReloadSettings() {
	auto num = [](std::string_view id, double def) { return voxel::Setting(id).AsNumber(def); };
	Settings &s = State<Cached>().settings;
	s.speed = num("speed", 3);
	s.accel = num("velocity", 1.6);
	s.doorTime = num("door_time", 4);
	s.doorSpeed = num("door_speed", 0.45);
	s.maxHeight = Floor(num("max_height", 30));
	s.shaftMin = OddSize(num("shaft_min", kShaftMin), kShaftMin);
	s.shaftMax = std::max(s.shaftMin, OddSize(num("shaft_max", kShaftMax), kShaftMax));
	s.floorGap = std::max(4, Floor(num("floor_gap", 4)));
	s.cabinHeight = num("cabin_height", 4) == 5 ? 5 : 4; // 2 ou 3 blocs libres
	s.ownerOnly = voxel::Setting("owner_only").Truthy();
}

} // namespace elevators

VOXELIA_PLUGIN(elevators::Init)
