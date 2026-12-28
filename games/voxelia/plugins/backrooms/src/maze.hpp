#pragma once
/**
 * @file maze.hpp
 * @brief Labyrinthes des Backrooms : étages de cellules carrées, décrits dans world/generators/.
 *
 * Étage k : sol en floor + k × (height + 1), plafond `height` blocs au-dessus. Chaque étage a son propre tracé.
 * Tout dépend de la position et de la graine.
 */
#include <voxelia/plugins/sdk.hpp>

namespace backrooms {

using namespace voxelia::sdk;

/// Déclare le générateur `id` (« plugin:nom »), lu à sa première utilisation : ses réglages sont ceux du monde.
void RegisterMaze(std::string_view id);

/// Gaine d'ascenseur : axe, fond (fosse comprise) et altitude du moteur.
struct ShaftSpan {
	int x = 0, y = 0, z = 0, bottom = 0;
};
/// Gaine `shaft` d'un labyrinthe (vide : la première).
[[nodiscard]] std::optional<ShaftSpan> FindShaft(const std::string &generator, std::string_view shaft);

} // namespace backrooms
