#pragma once
// Complétion des commandes : terminal du jeu, console du Studio.
#include <string>
#include <string_view>
#include <vector>

namespace voxelia {

class Game;

/// Fin possible d'une ligne de console : le mot à remplacer commence à `start`.
struct ConsoleCompletion {
	size_t start = 0;
	std::vector<std::string> candidates; // triés, sans doublon
	std::string common;					 // début commun à tous
};
[[nodiscard]] ConsoleCompletion CompleteConsole(Game *game, std::string_view line);

} // namespace voxelia
