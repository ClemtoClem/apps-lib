# Arène

Jeu réservé aux serveurs : combats entre joueurs dans une arène bâtie à 180 blocs d'altitude.

- On arrive dans la salle d'attente vitrée et l'on choisit son équipement (`/kit`). La manche part dès que les joueurs suffisent.
- Le premier au nombre de victoires demandé, ou le meilleur à la fin du temps, l'emporte. Les victoires s'ajoutent dans `/records arena:wins`.
- `/arena start` et `/arena stop` (administrateur).
- L'inventaire et l'endroit d'arrivée sont rendus au départ, même après un arrêt brutal du serveur.

Les équipements sont dans `config.json` ; joueurs, durée et objectif sont des réglages.
