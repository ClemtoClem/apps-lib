# Voxelia — monde, streaming, base de données et plugins

> Voir aussi [guide.md](guide.md) : le guide complet organisé en cinq parties (modules, code
> du jeu, code du Studio, programmation des plugins, utilisation du Studio), et
> [l'audit Voxelia](../../docs/games/voxelia-audit.md) (constats, corrections, optimisations).
> Ce document-ci détaille les aspects techniques internes (streaming, base, maillage, atelier).

`games/voxelia` assemble `engine.voxel`, `foundation.ecs`, `foundation.sql`,
`platform.sdl3` et `graphics.ui`.

Le code est rangé par module : un en-tête `include/voxelia/<module>/<nom>.hpp` déclare ce
que définit `src/<module>/<nom>.cpp` (inclusion : `#include "voxelia/game/game.hpp"`).

| Module | En-têtes (`include/voxelia/…`) | Sources (`src/…`) | Rôle |
|---|---|---|---|
| — | `common.hpp` | `main.cpp` | Constantes partagées (version, choix des formulaires, langues) ; point d'entrée (`voxelia::Run`) |
| `app` | `app/app.hpp` | `app/app.cpp`, `app/menus.cpp`, `app/settings_screen.cpp` | Application : boucle SDL, écrans, console, captures ; menus par **factory builder** ; écrans retenus (paramètres, mondes, plugins, pause, **Règles du monde**) |
| `core` | `core/settings.hpp`, `core/features.hpp` | `core/settings.cpp`, `core/features.cpp` | Réglages globaux, d'un monde et des plugins ; **registre des fonctionnalités** (règles déclarées par les plugins, réglées par monde) — testé (`tests/test_features.cpp`) |
| `content` | `content/content.hpp`, `content/hotreload.hpp` | `content/content.cpp`, `content/hotreload.cpp` | Plugins → blocs, objets, recettes, skins, rigs, texture-tableau ; rechargement à chaud |
| `audio` | `audio/audio.hpp` | `audio/audio.cpp` | Musique (fondu enchaîné), sons d'interface, émetteurs spatialisés |
| `plugins` | `plugins/sdk.hpp`, `plugins/gen.hpp`, `plugins/host.hpp`, `plugins/value.hpp`, `plugins/plugin_host.hpp`, `plugins/plugin_toolchain.hpp`, `plugins/formula.hpp` | `plugins/plugin_host.cpp`, `plugins/generator_api.cpp`, `plugins/structure_api.cpp`, `plugins/formula.cpp`, `plugins/plugin_toolchain.cpp`, `plugins/plugin_test.cpp` | **SDK des plugins C++** (`sdk.hpp`, `gen.hpp`), chargement des `.so`, API du jeu ; compilation par cpp-maker et essai — testé (`tests/test_plugins.cpp`) |
| `world` | `world/structures.hpp` | `world/structures.cpp` | Structures de blocs : presse-papiers, transformations, tracés de formules, fichiers `.vxs.json` / `.json` / `.we` — testé (`tests/test_structures.cpp`) |
| `game` | `game/game.hpp` | `game/game.cpp`, `game/hud.cpp`, `game/survival.cpp`, `game/creatures.cpp`, `game/forms.cpp`, `game/seasons.cpp` | Partie : joueur, ECS, streaming, maillages → GPU ; HUD et inventaire ; mécanismes de survie ; créatures (comportements, butin, objets au sol, ticks de blocs) ; saisons (neige au sol, glace, feuillage) ; formulaires des plugins |
| `editor` | `editor/world_editor.hpp` | `editor/world_editor.cpp` | Éditeur du monde en direct (F4) : caméra libre, gizmo, superpositions de débogage |
| `studio` | `studio/shell.hpp` (fenêtre, menus, dock, palette), `studio/workbench.hpp` (services partagés, classe `Panel`), `studio/panels.hpp` (espaces de travail), `studio/schema.hpp`, `studio/definitions.hpp`, `studio/data_store.hpp`, `studio/data_form.hpp` (éditeur de données), `studio/code_editor.hpp`, `studio/model_workshop.hpp`, `studio/worldgen_workshop.hpp` | `studio/*.cpp`, un fichier par famille de panneaux dans `studio/panels/` | Voxelia Studio — testé (`tests/test_schema.cpp`, `tests/test_content_model.cpp`) |
| `ui` | `ui/style.hpp`, `ui/plugins.hpp` | `ui/style.cpp`, `ui/plugins.cpp` | Thème et feuille de style communs du jeu et du Studio ; type, état et interrupteur des plugins |

Dépendances entre en-têtes (du plus bas au plus haut) : `common` → `core` → `content`,
`audio`, `world` → `plugins` → `game` → `editor`, `studio` → `app`. Un fichier source
n'inclut que l'en-tête de son module quand il suffit (`game/*.cpp` : `game/game.hpp`) ;
seuls l'application, les menus et le Studio incluent `app/app.hpp`.

## Raccourcis clavier

| Touche | Action |
|---|---|
| ZQSD / WASD, Espace, Maj, Ctrl / double-W | se déplacer, sauter / monter, s'accroupir / descendre (vol) · courir (Ctrl ou double-tap W) |
| Souris, clic gauche / droit / milieu, E | regarder, casser / poser, utiliser (`block_use`) · clic du milieu : prélever le bloc visé dans la barre d'outils |
| Q / Ctrl+Q | jeter un objet / toute la pile de la main active |
| 1–9, molette | barre d'outils |
| F / double-Espace | vol |
| T, Entrée, `/` | console (`/help`) |
| F1 | masquer / afficher le HUD et les superpositions d'édition |
| F2 | capture d'écran |
| F3 | superpositions de débogage |
| F4 | éditeur du monde en direct (caméra libre, gizmo) |
| F5 ou Ctrl+S | sauvegarder |
| F6 | vue de la caméra (première personne, dos, face, côté) |
| F9 | fenêtre des serveurs (gérer les serveurs locaux) |
| F10 | Voxelia Studio |
| F11 | plein écran |
| Échap | pause |
| C | roue des émotes : expressions, clins d'œil, gestes |
| V / B / N | gestes (coucou, grands signes, petit coucou) · K : style de nage · X : échanger les mains |

**Studio** (global) : Ctrl+Maj+P palette de commandes, Ctrl+P ouvrir un fichier ou une définition, Ctrl+1 à Ctrl+7 espaces de travail,
Ctrl+B / Ctrl+J / Ctrl+Maj+B panneaux de gauche / du bas / de droite, Ctrl+S enregistrer, Ctrl+Maj+S tout enregistrer,
F5 compiler le plugin du fichier ouvert (Maj+F5 : puis le tester), F7 vérifier, F8 pause / reprise de la simulation,
F9 un pas de simulation, F10 retour au jeu, F11 agrandir le panneau. Vue 3D (souris dessus) : G gizmo,
F cadrer ; la vue se pilote au clavier (ZQSD/WASD, Q/E, Maj).

**Terminal** (`T`, Entrée, `/`), comme sous Linux (`app/terminal.cpp`) : les lignes trop longues passent à la
ligne et gardent leur indentation ; la souris sélectionne (double clic : un mot, triple : une ligne).

| Touche | Effet |
|--------|-------|
| Ctrl+Maj+C, Ctrl+Maj+V | copier, coller (aussi Ctrl+C / Ctrl+V, clic droit, clic du milieu) |
| ↑ ↓, Ctrl+P / Ctrl+N | historique, gardé d'une partie à l'autre |
| Tab (deux fois : la liste) | compléter une commande, un nom |
| Ctrl+A / E, Ctrl+U / K / W | début / fin de ligne ; effacer avant, après, un mot |
| Ctrl+C (sans sélection), Ctrl+L, Ctrl+D | annuler la ligne, vider l'écran, fermer |
| Maj+Entrée | nouvelle ligne |

**Commandes** : `/help`, `/tp x y z`, `/time t`, `/weather [clear|rain|snow] [s]`, `/season [printemps|été|automne|hiver]`, `/look lacet tangage`, `/save`, `/stats`,
`/spawn type n`, `/near rayon type`, `/chunks rayon` (recherche par index de Morton dans la base,
sans charger), `/events n`, `/sql REQUÊTE` (base du monde), `/emit évènement {json}`
(émettre un évènement, pour essayer un plugin) et les commandes des plugins.

## Captures

```sh
voxelia --frames 5 --screenshot menu.png                      # menu principal
voxelia --world nouveau-monde --no-input --frames 5 --screenshot jeu.png
voxelia --world essai --no-input --exec "/summon guard ~ ~ ~-4" --frames 60 --wait 8 --screenshot garde.png
```

![Menu principal](../../screenshots/voxelia-menu.png)

![En jeu](../../screenshots/voxelia-game.png)

## Chunks

- Chunk de 32³ voxels, tableau plat 1D (`index = x + z·32 + y·32²`) de `BlockId` 16 bits.
- Représentation creuse : un chunk uniforme (ciel, roche pleine) n'alloue rien
  (`Chunk::Compact`) — environ 60 % des chunks chargés à la surface.
- Clé = **clé de Morton 3D** des coordonnées de chunk (21 bits par axe, coordonnées
  biaisées) : deux chunks voisins ont des clés proches, ce qui donne de la localité
  aux index ordonnés et aux fichiers de régions.
- Les chunks actifs sont dans une `core::RobinMap<ChunkKey, Chunk>` : recherche O(1),
  sondage borné, aucune pierre tombale.

## Flux de chargement et de sauvegarde (`voxel::World::Update`)

1. **Le joueur avance** : quand il change de chunk, la liste des chunks souhaités
   (cylindre `viewDistance` × `verticalDistance`) est recalculée et triée par distance.
2. **Requête DB** : pour chaque chunk manquant (au plus `maxPendingLoads` en vol), une
   tâche du pool (priorité haute) calcule la clé de Morton et interroge le
   `sql::RegionStore`. Absent → génération procédurale (`TerrainGenerator`, sans
   dépendance entre chunks, donc parallèle).
3. **Désérialisation** : les voxels RLE remplissent le tableau plat ; les entités sont
   décodées en `EntityRecord` (données pures, produites hors du thread principal).
4. **Mise en cache** : sur le thread principal, le chunk entre dans la `RobinMap`, ses
   entités reprennent vie dans l'ECS (`InstantiateEntity`) et sont inscrites dans sa
   liste ; le chunk et ses voisins sont marqués à remailler.
5. **Déchargement** : un chunk hors du champ (+2 de marge) est sérialisé (voxels +
   entités, qui sont retirées de l'ECS), envoyé au `RegionStore` de façon asynchrone
   (priorité basse), puis retiré de la table. Un chunk généré, intact et sans entité
   n'est pas écrit : il sera régénéré à l'identique.

Le maillage suit le même principe : copie rembourrée 34³ sur le thread principal,
maillage glouton avec AO sur le pool, téléversement groupé sur le GPU (budget en octets
par image).

## Grille spatiale d'entités

- Pas d'arbre global : chaque chunk tient la liste `Chunk::entities`.
- Le composant `GridCell {chunk, slot}` donne le chunk courant et le rang dans la liste :
  retrait O(1) par swap-remove (le rang de l'entité déplacée est corrigé).
- `World::UpdateEntityGrid` : détection **parallèle** des franchissements (lecture des
  colonnes `Transform`/`GridCell`, un tampon local par lot), puis application séquentielle :
  désinscription du chunk A, inscription dans B. Si B n'est pas chargé, l'entité reste
  rattachée à A.
- `World::ForEachEntityNear(pos, n)` parcourt le chunk courant et ses voisins dans un rayon
  de `n` chunks (`entityQueryRadius` dans les paramètres) ; `QueryEntities` filtre ensuite
  par distance exacte et par type.
- La simulation (errance, gravité, collisions AABB) ne touche que les entités des chunks
  à moins de `simulationDistance`.

## Saisons, météo et faune animée

- **Saisons** (`vanilla:seasons`, monde principal) : date de 0 à 4 (printemps, été, automne,
  hiver) et manteau neigeux 0..8. Le shader recolore herbe et feuillages, dégarnit les arbres
  caducs et blanchit les plantes ; `CoverGround` pose par colonne des couches de neige
  plates (`vanilla:snow_layer_1..8`, `graphics.thickness`), des feuilles mortes et gèle l'eau
  en `vanilla:thin_ice` selon le climat, l'altitude et les congères. La neige ralentit la
  marche. `/season`, API `world.season/season_date/set_season/snow_depth`, réglages dans la
  fonctionnalité `vanilla:seasons`, synchronisation serveur → client par `ToClient::Weather`.
- **Météo** : pluie/neige décidées par la saison et le climat, ambiances sonores associées,
  neige et pluie dessinées par quads texturés ; réglages `vanilla:weather`.
- **Faune** : 18 animaux (chat, chien, renard, ours, panda, éléphant, lapin, souris, taupe,
  singe, porcelet, licorne, perroquet, manchot, grenouille, tortue, axolotl, crocodile) ont
  des **rigs articulés animés** (`models/mobs.json`) et leurs skins générées
  (`textures/entities/<nom>/<nom>.png`, script `tools/gen_mobs.py`) : marche, repos, tête qui
  suit le joueur proche, clignements/balancements procéduraux (`walk`, `idle`, `walk_pos`,
  `idle_pos`). Les règles d'apparition tiennent compte de la saison (`spawn.seasons`).
- **Studio** : le panneau **Monde** règle l'heure, la saison (curseur + quatre boutons) et la
  météo (clair/pluie/neige) sur la partie en cours ; l'**éditeur de contenu** expose
  `graphics.thickness` et `graphics.season` pour les blocs.

## Base de données d'un monde (`~/.local/share/apps-lib/voxelia/worlds/<nom>/`)

| Élément | Contenu |
|---|---|
| `regions/r.<clé>.vreg` | Blobs de chunks : une région = 16³ chunks (`clé >> 12`), journal en ajout seul, CRC par enregistrement, compaction auto (> 50 % d'espace mort), verrou par région |
| `world.vqdb` | Instantané CRC de la base relationnelle (écriture atomique) |
| table `meta` | graine, position du joueur, heure, données des plugins (`data:<clé>`) |
| table `chunks` | chunks sauvegardés ; `zkey` (Morton) indexée en B+arbre pour les recherches par boîte |
| table `entities` | index spatial des entités des chunks **déchargés** (`/chunks`, `FindStoredEntities`) |
| table `config` | configuration fusionnée des plugins, aplatie (`player.speed`) |
| table `events` | journal des événements du jeu et des plugins (`tick` et `chunk` indexés) |
| table `plugins` | plugins, versions, activation, priorité |

Exemples dans la console :

```
/sql SELECT key, cx, cy, cz, entities FROM chunks WHERE entities > 0 LIMIT 10
/sql SELECT COUNT(*) FROM events WHERE type = 'block_placed'
/sql SELECT value FROM config WHERE key LIKE 'player.%'
/events 20
```

## Multijoueur et serveurs

Voxelia se joue **en ligne**. Le **serveur** est un Voxelia sans fenêtre (le même
programme, lancé avec `--server`) : il possède le monde, exécute le code des
plugins et fait autorité. Le **client** (`--join`) affiche le monde reçu, n'exécute aucun
plugin, et envoie ses gestes. Chaque serveur est un programme à part : il continue si le
jeu se ferme, et le jeu le retrouve en se rouvrant.

- **Rôles** (du moins au plus puissant) : **visiteur** (regarde sans toucher), **survie**,
  **créatif**, **développeur**, **administrateur**. Chaque rôle a un mode de jeu, des
  autorisations par défaut et peut être **ouvert à tous** ou protégé par un **mot de passe**.
  Un joueur peut aussi être **nommé** à un rôle par un administrateur.
- **Commandes** : plus de 120 (`/help`), en solo comme en ligne, avec des **autorisations**
  par rôle. L'administrateur les règle (`/perm allow|deny|enable|disable|reset`, la fenêtre
  des serveurs, ou `permissions.json` du monde). Une commande a un état **activé** ; couper
  « commandes et triche » désactive toutes les commandes de triche d'un coup.
- **Fenêtre des serveurs** (F9, `--servers`, ou menu principal → *Serveurs*) : une **troisième
  fenêtre** à côté du jeu et du Studio. On y liste, **crée** (nom, port, difficulté, rôles
  ouverts, monde copié…), **démarre**, **arrête**, **redémarre** et met à la corbeille des
  serveurs locaux (`~/.local/share/apps-lib/voxelia/servers/<id>/`). Par serveur : console
  et statistiques en direct (TPS, mémoire, chunks, joueurs), **joueurs** (rôles, expulser,
  bannir), **commandes et autorisations**, **réglages** (propriétés, rôles, mots de passe),
  **plugins** activés/désactivés, **sauvegardes** et **activité**. Le bouton *Jouer* se connecte
  en propriétaire (jeton de `runtime.json`, tous les rôles ouverts).
- **Écrans du jeu** : *Multijoueur* (serveurs enregistrés, découverte sur le réseau local,
  adresse + pseudo + rôle + mots de passe) et *Connexion* (progression, raison d'un refus).
  En ligne, le menu pause propose *Quitter le serveur* au lieu d'enregistrer le monde.

Limites : un serveur ne gère qu'**une dimension** (voyager y est refusé) ; le trafic n'est
**pas chiffré** (un mot de passe ne voyage jamais en clair, seule son empreinte est envoyée
à l'inscription) ; les clients doivent avoir **les mêmes plugins** que le serveur.

## Plugins

Un plugin est un dossier de `games/voxelia/plugins/` :

| Fichier | Rôle |
|---|---|
| `plugin.json` | `id`, `name`, `version`, `description`, `kind` (type), `dependencies`, `optionalDependencies`, `priority` |
| `blocks/*.json` | blocs : `id`, `displayName` (clé i18n, comme tout texte visible), `tags`, `graphics.texture(s)`, `material` (`OPAQUE`, `CUTOUT`, `TRANSLUCENT`, `TRANSPARENT`), `light` |
| `items/*.json`, `recipes/*.json`, `entities/*.json` | objets, recettes et cuissons, créatures |
| `templates/{rigs,animations,entities}/*.json` | squelettes, animations et bases communes de créatures |
| `world/{biomes,biome_rules,dimensions,generators,structures}/*.json` | monde |
| `features/*.json` | fonctionnalités activables et leurs réglages |
| `config.json` | `values` fusionnées (une clé de premier niveau d'un plugin plus tardif remplace la précédente) |
| `schemas/*.json` | formulaires du Studio pour les données propres au plugin (voir [schemas/README.md](schemas/README.md)) |
| `textures/assets.json` | alias de textures (`path`, `compose` avec `^`, `tint`, `opacity`, `lighting`, `procedural`, `biomeTint`) |
| `plugin.toml`, `src/*.cpp` | code C++23, compilé par `cpp-maker build <id>` dans `plugins_bin/<id>.so` |

Le menu **Plugins** active ou désactive un plugin (réglage persistant, appliqué au monde suivant). Chaque serveur a sa
propre liste, dans l'onglet **Contenus** de la fenêtre des serveurs.

Types (`kind`) : plugin, bibliothèque, jeu, et les trois mêmes réservés aux serveurs. Une bibliothèque est chargée quand
un plugin actif en dépend ; un seul jeu est actif à la fois. `voxel::ResolvePlugins` ([plugins.hpp](../../libs/engine/voxel/include/voxel/plugins.hpp))
calcule l'ordre de chargement et l'état de chaque plugin. Détails : [guide.md](guide.md#41-pluginjson).

### Code C++

Un plugin est une bibliothèque `.so` écrite avec [`sdk.hpp`](include/voxelia/plugins/sdk.hpp) ; un exemple complet et les règles à
connaître sont dans [plugins/README.md](plugins/README.md), la liste des évènements dans [guide.md](guide.md#47-code-c).

- **Chargement** : au lancement, `PluginHost` fait compiler les plugins dont les sources ont changé (`BuildPluginLibrary`), ouvre une
  copie privée de chaque bibliothèque (le jeu et un serveur local ne partagent pas leur état), vérifie la version du
  SDK (`kPluginAbi`), puis appelle `Init`.
- **Échanges** : les appels fréquents (lire ou poser un bloc, position, vitesse, morceau à générer) passent par la table de fonctions
  `HostApi`, sans conversion ; les autres par `Invoke<"world.fill">(…)`, avec des `Value`. Le SDK cache les deux.
- **Erreurs** : une exception est rattrapée à la frontière du plugin et écrite dans la console ; un système, un comportement ou un générateur fautif est coupé. Un plantage arrête le jeu :
  essayer d'abord avec `--test-plugins`, qui tourne dans un autre processus.

## Voxelia Studio

Le Studio (F10 en jeu, `--studio`) s'ouvre dans une seconde fenêtre SDL sur le **même** device GPU et la **même**
partie : rien n'est copié. **Le fermer n'arrête pas le jeu** ; des documents non enregistrés demandent d'abord
confirmation.

Toute l'interface est un arbre retenu construit par le factory builder (`ui::Ui` / `ui::WidgetBuilder`). La coquille
(`studio::Shell`) et chaque panneau ont leur propre arbre, reconstruit seulement quand sa signature change ; les
valeurs qui bougent (tick, compteurs, titres) sont liées et ne reconstruisent rien. Seules les surfaces dessinées à la
main (vue 3D, code, peinture, UV, carte, graphe) sont des feuilles `ui::Custom`.

- **Barre de titre** : icône, menus, titre, recherche, palette de commandes, régions du dock, retour au jeu, puis
  réduire / agrandir / fermer. On déplace la fenêtre par la barre ; un double-clic l'agrandit.
- **Barre d'outils** : enregistrer, annuler, **Compiler**, **Essayer**, pause et pas à pas, recharger les plugins.
- **Barre d'activités** (à gauche) : les espaces de travail.
- **Barre d'état** : problèmes, message, emplacement du document, partie en cours.

Ajouter un panneau : dériver de `studio::Panel` (ou `FormPanel`), donner son identifiant, son titre et son icône, et
l'ajouter dans une fonction `Add…Panels` ; il apparaît de lui-même dans les menus, la palette et le bouton « + » du dock.

### Espaces de travail

Un espace de travail est une disposition du dock (`ui::DockState`). Un onglet se déplace par glisser-déposer ou par son menu
contextuel, se ferme au clic du milieu, et se rajoute par « + ». Chaque espace garde ses modifications ; le bouton ↶ rétablit
la disposition d'origine. Tout est enregistré dans `<data>/studio_layout.json`.

| Espace (`--studio-tab`) | Usage |
|---|---|
| Monde (`world`) | partie en direct : vue 3D, Outliner, propriétés, console, mécanismes, performances, SQL |
| Données (`data`) | toutes les définitions des plugins, en formulaire ou en JSON |
| Modèles (`modeling`) | formes 3D, pivots, collisions, animations |
| Textures (`painting`) | peinture au pixel, palette, UV |
| Code (`scripting`) | explorateur, éditeur C++, terminal, problèmes |
| Terrain (`worldgen`) | générateur, carte, banc d'essai |
| Textes (`texts`) | plugins et traductions |

![Studio — Données](../../screenshots/voxelia-studio-data.png)

![Studio — Textures](../../screenshots/voxelia-studio-paint-2d.png)

![Studio — Code](../../screenshots/voxelia-studio-scripting.png)

![Studio — Terrain](../../screenshots/voxelia-studio-world-generator.png)

### Éditeur de données

Les formulaires viennent des **schémas** (`schemas/*.json`, complétés par `<plugin>/schemas/`), pas du code : une clé ajoutée à
un schéma devient modifiable. Un champ connaît son type : curseur, couleur, liste, texture, son, référence vers une autre
définition (choix dans la liste, bouton pour l'ouvrir), fonction C++ (bouton pour aller à son code). Une clé absente du schéma
reste visible sous « Autres propriétés ». Les structures ont une grille par couche.

`studio::DataStore` lit les définitions en arrière-plan, garde l'annulation par document et signale dans **Problèmes** les valeurs
hors schéma, les références et les fonctions introuvables. L'enregistrement ne réécrit que la définition modifiée
(`dataio::UpdateJson`) : commentaires et mise en forme du reste sont gardés, et le jeu recharge le contenu à chaud.

### Panneaux

- **Outliner** : entités vivantes (`voxel::CollectEntities`) groupées par catégorie
  (joueurs, créatures, objets, projectiles, autres), filtres par identifiant, catégorie et
  distance ; liste virtualisée rafraîchie à 5 Hz. Clic : sélection ; double-clic : cadrage.
- **Entités** : rayon des créatures, compteurs par genre, plus proches, et apparition directe
  d'une créature devant le joueur (type saisi, qualification `vanilla:` automatique).
- **Propriétés** : une section par composant — position, orientation, vitesse, boîte de
  collision, gravité, collisions, santé, errance, skin, données des plugins — modifiables à la
  volée (`ui::Context::DragNumber` : glisser pour changer, Maj pour la précision, clic pour
  saisir). Actions : cadrer, suivre, supprimer.
- **Vue 3D** : barre d'outils pause / pas à pas de la simulation (`Game::SetPaused`,
  `Game::Step` : le streaming et le joueur continuent), gizmo déplacer / tourner, cadrer,
  suivre. Raccourcis quand la souris survole la vue : G (gizmo), F (cadrer). Les entités y
  sont dessinées avec leurs **modèles et skins** (rigs animés, avatar du joueur en vue
  tierce), avec un **gizmo XYZ** sur l'entité sélectionnée ou suivie pour la déplacer.
- **Pinceau de blocs** (bouton pinceau de la vue 3D, ou `--studio-edit`) : édition du monde
  en direct — **placer / casser / remplacer** au clic (un glisser orbite), rayon 0..4,
  **pipette** (Maj+clic), **annuler / rétablir**, **enregistrer le monde**. Le bloc se
  choisit dans le panneau **Blocs**. En solo l'écriture est directe ; en multijoueur le
  Studio envoie des `/setblock` au serveur. Un serveur local rechargeant les plugins à chaud,
  l'édition du code ou d'un bloc s'applique sans redémarrage.
- **Plugins** : type, état (et pourquoi un plugin est inactif), version, dépendances, contenu fourni,
  activation (hors partie), rechargement à chaud, compilation et essai (**Compiler**, **Tester**), ouverture de
  `plugin.json`, `config.json` et des sources. Le bouton **Nouveau plugin** (aussi dans la barre de
  l'explorateur) crée un plugin de départ complet (`plugin.json`, `config.json`, bloc avec texture
  procédurale, recette, `plugin.toml`, `src/main.cpp` et README), prêt à être modifié à chaud et à être
  déployé sur un serveur.
- **Peinture** : texture sélectionnée au pixel (molette : zoom vers le curseur, clic droit
  ou milieu : déplacer, coordonnées et couleur du pixel survolé).
- **Terminal** : sortie de cpp-maker et des essais et saisie de commandes, lancées à la racine
  du projet (`cpp-maker build core`).
- **Définition** : la vue JSON (`{}`) et les valeurs libres longues du formulaire s'ouvrent dans l'éditeur de code du
  module ui (`Form::CodeBox`) : coloration, numéros de ligne, barres de défilement, ligne fautive signalée, Ctrl+Z / Ctrl+Y.
- **Code**, **Explorateur**, **Console**, **Monde** (statistiques, entités, blocs, SQL
  chargés en arrière-plan), **Textures**, **UV**, **Logique** (éditeur nodal).

`voxelia --studio-tab ID` active au démarrage un espace de travail (tableau ci-dessus), un panneau (`terminal`, `sql`, `blocks`…),
la vue 3D seule (`3d`), un modèle (`model:vanilla:lamp`), une définition (`"block vanilla:stone"`) ou une commande de la palette
(`run:view.palette`). `avatar:R:O` ouvre l'onglet O du menu de rang R du personnage, comptés depuis 0 (`avatar:1:3` : oreilles).

### Atelier de modélisation (phase 2)

Formes 3D des plugins, lues et écrites par `voxel/model.hpp` (une représentation commune,
`voxel::Model` : parties avec pivot et rotation, cubes, maillages, collision, animations) :

| Format | Où | Édition |
|---|---|---|
| nodebox | bloc `nodebox: [[x0,y0,z0,x1,y1,z1]…]` (liste, `{fixed}`, `{type/shape: FIXED}`) | cubes (unités bloc, accroche 1/16) |
| croix | bloc `shape: "cross"` | lecture |
| json | modèle `format: json`, `data.boxes` (référencé par `shape: {type: model}`) | cubes |
| rig | modèle `format: rig` : `parts` (`pivot`, `rotation`, `walk`/`idle`/`look`), boîtes `from/size/uv/inflate/mirror` | cubes, pivots, rotations, box UV, animations |
| obj | modèle `format: obj` ou bloc `type: obj` (`o`/`g` → parties) | parties déplacées, réécrit en .obj |
| b3d | bloc `type: b3d` (Blitz3D : `NODE`/`MESH`/`VRTS`/`TRIS`) | lecture, export .obj |

- **Modèles** : catalogue des formes de tous les plugins (lu en arrière-plan), recherche et
  filtre par format. Un bloc dont la forme est un modèle ouvre ce modèle. La rangée de
  **gabarits** (Cube, Porte, Dalle, Torche) crée un **modèle générique** (rig) enregistré
  dans `<core>/models/studio_rigs.json` puis ouvert ; la porte illustre la **mécanique**
  (panneau pivoté sur sa charnière + animation « ouvrir ») réutilisable par plusieurs objets.
- **Modèle 3D** : vue projetée (tri en profondeur, élimination des faces arrière cubes et
  maillages — bouton **Double-face** pour les voir), caméra orbitale, grille 1/16, boîte
  englobante et cotes en mètres, boîtes de collision. Modes **Édition** (clic : sélection ;
  gizmo W déplacer, E redimensionner, R tourner la partie ; Maj : précis, Ctrl : sans
  accroche ; Suppr, Ctrl+D), **Peinture** (pinceau directement sur les faces 3D) et
  **Animation** (le gizmo pose des images clés).
- **Sous-éléments** (type Sketchup/Blockbench) : trois modes de sélection — **sommet**,
  **arête**, **face** — avec **multi-sélection** (Maj + clic) et surbrillance. En mode
  **face**, glisser une face fait un **push/pull** : tirer vers l'extérieur extrude un
  nouveau cube, pousser vers l'intérieur creuse (rétrécit) la boîte le long de la normale,
  avec accroche à la grille. Le bouton **X** reste un extrude rapide au clic.
- **Arborescence** : parties et cubes (visibilité), collision ; le bouton **Ajouter** ouvre
  un menu (Box, Boîte de collision, Répertoire) et un bouton crée une boîte de collision de
  la même taille que la box sélectionnée. Le bouton **Modèles de collision** applique un
  gabarit : cube plein, dalle, **pentes +X/-X/+Z/-Z (vraies faces inclinées : 45°, 27°, 14°)**, coin de toit et pilier.
- **Outils 3D** (seconde rangée de la barre du modèle 3D et onglet **Élément**) : modes de
  sélection **box / sommet / arête / surface** (1/2/3/4), multi-sélection Maj+clic, extrusion
  des surfaces sélectionnées (X), panneau en relief avec marge (I), poussée (push), division
  d'une box ou d'une collision (K, Maj+K change d'axe), miroir (M), réseau rectangulaire (P),
  copier/coller (Ctrl+C/V) et suppression. Épaisseur, marge, axes, nombre et espacement sont
  réglables dans l'onglet **Élément** (`studio::ExtrudeFace`, `InsetExtrudeFace`,
  `PushPullFace`, `SplitBox`, `MirrorBox`, `PatternBox`, `MakeCollisionTemplate`).
- **Élément** : modèle (enregistrer, ouvrir le JSON, exporter .obj, convertir en rig dans
  `<plugin>/models/studio_rigs.json`, **Auto-UV**, **Importer une texture…**), **mécanique
  générique** (type « porte / tiroir / interrupteur », animation d'activation, bascule),
  **variante de bloc** (« Créer un bloc… » : aplatit le modèle en nodebox + texture +
  `interact.toggle`, enregistré dans `<plugin>/blocks/studio_blocks.json`), partie (nom, pivot,
  rotation), cube (origine, taille, UV, gonflement, miroir), collision AABB.
- **UV** : dépliage « box UV » de la partie sélectionnée sur la texture ; glisser déplace
  le dépliage du cube. **Auto-UV** range toutes les boîtes dans une **grille sans chevauchement**
  (`voxel::AutoBoxUv`, emballage par étagères) en agrandissant la texture si nécessaire.
  **Importer une texture…** ouvre un dialogue PNG, l'associe au modèle (active le box UV) et
  applique le cadrillage automatique. Un **bloc nodebox à plusieurs textures de faces** (6
  textures `north/south/top/bottom/east/west`) est réuni en **une seule texture UV** (atlas
  3×2), quelle que soit la déclaration JSON : peinture et UV unifiés pour tous les éléments.
- **Peinture** : pixel art sur la texture du modèle (skin de la créature, image du maillage,
  texture du bloc) ou sur la source PNG d'une texture choisie dans « Textures » : crayon,
  gomme, pipette, remplissage, tailles 1 à 3, palette, couleur RGBA. L'enregistrement d'une
  texture de bloc la recharge à chaud dans la partie (couches 16×16 du renderer).
- **Animation** : animations du modèle (durée, boucle), pistes de rotation et de position
  par partie (`animations: [{name, length, loop, tracks: [{part, rotation: [[t,x,y,z]…],
  position}]}]`), tête de lecture, clic droit sur une clé : suppression ; aperçu des
  mouvements procéduraux des rigs.

Annulation / rétablissement (Ctrl+Z / Ctrl+Y, 64 étapes, une par geste) pour le modèle et
pour la peinture. L'enregistrement (Ctrl+S) ne remplace que la définition modifiée dans son
fichier (`dataio::ReplaceJsonArrayElement`) : commentaires et mise en forme du reste du
fichier sont conservés. Une collision `FROM_NODEBOX` modifiée devient `FIXED`.

### Modèles génériques, mécaniques et variantes

Un **modèle générique** est un rig (`models/studio_rigs.json`) destiné à être **réutilisé par
plusieurs objets** : le gabarit **Porte** (panneau pivoté sur sa charnière + animation
« ouvrir ») illustre le principe.

- La **mécanique générique** est déclarée sur le rig via `mechanic: {type, animation, toggle}`
  (éditable dans l'onglet « Élément ») : `type` décrit le comportement (« door », « drawer »,
  « switch »), `animation` l'animation jouée à l'activation (rotation du panneau autour du
  pivot), `toggle` l'aller-retour. Parse/write par `voxel::ParseRig` / `RigToJson`.
- La **variante de bloc** (« Créer un bloc… ») aplatit le modèle en nodebox, y associe une
  texture et, si la mécanique est une bascule, pose `interact.toggle` vers la variante
  `_on` ; le bloc est écrit dans `<plugin>/blocks/studio_blocks.json`. Plusieurs blocs peuvent
  ainsi partager la même forme avec des textures différentes (une porte en chêne, en fer…).

La prise en charge au **rendu** d'un bloc qui référence un rig animé (forme `shape: {type:
model}` avec animation) reste une évolution ultérieure du moteur ; la variante aplatit
aujourd'hui la pose de repos en nodebox, comme le font les blocs `vanilla:lamp`.

## Phase 3 : formes, collisions, mécanique, lumière et son

### Formes des blocs dans le jeu

`BlockDef` porte maintenant la forme du bloc (`boxes` : nodebox, `mesh` : triangles d'un
`.obj` / `.b3d` du plugin), ses boîtes de collision (`collision`) et sa connectivité
(`connect`). Le mesher produit, à côté des cubes gloutons, un **maillage détaillé** par
chunk (`DetailVertex`, positions flottantes, UV alignées sur le monde) rendu par un
pipeline dédié (`detail.vert` + `voxel.frag`). Une face posée contre un cube opaque est
omise. Les blocs à forme ne cachent plus leurs voisins (`IsOpaque()` faux).

Connectivité (exemple : `vanilla:fence`) :

```json
"connects": { "to": ["#fence", "#solid"],
              "north": [[-0.06, 0.1, -0.5, 0.06, 0.25, -0.125]], "east": [...], ... }
```

Les boîtes d'une face s'ajoutent quand le voisin de ce côté est cité (identifiant,
`#étiquette`, `#solid` = cube plein opaque). Dans l'atelier de modélisation, chaque face
est une partie `connect_<face>` (section « Connectivité » de l'onglet Élément).

La physique (`World::Collide`) teste les boîtes de collision des blocs (cube plein par
défaut ; une rangée de marge en Y pour les boîtes qui débordent du bloc) : dalles,
barrières, étagères arrêtent les entités à leur vraie hauteur.

### Physique des blocs (chute, liquides, explosions)

Un bloc = **1 m³**, la gravité vaut 9,81 m/s². `World::Update(focus, dt)` reçoit le temps
écoulé : la simulation est indépendante de la fréquence d'images.

- **Chute** (`simulation.falling.enabled`, ex. sable/gravier) : le bloc n'est plus téléporté
  d'une case à l'autre ; il **accélère sous la gravité** (vitesse en m/s, limite ≈ 40 m/s) et
  ne descend d'une cellule que lorsque son avancement atteint 1 m. Il atterrit sur le premier
  support et les blocs au-dessus peuvent alors tomber à leur tour.
- **Liquides** (`liquid.range`, `liquid.tick`) : écoulement vertical immédiat puis étalement
  horizontal borné par la portée, avec **viscosité** (`tick`) ; les sources pleines
  régénèrent une source selon la règle 2×2 (eau infinie).
- **Explosions** (`gameplay.explosion.radius/delay` sur un bloc, ex. TNT ; `blastResistance`
  par bloc) : `World::Explode` échantillonne des rayons depuis le centre, atténue leur
  intensité à travers les blocs (résistance), détruit ce qui cède et applique dégâts et recul
  aux entités (retombée linéaire avec la distance). Les blocs explosifs atteints sont
  renvoyés pour enchaînement. `game::Explode(position, rayon, dégâts [, grief])` est exposé aux
  plugins ; `grief = false` désactive la destruction (règle « mobGriefing »).

### Mécanique des entités (`voxel/mechanics.hpp`)

Composants : `Uid` (identifiant stable, sauvegardé), `Mass`, `LightEmitter`,
`SoundEmitter`, `Joints`. Un joint appartient à une entité A et vise B par son `Uid` :

| Joint | Effet | Moteur / limites |
|---|---|---|
| Attache | B suit A rigidement | — |
| Charnière | B tourne autour d'un axe vertical à l'ancre de A | °/s, [min, max] en ° |
| Glissière | B glisse le long d'un axe du repère de A | m/s, [min, max] en m |
| Poulie | y(A) + ratio·y(B) = longueur ; masses, gravité, moteur à force limitée | m/s, N, hauteurs |
| Corde | distance(ancre, B) ≤ longueur | — |

Le système `mechanics.joints` s'exécute après l'intégration physique (suspendu avec la
simulation). Les enregistrements d'entités passent en version 2 (`uid` + JSON de la
mécanique) ; les chunks en version 1 restent lisibles.

### Lumière et son

- Jusqu'à 16 lumières ponctuelles (les plus proches de la caméra) éclairent les chunks
  (atténuation quadratique dans `voxel.frag`), dans le jeu et dans la vue 3D du Studio.
- Les sons des entités sont joués en boucle, spatialisés (`MixTrack::Set3DPosition`) et
  atténués par la distance. Identifiants : `sounds/assets.json` des plugins, ou fichiers posés
  dans `<plugin>/sounds/` (`elevators:sounds/elevator_motor_loop.wav`).

### Studio

- **Propriétés** : sections Éclairage (émettre, intensité, portée, couleur, position),
  Son (son, volume, portée, boucle), Masse, Mécanique (joints portés : type, ancre, axe,
  rapport, longueur, limites, moteur ; joints reçus ; ajout d'un joint vers une entité proche).
- **Mécanismes** (onglet du bas) : entités en nœuds, joints en liens colorés par type ;
  glisser d'une sortie (●) vers une entité crée un joint ; clic sur l'étiquette d'un lien :
  réglages ; « Ascenseur de démonstration » (cabine sur poulie, contrepoids, porte
  coulissante, lumière, son du moteur) et « Porte de démonstration » (charnière motorisée).
- **Vue 3D** : lumières dynamiques, sources de lumière, poulies et câbles, ancres des joints.

## Phase 4 : code des plugins et rechargement à chaud

### Rechargement à chaud

`HotReload` analyse une fois par seconde, sur un thread du pool, les dates de modification
des fichiers des plugins (`.cpp`, `.hpp`, `plugin.toml`, `.json`, `.png`, `.obj`, `.b3d` ; dossiers `sounds/` et
`tools/` exclus). Le thread principal applique les changements (`App::ApplyHotReload`),
que le fichier ait été enregistré par le Studio ou par un autre éditeur :

| Fichier modifié | Effet | Monde |
|---|---|---|
| `.cpp`, `.hpp`, `plugin.toml` | plugin recompilé en arrière-plan, puis `Game::ReloadPlugins` : évènements, systèmes et commandes réenregistrés ; si la compilation échoue, l'ancienne version reste | entités, blocs et données conservés |
| JSON de contenu, `.obj` / `.b3d` | `Content::ReloadDefinitions` : blocs redéfinis dans le même registre (identifiants stables), textures et tables de maillage refaites, chunks remaillés | conservé |
| `.png` | `Content::ReloadTextureFiles` : seules les couches concernées sont recalculées | conservé |
| `models/*.json` | catalogue de l'atelier relu | — |

Chaque rechargement est journalisé (console, notification, panneau Performances) ; il se
désactive dans le panneau Plugins. Un document ouvert et non modifié dans le Studio est relu.

### Éditeur de code

Sélection (souris, double-clic, Maj + flèches, Ctrl+A), presse-papiers (Ctrl+C/X/V, ligne
entière sans sélection), annuler / rétablir (Ctrl+Z / Ctrl+Y, frappe regroupée),
rechercher (Ctrl+F, F3) et remplacer (Ctrl+H), aller à la ligne (Ctrl+G), commenter
(Ctrl+/), dupliquer la ligne (Ctrl+D), indentation de la sélection (Tab / Maj+Tab).
Diagnostic en direct 0,4 s après la dernière frappe (C++ : accolades et textes non fermés ; JSON, GLSL… ; erreurs du compilateur après F5) : marqueur
dans la gouttière, soulignement ondulé, message cliquable. Complétion (après « . », dès deux
lettres, ou Ctrl+Espace) : fonctions du SDK et des plugins ouvertes par l'analyse de leurs en-têtes et sources, mots-clés.

### Console et métriques

- Console : couleurs par nature (erreur, avertissement, commande, rechargement), filtres
  avec compteurs, liens `fichier.cpp:ligne:colonne` qui ouvrent le fichier à l'endroit
  de l'erreur, historique (↑ / ↓), complétion (Tab) des commandes `/…`.
- Performances : image, mise à jour, chaque système ECS, entités, chunks, rendu (courbes
  échantillonnées à 10 Hz, figeables), mécanique, derniers rechargements.

## Phase 5 : éditeur du monde en direct

### Mode éditeur dans la fenêtre du jeu (F4, ou `--editor`)

- **Caméra libre** : la caméra se détache du joueur (qui reste immobile) ; ZQSD/WASD,
  Espace ou E pour monter, Maj ou Q pour descendre, Ctrl rapide, regard au clic droit
  maintenu, molette : vitesse. Le streaming des chunks suit la caméra
  (`Game::SetCameraOverride`).
- **Sélection** au clic : entité (boîte traversée en premier par le rayon, masquée par un
  bloc plus proche), sinon bloc visé (contour, nom, coordonnées).
- **Gizmo** (`TransformGizmo`, dessiné en 2D sur l'image) : flèches X / Y / Z (G), un axe à
  la fois, accroche au 1/16 de bloc ; cercle de cap autour de Y (R), accroche à 15° ;
  Ctrl : sans accroche. Suppr : supprimer l'entité sélectionnée.
- **Panneau** : mode du gizmo, superpositions, « Joueur ici » (téléporte le joueur sous la
  caméra), retour au joueur.

### Constantes et réglages du Studio

`include/voxelia/studio/parameters.hpp` réunit toutes les constantes du Studio. Un réglage s'écrit sur une ligne :

```cpp
//                                      défaut  min     max   pas     décimales, unité
inline constexpr F32Parameter kSculptRadius{0.06f, 0.005f, 0.5f, 0.005f, 3, " m"};
```

Le même réglage donne la valeur de départ d'un document, les bornes de sa validation et le curseur du Studio
(`ui::Slider(kSculptRadius)`, `Form::Slider`, `Form::Number`). Un défaut hors des bornes ou un pas nul ne compile pas.
Le fichier contient aussi les limites de l'avatar, les dimensions de l'interface, les couleurs des axes et la
profondeur des historiques. `tests/test_studio_parameters.cpp` vérifie l'accord avec les documents et le moteur.
Un champ décrit par un schéma de plugin garde les bornes de son schéma.

### Réglages bornés du jeu, des mondes et des serveurs

`include/voxelia/core/parameters.hpp` donne, sur le même modèle, le défaut, le minimum, le maximum et le pas de
chaque nombre de `settings.json`, `world.json` et `server.json` :

| Espace | Réglages |
| --- | --- |
| `parameters::graphics`, `controls`, `audio`, `performance`, `gameplay` | `Settings` (menu « Paramètres ») |
| `parameters::world` | `WorldSettings` (relief, durée du jour, difficulté…) |
| `parameters::server` | `net::ServerConfig` (port, joueurs, sauvegardes…) |

La structure y prend sa valeur de départ. La lecture du fichier, `/property`, les curseurs du menu et la fenêtre des
serveurs y prennent leurs bornes ; un nombre hors des bornes y est ramené. Dans le menu « Paramètres » et dans les
réglages d'un serveur, une flèche rend sa valeur par défaut à chaque réglage. `tests/test_parameters.cpp` vérifie ces
règles.

### Superpositions de débogage (jeu et vue 3D du Studio)

`CollectDebugLines` produit des segments 3D, projetés sur le canvas (`Projector`) :
boîtes AABB des entités (sélection en jaune, joueur en bleu) avec leur cap, vecteurs vitesse
(trajet sur 0,5 s), bordures des chunks voisins (orange : modifié, bleu : généré), portée
(trois cercles) et rayons des lumières dynamiques arrêtés au premier bloc, ancres et liens
des joints. Dans le Studio, la barre de la vue 3D active chaque superposition, et la vue se
pilote au clavier quand la souris la survole (ZQSD/WASD, Q/E, Maj).

## Phase 6 : outils de génération du monde

### Générateur paramétrable (`voxel/terrain.hpp`)

`TerrainSettings` décrit tout le générateur, enregistré en JSON dans la base du monde (méta
`terrain`) et dans `world.json` ; un monde plus ancien (méta `generator`/`relief`) garde son
générateur. Les valeurs par défaut reproduisent exactement l'ancien relief.

- `TerrainShape` : continents (échelle, amplitude), collines, crêtes montagneuses et étendue
  des massifs, détail du sol, octaves ; climat (échelle, biais de température et
  d'humidité) ; grottes, fosses abyssales, densité des arbres.
- `StructureRule` : structure d'un plugin (`world/structures/*.json`) placée automatiquement —
  chance par cellule, espacement (au plus une par cellule, position tirée dans la cellule),
  biomes autorisés. Le placement est déterministe et indépendant de l'ordre de génération
  des chunks : chaque chunk pose la partie des structures qui le recoupe.
- `TerrainGenerator::Sample(x, z)` (altitude, biome, température, humidité) et
  `StructuresIn` servent aux aperçus.

### Reliefs aquatiques, lacs de lave et liquides

- **Recouvrement des océans** : l'eau est posée de `c.height+1` à `kSeaLevel` (fosses
  abyssales comprises) ; le sol sous-marin garde une couche de surface solide, donc l'océan
  ne se vide pas.
- **Lacs de lave souterrains** : `LavaLakeAt` place des poches sphériques de `vanilla:lava`
  liquide (plus fréquentes avec la profondeur, vers la mer de lave du noyau), chacune scellée
  par une croûte d'**obsidienne** — les failles (`IsFault`) ne les percent pas.
- **Mer de lave du noyau externe** : continue (aucune faille ne la creuse), contrairement au
  manteau et à la croûte où les failles percent des crevasses verticales.
- **Sources infinies** : `liquid.renewable` (eau, source chaude) active la règle 2×2 dans
  `FlowLiquid` ; la lave (`renewable` absent) s'épuise.

### Studio : espace « Terrain »

- **Générateur** : préréglages (Normal, Plat, Amplifié, Archipel, Collines, réglages de la
  partie ouverte), graine, type, relief, curseurs des bruits et du climat, grottes, arbres,
  créatures, règles de structures (structure, chance, espacement, biomes) ; « Créer un monde
  avec ces réglages ».
- **Carte** : vue de dessus calculée en arrière-plan 0,3 s après le dernier réglage
  (biomes, relief ombré, profondeur de l'eau, neige des sommets, structures, origine,
  joueur de la partie si même graine) ; glisser : déplacer, molette : zoom ; altitude et
  biome du point survolé ; profil d'altitude de la ligne centrale ; légende.
- **Banc d'essai** : « Lancer la simulation » recrée le monde `banc_d_essai` (plat et
  neutre, ou réglages du générateur ; sans créatures, jour fixe) puis, une fois chargé, pose
  devant le joueur une structure, un bloc, la démonstration d'ascenseur ou de porte, ou
  exécute une commande (`/elevator build` du plugin `elevators`) ; le Studio passe à « Monde »
  sur le résultat. Bilan : blocs posés, entités créées, joints actifs, entités
  coincées dans un bloc, erreurs de la console.

## HUD, inventaires, interactions et avatar du joueur

### Placement dynamique (`ui/layout.hpp`)

Fonctions pures recalculées à chaque image depuis la taille de la fenêtre : `Place` (rectangle
ancré : coins, bords, centre, avec marges), `FitScale` (échelle d'interface, 1 à 1280×720),
`FitAspect`, découpes `CutTop/Bottom/Left/Right`, `Row`/`Column` flexibles (`FlexItem` : taille,
part `grow`, bornes `min`/`max` ; les éléments rétrécissent quand la place manque), `Grid`
(cases carrées, `Cell`, `HitTest`), `AnchorStack` (empilement sans chevauchement à partir d'un
bord) et `KeepInside`. Le HUD et les menus du jeu n'utilisent plus de coordonnées fixes.

### Interface conservée (`ui/retained.hpp`, `games/voxelia/src/menus.cpp`)

Les **menus du jeu** sont construits par une **arborescence déclarative de widgets** inspirée de
Flutter (factory builder), puis affichés automatiquement par le module `ui` :

- `BuildInterface(app)` crée un `ui::WidgetTree` autour du `ui::Context` existant et enregistre
  une fonction de construction `runApp(fn)` **ré-évaluée à chaque image** (comme le `build` de
  Flutter) — les listes dynamiques (mondes, plugins, skins) restent donc à jour.
- La boucle principale appelle `interface->Begin(input, dt)` / `interface->Render()` /
  `interface->End()` ; `Render` reconstruit l'arbre courant puis le dessine et déclenche les
  fonctions de rappel (`onPressed`, `onChanged`, `onSubmit`).
- Les écrans « formulaires » (nouveau monde, paramètres du monde, paramètres globaux, configuration
  des plugins) sont décomposés en widgets : `ui::Dialog`, `ui::PageHeader`, `ui::ScrollView`,
  `ui::Section`, `ui::SettingText/Choice/Int/Float/Toggle` (valeur par copie + `onChanged(nouvelle
  valeur)`), `ui::ButtonAt`/`ui::PrimaryButton`/`ui::Footer`.
- Les écrans au dessin personnalisé (menu principal avec personnage 3D et lecteur de musique,
  grilles de mondes/plugins/skins) sont des **`ui::Custom`** qui gardent leur code de dessin immédiat
  ; le terminal du jeu est lui aussi un `ui::Custom` montré pendant l'écran « Jeu ».

### HUD (`games/voxelia/src/hud.cpp`)

- Barre d'outils ancrée en bas (icônes isométriques des blocs tirées d'un atlas généré à partir
  des textures, objets des plugins), quantités en survie, case de la main gauche à côté.
- Au-dessus, empilés : cœurs et faim (survie), armure et air (si utiles), nom de l'objet en main
  (s'efface après 2,5 s).
- Sous le viseur : nom de l'objet ou de l'entité visée (avec ses PV) et l'action du clic droit
  (« ouvrir / fermer », « allumer / éteindre », « s'asseoir », « se coucher », « utiliser »).
- En haut : état du joueur (accroupi, assis, couché, nage et son style, chute libre, geste en
  cours, vue de la caméra) ; aide des touches les premières secondes ; écran assombri en dormant.

### Inventaires

- Objets des plugins (`items/*.json`, `type: item`) chargés avec leur icône : `ItemId` unifie blocs
  et objets ; pile maximale, armure (`armor.slot`, `armor.points`).
- **Survie** : personnage (aperçu de la skin avec l'armure portée), 4 emplacements d'armure,
  main gauche, sac 3 × 9 et barre d'outils, fabrication (recettes réalisables d'abord, quantités
  possédées / requises, étiquettes `#planks`, bouton **Trier** du sac, Maj+clic sur une recette
  pour fabriquer le maximum). Four gratuit de l'inventaire : fonctionnalité
  `vanilla:inventory_smelting`, coupée par défaut. Clic : prendre / poser / échanger ; clic
  droit : moitié / un seul ; Maj+clic : transfert barre ↔ sac. L'inventaire est sauvegardé.
  Les info-bulles détaillent armure, dégâts, minage, palier d'outil et pile maximale.
- **Prélever / jeter** : clic du milieu sur un bloc (ou un objet au sol) pour le sélectionner
  dans la barre (survie : barre puis échange avec le sac ; créatif : case active) ; Q jette
  un objet, Ctrl+Q toute la pile (évènement `item_dropped`, synchronisé en multijoueur).
- **Créatif** : onglets (Construction, Nature, Mobilier, Mécanismes, Liquides, Objets, Armures),
  recherche par nom ou identifiant, réserve infinie (clic : une pile, clic droit : un, Maj+clic :
  dans la case active), corbeille.

### Clics sur les objets du jeu et fonctions des plugins

Clic gauche (casser / frapper) et clic droit (utiliser / poser) sur un bloc ou une entité :

1. évènement `block_click` / `entity_click` (`button`, `x`, `y`, `z`, `root_x…`, `nx…`, `block`,
   `entity`, `kind`, `player`, `sneaking`, `held`) ;
2. gestionnaires `voxel::Interact(cible, fn)` — cible : bloc, `#étiquette`, genre d'entité,
   `block`, `entity` ou `*` ;
3. fonction nommée par le bloc : `"interact": {"call": "press_button"}`, déclarée par `voxel::Function("press_button", fn)` ;
4. sinon l'action par défaut : `"interact": {"toggle": …, "sound": …}` (portes, lampes — les
   parties d'un bloc multiple basculent ensemble), `"action": "sit"` (chaise) ou `"sleep"` (lit),
   `block_use`, puis la pose du bloc tenu ; clic gauche : casser (bloc multiple entier) ou frapper.

Un gestionnaire qui renvoie `false` annule l'action par défaut. Le gestionnaire lit les champs par
leur nom (`ev.At()`, `ev.Str("block")`, `ev.Ent("actor")`). Accroupi, le clic droit pose au lieu d'interagir (E interagit toujours).
Exemples dans `plugins/vanilla/src/interactions.cpp` : bouton (`vanilla:button`) qui bascule les
lampes voisines, lampe (`vanilla:lamp` ↔ `vanilla:lamp_off`), caresser les animaux.

### Avatar du joueur (`voxel/avatar.hpp`)

Bipède à 6 parties articulées (skin 64×64, ancien format 64×32 converti), posé à chaque image
(`ComputeAvatarPose` + `BlendPose` pour des transitions douces), avec les objets tenus dans les
deux mains et les pièces d'armure (atlas 128×64 : skin, objets, couleurs d'armure).

Le **rig éditable** (`BuildAvatarRig`, enregistré dans `<core>/models/player_avatar.json`)
reprend exactement cette géométrie : parties en absolu autour de leur pivot (cou, épaules,
hanches), avatar centré de 1,8 bloc (pieds à −0,9). Il est rendu par le jeu quand le rig a
été retouché et que le joueur porte un simple skin ; sinon, le personnage du studio d'avatar le remplace. La forme et les animations du rig se
modifient dans l'atelier de modélisation (onglet « Modèles » → « Avatar du joueur »).

- **Première personne** : la caméra est à l'avant du visage, à hauteur des yeux ; la tête n'est
  pas dessinée ; le bras droit (et le gauche s'il tient un objet) suit le regard et reste dans le
  champ ; en baissant les yeux on voit son torse, ses jambes et ses pieds.
- Postures : debout / marche, **accroupi** (Maj : torse penché, jambes fléchies, boîte de
  collision abaissée, pas de chute au bord des blocs), **assis** (clic droit sur une chaise, dos au
  dossier), **couché** (clic droit sur un lit, la nuit passe après quelques secondes),
  **nage** (dans un liquide : crawl, brasse, dos crawlé — K pour changer ; nage sur place quand on
  s'arrête, flottaison), **chute libre** (bras et jambes écartés au-delà de 4 blocs de chute),
  vol.
- Gestes : **coucou** (V), **grands signes** (B), **petit coucou** (N), **enfiler une armure**
  (joué en équipant une pièce : casque, plastron, jambières, bottes) ; balancement du bras à chaque
  action.
- Caméra (F6) : première personne, vue de dos, de face, de côté. X : échanger les mains.

Captures automatisées : `--no-input` ignore la souris et le clavier (seules les commandes
`--exec` pilotent le joueur), par exemple `--exec '/tp 0 80 0' --exec '/time 0.5'`.
`--check` liste les erreurs des plugins (images, objets, sons inconnus), puis quitte. `--test-plugins a,b` les essaie dans
un monde jetable, sans fenêtre ; `--exec '/commande'` et `--exec 'wait 10'` y ajoutent des étapes.
`--click x,y`, `--drag x0,y0,x1,y1`, `--type texte` et `--key ctrl+c` simulent des gestes, dans l'ordre donné. Avec
`--servers`, ils visent la fenêtre des serveurs.
`--hold primary,forward` garde des touches enfoncées (casser, avancer…), une fois les `--exec` appliqués ; `use:2` presse deux fois au lieu de maintenir. Dans le Studio,
`--studio-drag x0,y0,x1,y1` simule un geste de souris ; on peut en donner plusieurs à la suite.

### Studio d'avatar (`voxelia/avatar/`)

Onglet **Avatar** de Voxelia Studio (aussi ouvert depuis le menu principal → « Changer » et la pause → skin). Le
personnage est une donnée (`Appearance`), convertie en un maillage opaque et un maillage translucide partagés par tous
ceux qui la portent : joueurs et PNJ.

| Fichier | Rôle |
| --- | --- |
| `appearance` | Schéma JSON v2, catalogue, espèces, limites (`Validate`, `Sanitize`), hachage, code `VXA1:`, portrait PNG |
| `geometry` | Corps, visage, vêtements, appendices, formes et voxels → quadrilatères ; faces cachées retirées |
| `build`, `sculpt`, `wear` | Style sculpté : surfaces profilées, corps, visage et coiffures, puis vêtements et accessoires |
| `mesh` | Atlas unique 512×512, trois niveaux de détail, ombre ambiante cuite, cape et cheveux souples, cuisson en arrière-plan |
| `voxel_io` | Outils de sculpture ; `.vox`, `.qb`, `.obj`, `.gltf`/`.glb`, skin PNG en relief |
| `preview` | Rendu du studio, des vignettes et des portraits |
| `attach`, `lower` | Oreilles, cornes, ailes, queues et leurs accessoires ; 21 modèles de bas du corps |
| `marks` | Marques du visage (fard, peinture, maquillage, cicatrice, moustaches, barbe naissante) peintes dans la texture |
| `studio`, `studio_panels`, `studio_parts` | État (annuler/rétablir), panneaux, menus des parties ajoutées ; briques communes dans `inspector.hpp` |
| `piece`, `library` | Pièces modelées, posées et ajustées au corps ; modèles de départ (corps, vêtements, accessoires, coiffures) |
| `clip` | Animations par clés, coudes et genoux compris, avec leurs sons |
| `bundle` | Dossier de travail et archive `.voxavatar` : modèles `.obj`, images, sons, animations |
| `npc` | PNJ habillés et accessoires des créatures, tirés de la fiche de l'entité |

L'atelier est dans `src/studio/avatar_workshop*.cpp` et `avatar_tools.cpp` : modes Aperçu, Placer, Modeler, Sculpter,
Peindre et Animer. Il s'appuie sur deux modules génériques, `engine/polymesh` (maillages modifiables) et
`engine/physics` (`Surface` : rayon, point le plus proche, intérieur).

- **Visage & Expressions** : *Oreilles* (humaines et animales) et *Cornes*. **Morphologie** : *Poitrine* (personnage
  féminin), *Bas du corps*, *Ailes* et *Queue*. Chaque menu règle le modèle, la taille, la position, l'inclinaison
  X/Y/Z, les couleurs et jusqu'à six accessoires (`Ornament`).
- Chaque menu propose les pièces de la bibliothèque qui le concernent (`Suits`, `library.cpp`) et les modèles
  enregistrés par le joueur. Une nouvelle pièce des groupes `Body` ou `Hair` doit avoir son menu : un test le vérifie.
- Marques du visage : elles n'ajoutent aucune face. Le devant de la tête (`Quad::canvas`) lit une image de
  160 × 160 texels dans un coin de l'atlas, écrite par `PaintMarks`.
- Nouveau modèle d'oreilles, de cornes, d'ailes ou de queue : son nom dans `AppendixVariants`, sa forme dans
  `attach.cpp`, sa clé `ui.avatar.variant.*`. Une ligne `Guide` lui permet de porter des accessoires.
- Taille : tout le personnage tient dans 3 × 3 × 3 m (`kMaxAvatarSize`), en jeu comme à l'import.
- Pose d'une pièce : l'aimant la pose sur la surface visée ; ce qui en traverse une autre passe en rouge.
- Vêtements : chaque sommet suit un ou deux os, puis est repoussé hors des membres en mouvement. Les cheveux
  rentrent sous les chapeaux (`TuckHair`).

- Style de corps (`rig.jointStyle`) : `sculpted` par défaut (volumes arrondis, vêtements ajustés, normales
  continues) ; `cubes`, `chamfer` et `spherical` gardent les membres en boîtes. Une apparence v1 passe au
  style sculpté à la lecture, sauf si ses membres sont flottants.
- Matières : le code de matière et l'ombre ambiante sont rangés dans la longueur de la normale
  (`PackSurface`). `model.frag` (`ShadeAvatar`) et `preview.cpp` font le même calcul : modifier les deux.
- Une pièce suit le corps avec `PartRing` (section à une hauteur donnée) et `AddShell` ; les pièces
  `profiled` ont le même dessin dans tous les styles. Une chaîne souple doit exister à tous les niveaux de détail.
- L'armure portée en jeu remplace les vêtements du même emplacement (`WearArmor`), à la couleur de l'objet.
- Ordre des couches : rig → corps → sous-couche → vêtements et armure → voxels → accessoires.
- Expressions : `KO > dégâts > émote > action > état de base`, clignement par-dessus.
- La silhouette ne change jamais la boîte de collision ni la hauteur des yeux.
- PNJ (`game/npc_view.cpp`) : posés ensemble, en parallèle ; seuls les plus proches gardent le plein détail, les
  autres s'allègent. `VOXELIA_COST=1` et le test `Npc.Cost` (version optimisée) donnent le coût de chacun.
- Réseau : le client envoie son JSON, le serveur le revérifie (4 Mio, une fois toutes les 2 s) et ne
  diffuse que son hachage ; chaque client demande les apparences qui lui manquent.
- Salissures en jeu : fonctionnalité `vanilla:avatar_dirt`, désactivable par monde.
- **C** : roue des émotes. Dans le studio, **Ctrl+Z** / **Ctrl+Y** : annuler / rétablir.
- Apparence et tenues enregistrées dans `avatar.json`, dans le dossier de données du jeu.
