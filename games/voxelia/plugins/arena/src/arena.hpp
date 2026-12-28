#pragma once
/// Plugin « arena » : combats entre joueurs d'un serveur, avec équipement au choix.
#include <algorithm>
#include <format>
#include <map>
#include <ranges>
#include <string>
#include <vector>

#include <toolkit/toolkit.hpp>
#include <voxelia/plugins/sdk.hpp>

namespace arena {

using namespace voxelia::sdk;

enum class Phase { Waiting, Countdown, Fighting };

struct Fighter {
	Entity entity;
	std::string name;
	std::string kit = {};
	int kills = 0, deaths = 0;
	int64_t safeUntil = 0; ///< pas de jeu jusqu'auquel rien ne le blesse, après une réapparition
};

struct Match {
	Phase phase = Phase::Waiting;
	std::vector<Fighter> fighters = {};
	double left = 0; ///< secondes de combat restantes
	bool built = false;
};

[[nodiscard]] Fighter *Find(Entity e);

// ── Lieu ──
void Build(); ///< bâtit l'arène quand ses morceaux de monde sont chargés
[[nodiscard]] Vec3 LobbySpot();
[[nodiscard]] Vec3 FightSpot(); ///< place libre, loin des autres combattants
[[nodiscard]] bool Inside(Cell c);

// ── Équipement ──
void Equip(Fighter &f);
void OpenKits(Entity p);
void RegisterKits();

// ── Déroulement ──
void RegisterMatch();

} // namespace arena
