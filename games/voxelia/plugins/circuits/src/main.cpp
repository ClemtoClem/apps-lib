// Circuits de redstone. network.cpp : le courant ; pistons.cpp : les blocs déplacés ; inputs.cpp : pose, clics, capteurs.
#include "circuits.hpp"

using namespace circuits;

static void Init() {
	RegisterNetwork();
	RegisterInputs();
}

VOXELIA_PLUGIN(Init)
