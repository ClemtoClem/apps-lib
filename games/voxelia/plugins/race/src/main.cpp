// Course : circuits chronométrés, à pied ou avec les véhicules d'un autre plugin.
//
// Ce que les autres plugins reçoivent :
//   évènement « race_ready »    {player, circuit, x, y, z, yaw}  un coureur est placé sur la grille
//   évènement « race_started »  {circuit}                        le départ est donné
//   évènement « race_left »     {player, circuit, finished}      arrivée ou abandon
//   service   « race:locked »   (joueur) → vrai tant que le départ n'est pas donné
#include "race.hpp"

using namespace race;

static void Init() {
	RegisterTrack();
	RegisterCircuits();
	RegisterRaces();
}

VOXELIA_PLUGIN(Init)
