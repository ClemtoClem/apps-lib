# engine.voxel

Moteur de monde voxel : chunks, streaming asynchrone sur `foundation.sql`, grille spatiale
d'entités, maillage glouton avec occlusion ambiante, terrain procédural, physique des blocs,
plugins et modèles. Espace de noms `voxel`. Utilisé par le jeu **Voxelia** (voir
[`games/voxelia/README.md`](../../games/voxelia/README.md) pour l'assemblage complet, le Studio
et l'API des plugins).

## Chunks

- Chunk de **32³** voxels, tableau plat 1D (`index = x + z·32 + y·32²`) de `BlockId` 16 bits.
- **Représentation creuse** : un chunk uniforme (ciel, roche pleine) n'alloue rien
  (`Chunk::Compact`) — environ 60 % des chunks chargés à la surface.
- **Clé = clé de Morton 3D** des coordonnées de chunk (21 bits par axe, coordonnées biaisées) :
  deux chunks voisins ont des clés proches (localité des index ordonnés et des régions).
- Les chunks actifs vivent dans une `core::RobinMap<ChunkKey, Chunk>` (recherche O(1)).

## Streaming (`voxel::World::Update`)

1. quand le joueur change de chunk, la liste des chunks souhaités (cylindre `viewDistance` ×
   `verticalDistance`) est recalculée et triée par distance ;
2. chaque chunk manquant (au plus `maxPendingLoads` en vol) est chargé par une tâche du pool :
   clé de Morton → `sql::RegionStore` ; absent → génération procédurale (`TerrainGenerator`,
   sans dépendance entre chunks, donc parallèle) ;
3. les voxels RLE remplissent le tableau plat ; les entités sont décodées en `EntityRecord`
   (données pures, produites hors du thread principal) ;
4. sur le thread principal, le chunk entre dans la `RobinMap`, ses entités reprennent vie dans
   l'ECS et sont inscrites dans sa liste ; le chunk et ses voisins sont marqués à remailler ;
5. un chunk hors du champ (+2 de marge) est sérialisé, envoyé au `RegionStore` (priorité basse)
   puis retiré ; un chunk généré intact et sans entité n'est pas écrit.

Le maillage suit le même principe : le thread principal copie par rangées le chunk et sa marge
(48³, tampons `MeshJob` réutilisés, 2 ms par image au plus), le pool calcule la lumière du ciel
et le maillage glouton avec AO, puis le GPU reçoit un téléversement groupé (budget en octets par image).

## Grille spatiale d'entités

Pas d'arbre global : chaque chunk tient la liste `Chunk::entities`. Le composant
`GridCell {chunk, slot}` donne le chunk courant et le rang dans la liste (retrait O(1) par
swap-remove). `UpdateEntityGrid` détecte les franchissements **en parallèle** puis applique
séquentiellement ; `ForEachEntityNear` parcourt le chunk courant et ses voisins dans un rayon
de `n` chunks.

## Physique des blocs

Un bloc = 1 m³, gravité 9,81 m/s², simulation indépendante de la fréquence d'images
(`World::Update(focus, dt)`) :

- **Chute** (`simulation.falling.enabled`, sable/gravier) : le bloc accélère (limite ≈ 40 m/s)
  et ne descend d'une cellule que lorsque son avancement atteint 1 m ;
- **Liquides** (`liquid.range`, `liquid.tick`) : écoulement vertical puis étalement horizontal,
  viscosité, sources pleines régénérées (règle 2×2, eau infinie) ;
- **Explosions** (`World::Explode`) : rayons atténués par la `blastResistance` des blocs,
  dégâts et recul aux entités, enchaînement des blocs explosifs.

## Terrain et génération (`voxel/terrain.hpp`)

`TerrainSettings` décrit tout le générateur (relief : continents, collines, crêtes, détail ;
climat ; grottes, fosses, arbres) et se sérialise en JSON dans la base du monde. Les
`StructureRule` placent les structures des plugins de façon déterministe (une par cellule, biomes
autorisés). `TerrainGenerator::Sample(x, z)` et `StructuresIn` servent aux aperçus du Studio.

## Plugins (`voxel/plugins.hpp`)

`PluginManager::Discover` lit les `plugin.json` d'un dossier ; `ResolvePlugins` trie les plugins (dépendances d'abord) et dit
lesquels sont actifs, d'après une `PluginSelection` donnée par l'application : plugins coupés, jeu choisi, plugins toujours
demandés, serveur ou non. `PluginInfo::state` et `blockedBy` expliquent un plugin inactif. `SelectPlugin` allume ou éteint un
plugin avec ses dépendances. Types : `Normal`, `Library` (chargée à la demande), `Game` (un seul actif), chacun
réservable aux serveurs. Le moteur ne réserve aucun rôle à un plugin précis : l'application le demande par `required`.

## Eau

Blocs d'aspect 7 (`voxel.frag`) : vagues, reflet du ciel selon l'angle et éclat du soleil vus de dessus ; fenêtre de Snell vue
de dessous. `SceneParams::underwater` et `waterSurface` ajoutent, caméra immergée, l'absorption selon la profondeur (le
rouge d'abord), l'eau trouble au loin et les caustiques sur les surfaces horizontales éclairées par le ciel.

## Mécanique des entités (`voxel/mechanics.hpp`)

Composants `Uid` (identifiant stable sauvegardé), `Mass`, `LightEmitter`, `SoundEmitter`,
`Joints`. Un joint appartient à une entité A et vise B par son `Uid` : **attache**,
**charnière** (rotation autour d'un axe, °/s, bornes), **glissière** (m/s, bornes),
**poulie** (masses, gravité, moteur à force limitée), **corde** (distance bornée). Le système
`mechanics.joints` s'exécute après l'intégration physique.

## Modèles et atelier (`voxel/model.hpp`)

Représentation commune `voxel::Model` (parties avec pivot et rotation, cubes, maillages,
collision, animations) lue et écrite depuis les formats des plugins : **nodebox**, **croix**,
**json**, **rig** (parties, pivots, UV, animations), **obj**, **b3d**. L'atelier de
modélisation du Studio (édition, peinture, animation, auto-UV) s'appuie dessus.

## Exemple

```cpp
#include <voxel/world.hpp>

voxel::World world;
world.Load(cheminDuMonde);              // régions + base relationnelle
// … ou génération : world.New(seed, settings);

world.Update(focus, dt);                // streaming, entités, physique des blocs
world.SetBlock({x, y, z}, blockId);
auto id = world.GetBlock({x, y, z});
world.ForEachEntityNear(pos, 2, [](ecs::Entity e) { /* … */ });
```

## Tests

```sh
cpp-maker test engine.voxel
```
