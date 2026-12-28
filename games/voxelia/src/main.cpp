// Voxelia — point d'entrée (l'application est dans app/app.cpp, liée aussi aux tests).
//
//   voxelia [--world DOSSIER] [--new] [--seed N] [--plugins DIR] [--data DIR] [--frames N]
//           [--screenshot FICHIER] [--screen ÉCRAN] [--exec "commande"] [--studio] [--open FICHIER] [--studio-tab ID] [--no-vsync]
#include "voxelia/app/app.hpp"

int main(int argc, char **argv) { return voxelia::Run(argc, argv); }
