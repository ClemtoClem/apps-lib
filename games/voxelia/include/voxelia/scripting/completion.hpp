#pragma once
// Complétion des scripts et des commandes : éditeur du Studio, consoles.
#include <string>
#include <string_view>
#include <vector>

namespace voxelia {

class Game;

/// Membres d'un module (« voxel.o ») ou noms globaux et mots-clés, depuis l'interpréteur de la partie
/// (sinon la bibliothèque standard). Ceux qui commencent par `prefix` d'abord.
[[nodiscard]] std::vector<std::string> Completions(Game *game, std::string_view prefix);

/// Fin possible d'une ligne de console : le mot à remplacer commence à `start`.
struct ConsoleCompletion {
	size_t start = 0;
	std::vector<std::string> candidates; // triés, sans doublon
	std::string common;					 // début commun à tous
};
[[nodiscard]] ConsoleCompletion CompleteConsole(Game *game, std::string_view line);

} // namespace voxelia
