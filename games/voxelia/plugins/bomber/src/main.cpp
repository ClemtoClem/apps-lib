// Bomber : une arène, des bombes, un seul rescapé. Les arènes s'enchaînent ; l'ordinateur complète les places vides.
#include "bomber.hpp"

using namespace bomber;

static void Init() {
	RegisterArena();
	RegisterMatch();
}

VOXELIA_PLUGIN(Init)
