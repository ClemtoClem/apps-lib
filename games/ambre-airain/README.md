# Ambre & Airain

Plateformer d'action **3D temps réel** original (C++23 / SDL3) : un duo de héros
complémentaires affronte une armée d'automates de bronze à travers trois niveaux,
jusqu'au combat contre le Colosse d'Airain.

> Sur l'archipel des Salines, les phares s'éteignent un à un : la Légion d'Airain,
> une armée d'automates sortie de la Fonderie, s'empare de l'ambre qui les alimente.
> Lio, éclaireuse agile, et Borka, forgeron colosse, partent les rallumer.

## Lancer

```sh
cpp-maker run ambre-airain                    # menu principal
cpp-maker run ambre-airain -- --play          # niveau 1 directement
cpp-maker test ambre-airain                   # tests unitaires
python3 games/ambre-airain/tools/gen_models.py  # régénère les modèles .obj/.mtl
```

| Option | Effet |
|---|---|
| `--play` | démarre une partie sans passer par le menu |
| `--level=N` | niveau de départ (0 à 2) |
| `--borka` | commence avec Borka |
| `--at=X` | place le héros à l'abscisse X (débogage, captures) |
| `--quality=0\|1\|2` | basse, moyenne, élevée (ombres, bloom, rayons, TAA) |
| `--lang=N` | langue (0 FR, 1 EN, 2 DE, 3 ES, 4 IT, 5 NL) |
| `--zoom=F` | distance de caméra |
| `--stats` | compteurs de rendu |
| `--frames=N`, `--screenshot=F.png` | captures reproductibles (`graphics.app`) |

## Commandes

| Touche | Action |
|---|---|
| `ZQSD` / `WASD` / flèches | courir |
| `Espace` / `Z` / `W` / `↑` | sauter (saut variable ; **Lio** : double saut avec salto) |
| `E` / `X` / `J` / clic gauche | attaquer : combo en 3 coups, le dernier projette |
| `Tab` / `C` | alterner Lio ⇄ Borka |
| `Échap` | pause |

## Gameplay

- **Deux héros** : Lio est rapide, saute plus haut et peut faire un double saut. Borka
  est lent mais frappe deux fois plus fort, a plus d'allonge, projette plus loin et
  brise les **caisses renforcées** (cerclées de fer). Les niveaux obligent à alterner.
- **Combo** : trois coups enchaînés dans la fenêtre de 0,55 s ; le troisième inflige un
  bonus de dégâts, secoue la caméra et projette l'automate, qui **renverse en quilles**
  ceux qu'il percute. La chaîne de coups sans être touché multiplie les points.
- **Légion d'Airain** : les automates patrouillent, poursuivent le héros, puis
  **arment leur coup** (penchés en arrière, œil embrasé) avant de frapper. On peut
  esquiver, interrompre ou leur sauter sur la tête.
  - *Automate* : 2 PV, lance.
  - *Gardien* : 4 PV, pavois, frappe plus lente et plus large.
  - *Colosse d'Airain* (boss, niveau 3) : 16 PV. Seul le coup final du combo le fait
    vaciller. Son **onde de choc** au sol se saute ; elle touche même sous braise.
- **Objectif** : rassembler l'ambre (au sol, en hauteur, dans les caisses) puis
  rallumer le **phare**. Sa flamme s'allume dès que l'objectif est rempli. Au niveau 3,
  il faut aussi abattre le Colosse.
- **Collectibles** : éclat d'ambre (+100), braise ardente (12 s de force : +1 dégât,
  vitesse, immunité aux automates), miche de pain (+1 cœur, 4 au maximum).
- **Dangers** : la mer (niveaux 1 et 2) et le bronze en fusion (niveau 3) coûtent un
  cœur et ramènent au dernier point de contrôle.

## Niveaux

| # | Nom | Ambiance |
|---|---|---|
| 1 | Port des Salines | maisons sur pilotis, pontons, barques, oliviers, lumière méditerranéenne |
| 2 | Bois des Cèdres | cèdres étagés, ruines moussues, brume bleu-vert, premiers gardiens |
| 3 | Fonderie d'Airain | passerelles de métal, cheminées rougeoyantes, métal en fusion, arène du Colosse |

## Architecture

```
include/ambre/
  common.hpp      constantes, héros, localisation (6 langues)
  level.hpp       surfaces, solides, caisses, automates, collectibles, ambiance
  game.hpp        simulation sans GPU (testable) : héros, combo, IA, caisses, boss
  obj_loader.hpp  chargeur Wavefront .obj/.mtl → maillages PBR par matériau
  app.hpp         rendu 3D, effets (gerbes, onde de choc, secousse), HUD, menus
src/              implémentations correspondantes
tools/gen_models.py  générateur des 26 modèles .obj (personnages, ennemis, décors)
assets/models/    modèles générés (ambre.mtl partagé)
tests/            chargeur, niveaux, double saut, combo, caisses, frappe, boss
```

- **Physique** (`engine.physics`) : le décor est une soupe de triangles statique. Les
  caisses sont des maillages cinématiques désactivés quand on les brise. Le héros est
  un corps-boîte qui franchit les marches de 45 cm.
- **Rendu** (`sdl3::Renderer3D`) : PBR, ombres du soleil, lanternes en lumières
  ponctuelles (les 4 plus proches), lueur du métal en fusion, bloom, rayons, TAA. Les
  textures de terrain sont procédurales (herbe, sable, planches, dalles, tôle rivetée).
- **Modèles** : low-poly à normales plates, matériaux émissifs (yeux des automates,
  fournaises, ambre, flammes). +Y vers le haut, regard vers +X, pieds à y = 0.
