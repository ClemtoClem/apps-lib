# rea

Application de **rétro-ingénierie de binaires** (à la Ghidra), construite sur
`foundation.rea`, `engine.disasm` et `graphics.ui`. Elle charge un exécutable ELF64 x86-64
(sections, symboles, chaînes, désassemblage, lifting C, graphe d'appels) ou une ROM brute
(ARM / Thumb / MIPS32) selon l'architecture choisie.

```sh
cpp-maker run rea -- build/host/release/bin/example-ui   # ouvre un ELF
rea <binaire|rom>                                         # ouvre directement un fichier
build/host/release/bin/rea build/host/release/bin/rea --frames=5 --screenshot=capture.png

# ROM brute : architecture, adresse de base et longueur de désassemblage
rea rom.gba --arch=arm --base=0x08000000 --length=0x4000
rea rom.gba --arch=thumb --base=0x08000000
```

Pour une ROM, `--arch` accepte `x86_64`, `arm`, `thumb` et `mips32` ;
`--base` fixe l'adresse affichée (0x08000000 pour une GBA) et `--length`
limite le balayage linéaire (utile sur 8 Mio : 0 = tout le fichier).

## Interface

Disposition ancrable (`ui::DockLayout`) en trois régions :

| Région | Onglets |
|---|---|
| **Gauche** | Symboles |
| **Centre** | Code (désassemblage) |
| **Droite** | Graphe, Appels, Références, Chaînes, Octets, Sécurité, Signatures, En-tête |

Au-dessus : un bandeau d'information (binaire, point d'entrée, nombre de fonctions et de
chaînes) ; pour une ROM, un désassemblage linéaire avec l'architecture courante.

- **Code** : désassemblage cliquable ; clic sur une fonction → graphe d'appels, appelants,
  références croisées ; « lifting » d'une fonction vers du C.
- **Chaînes / Signatures / Sécurité / En-tête** : analyses de `foundation.rea` (chaînes,
  signatures d'algorithmes, PIE/NX/RELRO/canary, en-tête ELF).
- **Projet** : les annotations (commentaires, renommages) se sauvegardent en JSON et se
  rouvrent plus tard.

## Raccourcis clavier

| Touche | Action |
|---|---|
| Ctrl+O | ouvrir un fichier |
| Ctrl+S | enregistrer le projet |
| Ctrl+G | aller à une adresse |
| Alt+← / Alt+→ | précédent / suivant (historique de navigation) |
| Échap | quitter |

![rea](../../screenshots/rea.png)
