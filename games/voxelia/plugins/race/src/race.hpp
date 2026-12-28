#pragma once
/// Plugin « course » : circuits (portes à franchir dans l'ordre) et déroulement d'une course.
#include <map>
#include <string>
#include <vector>

#include "toolkit/toolkit.hpp"

namespace race {

using namespace voxelia::sdk;

/// Porte : franchie quand le coureur passe à moins de `radius` (à l'horizontale).
struct Gate {
	Vec3 at;
	double radius = 8;
};

struct Circuit {
	std::string id;		///< nom tapé dans les commandes
	std::string title;	///< nom affiché
	double yaw = 0;		///< cap au départ
	std::vector<Gate> gates = {}; ///< la première est la ligne de départ et d'arrivée
};

// ── Circuit du générateur « race:circuit » (track.cpp) ──
void RegisterTrack();
[[nodiscard]] Circuit BuiltInCircuit();

// ── Circuits du monde (circuits.cpp) ──
void RegisterCircuits();
[[nodiscard]] std::vector<Circuit> Circuits();
[[nodiscard]] std::optional<Circuit> FindCircuit(std::string_view id);

// ── Courses (race.cpp) ──
void RegisterRaces();

/// Avant d'un cap : 0 vers −z, π/2 vers +x.
[[nodiscard]] inline Vec3 Ahead(double yaw) { return {std::sin(yaw), 0, -std::cos(yaw)}; }

} // namespace race
