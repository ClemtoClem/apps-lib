// Terrain « Circuit » : une piste fermée dessinée par une courbe, au milieu d'une prairie vallonnée.
#include <format>
#include <numbers>
#include <string>

#include <voxelia/plugins/gen.hpp>

#include "race.hpp"

namespace race {

namespace {

constexpr int kGround = 63;		   // altitude de la piste
constexpr double kHalf = 5.0;	   // demi-largeur de la piste
constexpr double kKerb = 1.0;	   // largeur des bordures
constexpr int kGates = 8;
constexpr double kTurn = 2 * std::numbers::pi;

double Radius(double a) { return 78 + 17 * std::sin(3 * a) + 9 * std::cos(2 * a); }
double Slope(double a) { return 51 * std::cos(3 * a) - 18 * std::sin(2 * a); } // dérivée de Radius

Vec3 At(double a, double side = 0) {
	const double r = Radius(a), s = Slope(a), n = std::hypot(r, s);
	// Normale à la courbe, vers l'extérieur.
	const double nx = (std::cos(a) * r + std::sin(a) * s) / n, nz = (std::sin(a) * r - std::cos(a) * s) / n;
	return {r * std::cos(a) + nx * side, double(kGround + 1), r * std::sin(a) + nz * side};
}

double Heading(double a) {
	const double r = Radius(a), s = Slope(a);
	return std::atan2(s * std::cos(a) - r * std::sin(a), -(s * std::sin(a) + r * std::cos(a)));
}

/// Place d'une colonne par rapport à la piste.
struct Place {
	double side = 0;  ///< distance signée à l'axe (positive : extérieur)
	double angle = 0; ///< 0..2π
	double along = 0; ///< blocs depuis la ligne de départ, négatif juste avant
};
Place Locate(double x, double z) {
	double a = std::atan2(z, x);
	const double r = std::hypot(x, z), track = Radius(a), slope = Slope(a);
	Place p;
	p.side = (r - track) / std::sqrt(1 + slope * slope / (track * track));
	p.along = a * std::hypot(track, slope);
	p.angle = a < 0 ? a + kTurn : a;
	return p;
}

/// Distance le long de la piste à l'angle `a`.
double Along(const Place &p, double a) { return std::remainder(p.angle - a, kTurn) * std::hypot(Radius(a), Slope(a)); }

/// Bosses posées sur la piste, là où elle suit un axe du monde : quatre blocs de montée, un plateau, la descente.
struct Hump {
	bool alongX = false; ///< sens de la piste
	int start = 0;		 ///< premier bloc de la première pente
	int flat = 2;		 ///< longueur du plateau
	int across = 0;		 ///< position sur l'autre axe
	bool half = false;	 ///< intérieur de la piste seulement
};
constexpr Hump kHumps[] = {{.start = 21, .across = 94, .half = true}, {.alongX = true, .start = -57, .flat = 3, .across = 65}};

/// Morceau de bosse sur cette colonne de piste : nom du bloc, vide ailleurs.
std::string HumpAt(int x, int z, double side) {
	for (const Hump &h : kHumps) {
		const int along = (h.alongX ? x : z) - h.start, across = h.alongX ? z : x;
		if (along < 0 || along >= 8 + h.flat || std::abs(across - h.across) > 12 || (h.half && side > 0))
			continue;
		if (along < 4)
			return std::format("race:ramp_{}_{}", h.alongX ? "east" : "south", along + 1);
		if (along < 4 + h.flat)
			return "vanilla:orange_concrete";
		return std::format("race:ramp_{}_{}", h.alongX ? "west" : "north", 8 + h.flat - along);
	}
	return {};
}

int GroundAt(int x, int z, double side) {
	const double away = std::clamp((std::abs(side) - 12) / 24, 0.0, 1.0);
	return kGround + Floor(away * (7 + 9 * gen::Fbm(x, z, 0.011, 3, 4)));
}

void Generate() {
	const auto &c = gen::Chunk();
	if (c.y > kGround + 24 || c.y + gen::kSize < 0)
		return;
	const BlockId stone = world::Id("vanilla:stone"), dirt = world::Id("vanilla:dirt"), grass = world::Id("vanilla:grass"), road = world::Id("vanilla:gray_concrete"),
				  red = world::Id("vanilla:red_concrete"), white = world::Id("vanilla:white_concrete"), black = world::Id("vanilla:black_concrete"), boost = world::Id("race:boost"),
				  lamp = world::Id("vanilla:glowstone"), flowers[] = {world::Id("vanilla:flower_red"), world::Id("vanilla:flower_yellow")};
	for (int z = c.z; z < c.z + gen::kSize; ++z)
		for (int x = c.x; x < c.x + gen::kSize; ++x) {
			const Place p = Locate(x + 0.5, z + 0.5);
			const double off = std::abs(p.side);
			const int top = GroundAt(x, z, p.side);
			gen::Fill({x, 0, z}, {x, top - 4, z}, stone);
			gen::Fill({x, top - 3, z}, {x, top - 1, z}, dirt);
			if (off < kHalf) {
				BlockId surface = road;
				if (std::abs(p.along) < 1.5) // damier de la ligne de départ
					surface = (Floor(p.side + 50) + Floor(p.along + 50)) % 2 ? white : black;
				for (int k = 0; k < 4; ++k) // accélérateurs, un par quart de tour
					if (const double s = Along(p, (k + 0.55) * kTurn / 4); std::abs(s) < 2 && std::abs(p.side - (k % 2 ? 2 : -2)) < 1.5)
						surface = boost;
				gen::Set(x, top, z, surface);
				if (const std::string hump = HumpAt(x, z, p.side); !hump.empty())
					gen::Set(x, top + 1, z, world::Id(hump));
				continue;
			}
			if (off < kHalf + kKerb) {
				gen::Set(x, top, z, Mod(Floor(p.angle * Radius(p.angle) / 3), 2) ? red : white);
				continue;
			}
			gen::Set(x, top, z, grass);
			// Portes : deux mâts éclairés, plus hauts à l'arrivée.
			if (off >= kHalf + 1.5 && off < kHalf + 2.5)
				for (int k = 0; k < kGates; ++k)
					if (std::abs(Along(p, k * kTurn / kGates)) < 0.6) {
						const int height = k == 0 ? 7 : 4;
						gen::Fill({x, top + 1, z}, {x, top + height, z}, k == 0 ? black : white);
						gen::Set(x, top + height + 1, z, lamp);
					}
			if (off > 12 && gen::Random(x, top, z) < 0.02)
				gen::Set(x, top + 1, z, flowers[gen::Random(x, top, z, 1) < 0.5 ? 0 : 1]);
		}
}

} // namespace

Circuit BuiltInCircuit() {
	Circuit c{.id = "ring", .title = i18n::Msg("plugin.race.circuit.ring"), .yaw = Heading(0)};
	for (int k = 0; k < kGates; ++k)
		c.gates.push_back({At(k * kTurn / kGates), 7.5});
	return c;
}

void RegisterTrack() {
	voxel::Generator("circuit", Generate, {.spawn = [] {
						 const Vec3 p = At(-0.12, 9);
						 return Cell{p.X(), kGround + 2, p.Z()};
					 }});
}

} // namespace race
