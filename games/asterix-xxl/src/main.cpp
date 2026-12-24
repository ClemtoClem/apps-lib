// Point d'entrée du remake « Astérix & Obélix XXL ».
//
//   asterix-xxl [--play] [--level=N] [--quality=0|1|2] [--lang=N] [--stats]
//               [--frames=N] [--screenshot=F.png] [--record=DIR] [--wait=S]
#include "asterix/app.hpp"

int main(int argc, char **argv) { return asterix::Run(argc, argv); }
