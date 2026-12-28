// Arène : on arrive dans la salle d'attente, on choisit son équipement, le combat part dès que les joueurs suffisent.
// Ce que chacun portait en arrivant, et l'endroit où il était, lui sont rendus quand il part.
#include "arena.hpp"

using namespace arena;

static void Init() {
	RegisterKits();
	RegisterMatch();
}

VOXELIA_PLUGIN(Init)
