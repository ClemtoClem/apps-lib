#pragma once
/// Plugin « bomber » : poser des bombes dans une arène et rester le dernier debout (d'après le jeu Luanti « Blockbomber »).
#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <toolkit/toolkit.hpp>
#include <voxelia/plugins/sdk.hpp>

namespace bomber {

using namespace voxelia::sdk;

inline constexpr int kFloor = 64, kStand = kFloor + 1; ///< étages du sol et de ceux qui marchent dessus
inline constexpr double kFuse = 3.5, kBlast = 0.5, kBadTime = 10;

/// Case de l'arène, vue de dessus.
struct Spot {
	int x = 0, z = 0;
	friend auto operator<=>(const Spot &, const Spot &) = default;
	friend Spot operator+(Spot a, Spot b) noexcept { return {a.x + b.x, a.z + b.z}; }
	friend Spot operator*(Spot a, int k) noexcept { return {a.x * k, a.z * k}; }
	[[nodiscard]] Vec3 Middle(double y = kStand) const noexcept { return {x + 0.5, y, z + 0.5}; }
	[[nodiscard]] Cell Up() const noexcept { return {x, kStand, z}; }
};
[[nodiscard]] inline Spot SpotOf(Vec3 p) noexcept { return {p.X(), p.Z()}; }
/// Nord, est, sud, ouest (comme l'orientation d'un bloc), puis les diagonales.
inline constexpr std::array<Spot, 8> kWays{{{0, -1}, {1, 0}, {0, 1}, {-1, 0}, {1, -1}, {1, 1}, {-1, 1}, {-1, -1}}};

enum class Power { Bomb, Fire, Speed, Life, Throw, Kick, Multi, Revive, Superfast, Slow, Dizzy, NoBomb, Party, Count };
inline constexpr size_t kPowers = size_t(Power::Count);
inline constexpr std::array<std::string_view, kPowers> kPowerIds{"bomb", "fire", "speed", "life", "throw", "kick", "multi", "revive", "superfast", "slow", "dizzy", "no_bomb", "party"};
[[nodiscard]] inline bool Bad(Power p) noexcept { return p >= Power::Superfast; }
[[nodiscard]] inline std::string PowerBlock(Power p) { return "bomber:power_" + std::string(kPowerIds[size_t(p)]); }

struct Fighter {
	Entity entity = {};
	std::string name;
	bool rival = false, alive = true;
	Spot start = {};
	std::array<int, kPowers> has{};		///< bonus gardés ; « Bomb » : bombes en poche
	std::array<double, kPowers> bad{}; ///< secondes restantes de chaque malus
	double safe = 0;					///< secondes sans risque, après une vie perdue
	Vec3 aim{0, 0, -1};					///< direction voulue
	double pushing = 0;					///< force de cette direction ; 0 : immobile
	bool jumped = false, sneaked = false, turned = false; ///< touches tenues ; déjà tourné vers le centre
	std::string shown = {};					///< dernier inventaire envoyé
	// Adversaire de l'ordinateur
	std::optional<Spot> step = {};
	double think = 0;

	[[nodiscard]] int Has(Power p) const noexcept { return has[size_t(p)]; }
	[[nodiscard]] bool Suffers(Power p) const noexcept { return bad[size_t(p)] > 0; }
	void Reset() {
		has = {}, bad = {}, safe = 1.5, step = {}, shown = "?";
		has[size_t(Power::Bomb)] = has[size_t(Power::Fire)] = 1;
	}
};

struct Bomb {
	enum class Move { Rest, Roll, Fly, Fall };
	Entity entity, owner;
	Spot at;
	double left = kFuse;
	int fire = 1;
	bool multi = false, barrier = false;
	Move move = Move::Rest;
	int way = 0;		///< direction du roulement
	Spot from;			///< départ d'un vol
	double time = 0, span = 0;
};

struct Flame {
	Entity owner;
	double left = kBlast;
	std::optional<Power> prize; ///< bonus qui apparaît quand la flamme s'éteint
};

struct Arena {
	std::string id, title, author;
	std::vector<Spot> starts = {};
	Spot corner = {}, size = {};
};

enum class Phase { Waiting, Countdown, Running, Over };

struct Choice {
	std::string arena, theme;
	std::optional<int> rivals, skill;
};

struct Match {
	Phase phase = Phase::Waiting;
	Arena arena;
	std::vector<Fighter> fighters;
	std::vector<Bomb> bombs;
	std::map<Spot, Flame> flames;
	Choice choice;		  ///< demandé par /bomber
	double clock = 0, wait = 1, panel = 0;
	int round = 0;
	bool sudden = false;
};
[[nodiscard]] inline Match &Now() { return State<Match>(); }

[[nodiscard]] bool Active();
[[nodiscard]] int Skill();
[[nodiscard]] Fighter *Find(Entity e);
[[nodiscard]] double Feet(Entity e);

// ── Arène ──
enum class Tile { Empty, Solid, Breakable, Crate, Prize, Flame, Barrier };
[[nodiscard]] Tile TileAt(Spot s);
[[nodiscard]] std::optional<Power> PrizeAt(Spot s);
enum class Ground { None, Plain, Arrow, Mortar };
[[nodiscard]] Ground GroundAt(Spot s);
[[nodiscard]] int ArrowAt(Spot s); ///< direction (indice de `kWays`)
[[nodiscard]] std::vector<Spot> Floors();
[[nodiscard]] bool Ready();		   ///< morceaux de monde chargés
void Build(int players, int fighters); ///< choisit et pose l'arène suivante
void SetTile(Spot s, std::string_view block);
[[nodiscard]] Vec3 Gallery();	   ///< d'où regardent les éliminés
[[nodiscard]] std::string ArenaList();
void OpenMenu(Entity p);
void RegisterArena();

// ── Bombes ──
[[nodiscard]] Bomb *BombAt(Spot s);
bool Drop(Entity owner, Spot s, int fire, bool multi);
void DropFrom(Fighter &f);
void Kick(Bomb &b, int way);
void Throw(Bomb &b, int way);
void UpdateBombs(double dt);
void ClearBombs();
/// Cases touchées par une bombe ; `hits` : blocs fragiles atteints (une caisse compte triple).
[[nodiscard]] std::vector<Spot> Cover(Spot at, int fire, bool multi, int *hits = nullptr);

// ── Adversaires ──
void UpdateRivals(double dt);

// ── Partie ──
void RegisterMatch();

} // namespace bomber
