// Nulle Part : une dimension vide et brumeuse, d'où des arches ramènent.
//
// Services pour les autres plugins :
//   « nowhere:send » (joueur)           l'y envoie ; vrai si le voyage commence
//   « nowhere:inside » ()               vrai si le monde ouvert est Nulle Part
//   « nowhere:exit » (x, z)             arche la plus proche : {x, y, z, distance}
#include <voxelia/plugins/gen.hpp>

using namespace voxelia::sdk;

namespace {

constexpr std::string_view kDimension = "nowhere:nowhere";
constexpr int kRegion = 192; ///< une arche par région de ce côté
constexpr int kGround = 64;

int64_t Hash(int64_t x, int64_t z, uint64_t salt) {
	return static_cast<int64_t>(core::Mix64((uint64_t(x) * 0x9E3779B97F4A7C15ULL) ^ core::Mix64(uint64_t(z) + salt)) >> 8);
}
/// Dunes basses : assez pour perdre ses repères, jamais assez pour gêner la marche.
int HeightAt(int x, int z) { return kGround + Floor(1.6 * std::sin(x * 0.043) * std::cos(z * 0.037) + 1.2 * std::sin((x + z) * 0.019)); }

/// Arche de la région (rx, rz) : toujours au même endroit, loin du bord pour tenir dans la région.
Cell ArchOf(int rx, int rz) {
	const int margin = 24, span = kRegion - 2 * margin;
	const int x = rx * kRegion + margin + int(Hash(rx, rz, 1) % span), z = rz * kRegion + margin + int(Hash(rx, rz, 2) % span);
	return {x, HeightAt(x, z), z};
}
int RegionOf(int v) { return Floor(double(v) / kRegion); }

Cell NearestArch(int x, int z) {
	Cell best;
	double distance = 1e18;
	for (int dx = -1; dx <= 1; ++dx)
		for (int dz = -1; dz <= 1; ++dz)
			if (const Cell a = ArchOf(RegionOf(x) + dx, RegionOf(z) + dz); std::hypot(a.x - x, a.z - z) < distance) {
				distance = std::hypot(a.x - x, a.z - z);
				best = a;
			}
	return best;
}

void Generate() {
	const GenChunk &c = gen::Chunk();
	if (c.y > kGround + 40 || c.y + gen::kSize < 0)
		return;
	const BlockId ground = world::Id("vanilla:white_concrete"), mark = world::Id("vanilla:light_gray_concrete"), stone = world::Id("vanilla:quartz_block"), light = world::Id("vanilla:sea_lantern"),
				  portal = world::Id("vanilla:portal_return"), pillar = world::Id("vanilla:quartz_pillar");
	for (int z = c.z; z < c.z + gen::kSize; ++z)
		for (int x = c.x; x < c.x + gen::kSize; ++x) {
			const int top = HeightAt(x, z);
			gen::Fill({x, 0, z}, {x, top, z}, ground);
			if (gen::Random(x, 0, z) < 0.004)
				gen::Set(x, top, z, mark);
			// Colonnes isolées : les seuls repères, tous semblables.
			if (gen::Random(x, 1, z) < 0.00025)
				gen::Fill({x, top + 1, z}, {x, top + 4 + Floor(gen::Random(x, 2, z) * 14), z}, pillar);
		}
	for (int rx = RegionOf(c.x) - 1; rx <= RegionOf(c.x) + 1; ++rx)
		for (int rz = RegionOf(c.z) - 1; rz <= RegionOf(c.z) + 1; ++rz) {
			const Cell a = ArchOf(rx, rz);
			if (a.x + 6 < c.x || a.x - 6 >= c.x + gen::kSize || a.z + 6 < c.z || a.z - 6 >= c.z + gen::kSize)
				continue;
			gen::Fill({a.x - 4, a.y, a.z - 4}, {a.x + 4, a.y, a.z + 4}, stone);
			gen::Fill({a.x - 4, a.y + 1, a.z - 4}, {a.x + 4, a.y + 8, a.z + 4}, kAir);
			gen::Fill({a.x - 2, a.y + 1, a.z}, {a.x + 2, a.y + 5, a.z}, stone);
			gen::Fill({a.x - 1, a.y + 1, a.z}, {a.x + 1, a.y + 4, a.z}, portal);
			gen::Fill({a.x, a.y + 6, a.z}, {a.x, a.y + 30, a.z}, light); // visible de loin dans la brume
		}
}

/// Arrivée à mi-chemin entre deux arches : la sortie n'est pas en vue.
Cell Spawn() {
	const Cell a = ArchOf(0, 0), b = ArchOf(1, 0);
	const int x = (a.x + b.x) / 2, z = (a.z + b.z) / 2;
	return {x, HeightAt(x, z) + 2, z};
}

Value Exit(double x, double z) {
	const Cell a = NearestArch(Floor(x), Floor(z));
	return Map{{"x", a.x}, {"y", a.y + 1}, {"z", a.z}, {"distance", std::hypot(a.x + 0.5 - x, a.z + 0.5 - z)}};
}

bool Send(Entity p) {
	if (world::Dimension() == kDimension)
		return false;
	return voxel::CallService("vanilla:travel", p, kDimension).Truthy(); // le point de départ est gardé pour l'arche
}

void Init() {
	voxel::Generator("nowhere", Generate, {.spawn = Spawn});
	voxel::Service("nowhere:send", [](std::span<const Value> a) { return Value(!a.empty() && Send(Entity::From(a[0]))); });
	voxel::Service("nowhere:inside", [](std::span<const Value>) { return Value(world::Dimension() == kDimension); });
	voxel::Service("nowhere:exit", [](std::span<const Value> a) { return a.size() < 2 ? Value() : Exit(a[0].AsNumber(), a[1].AsNumber()); });
	voxel::On("dimension_changed", [](const Event &ev) {
		if (ev.Str("to") == kDimension)
			game::Title(ev.Ent("player"), i18n::Msg("plugin.nowhere.msg.title"), i18n::Msg("plugin.nowhere.msg.subtitle"), 5);
	});
	voxel::Command("nowhere", "/nowhere", i18n::Msg("plugin.nowhere.command.description"), {.roles = "creative", .cheat = true}, [](Entity p, const Args &) {
		return Send(p) ? std::string() : i18n::Msg("plugin.nowhere.msg.closed");
	});
}

} // namespace

VOXELIA_PLUGIN(Init)
