# Astérix & Obélix XXL — remake 3D

> Portage **C++23 / SDL3** du jeu GBA *Astérix & Obélix XXL (Europe)*.
> L'histoire, les 12 niveaux, les noms et les dialogues sont **extraits de la ROM**
> par rétro-ingénierie avec `rea` / `engine.disasm` (voir
> [REVERSE-ENGINEERING.md](../../docs/games/asterix-xxl/REVERSE-ENGINEERING.md)).
> Le jeu d'origine est un plateformer 2D à tuiles ; ce remake en propose une
> réinterprétation **3D temps réel** (SDL_GPU, PBR, ombres, bloom, TAA) avec
> `engine.physics` et des modèles `.obj` entièrement recréés.

![Menu principal](../../screenshots/asterix-xxl-menu.png)

![Introduction](../../screenshots/asterix-xxl-intro.png)

## Lancer

```sh
cpp-maker run asterix-xxl                 # menu principal
cpp-maker run asterix-xxl -- --play       # démarrer directement au niveau 1
cpp-maker build asterix-xxl               # compiler seulement
cpp-maker test asterix-xxl                # tests unitaires
python3 games/asterix-xxl/tools/extract_story.py   # régénère l'histoire depuis la ROM
```

Options :

| Option | Effet |
|---|---|
| `--play` | démarre une partie sans passer par le menu |
| `--level=N` | niveau de départ (0 à 11) |
| `--quality=0\|1\|2` | basse, moyenne, élevée (ombres, bloom, rayons, TAA) |
| `--lang=N` | langue (0 FR, 1 EN, 2 DE, 3 ES, 4 IT, 5 NL) |
| `--zoom=F` | distance de caméra (utile aux captures) |
| `--stats` | compteurs de rendu en surimpression |
| `--intro` | démarre sur la scène d'introduction |
| `--cutscene=ID` | force une scène (`intro_chasse`, `normandie`, `grece`, `helvetie`, `egypte`, `victoire`, `epilogue`) |
| `--beat=N` | page de cutscene à afficher (captures) |
| `--at=X` | place le joueur à l'abscisse X (débogage/captures) |
| `--frames=N`, `--screenshot=F.png`, `--wait=S` | captures reproductibles (fournis par `graphics.app`) |

## Commandes

| Touche | Action |
|---|---|
| `ZQSD` / `WASD` / flèches | courir à gauche / à droite |
| `Espace` / `W` / `Z` / `↑` | sauter (saut variable) |
| `E` / `X` / clic gauche | attaquer |
| `Tab` | passer d'Astérix à Obélix (et inversement) |
| molette | régler le zoom de la caméra |
| `Échap` | pause / reprendre (ou passer une cutscene) |
| `↑ ↓` puis `Entrée` | naviguer dans le menu |
| `Espace` / `Entrée` / clic | avancer dans les dialogues |

Astérix est plus rapide et saute plus haut ; Obélix est plus lent mais frappe plus
loin. La **potion magique** rend invulnérable et vainc les Romains au contact
pendant 12 secondes.

## Histoire et niveaux

La trame est celle des textes de la ROM (60 répliques × 6 langues) :

1. **Introduction** — Astérix et Obélix partent chasser. Un orage éclate, la
   foudre tombe dans la forêt ; le village est en flammes. Panoramix explique
   que les Romains ont capturé les villageois et brisé la carte de marbre de
   César. Chacun en a un morceau ; le premier indique la Normandie.
2. **Gaule 1–2** — poursuite.
3. **Normandie 1–2** — le groupe libéré raconte le glacier ; Falbala et
   Bonemine sont emmenées à Athènes.
4. **Grèce 1–2** — Falbala et Bonemine libérées ; Agécanonix est à Genève.
5. **Helvétie 1–2** — Assurancetourix est prisonnier en Égypte.
6. **Égypte 1–2** — Assurancetourix libéré ; Abraracourcix est conduit à Rome.
7. **Rome 1–2** — César vaincu, tous les Gaulois libérés, puis banquet final.

| # | Niveau | Région du remake |
|---:|---|---|
| 1 | GAULE 1 | village gaulois |
| 2 | GAULE 2 | forêt des Carnutes |
| 3 | NORMANDIE 1 | côte normande |
| 4 | NORMANDIE 2 | forêt côtière |
| 5 | GRECE 1 | sanctuaire grec |
| 6 | GRECE 2 | temple et colonnades |
| 7 | HELVETIE 1 | forêt enneigée |
| 8 | HELVETIE 2 | village sous la neige |
| 9 | EGYPTE 1 | désert et pyramides |
| 10 | EGYPTE 2 | oasis et obélisques |
| 11 | ROME 1 | camp romain |
| 12 | ROME 2 | place de Rome |

Entre les régions, une **scène de dialogue** reprend les répliques extraites
(découpées en pages comme dans la ROM) : groupe du glacier, Falbala, Assurancetourix,
victoire et épilogue. Les **casques romains** remplacent les menhirs : ce sont
les objets de butin mentionnés par les textes de la ROM. Les niveaux se
terminent en atteignant l'étendard romain ; les casques servent au score.

