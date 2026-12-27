# Voxelia — Guide complet

Ce document décrit tout ce qui est implémenté dans Voxelia, organisé en cinq parties :

1. [Les modules](#1-les-modules) — la bibliothèque C++ en couches.
2. [Le code du jeu C++](#2-le-code-du-jeu-c) — la session de jeu et ses systèmes.
3. [Le code du Studio C++](#3-le-code-du-studio-c) — l'IDE des mods.
4. [Programmer des mods](#4-programmer-des-mods) — créer des blocs, objets, entités et scripts via JSON.
5. [Utiliser le Studio](#5-utiliser-le-studio) — mode d'emploi de l'atelier.

---

# 1. Les modules

Voxelia (`apps/voxelia`) assemble des modules C++23 répartis en couches ; un module ne
dépend que de sa couche ou d'une couche inférieure :

`foundation → engine → platform → graphics → ui → applications`

| Couche | Module | Rôle |
|---|---|---|
| foundation | `core` | `Result`/`Option`, chaînes UTF, hachage 64 bits, **clés de Morton** 2D/3D, **`RobinMap`** (hachage Robin Hood), journal, horloges |
| foundation | `math` | Vecteurs/matrices (profondeur [0,1]), quaternions, AABB, frustum, rayons, **bruit** simplex/fBm/ridged, RNG xoshiro |
| foundation | `jobs` | **`ThreadPool`** (`std::jthread`, 3 priorités), `ParallelFor`, `WaitGroup`, **`AsyncValue<T>`** (valeur calculée en arrière-plan) |
| foundation | `diagnostics` | Assertions, **traceur** par fil (zones/images/compteurs, captures `.vcap`) |
| foundation | `dataio` | **JSON tolérant** (commentaires `//`, virgules finales), flux binaires varint, CRC-32, RLE |
| foundation | `ecs` | ECS à **archétypes** (colonnes SoA, requêtes en cache, `ParEach`), ordonnanceur de systèmes |
| foundation | `events` | `Signal`, `EventBus` à double tampon (événements nommés des mods) |
| foundation | `sql` | Base embarquée (tables en colonnes, index B+arbre), SQL, instantané CRC, **`RegionStore`** |
| foundation | `script` | **Langage des mods** : lexeur, analyseur, interpréteur, liaisons hôte |
| engine | `voxel` | Le **moteur voxel** (détaillé ci-dessous) |
| platform | `sdl3` | Wrapper C++ de SDL3 (fenêtres, renderer 2D, GPU, image, audio) |
| graphics | `gfx` | Rendu **SDL_GPU** des chunks (shaders SPIR-V), **canvas 2D** par lots, composition d'images |
| ui | `ui` | **Interface en mode immédiat** (`ui::Context`) et **interface conservée** inspirée de Flutter (`ui::WidgetTree`, factory builder), `DockLayout`, `Viewport3D` |

## 1.1 Le moteur `voxel` (`libs/engine/voxel`)

| Fichier | Contenu |
|---|---|
| `types.hpp` | Constantes (chunk 32³, clé de Morton, faces), `BlockId`, plage verticale du monde |
| `blocks.hpp` | `BlockDef` : matériau, textures par face, lumière, forme, **liquides**, **blocs qui tombent**, **réflectance**, **orientation** ; `BlockRegistry` |
| `chunk.hpp` | `Chunk` : voxels 1D (creux si uniforme) + **orientations par voxel** + liste d'entités |
| `world.hpp` | `World` : streaming, accès voxels (`SetBlock`, `GetOrient`), structures, entités, physique |
| `terrain.hpp` | `TerrainGenerator` : relief, biomes, climat, **géologie profonde**, minerais, strates, structures |
| `avatar.hpp` | Bipède 6 parties : postures, nage, gestes, maillage posé, **rig éditable** |
| `model.hpp` | `Model` : formes (nodebox, croix, rig, .obj, .b3d), animations, `BuildQuads`/`BuildModelMesh` |
| `mesher.hpp` | Maillage glouton + AO, formes détaillées, connectivité |
| `mechanics.hpp` | Joints entre entités : attache, charnière, **glissière**, **poulie**, corde |
| `orientation.hpp` | **Orientation d'un bloc** : 24 rotations du cube, noms et angles |
| `entities.hpp` | Composants ECS : `Transform`, `Body`, `Kind`, `Skin`, `Health`, `Wander`… et sérialisation |
| `mods.hpp` | Découverte/chargement des mods : blocs, config, textures, **structures** |
| `storage.hpp` | Persistance : blobs de chunks (voxels + orientations + entités), base relationnelle |
| `inspect.hpp` | Collecte/filtre des entités pour l'Outliner du Studio |

## 1.2 `graphics.gfx` et `graphics.ui`

- **`gfx/voxel_renderer.hpp`** : rendu des chunks (opaque/translucide/détail), boîtes
  instanciées, **lumières typées**, **ombres**, **modèles texturés** (skin du joueur, rigs
  des entités), **post-traitement** plein écran.
- **`gfx/canvas.hpp`** : dessin 2D par lots (polices, icônes Material, formes, texte).
- **`gfx/image.hpp`** : images RGBA, composition `a^b^tint(...)`, redimensionnement.
- **`graphics/ui.hpp`** : widgets immédiats (boutons, curseurs, onglets, arborescence, champs de
  saisie, barres de défilement), `ui::Context::Tree` (arborescence de fichiers).
- **`ui/retained.hpp`** : interface **conservée** inspirée de Flutter — arborescence de widgets
  construite par **factory builder** (`ui::Column`, `ui::Dialog`, `ui::Setting*`, `ui::MenuButton`…),
  rendue automatiquement par `WidgetTree::Begin / Render / End` ; `runApp(fn)` ré-évalue l'arbre à
  chaque image (comme le `build` de Flutter), `ui::Custom` héberge le dessin personnalisé.
- **`ui/dock.hpp`** : disposition ancrable (gauche/centre/droite/bas, onglets déplaçables).
- **`ui/viewport3d.hpp`** : texture 3D de la scène du jeu réutilisée comme widget.
- **`ui/layout.hpp`** : placement dynamique (`Place`, `FitScale`, `Row`/`Column`, `Grid`).

---

# 2. Le code du jeu C++

`games/voxelia/` assemble le moteur dans une application SDL3. Le code est rangé par module :
`include/voxelia/<module>/*.hpp` (déclarations) et `src/<module>/*.cpp` (définitions) ; le
tableau complet est dans le [README](README.md).

| Fichier (`src/…`) | Rôle |
|---|---|
| `app/app.cpp` | Boucle SDL, rendu de l'interface conservée, console, captures, **monde d'arrière-plan du menu** (aperçu partiel, sans entités), application du rechargement à chaud |
| `game/game.cpp` | **Session de jeu** : joueur, interactions, ordonnanceur ECS, streaming, maillages → GPU, volumes d'ombres et de lumière des blocs |
| `game/survival.cpp`, `game/creatures.cpp`, `game/forms.cpp` | Mécanismes de survie (effets, dégâts, mort) ; créatures (comportements, butin, ticks de blocs) ; formulaires des mods |
| `content/content.cpp` | Mods → registre de blocs → texture-tableau 128×128, **registre de contenu** (blocs/objets/recettes/entités/fonctionnalités), rigs des entités |
| `scripting/script_host.cpp`, `scripting/structure_api.cpp` | Interpréteur Script et **API des mods** (`voxel`, `world`, `entity`, `player`, `game`, `features`, `content`, `sql`, `structure`, `formula`) |
| `game/hud.cpp` | HUD : barre d'outils, cœurs/faim/air/armure/expérience, aide, viseur, inventaire |
| `app/menus.cpp`, `app/settings_screen.cpp` | Menus (principal, nouveau monde, mondes, paramètres, pause, règles du monde) — **factory builder** et écrans retenus |
| `core/settings.cpp`, `core/features.cpp` | Réglages persistants, paramètres de monde et de mods ; registre des fonctionnalités |
| `content/hotreload.cpp` | **Rechargement à chaud** : surveillance des fichiers des mods |
| `editor/world_editor.cpp` | Éditeur du monde en direct : caméra libre, gizmo, superpositions |
| `audio/audio.cpp` | Sons et musiques (SDL3_mixer), spatialisation des émetteurs, ambiances par canal |
| `commands/*.cpp` | **Commandes** du jeu (solo, serveur, console) : ~120 commandes par thème (général, joueurs, monde, serveur, développement), rôles et état « activée » par défaut |
| `net/*.cpp` | **Réseau** : messages TCP (protocole), mots de passe (PBKDF2), serveur (autorité, sans fenêtre), client (réception du monde), fichiers des serveurs (réglages, comptes, sauvegardes) |
| `servers/*.cpp` | **Fenêtre des serveurs** : liste, création, démarrage/arrêt, console, joueurs, commandes/autorisations, réglages, mods, sauvegardes et activité des serveurs locaux |
| `app/multiplayer.cpp` | Écrans du jeu en ligne : « Multijoueur » (serveurs connus, réseau local), « Connexion », pause d'une partie en ligne |

## 2.1 Le monde et sa génération

- **Chunk de 32³** voxels (`BlockId` 16 bits), tableau plat 1D, stockage **creux** (un chunk
  uniforme n'alloue rien). Chaque voxel porte en plus une **orientation** (`uint8_t`, 0..23),
  elle aussi creuse. Clé = **Morton 3D** ; table `RobinMap`.
- **Géologie réaliste** : la surface/les océans sont à Y = 0 ; en profondeur, croûte
  (35 km) → manteau (2 270 km) → noyau externe (2 370 km) → mer de lave (100 km) →
  **inversion de gravité** → **monde miroir** (surface inversée ≈ −4 740 288 m). `RockAt`
  et `OreAt` répartissent roches, strates (`m_strata`) et minerais par profondeur.
- **Biomes, climat, relief** : bruits de Perlin/simplex (continents, collines, montagnes),
  arbres, végétation, grottes 3D, structures auto-placées (`StructureRule`), créatures
  initiales.
- **Streaming asynchrone** : requêtes DB/génération sur le pool (sans dépendance entre
  chunks), maillage glouton avec AO en parallèle, téléversement GPU groupé (budget/image).
- **Physique des blocs** : blocs qui **tombent** (sable, gravier), **liquides** qui
  s'écoulent (viscosité via `liquidTick`, mélange lave/eau), déclenchés événementiellement
  (`ScheduleBlockPhysics`).
- **Grille spatiale d'entités** : chaque chunk liste ses entités ; `ForEachEntityNear` est
  O(1) par chunk voisin.

## 2.2 Le joueur et son avatar

- Bipède 6 parties articulées (skin 64×64, ancien format converti), postures (debout, marche,
  accroupi, assis, couché, nage, chute libre, vol), gestes (coucou, saluts, enfiler une
  armure), objets tenus et armure (atlas 128×64). **Première personne** : tête masquée,
  bras qui suivent le regard.
- **Avatar éditable** : le Studio édite le **rig du joueur** (`core/models/player_avatar.json`,
  forme + animations). Le jeu le recharge (détection par date de fichier), pose les animations
  nommées selon l'état (`walk`, `idle`, `swim`…) ou retombe sur la pose procédurale, et rend
  les **objets tenus et l'armure** posés sur les parties du rig.

## 2.3 Les entités et leurs rigs

- Composants ECS : `Transform`, `Velocity`, `Body`, `Health`, `Kind`, `Skin`, `Wander`,
  `LightEmitter`, `SoundEmitter`, `Joints`…
- **Rendu des entités** : chaque `kind` peut référencer un **rig** (modèle articulé + skin)
  dans `creatures/*.json` (`rig.model`, `scale`, `skins`). Le jeu charge ces rigs
  (`models/rigs.json`), résout les skins (composition `^colorize`, superpositions), et anime
  les créatures (marche quand elles se déplacent, `idle` sinon). Repli : boîte colorée.
- L'apparition naturelle utilise `content.get("entity", id)` et `content.list("entity")`.

## 2.4 Éclairage et rendu

- **Ciel vivant** (`sky.vert`/`sky.frag`) : dégradé jour/nuit, teintes chaudes à l'aube et au
  crépuscule, soleil et halo, lune, étoiles procédurales et nuages défilants (couche
  `environment/clouds`), grisés par la météo.
- **Météo** (`core:weather`, réglable par monde) : pluie ou neige autour du joueur (quads
  texturés, densité et fondu lissé), changements automatiques selon le biome (neige dans les
  biomes froids, pluie ailleurs, rien dans les déserts), commandes `/weather [clear|rain|snow]
  [secondes]` et API `world.weather()`, `world.set_weather(kind, secondes)`, synchronisation
  serveur/client (`ToClient::Weather`) et ambiances sonores de pluie/neige.
- **Physique de surface** : `physics.surface.slipperiness` (glisse du joueur et freinage des
  créatures, ex. glace bleue) et `physics.surface.speed` (multiplicateur de vitesse de marche),
  exposés par `world.block_info`.
- **Lumières typées** (jusqu'à 16) : ponctuelle, spot (cône), directionnelle ; couleur,
  intensité, portée.
- **Réflectance** : nombre de rebonds configurable (métaux, verre, glace brillants).
- **Ombres portées** : grille d'opacité 3D (48³) autour de la caméra + ray-marching ; les
  textures **transparentes** (feuillage, verre, eau) filtrent partiellement la lumière.
- **Textures 128×128** avec mipmaps (8 niveaux) et **LOD** par distance configurable.
- **Post-traitement** plein écran : sous-marin, chaleur, éblouissement, étourdissement,
  asphyxie — pilotables par les mods (`voxel.post_effect(nom, force)`).

## 2.5 HUD et inventaire

- HUD : cœurs, faim, air, armure ; barre d'outils (icônes isométriques), nom de l'objet.
- **Survie** : sac 3×9, fabrication (recettes avec motif `pattern`/`key` ou `ingredients`),
  armure, main gauche.
- **Portes** : posées face au joueur ; deux portes pareilles côte à côte s'ouvrent ensemble
  (`core:double_doors`). Mouvement : `core:block_swing`.
- **Établi** et **four** : clic droit. Le four a trois cases (à cuire, combustible, résultat) et
  cuit aussi fenêtre fermée (fonctionnalités `core:crafting_table`, `core:furnace`).
- **Créatif** : onglets, recherche, réserve infinie, corbeille.
- **Confort** : bouton **Trier** du sac, Maj+clic sur une recette pour fabriquer le maximum,
  info-bulles détaillées (armure, dégâts, minage, palier, pile), clic du milieu pour prélever
  le bloc visé, **Q** / **Ctrl+Q** pour jeter un objet / toute la pile, double-tap **W** pour
  courir, double-tap **Espace** pour basculer le vol, **F1** pour masquer le HUD,
  **Ctrl+S** pour sauvegarder.
- Inventaire ouvert avec Tab, fermé avec Échap ; `PlayerInput` neutralisé quand ouvert.

## 2.6 Minage progressif, outils et difficulté

- **Minage progressif** : casser un bloc prend un temps proportionnel à sa **dureté**
  (`gameplay.hardness`) divisé par la **vitesse de l'outil tenu**. Le bon outil (pioche/hache/
  pelle, `gameplay.tool`) est rapide ; la main nue ou un mauvais outil sont lents. En **créatif**,
  tout se casse en un coup.
- **Outils** (`items/*.json`, `type: tool`) : `tool: {kind, speed, damage, level}`. `speed` est
  le multiplicateur de minage, `damage` les **dégâts de l'arme** (une épée frappe plus fort que
  la main nue).
- **Difficulté** (`Paramètres → Interface → Jouabilité`) : `game.difficulty` (0 normale,
  1 difficile) est exposé aux scripts des mods pour moduler l'apparition et la vie des créatures.
- **Sons de jeu spatialisés** : `game.sound(id, x, y, z [, volume])` joue un **son 3D ponctuel**
  depuis les scripts (jukebox, bruit des pnj/monstres…). Le jeu émet aussi des sons par
  **matériau de bloc** (`sounds` du bloc) : marche (`_footstep`), coup de minage (`_hit`), casse
  (`_dug`/`break`), pose (`_place`), ramassage (`pickup`) et nage (`water`). Le volume des effets
  se règle dans **Paramètres → Audio** (`effectsVolume`).

## 2.7 Orientation des blocs

- Quand on pose un bloc, il **fait face au joueur** (cap déduit de la position du joueur).
- **Accroupi**, le bloc est posé **verticalement** (tronc d'arbre), sans auto-face.
- La définition JSON du bloc peut **désactiver** l'auto-orientation (`auto: false`), imposer
  une **orientation par défaut**, ou restreindre `allowed`/`forbidden` (noms ou angles).
- L'orientation est **persistée** avec les chunks et rendue (formes tournées, textures des
  cubes réassignées). Les structures peuvent fixer l'orientation de chaque bloc.

## 2.8 Le menu principal

- **Aperçu du monde** en arrière-plan : un petit volume (surface seule) est généré, **sans
  entités ni joueur visible**, avec une caméra panoramique lente (`GameOptions::preview`).

---

# 3. Le code du Studio C++

Le Studio (F10 en jeu, ou `--studio`) est un **IDE des mods** dans une seconde fenêtre SDL
sur le **même device GPU et la même partie** (rien n'est copié).

| Fichier | Rôle |
|---|---|
| `studio/studio.cpp` | Fenêtre et **interface retenue** (factory builder : barre d'outils, dock, explorateur, console, panneaux, dialogue), vue 3D, édition du monde |
| `studio/code_editor.cpp` | **Éditeur de code** : sélection, annulation, recherche, diagnostic en direct, complétion |
| `studio/model_workshop.cpp` | **Atelier de modélisation** : catalogue, vue 3D, arborescence, UV, peinture, **animation**, **avatar du joueur** |
| `studio/model_tools.cpp` | Primitives d'édition : gabarits de collision (pente en 4 boîtes…), extrusion, panneau, push/pull, division, miroir, réseau |
| `studio/panels.cpp` | Espaces de travail, **Outliner**, propriétés d'entité, gestionnaire de mods, mécanismes |
| `studio/worldgen_workshop.cpp` | Générateur (relief/climat/structures), carte, **banc d'essai** |

## 3.1 Espaces de travail et dock

- Un espace = une disposition du dock (onglets, onglet actif, tailles des régions
  gauche/centre/droite/bas), enregistrée dans `studio_layout.json`.
- Onglets déplaçables par glisser-déposer ; chaque espace garde ses modifications.
- L'**explorateur** est un `TreeView` retenu affichant l'arborescence complète des mods
  (sous-répertoires contenant `.script` ou `.json`), construite sur un **thread** à
  l'ouverture. Clic = sélection, double-clic = ouvrir un fichier ou déplier un dossier, clic
  droit = menu (ouvrir/renommer/dupliquer/supprimer). Le renommage s'effectue dans un champ
  retenu lié au nœud sélectionné.
- La coquille du Studio (barre d'outils, dock à séparateurs et onglets déplaçables, barre
  d'état, dialogues Nouveau mod et tabulation) est construite statiquement par le factory
  builder `ui::Ui` ; les panneaux (droite, console, textures, onglets d'édition) sont
  reconstruits par signature ou mis à jour par `Patch` ciblé. Seuls les widgets visibles
  sont rendus.

## 3.2 Éditeur de code

Sélection, presse-papiers, annuler/rétablir, recherche/remplacement, aller à la ligne,
commenter, dupliquer, indentation. **Diagnostic en direct** (Script ou JSON), **complétion**
des modules/fonctions de l'interpréteur de la partie, liens d'erreur cliquables.

## 3.3 Vue 3D du monde en direct

Texture de la scène du jeu rendue par `ui::Viewport3D` : pause/pas à pas de la simulation,
gizmo déplacer/tourner, cadrer/suivre, superpositions (collisions, vitesses, chunks,
lumières, joints). Quand **aucun monde n'est ouvert**, la vue affiche « Ouvrez un monde dans
le menu du jeu ».

## 3.4 Atelier de modélisation

- **Catalogue** des formes de tous les mods (nodebox, croix, rig, .obj, .b3d), lu en
  arrière-plan, avec des **gabarits** (Cube, Porte, Dalle, Torche) qui créent un **modèle
  générique** (rig) réutilisable, enregistré dans `core/models/studio_rigs.json`.
- **Modèle 3D** : projection, caméra orbitale, gizmo (déplacer/redimensionner/tourner),
  modes Édition / Peinture / Animation ; seconde rangée d'outils : sélection box / sommet /
  arête / surface, extrusion, panneau en relief, push, division, miroir, réseau, copier/coller.
- **Collision** : gabarits prêts à l'emploi (cube plein, dalle, pentes en 4 boîtes selon
  ±X/±Z, pilier), ajout d'une boîte de collision, ou copie de la box sélectionnée en boîte
  de collision de même taille.
- **Arborescence** (parties et cubes), **Élément** (propriétés, **mécanique générique** :
  type + animation + bascule, **variante de bloc** « Créer un bloc… »), **UV** (box UV +
  **Auto-UV** : cadrillage automatique sans chevauchement), **Peinture** (pixel art sur
  skin/texture, **Importer une texture…** pour associer un PNG au modèle), **Animation**
  (images clés de rotation/position par partie).
- Un **modèle générique** (rig) peut être **réutilisé par plusieurs blocs** : la mécanique
  (`mechanic`) déclare le comportement et « Créer un bloc… » génère des variantes de blocs
  partageant la même forme avec des textures différentes.
- L'**avatar du joueur** est un rig éditable (`core:player_avatar`) : forme et animations
  modifiables, enregistrées dans `core/models/player_avatar.json`, rechargées par le jeu.

## 3.5 Panneaux du monde et génération

- **Outliner** : entités groupées par catégorie, filtres, virtualisation.
- **Propriétés** : position, orientation, vitesse, collision, santé, skin, éclairage, son,
  masse, mécanique (joints).
- **Monde** : statistiques, entités, blocs, SQL (chargés en arrière-plan).
- **Génération** : préréglages, graine, curseurs de bruit/climat, structures ; **carte** vue
  de dessus ; **banc d'essai** (recrée un monde de test et pose structure/bloc/ascenseur).

---

# 4. Programmer des mods

Un mod est un dossier de `games/voxelia/mods/`. Mods fournis : `core` (jeu de base),
`faune` (cerf, sanglier, chouette, naturaliste et viandes), `elevators` (ascenseurs),
`backrooms`, `edit`.

| Fichier | Rôle |
|---|---|
| `mod.json` | identité, priorité de chargement, dépendances, **paramètres** |
| `blocks.json` / `blocks/*.json` | blocs |
| `items/*.json` | objets (`type: item`) |
| `recipes/*.json` | recettes de fabrication et de cuisson |
| `creatures/*.json` | entités (`type: creature`/`entity`/`interactive`) |
| `models/*.json` | modèles `rig` (créatures) et autres formes |
| `world/structures.json` | structures préfabriquées |
| `config.json` | valeurs fusionnées (`values`) |
| `textures/assets.json` | alias de textures |
| `init.script` + `scripts/*.script` | scripts, dans l'ordre des noms |

## 4.1 `mod.json`

```json
{
  "id": "elevators", "name": "Ascenseurs", "version": "1.1.0",
  "description": "…", "dependencies": ["core"], "priority": 0,
  "settings": [
    { "id": "speed", "type": "float", "default": 3.0, "min": 0.5, "max": 12,
      "label": "Vitesse (blocs/s)", "description": "…", "group": "Général", "unit": "" }
  ]
}
```

Les paramètres se lisent en script par `voxel.setting(id, défaut)`.

## 4.2 Blocs (`blocks.json`)

```json
{
  "id": "example_log",
  "displayName": "Tronc d'exemple",
  "tags": ["wood", "tree"],
  "sounds": "core:wood",
  "graphics": {
    "textures": { "top": "example:log_top", "side": "example:log_side", "bottom": "example:log_top" },
    "material": "OPAQUE", "light": 0
  },
  "gameplay": { "hardness": 2, "tool": "axe", "explosion": { "delay": 2, "radius": 4 } },
  "orientation": { "auto": true, "default": "axis=y",
                   "allowed": ["axis=x", "axis=y", "axis=z"], "forbidden": [] }
}
```

Champs importants :

| Champ | Rôle |
|---|---|
| `graphics.texture(s)` | texture par face (`top`, `side`, `bottom`, `east`, `west`, `south`, `north`) |
| `graphics.material` | `OPAQUE`, `CUTOUT`, `TRANSLUCENT`, `TRANSPARENT` |
| `graphics.light` | lumière émise 0..15 |
| `graphics.reflectivity` | 0 mat, 1 miroir (ou sur la texture dans `textures/assets.json`) |
| `nodebox` | forme (boîtes `[[x0,y0,z0,x1,y1,z1]…]`) |
| `physics.collision` | `FIXED` + `fixed`, ou `FROM_NODEBOX` |
| `connects` | connectivité (clôtures) : `{ "to": ["#fence"], "north": [[…]] }` |
| `interact` | `{ "toggle": "…", "action": "sit", "sound": "…", "call": "fn" }` |
| `liquid` | liquide : `{ "range": 3, "tick": 1.5, "renewable": true, "flowingTexture": "…", "mix": [{ "with": "core:water", "source": "core:obsidian", "flowing": "core:stone" }] }` |
| `simulation.falling` | `{ "enabled": true }` si le bloc tombe (sable, gravier) |
| `gameplay.blastResistance` | résistance aux explosions (par défaut ≈ `hardness`) |
| `gameplay.explosion` | bloc explosif : `{ "radius": 3, "delay": 3 }` (TNT) |
| `orientation` | auto-face, défaut, listes `allowed`/`forbidden` |

L'**orientation** s'écrit par **noms** (`north`, `south`, `east`, `west`, `top`, `bottom`,
`axis=x/y/z`) ou par **angles** en degrés (`"90,0,0"`).

## 4.3 Objets (`items/*.json`)

```json
{ "type": "item", "id": "leather_helmet", "displayName": "Casque en cuir",
  "icon": "core:items/leather_helmet", "tags": ["armor", "head"], "maxStack": 1,
  "armor": { "slot": "head", "points": 1, "durability": 80 } }
```

## 4.4 Recettes (`recipes/*.json`)

```json
{ "type": "recipe", "id": "planks", "category": "building", "ingredients": ["oak_log"],
  "result": { "item": "oak_planks", "count": 4 } }
```
Avec motif : `"pattern": ["PPP","PLP","PPP"], "key": {"P": "oak_planks", "L": "oak_log"}`.
Cuisson : `"kind": "cooking", "ingredients": ["sand"], "result": "glass", "time": 3`.

## 4.5 Entités (`creatures/*.json`)

```json
{
  "type": "creature", "id": "sheep", "displayName": "Mouton",
  "tags": ["animal", "passive"], "health": 20,
  "physics": { "collider": [0.6, 1.0, 0.6], "mass": 30, "maxSpeed": 2.0 },
  "rig": { "model": "core:sheep", "scale": 1.0, "skins": ["core:entities/sheep/sheep^entities/sheep/sheep_fur.png"] },
  "spawn": { "dimensions": ["core:overworld"], "chance": 0.02, "max": 6 },
  "behaviors": ["core:chase"], "drops": [["core:wool", 1]], "xp": 2
}
```

- `rig.model` : un modèle `rig` de `models/rigs.json` (parties, pivots, animations `walk`/`idle`).
- `rig.skins` : texture (composition `^colorize`, superpositions `^fichier.png`).
- `spawn` : apparition naturelle (`biomes`, `night`, `onBlocks`, `chance`, `max`…).
- `behaviors` : liste ordonnée, appelée à 20 Hz par le moteur (fonctionnalité `core:creature_ai`).
  Une chaîne (`"core:burn_in_daylight"`) ou un objet `{"id": "core:chase", "range": 24, …}` dont
  les autres clés sont les **paramètres** passés au script. Un nom sans préfixe est qualifié par
  le mod de la créature (`"flee"` → `core:flee`). Seuls `wander` (errance) et `float`
  (flottabilité) sont natifs ; tous les autres s'écrivent avec
  `voxel.behavior(nom, fn(e, params, dt))` — rendre `true` prend la main (les suivants attendent).
- `size` (boîte de collision), `health` (×1,5 en difficile pour les `hostile`), `physics.maxSpeed`,
  `physics.flies` (sans gravité), `sounds.hurt/death`, `drops` (`[["core:x", n]]` ou
  `[{"item", "count", "chance"}]`), `xp` : appliqués par `world.spawn` et à la mort.

## 4.6 Structures (`world/structures.json`)

```json
{ "type": "structure", "id": "pillar", "anchor": [1, 0, 1],
  "palette": { "L": "oak_log@axis=y", "S": "stone" },
  "layers": [ [" S ", "SLS", " S "], [" L ", "LLL", " L "] ] }
```

La **palette** peut préciser l'orientation de chaque bloc (`bloc@orientation`, nom ou angles).
`world.structure(name, x, y, z)` pose une structure à l'orientation donnée.

**Presse-papiers de structures** (`structure.*`, utilisé par le mod `edit`) : une structure
nommée est une boîte de blocs avec une **ancre** (cellule posée au point de collage) ; les
cellules vides ne modifient rien au collage, l'air efface (sauf `{keep_air: false}`).

```js
structure.copy("clip", x0, y0, z0, x1, y1, z1, ax, ay, az)  // → {size, blocks, anchor}
structure.paste("clip", x, y, z, {keep_air: false})          // → blocs modifiés
structure.rotate("clip", 1)  structure.mirror("clip", "x")  structure.hollow("clip"[, "y"])
structure.box("b", 5, 3, 5, "core:stone")  structure.set_anchor("b", 2, 0, 2)
structure.bounds("clip", x, y, z)  structure.info("clip")  structure.duplicate("a", "b")
structure.plot("s", {kind: "implicit", block: "core:glass", expression: "x^2+y^2+z^2 <= 25",
                     box: [-5, -5, -5, 5, 5, 5], hollow: true})   // → {ok, error, size, blocks}
structure.plot("h", {kind: "curve", block: "core:gold_block", x: "6cos(t)", y: "t", z: "6sin(t)", t: [0, 12.5, 80]})
structure.save("clip", "maison.we")  structure.load("maison.we", "clip")  structure.load("core:house", "clip")
structure.list([échange])  structure.directory([échange])  structure.delete(fichier)
```

`plot` : `implicit` (relation → solide, ou f(x, y, z) → surface f = 0 fine et étanche),
`curve` (t), `surface` (u, v), `solid` (u, v, w) ; `z_up` (z vertical, convention mathplot),
`scale` (blocs par unité), `max_size`, `time_limit`. Fichiers : `.vxs.json` (natif),
`.json` (structure de mod), `.we` (WorldEdit de Minetest) ; dans `structures/` du monde ou
le dossier d'échange `~/.local/share/apps-lib/voxelia/structures/` (`échange = true`).

**Formules** (`formula.check(texte, [variables])`, `formula.eval(texte, {x: 1})`) : `+ - * / % ^`,
comparaisons, `and/or/not`, `sin cos tan sqrt abs floor min max atan2 hypot clamp…`, `pi`,
`e`, multiplication implicite (`2pi`, `10cos(t)`, `(x+1)(x-1)`).

## 4.7 Scripts

Les scripts (`.script`) déclarent des **hooks**, des **systèmes** (20 Hz), des **commandes** :

```js
voxel.on("block_use", fn(x, y, z, block, actor) { … return false /* annule */ })
voxel.system("mon_systeme", fn(dt) { … })
voxel.command("exemple", "/exemple", "description", fn(joueur, args) { return "ok" })
```

Un mod peut aussi **générer le terrain** : générateur déclaré dans `mod.json` (`generators`),
proposé à la création d'un monde (« Générateur de mod ») ou par `--generator mod:id`, et écrit en
script avec `voxel.generator(id, fn(ox, oy, oz, seed))` et le module `gen` — voir
[mods/README.md](mods/README.md#terrain-generators-written-in-script) et `core/scripts/islands.script`.

Les fonctions communes vont dans des **modules** (`<mod>/lib/*.script`), importés par
`const m = import "mod:nom"` : chacun a sa propre portée, ce qui évite qu'un fichier remplace
une fonction de même nom d'un autre. Un mod n'importe que lui-même et ses dépendances. La
bibliothèque standard confinée est disponible (`json`, `array`, `noise`, `text`, `re`,
`random`…), ainsi que `storage` (fichiers du dossier du monde) ; voir
[mods/README.md](mods/README.md#modules-lib-and-the-standard-library).

### API Script

- **`voxel`** : `on`, `interact`, `system`, `command`, `behavior`, `setting`, `emit`,
  `post_effect`, `skin`.
- **`world`** : `get/set(x,y,z,bloc[,orientation])`, `param(x,y,z)` (orientation),
  `fill(x0..z1, bloc[, all|hollow|walls|outline|keep])`, `replace/count`, `schedule_tick`, `surface/ground`, `raycast`, `structure`, `entities(x,y,z,r[,filtre])`
  (filtre : genre `core:pig`, catégorie `creature`/`player`/`item`, étiquette `#hostile`),
  `spawn(genre,x,y,z)` (d'après la définition), `drop(objet,n,x,y,z)`, `biome(x,z)`,
  `climate(x,z)`, `block_info(x,y,z)`, `loaded`, `load`, `data/set_data`.
- **`entity`** : `pos/set_pos/translate`, `kind`, `tags/has_tag`, `velocity/set_velocity/impulse`,
  `move(e,dx,dz[,vitesse])` (marche), `look(e,angle)`, `body(e)` (sol, gravité, liquide…),
  `health/max_health/set_health/heal`, `damage(e,n[,source[,cause]])` (armure, recul, mort,
  butin), `kill`, `remove`, `effect(e,id,s,niveau)/has_effect/clear_effect/effects`,
  `prop/set_prop`, `nearest_player(e[,portée])`, `players`, `count`, `target`, `forward`,
  `give/take/held/count`, `armor/equip`, `add_xp`, `skin/set_skin`.
- **`player`** : vitaux `hunger/set_hunger`, `saturation/set_saturation`, `air/set_air`,
  `health/heal/damage(n,cause)`, `xp/level/add_xp/set_xp`, `dead`, `creative`, `flying`,
  `set_spawn/spawn`, `set_modifiers({speed, jump, mining, gravity})/modifiers` ; postures
  `sit/sleep/stand/crouch`, `click`, `look`, `camera`, `swim_style`, `emote`, `inventory`,
  `gamemode`.
- **`game`** : `say/notify/log`, `time/set_time`, `mode`, `difficulty` (`normal`/`hard`),
  `rule`, `sound`, `ambient(son, volume, {channel, loop, fade_in, fade_out})/stop_ambient`,
  `highlight(id, x0..z1, couleur)/clear_highlight` (cellules incluses ; couleur `#rrggbb` ou
  `[r, g, b, a]`), `explode`, `tick`, `open_ui(p, "form", spec)/close_ui`.
- **`structure`**, **`formula`** : voir §4.6.

**Formulaires** (`game.open_ui(p, "form", {id, title, description, width, submit, cancel,
fields, buttons})`) : champs `label` (`text`), `text`, `number`, `slider` (`min`, `max`,
`step`), `bool`, `choice` (`options`, `labels`), `block` (saisie avec suggestions), chacun avec
`id`, `label`, `default`, `description` et `visible_if: {field, in: […]}`. La validation émet
`form_submit(p, form, v)` (`v.<id>` ; `v._button` : bouton du mod cliqué), la fermeture
`form_closed(p, form)`.

**Ticks de blocs** : `voxel.block_tick(cible, fn(x, y, z, block))` (cible `core:fire` ou
`#étiquette`) est appelé quand un tick aléatoire tombe sur un tel bloc (fonctionnalité
`core:block_ticks` : rayon, tirages par chunk) ou quand un tick programmé échoit
(`world.schedule_tick(x, y, z, secondes)`). Le feu du mod core (`scripts/fire.script`) est
écrit ainsi : âge dans le paramètre du bloc, combustion des voisins inflammables, propagation,
extinction par l'eau, lave qui enflamme — fonctionnalité `core:fire_spread`.
- **`features`** : voir ci-dessous.
- **`content`** : `config(chemin)` (configuration fusionnée, chemin pointé :
  `content.config("ambience.interval")`), `get(catégorie, id)` — catégories `block`, `item`,
  `entity`, `recipe`, `feature` — et `list(catégorie[, tag])`.
- **`sql`** : `query(requête, paramètres…)`.
- Globales : `format`, `join`, `split`, `range`, `keys`, `math.*`, `pos`, `tp`, `notify`…

**Évènements du moteur** (paramètres liés par nom) : `block_broken/placed/use/click/toggled`,
`entity_click`, `entity_damaged(target, amount, source, cause)`,
`entity_died(e, kind, killer)`, `entity_spawned`, `item_use(actor, item)` (`return false` =
pris en charge), `item_picked`, `item_dropped(player, item, count)`, `player_landed(actor, fall, block)`, `player_damaged`,
`player_respawn`, `player_level_up(level)`, `player_sleep/wake/sit/join`, `effect_added`,
`feature_changed(id, …)`, `world_load`.

## 4.8 Fonctionnalités : les règles du jeu sont des mods

Le moteur ne fournit que des **mécanismes** (stocker la faim et les effets, appliquer des
dégâts, faire mourir et réapparaître, émettre des évènements). Les **règles** — baisse de la
faim, régénération, noyade, dégâts de chute et de lave, alimentation, action des effets,
comportements des animaux, ambiances — sont écrites par les mods, surtout `core`
(`scripts/survival.script`, `scripts/creatures.script`, `scripts/ambience.script`). Chacune est
une **fonctionnalité** déclarée dans `features/*.json` :

```json
{"type": "feature", "id": "hunger", "name": "Faim", "category": "Survie",
 "description": "…", "enabled": true, "requires": ["core:vitals"],
 "params": {"decay": {"value": 0.04, "min": 0, "max": 2, "step": 0.01, "label": "Baisse par seconde"},
            "mode": {"value": "doux", "options": ["doux", "dur"]},
            "kill": {"value": false}}}
```

- Paramètres typés : nombre (bornes, pas ; un entier reste entier), booléen, texte, choix
  (`options`). Une valeur invalide est refusée avec un message.
- `requires` : une fonctionnalité dont une dépendance est coupée est **inactive**.
- Un mod plus tardif peut redéclarer `core:hunger` (nouveaux défauts) ou la désactiver et
  écrire sa propre règle.
- Les choix du joueur sont des **surcharges par monde** (table `meta`, clé `features`) :
  seules les différences avec les défauts sont enregistrées ; elles survivent au
  rechargement des mods et à la désactivation temporaire d'un mod.

Côté script :

```js
if (features.enabled("core:hunger")) {
    let decay = features.param("core:hunger", "decay", 0.04)
}
features.set("core:music", false)              // évènement feature_changed
features.set_param("core:hunger", "decay", 0.1)
features.declare("double_jump", {name: "Double saut", category: "Mouvement", params: {height: {value: 1.2}}})
features.info("core:hunger")  // {id, name, enabled, active, requires, params: {decay: {value, default, min…}}}
features.list("Survie")  features.categories()  features.reset("core:hunger")
```

Fonctionnalités appliquées par le moteur (déclarées par `core`, réglables comme les autres) :
`core:armor`, `core:death` (délai, inventaire conservé), `core:creature_ai`,
`core:creature_physics`, `core:loot`, `core:item_pickup`, `core:falling_blocks`,
`core:liquid_flow`, `core:block_light` (lumière des blocs propagée), `core:block_ticks`,
`core:effects_hud`.

Les objets déclarent leur action par `"onUse": "nom_de_fonction"` (fonction globale d'un
script, appelée avec `player` et `item` après l'évènement `item_use`).

Réglage en jeu : **Pause → Règles du monde** (interrupteurs et curseurs, appliqués tout de
suite), ou la console : `/feature` (liste : ● active, ○ inactive, ◐ bloquée, `*` modifiée),
`/feature hunger` (détail), `/feature hunger off`, `/feature hunger decay=0.1 starveDamage=2`,
`/feature hunger reset`.

---

# 5. Utiliser le Studio

## Éditeur de code

`.script`, `.json`, `.vert` / `.frag` / `.comp` / `.glsl`, `.obj`, `.mtl` et `.md` : coloration, erreurs et
avertissements pendant la frappe (gouttière, soulignement, repères dans l'ascenseur).

| Geste | Effet |
|---|---|
| Écrire `world.fill(` | prototype, argument courant souligné, description |
| Survoler un nom | prototype, ou message d'erreur |
| `Ctrl+Espace` | complétion avec prototypes |
| `F12` ou `Ctrl+clic` | définition de la fonction, dans tous les mods |
| `F4` / `Maj+F4` | problème suivant / précédent |
| `F7`, `Ctrl+S` | vérifie ; un shader passe aussi par `glslc` à l'enregistrement, s'il est installé |

`voxelia --studio --open fichier:ligne:colonne` ouvre un fichier au bon endroit. Les prototypes sont dans
`src/studio/api_table.inc`, leurs descriptions dans les catalogues (`api.world.fill`) : un test échoue si une
fonction du jeu n'y figure pas.

## Contenu : blocs, biomes, structures

- **Blocs** : nature en un clic (solide, décor, liquide, tombant, source de lumière, glissant), puis aspect,
  physique, dureté, écoulement.
- **Biomes** : climat, relief, sols, couleurs, végétation. Un biome créé ici reçoit une règle dans
  `world/biome_rules.json` ; sans elle, il n'apparaîtrait jamais.
- **Structures** : une couche à la fois, celle du dessous en transparence ; clic pour poser, clic droit pour
  effacer, `Maj+clic` pour l'ancre, molette pour changer de couche.

Seule la définition modifiée est réécrite dans son fichier. Un nom traduit est aussi mis à jour dans le
catalogue du mod, pour la langue en cours.

## Peinture et cartes

Outils : sélection (`S`), crayon (`B`), gomme (`E`), pipette (`I`), remplissage (`G`), remplacement (`H`), ligne
(`L`), rectangle (`R`), ellipse (`O`), dégradé (`D`), éclaircir (`U`), assombrir (`J`) ; `X` échange les deux
couleurs ; `Ctrl+C` / `X` / `V` sur la sélection ; symétries. Panneau de droite : réglages, filtres, nouvelle
image, et cartes de hauteur, de normales et d'occultation d'après l'image, ou de profondeur d'après le modèle 3D
ouvert.

**Matière des blocs** (`graphics`, réglable dans l'éditeur de contenu) : `reflectivity`, `roughness` (0 poli, 1 rugueux ;
étale et affaiblit les reflets), `grain` (0 à 1), `relief` (0 à 4). Le relief vient d'une carte de normales nommée `<texture>_n.png`,
à côté de la texture : le panneau « Cartes » la crée sous ce nom. Les reflets viennent du soleil,
de la lune et des lumières posées dans l'éditeur de monde, pas des torches ; ils ne se voient que si `reflectivity` dépasse 0. Ces réglages appartiennent à la texture : deux blocs
qui la partagent ont le même aspect. Chaque carte occupe une des 2048 couches de textures du jeu.

## Dessiner en 3D

Dans la vue « Modèle 3D », mode Édition :

- **Dessiner un volume** (`T`) : tire un rectangle sur une face ou au sol, relâche, puis monte pour ajouter de la matière
  ou descends pour percer. Un clic valide ; des chiffres puis `Entrée` donnent la hauteur exacte, en pixels (seizièmes de
  bloc). `Échap` abandonne. Un perçage découpe toutes les boîtes de la partie ; il s'annule en une fois.
- **Formes** : le bouton à côté choisit boîte, cylindre, pente ou sphère ; `Alt` pendant le tracé force un carré, donc un
  cercle. Les formes sont faites de boîtes, sur la grille (16 cases par côté au plus) ; elles servent aussi à percer. Dans un
  bloc, chaque forme ajoutée est une partie, qui se déplace d'un seul tenant tant que le modèle reste ouvert : le fichier
  du bloc ne garde que les boîtes.
- **Copier en tirant** : `Alt` + une flèche de déplacement laisse l'original et déplace une copie (boîte, partie ou boîte de
  collision). Tape ensuite `5` pour cinq copies au même pas, ou `/5` pour cinq copies réparties sur la distance.
- **Sélectionner plusieurs boîtes** (mode « box », `1`) : `Maj` + clic ajoute ou retire une boîte ; `Maj` + glisser trace un
  cadre, qui prend les boîtes entières vers la droite et toutes celles qu'il touche vers la gauche ; `Ctrl+A` prend tout.
  Dans l'arborescence, `Ctrl` + clic ajoute et `Maj` + clic prend une suite. Le groupe se déplace, se copie (`Alt`, `Ctrl+C`,
  `Ctrl+D`), se reflète (`M`), se répète (`P`) et se supprime d'un coup ; redimensionner et diviser restent boîte par boîte.
- **Mesurer** (`L`) : tire entre deux points ; les deux deviennent des repères, sur lesquels le dessin s'accroche.
  `Échap` les efface.
- **Accrochage** : bords (vert), milieux (bleu), repères (rose), sinon la grille ; `Maj` : grille quatre fois plus fine,
  `Ctrl` : libre.

Ces outils travaillent sur des boîtes : ils ne modifient pas les maillages `.obj` et `.b3d`.

## UV et collisions

- **UV** (modèles articulés) : « Boîte entière » déplace tout le dépliage ; « Face par face » place chaque face à la
  main (glisser, tirer un coin, quart de tour, retournement, ou « placer sur la sélection » de la peinture). Dans le
  JSON : `"faces": {"south": {"uv": [u0, v0, u1, v1], "rotation": 90}}`. « UV automatique » efface ces placements.
- **Collisions** : menu `+` de l'arborescence, « Collision automatique » ; les boîtes suivent la forme, parties
  tournées et maillages compris.

## 5.1 Ouvrir et naviguer

- **F10** en jeu, ou lancer `voxelia --studio`. La seconde fenêtre s'ouvre sur la même partie.
- **Espaces de travail** (barre d'outils) : *Monde en jeu*, *Modélisation*, *Peinture 2D*,
  *Scripting*, *Propriétés d'entités*. Chaque espace est un agencement d'onglets
  (déplaçables par glisser-déposer).
- **Explorateur** : l'arborescence des mods ; double-clic ouvre un fichier, clic droit
  sélectionne, F2 renomme, clic gauche ouvre un menu (ouvrir/renommer/dupliquer/supprimer).
  Le bouton **+ Nouveau mod** crée un mod de départ complet (bloc avec texture procédurale,
  recette, `init.script`, `README.md`) puis l'ouvre dans l'éditeur ; le même bouton existe
  dans le panneau **Mods**. L'arborescence se met à jour à chaud quand des fichiers ou des
  mods sont ajoutés/supprimés.
- **Panneau de droite** : onglets **Monde**, **Entités** (apparition directe d'une créature
  devant le joueur), **Blocs**, **SQL** et **Analyse** (inventaire du contenu, résultat de
  `Content::Check()`, dépendances des mods manquantes ou désactivées).

## 5.2 Éditer le monde (onglet Vue 3D / Outliner / Propriétés)

- **Vue 3D** : pause/pas à pas (F8/F9), gizmo (G), cadrer (F), suivre ; superpositions de
  débogage (collisions, vitesses, chunks, lumières, joints).
- **Entités en vrai** : la vue 3D dessine les **modèles et skins** des entités (rigs animés)
  et l'**avatar du joueur** en vue tierce, au lieu de simples boîtes. Le **gizmo XYZ** (X
  rouge, Y vert, Z bleu) s'affiche sur l'entité **sélectionnée** — ou **suivie** à défaut — et
  se **glisse par axe** pour la déplacer (accroche 1/16 ; Ctrl : libre). Cliquer une entité
  la sélectionne et affiche ses propriétés.
- **Outliner** : clic sélectionne une entité, double-clic cadre.
- **Entités** : rayon de recherche, compteurs par genre, plus proches et champ « Faire
  apparaître » pour tester une créature de mod sans console.
- **Analyse** : compteurs du contenu, validation complète des mods et dépendances, relance
  de l'analyse.
- **Propriétés** : modifier position, orientation, vitesse, santé, éclairage, son, masse,
  joints à la volée.

### Pinceau de blocs (éditer le monde)

Le bouton **pinceau** de la barre de la vue 3D active l'édition des blocs (`--studio-edit`
l'active au démarrage). Une barre d'édition apparaît :

| Contrôle | Effet |
|---|---|
| **Placer** / **Casser** / **Remplacer** | outil du clic gauche (le clic droit casse toujours) |
| **Rayon** (− / +) | pinceau sphérique de 0 à 4 blocs |
| **Pipette** (ou Maj+clic) | choisit le bloc visé comme bloc du pinceau |
| **Bloc : …** | bloc posé ; choisi dans le panneau **Blocs** (un clic y sélectionne le bloc en mode édition) |
| **Annuler / Rétablir** | historique du pinceau (4096 changements) |
| **Enregistrer le monde** | écrit le monde (un client ne l'écrit pas : voir multijoueur) |

Un **clic** (sans glisser) applique l'outil au bloc visé ; **glisser** continue d'orbiter
autour de la scène, la molette zoome. En **solo**, les blocs sont écrits directement dans la
partie ; en **multijoueur**, le Studio envoie des `/setblock` au serveur (les changements
reviennent à tous les joueurs). Un serveur local **recharge à chaud** les mods : l'édition
d'un script ou d'un bloc s'applique sans redémarrer (bouton « Ouvrir la fenêtre des
serveurs » dans le panneau **Monde**).

## 5.3 Créer/éditer des modèles, skins et animations

1. Onglet **Modèles** : chercher un modèle (nodebox, rig, .obj…) ou « **Avatar du joueur** ».
2. Onglet **Modèle 3D** : mode **Édition** (gizmo W/E/R : déplacer/redimensionner/tourner,
   Maj précis, Ctrl sans accroche), mode **Peinture**, mode **Animation**.
3. Onglet **Élément** : nom, pivot, rotation, origine/taille/UV des cubes, collision.
4. Onglet **UV** : déplacer le dépliage « box UV » d'une partie.
5. Onglet **Peinture** : pixel art sur la texture (crayon, gomme, pipette, remplissage).
6. Onglet **Animation** : ajouter des animations (durée, boucle), poser des images clés de
   rotation/position par partie.

**Ctrl+S** enregistre (seule la définition modifiée est réécrite, mise en forme conservée) ;
**Ctrl+Z/Ctrl+Y** annulent/rétablissent.

- Éditer l'**avatar du joueur** (forme + animations) se répercute en jeu à la sauvegarde.
- Éditer un **rig d'entité** (`core:biped`, `core:sheep`…) et l'enregistrer met à jour les
  créatures en jeu (rechargement à chaud), sans redémarrer.

## 5.4 Rechargement à chaud

Le Studio surveille les fichiers des mods une fois par seconde. Enregistrer un `.script`
recharge la logique (entités et monde conservés) ; un JSON de contenu redéfinit les blocs ;
un `.png` recalcule ses textures ; `models/*.json` recharge le catalogue et les rigs.

## 5.5 Raccourcis

| Touche | Action |
|---|---|
| Ctrl+S | enregistrer |
| Ctrl+Z / Ctrl+Y | annuler / rétablir |
| F5 / F7 | exécuter / vérifier le script |
| F8 / F9 | pause / pas de simulation |
| Ctrl+F / F3 | rechercher / suivant |
| Ctrl+H | remplacer |
| Ctrl+G | aller à la ligne |

Lancement ciblé : `voxelia --studio --studio-tab ID` (`world`, `modeling`, `painting`,
`scripting`, `entities`, `3d`, `analysis`, `sql`, `blocks`, `model:core:lamp`).
