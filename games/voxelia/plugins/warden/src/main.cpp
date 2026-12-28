// Garde : zones protégées, discussion filtrée, avertissements, journal des blocs. Réservé aux serveurs.
#include "warden_plugin.hpp"

using namespace guard;

static void Init() {
	RegisterZones();
	RegisterChat();
	RegisterBlocks();
	RegisterStaff();
}

VOXELIA_PLUGIN(Init)
