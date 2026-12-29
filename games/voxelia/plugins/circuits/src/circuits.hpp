#pragma once
/// Plugin « circuits » : courant de redstone, tout ou rien, qui ne s'affaiblit pas (comme le pack Luanti « Mesecons »).
///
/// Le rôle d'un bloc est la section « circuit » de sa définition ; celui d'un bloc d'un autre plugin se donne dans
/// config.json (« circuits.blocks »). L'état d'un circuit est dans les blocs eux-mêmes : un bloc allumé et un bloc
/// éteint sont deux blocs (« other » mène de l'un à l'autre), le monde les enregistre donc tout seul.
#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <voxelia/plugins/sdk.hpp>

namespace circuits {

using namespace voxelia::sdk;

enum class Role { None, Wire, Source, Gate, Torch, Clock, Load, Piston, Head, Note, Tnt, Opening };
enum class Trigger { None, Use, Step, Light, Near, Clock };
enum class Logic { Or, And, Nand, Nor, Xor };

struct Part {
	Role role = Role::None;
	Trigger trigger = Trigger::None;
	Logic logic = Logic::Or;
	bool on = false, attached = false, floor = false, items = false, sticky = false;
	bool back = false, sides = false; ///< entrées d'une porte
	double delay = 0, seconds = 0;
	BlockId other = kAir, next = kAir, head = kAir;
};

/// Les six faces, dans l'ordre des « hauts » d'une orientation (`orient / 4`).
inline constexpr std::array<Cell, 6> kFaces{{{0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}}};
inline constexpr std::array<Cell, 4> kCompass{{{0, 0, -1}, {1, 0, 0}, {0, 0, 1}, {-1, 0, 0}}};

/// Rôle d'un bloc ; `None` s'il ne prend pas part aux circuits.
[[nodiscard]] const Part &PartOf(BlockId id);
[[nodiscard]] inline BlockId At(Cell c) noexcept { return world::At(c.x, c.y, c.z); }
[[nodiscard]] inline const Part &PartAt(Cell c) { return PartOf(At(c)); }
[[nodiscard]] inline Cell UpOf(int orient) noexcept { return kFaces[size_t(orient / 4 % 6)]; }
/// Bloc plein : il porte leviers et torches, et transmet leur courant.
[[nodiscard]] bool Solid(Cell c);

// ── Réseau (network.cpp) ──
[[nodiscard]] bool Powered(Cell c);
void Touch(Cell c); ///< quelque chose a changé ici : la case et ses voisines seront recalculées
void Switch(Cell c, bool on);		///< passe un bloc à son autre état
void Watch(Cell c);					///< à surveiller à chaque pas (horloge, capteur, bouton enfoncé)
[[nodiscard]] bool Presses(Entity e, Cell c, const Part &p); ///< cette entité pèse-t-elle sur la dalle `c` ?
void Break(Cell c);					///< tombe en objet, son support a disparu
void RegisterNetwork();

// ── Pistons (pistons.cpp) ──
void MovePiston(Cell c, bool out);
void PistonBroken(Cell c, std::string_view block, int orient);

// ── Joueurs (inputs.cpp) ──
void PlayNote(Cell c);
void RegisterInputs();

} // namespace circuits
