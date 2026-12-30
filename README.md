# apps-lib

Bibliothèque C++23 pour applications et jeux 2D/3D, gérée avec
[`cpp-maker`](https://github.com/ClemtoClem/tui/tree/main/apps/cpp-maker).

```sh
cpp-maker build release                 # tout le projet
cpp-maker run release voxelia           # le jeu
cpp-maker run release profiler          # le visualiseur de captures
cpp-maker test                          # toutes les suites de tests
tools/compile_shaders.sh                # régénère le SPIR-V embarqué (glslc, si un .vert/.frag change)
```

Chaque module, application, jeu et exemple a sa propre documentation. Sommaire :

- **Modules** — [foundation](#fondation) · [engine](#moteur) · [platform](#plateforme) · [graphics](#graphique)
- **Applications** — [daw](#applications) · [pilot](#applications) · [profiler](#applications) · [rea](#applications) · [retro](#applications) · [sandbox](#applications) · [scribe](#applications)
- **Jeux** — [abyssale](#jeux) · [voxelia](#jeux) · [mute](#jeux)
- **Exemples** — [liste](#exemples)

---

## Couches et modules

Un module ne dépend que de sa couche ou d'une couche inférieure
(`foundation → platform → engine → graphics → applications`).

### Fondation

| Module | Rôle | Détails |
|---|---|---|
| [`core`](libs/foundation/core/README.md) | `Option`/`Result`, `Ref`, `Wrapper` RAII, `String`/`StringView`, UTF-8/16/32, hachage 64 bits, clés de Morton, `RobinMap`, `Pool`, horloges, journal | |
| [`i18n`](libs/foundation/i18n/README.md) | traducteur clé → texte, catalogues JSON par langue, découverte automatique `i18n/` ou `lang/`, sélection de langue | |
| [`math`](libs/foundation/math/README.md) | vecteurs, matrices, quaternions, AABB, frustum, rayons, bruit simplex/fBm, RNG, Bézier, couleurs, courbes, octree, polygones | |
| [`jobs`](libs/foundation/jobs/README.md) | pool `std::jthread` à 3 priorités, `ParallelFor`, `WaitGroup`, `Channel`, `AsyncValue` | |
| [`diagnostics`](libs/foundation/diagnostics/README.md) | assertions, traceur par fil (`.vcap`), session d'auto-diagnostic | |
| [`dataio`](libs/foundation/dataio/README.md) | arbre `Node` + codecs (JSON, XML, YAML, TOML, INI, CSV, CSS, HTML, glTF), flux binaires, CRC-32, RLE | |
| [`ecs`](libs/foundation/ecs/README.md) | ECS à archétypes : colonnes SoA, requêtes, `ParEach`, `SpawnBatch`, `CommandBuffer` | |
| [`events`](libs/foundation/events/README.md) | `Signal` à priorités, `EventBus` double tampon, événements nommés des plugins | |
| [`sql`](libs/foundation/sql/README.md) | base embarquée : tables, index hachage + B+arbre, SQL, instantané CRC, `RegionStore` par régions de Morton | |
| [`script`](libs/foundation/script/README.md) | langage de script générique : interpréteur, classes, modules, liaisons hôte (`ClassBinder`) | |
| [`archive`](libs/foundation/archive/README.md) | lecture/écriture d'archives (ZIP, 7z, RAR, TAR, gzip, bzip2, xz, zstd, ISO), arborescence virtuelle | |
| [`pdf`](libs/foundation/pdf/README.md) | lecture/écriture PDF en C++ pur, polices TrueType, métriques | |
| [`rea`](libs/foundation/rea/README.md) | rétro-ingénierie multi-formats (ELF, PE/.NET, Mach-O, WASM, Java/DEX/APK, bytecodes, ROM, archives) : analyse unifiée, lifting C, YARA, rapports, outils externes | |

### Moteur

| Module | Rôle | Détails |
|---|---|---|
| [`voxel`](libs/engine/voxel/README.md) | monde voxel : chunks, streaming sur `sql`, grille spatiale, maillage glouton + AO, terrain, physique des blocs, plugins, modèles | |
| [`physics`](libs/engine/physics/README.md) | corps (boîtes, sphères) contre décor de triangles et maillages cinématiques, rayons, pont ECS | |
| [`emu`](libs/engine/emu/README.md) | cadre d'émulation matérielle (arbre de périphériques, ordonnanceur, états) | |
| [`consoles`](libs/engine/consoles/README.md) | systèmes : Game Boy / Color, Game Boy Advance, Nintendo DS, NES | |
| [`disasm`](libs/engine/disasm/README.md) | désassembleur multi-architectures (x86-64/x86, ARM/Thumb, AArch64, MIPS32, RISC-V) | |
| [`document`](libs/engine/document/README.md) | moteur de documents bureautiques (nœuds, mise en page, pagination, `.docdb`, export PDF/HTML/CSV) | |
| [`generator`](libs/engine/generator/README.md) | génération procédurale de géométrie (maillages, formes, chemins) | |
| [`pathtrace`](libs/engine/pathtrace/README.md) | traceur de chemins sur CPU : images finales (lumière indirecte, ombres douces, reflets), sans GPU | |
| [`audio`](libs/engine/audio/README.md) | DSP : oscillateurs PolyBLEP, FFT, filtres biquad, réverbération, synthèse | |

### Plateforme

| Module | Rôle | Détails |
|---|---|---|
| [`sdl3`](libs/platform/sdl3/README.md) | wrapper C++ de SDL3 (dont rendu 3D sur SDL_GPU) | |
| [`net`](libs/platform/net/README.md) | parties multijoueurs (hôte, clients, serveur dédié), voix, recherche sur le réseau local, messagerie et Wi-Fi ad hoc (`nmcli`) | |
| [`remote`](libs/platform/remote/README.md) | API JSON d'une application : méthodes typées qui se décrivent, serveur JSON-RPC sur socket locale, client | |

### Graphique

| Module | Rôle | Détails |
|---|---|---|
| [`app`](libs/graphics/app/README.md) | cycle de vie des applications graphiques (fenêtre, canvas, pas fixe, captures) | |
| [`ui`](libs/graphics/ui/README.md) | interface immédiate et retenue, thèmes, traductions, dock, graphe de nœuds | |
| [`remote_ui`](libs/graphics/remote_ui/README.md) | pilotage d'une interface par requêtes JSON : lire, cliquer, saisir, capturer | |

## Applications

| Application | Description | Détails |
|---|---|---|
| [`daw`](apps/daw/README.md) | studio de musique : pistes, beats, piano roll, automation, table de mixage, plugins, SoundFont | instruments, plugins, raccourcis |
| [`pilot`](apps/pilot/README.md) | service local : une IA ou un script utilise `daw`, `sandbox`, `rea` et le jeu `mute` par requêtes JSON (ligne de commande, serveur MCP) | outils, garde-fous |
| [`sandbox`](apps/sandbox/README.md) | modeleur 3D à la SketchUp + éditeur de jeu (scènes, scripts, physique, mode Jeu) | interface, raccourcis, scripts |
| [`voxelia`](games/voxelia/README.md) | jeu voxel **et** Voxelia Studio (éditeur intégré) | streaming, base, plugins, atelier |
| [`scribe`](apps/scribe/README.md) | éditeur de documents à la Word / Writer | ruban, panneaux, raccourcis |
| [`profiler`](apps/profiler/README.md) | capture et visualisation des programmes instrumentés (`.vcap`) | |
| [`retro`](apps/retro/README.md) | émulation (GB/C, GBA, DS, NES) avec bibliothèque et débogueur | |
| [`rea`](apps/rea/README.md) | rétro-ingénierie de n'importe quel programme compilé (à la Ghidra), outils `re-tools` intégrés et API distante `pilot` | formats, API, outils |

## Jeux

| Jeu | Description | Détails |
|---|---|---|
| [`abyssale`](games/abyssale/README.md) | jardin abyssal sous-marin procédural | contrôles, architecture |
| [`voxelia`](games/voxelia/README.md) | monde voxel infini, plugins, Studio | voir aussi Applications |
| [`mute`](games/mute/README.md) | Un jeu d'extraction coopératif en multijoueur où vous devez récupérer et transporter des objets fragiles soumis à la physique sans faire de bruit — ni en les cognant, ni en parlant dans votre micro — sous peine d'alerter les créatures qui traquent la moindre onde sonore dans l'obscurité. | contrôles, histoire, horreur |

## Exemples

Chaque exemple démontre une partie de la bibliothèque (voir [`examples/examples.md`](examples/examples.md)
pour la table de correspondance avec l'ancien dépôt SDL3_Wrapper).

| Exemple | Démontre |
|---|---|
| [`example-platform`](examples/example-platform/README.md) | simulation à pas fixe + rendu interpolé |
| [`example-renderer`](examples/example-renderer/README.md) | API brute `sdl3::Renderer` dans une texture cible |
| [`example-ui-minimal`](examples/example-ui-minimal/README.md) | plus petite interface retenue |
| [`example-ui-aero`](examples/example-ui-aero/README.md) | thème verre fumé, fenêtres, menus, calendrier |
| [`example-ui`](examples/example-ui/README.md) | catalogue complet du module `ui`, thèmes et langues |
| [`example-ui-plot`](examples/example-ui-plot/README.md) | galerie `ui::PlotView` |
| [`example-ui-node-graph`](examples/example-ui-node-graph/README.md) | calculatrice visuelle sur `ui::NodeGraph` |
| [`example-ui-shader-effects`](examples/example-ui-shader-effects/README.md) | shaders de fragments sur widgets interactifs |
| [`example-ui-viewport3d`](examples/example-ui-viewport3d/README.md) | scène 3D dans l'interface (`ui::Viewport3D`) |
| [`example-render3d`](examples/example-render3d/README.md) | trois scènes `sdl3` (cube, PBR, ombres/particules) |
| [`example-gpu-basics`](examples/example-gpu-basics/README.md) | API SDL_GPU brute (SPIR-V, pipelines, mipmaps) |
| [`example-gpu-instancing`](examples/example-gpu-instancing/README.md) | jusqu'à 100 000 objets instanciés |
| [`example-audio-generator`](examples/example-audio-generator/README.md) | oscillateurs PolyBLEP, oscilloscope, spectre |
| [`example-audio-spectrum`](examples/example-audio-spectrum/README.md) | FFT, fenêtres, crêtes, note dominante |
| [`example-audio-patchbay`](examples/example-audio-patchbay/README.md) | graphe audio complet (osc, filtre, reverb, limiteur) |
| [`example-net-chat`](examples/example-net-chat/README.md) | messagerie LAN : découverte UDP, messages et fichiers |

---

## Prérequis

- GCC 15 ou Clang 21 (C++23), `cpp-maker`
- SDL3 ≥ 3.4 avec SDL3_image, SDL3_ttf, SDL3_mixer, SDL3_net (dépendances du wrapper)
- Un pilote Vulkan (SDL_GPU, shaders SPIR-V embarqués)
- `glslc` uniquement pour régénérer les shaders
- Valgrind:
```bash
# Si non installé
sudo apt install valgrind kcachegrind graphviz

# 1. Lancer le profilage (produit un fichier callgrind.out.<PID>)
valgrind --tool=callgrind ./mon_programme [args]

# 2. Résumé et annotation dans le terminal
callgrind_annotate callgrind.out.<PID>

# 3. Exploration graphique (graphe d'appels, hotspots)
kcachegrind callgrind.out.<PID>

# 4. Contrôle à chaud pendant l'exécution
callgrind_control -s
```

Note : lancé depuis le terminal de VSCode installé en snap, un programme SDL peut charger
la glibc du snap et planter au démarrage (`__libc_pthread_init`). Lancez-le depuis un
terminal système, ou avec un environnement nettoyé (`env -i HOME=$HOME DISPLAY=$DISPLAY
WAYLAND_DISPLAY=$WAYLAND_DISPLAY XDG_RUNTIME_DIR=$XDG_RUNTIME_DIR ./build/host/release/bin/voxelia`).