![En jeu](../../screenshots/asterix-xxl-game.png)

![Forêt des Carnutes](../../screenshots/asterix-xxl-forest.png)

## Architecture

| Module | En-têtes | Sources | Rôle |
|---|---|---|---|
| `common` | `include/asterix/common.hpp` | `src/common.cpp` | constantes, couleurs, localisation six langues, noms de niveaux |
| `story_data` | `include/asterix/story_data.hpp` | `src/story_data.cpp` | 8 scènes et 60 répliques extraites de la ROM (généré) |
| `obj_loader` | `include/asterix/obj_loader.hpp` | `src/obj_loader.cpp` | Wavefront `.obj` + `.mtl` (Kd, Ks, Ns, d, Ke) |
| `level` | `include/asterix/level.hpp` | `src/level.cpp` | 12 niveaux, thèmes régionaux, terrain, décor, ennemis, collectibles |
| `game` | `include/asterix/game.hpp` | `src/game.cpp` | physique, joueur, ennemis, objectif (sans GPU, testable) |
| `app` | `include/asterix/app.hpp` | `src/app.cpp` | boucle SDL3, `Renderer3D`, menus, cutscenes, HUD, sauvegarde |
| — | — | `src/main.cpp` | point d'entrée |

Dépendances : `foundation.core`, `foundation.math`, `engine.physics`,
`platform.sdl3`, `graphics.ui`, `graphics.app`.

### Rendu

- `sdl3::Renderer3D` sur **SDL_GPU** : matériaux PBR, ombres PCF du soleil,
  ciel analytique, brouillard, bloom, rayons, TAA, FXAA, tramage.
- Terrain fusionné par couleur, textures procédurales 64×64 (herbe, terre,
  pierre, marbre, sable, grès, neige, chaume) stockées en linéaire.
- Modèles low-poly à normales plates ; caméra latérale 3D avec suivi lissé,
  avance sur le regard et zoom molette ; caméra orbitale dans les menus et
  les cutscenes.
- Thèmes : Gaule (vert), Normandie (brume marine), Grèce (sable/temples),
  Helvétie (neige), Égypte (sable/pyramides), Rome (marbre/coucher de soleil).

### Physique

`engine.physics` fournit les triangles du décor, la boîte du joueur, les
raycasts de sol, le step-up et les contacts. Les ennemis (légionnaires et
centurions) utilisent des raycasts pour rester sur leur plateforme et font
demi-tour aux bords.

## Assets `.obj` recréés

```sh
python3 games/asterix-xxl/tools/gen_models.py
```

**27 modèles** (8 643 faces, ~16 300 triangles après triangulation) :

| Groupe | Fichiers |
|---|---|
| Héros | `asterix`, `obelix`, `idefix` |
| Romains | `romain`, `centurion`, `cesar`, `etendard`, `casque` |
| Animaux | `sanglier` |
| Village | `hutte`, `tente`, `tonneau`, `torche` |
| Nature | `arbre`, `pin`, `buisson`, `palmier`, `rocher` |
| Collectibles | `potion`, `jambon`, `os`, `casque` |
| Grèce / Rome | `colonne`, `statue`, `temple` |
| Égypte | `obelisque`, `pyramide`, `palmier` |
| Pierres | `menhir` |

Chaque face est exportée avec une normale plate et un matériau `.mtl` (couleur
sRGB, métal, rugosité, émission, transparence). Les matériaux sont chargés par
le jeu et adaptés au rendu PBR.

![Grèce](../../screenshots/asterix-xxl-grece.png)

![Helvétie](../../screenshots/asterix-xxl-helvetie.png)

![Égypte](../../screenshots/asterix-xxl-egypte.png)

![Rome](../../screenshots/asterix-xxl-rome.png)

## Rétro-ingénierie

- [REVERSE-ENGINEERING.md](../../docs/games/asterix-xxl/REVERSE-ENGINEERING.md) :
  adresses, tables, désassemblage ARM, extraction des textes et ordre narratif.
- [SCRIPT-FR.md](../../docs/games/asterix-xxl/SCRIPT-FR.md) : script français complet.
- `assets/story/story.json` : texte des 8 scènes dans les 6 langues.

```sh
# Analyse REA de la ROM (architecture et adresse GBA)
cpp-maker run rea -- "assets/roms/gba/Asterix-&-Obelix-XXL-Europe-En-Fr-De-Es-It-Nl/Asterix & Obelix XXL (Europe) (En,Fr,De,Es,It,Nl).gba" \
    --arch=arm --base=0x08000000 --length=0x4000
```

![REA sur la ROM](../../screenshots/asterix-xxl-rea.png)

## Limites de cette version

- La **boutique/économie de casques** et les améliorations de combat sont
  documentées par les textes de la ROM mais pas encore implémentées ; les
  casques sont collectés pour le score.
- L'**audio** (musique/SFX GBA) reste à extraire et à brancher.
- Les géométries 3D des niveaux sont une adaptation originale des thèmes et de
  l'ordre des niveaux ; les tilemaps GBA complètes n'ont pas été extraites.
