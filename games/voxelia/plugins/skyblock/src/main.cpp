// Skyblock : une île minuscule dans le vide, un cœur qui rend toujours un bloc, des défis.
// Les paliers du cœur, l'équipement de départ et les défis se règlent dans config.json (« skyblock »).
#include "skyblock.hpp"

using namespace skyblock;

static void Init() {
	RegisterArchipelago();
	RegisterIslands();
	RegisterHeart();
	RegisterChallenges();
}

VOXELIA_PLUGIN(Init)
