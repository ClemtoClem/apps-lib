// Point d'entrée d'Ambre & Airain.
//
//   ambre-airain [--play] [--level=N] [--borka] [--quality=0|1|2] [--lang=N] [--zoom=F] [--at=X] [--stats]
//                [--frames=N] [--screenshot=F.png] [--record=DIR] [--wait=S]
#include "ambre/app.hpp"

int main(int argc, char **argv) { return ambre::Run(argc, argv); }
