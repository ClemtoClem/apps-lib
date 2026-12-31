# Nouveaux systèmes de MUTE

Ce document décrit l'architecture, l'utilisation et les limites des systèmes ajoutés : butin
contextuel, outils et caisses, livres, télévision et combiné filaire, chaise roulante, slots
indépendants du chariot, rotation manuelle et synchronisation réseau.

## 1. Plan d'architecture

### Composants de simulation

- **`ItemC`** (`src/core/world_impl.hpp`)
  - `rotation` / `localRotation` (`math::FQuaternion`) : orientation complète d'un objet et
    orientation locale lorsqu'il est arrêté dans un slot de chariot (`localRotation` est relative
    au lacet du chariot).
  - `oriented` : un objet tourné à la main ne réoriente plus son lacet sur le regard du porteur.
  - `plugged`, `powered`, `handsetOff`, `socketProp` : état des appareils électriques et du combiné.
  - `wheelchair` : rang du meuble qui porte l'objet lorsqu'il est posé sur l'assise.
  - `tools` reste la liste des outils contenus pour `Toolbox` (20 emplacements) et `ToolChest`
    (6 emplacements) ; `IsToolBox` et `BoxSlots` centralisent la distinction.
- **`PlayerC`** (`RotationState` intégré) : axe actif, temps de maintien, secteur angulaire depuis
  le dernier quart de tour sonore, `rotationRefused`, caisse ouverte (`openChest`), livre en cours
  de déchirure (`tearItem`/`tearTime`) et objet maintenu pour l'emport (`holdItem`).
- **`ContainerState` et `CompartmentsOf`** : les compartiments gardent leurs portes/tiroirs ; le
  nouveau `LeafMotion::Open` représente les étagères (bibliothèques, rayonnages) sans vantail.
  Les emplacements nommés sont décrits par `PropSocket` et `SocketsOf` (`sock_tool_slot_0..3`,
  `sock_tv_top`, `sock_shelf_0..2`, `sock_cable`, `sock_phone`, `sock_notes`).
- **`WheelchairState`** (`world_impl.hpp`) : chargement unique, inclinaison courante, poussée et
  bascule, indexé par rang de meuble. Il est séparé de `MovedProp::cargo` : la chaise roulante
  porte un objet monté (état `kItemMounted`) sans fusionner les entités.
- **`CartState`** : `load` reste la liste ordonnée des entités indépendantes ; `CartView::slots`
  expose les places physiques (`CartSlotView` : entité, position locale, quaternion local). Les
  objets rangés ne s'entrechoquent pas entre eux mais restent des entités `ItemC` distinctes.
- **Butin contextuel** (`include/mute/core/loot.hpp`, `src/core/loot.cpp`) :
  `LootContextOf(PropKind)`, `LootTableOf(MapId)`, `LootEntries`, `SampleLoot`,
  `LootContextAccepts`. Les tables par défaut sont remplacées/complétées par
  `assets/world/loot/<map>.json` ; chaque contexte a des poids et les zones (`room.kind`) des
  multiplicateurs. `pristine_book_chance` règle la part de `BookPristine` parmi les livres.
  La génération de niveau utilise ses propres dés pour le butin contextuel afin de ne pas
  déplacer le tirage historique du mobilier et du butin au sol.

### Événements

`SimEvent::Type` ajoute avant `Count` : `ToolStored`, `RotationStep`, `RotationRefused`,
`BookTorn`, `BookRuined`, `PhoneTone`, `PhoneHangup`, `TelevisionPower`, `ChestOpen`, `ChestClose`,
`WheelchairLoad`, `WheelchairRefused`, `WheelchairTipped`.

### Audio et HUD

- `WorldAudio` traduit les nouveaux événements (cliquetis `Rattle`, papier, tonalité/raccrochage,
  alimentation TV, caisse, chaise) et ajoute un bourdonnement continu pour les téléviseurs et
  boîtiers allumés.
- `SoundBank` ajoute `SurfaceMaterial::Paper` (`ImpactPaper`, `BreakPaper`, `SlidePaper`) et
  `PhoneTone`, `PhoneHangup`, hors des plages d'identifiants historiques testées.
- `HudState` transporte les panneaux de contenu (`chestTools`/`chestOpen`, `cabinetTools`/
  `aimCabinet`), l'état de la chaise visée, les appareils et le message de rotation refusée.
  `Hud::Build` monte les panneaux `graphics.ui` de la caisse (6 emplacements) et de l'armoire
  (4 emplacements) avec icône, nom et usure.
- Touches : `T` tourne l'objet tenu ou visé autour de Y ; `Maj+T` autour de X ; `Ctrl+T` autour
  de Z. Sur un meuble, `T` garde la prise/dépose historique ; sur une boîte à outils classique
  (`Toolbox`), `T` garde l'usage de la boîte.
- Les messages HUD explicitent les refus : « Contenu fragile — rotation limitée », « Forme
  incompatible », « Charge trop lourde pour la chaise roulante ».

### Réseau et persistance

- Instantanés (`libs/platform/net/snapshot.hpp`, protocole `v7`) : `ItemState` porte le
  quaternion complet, les drapeaux `kItemPlugged`/`kItemPowered`/`kItemHandsetOff` et
  `socketProp` ; les nouveaux états `kItemMounted` (chaise) et `kItemPacked` (outil en boîte)
  existent déjà et sont répliqués.
- Outils rangés en armoire : `kItemHidden` + `heldBy = rang du compartiment` ; contenu des
  caisses : outils `kItemPacked` avec `heldBy = identifiant de la caisse`. Le client reconstruit
  les listes `tools` à partir des entités reçues.
- Slots de chariot : les objets `kItemStored` arrivent avec position et quaternion ; le client
  reconstruit `cart.load`, la position locale et `localRotation` à partir du lacet et de la
  position du chariot.
- Chaise roulante : les objets montés voyagent en `kItemMounted` et un objet d'instantané
  (`kWheelchairObjectBase | rang`) transporte inclinaison, poussée et bascule.
- Livres : le type (`BookPristine`/`BookDamaged`), la valeur et l'intégrité sont dans
  `ItemState` ; un livre abîmé est répliqué comme tout objet.
- Toutes les actions passent par la simulation autoritaire de l'hôte ; les clients reçoivent
  les états critiques et les événements dans les instantanés.

## 2. Guide d'exécution

```sh
# Compilation et tests
cpp-maker build release mute
cpp-maker test mute
cpp-maker test platform.net

# Lancer en solo
build/host/release/bin/mute --solo --map museum --difficulty calm

# Hôte + clients (même réseau ou redirection des ports 48700/TCP et 48701/UDP)
build/host/release/bin/mute --host --name Alice
build/host/release/bin/mute --connect 192.168.1.20:48700 --name Bob

# Serveur dédié
build/host/release/bin/mute --dedicated --port 48700 --udp-port 48701 --max-players 6 --rotate
```

### Régénérer les assets Sandbox

```sh
python3 games/mute/tools/make_props.py
python3 games/mute/tools/make_loot.py
```

Les scripts utilisent `pilot` et l'application Sandbox du dépôt et exportent `assets/models/props.*`
et `assets/models/loot.*`, ainsi que les projets dans `assets/projects/sandbox/`.

### Calibrer le butin

Modifier les fichiers `games/mute/assets/world/loot/<map>.json` :

- `pristine_book_chance` : proportion de livres neufs parmi les livres générés (0..1).
- `contexts.<contexte>.<item>` : poids relatif ; 0 retire l'objet.
- `zones.<room_kind>.<contexte>.<item>` : multiplicateur de poids (ou poids additionnel si
  l'objet n'est pas déjà présent).
- Les clés d'objets viennent de `ItemDef(kind).id` (`cassette`, `dvd_bundle`, `book_pristine`,
  `corded_phone`, `tv_box`, etc.).

Les contextes disponibles : `desk_drawer`, `office_cabinet`, `bookshelf`, `tv_stand`,
`meeting_table`, `nightstand`, `general`. La table de secours intégrée reste utilisée si un
fichier est absent ou incomplet.

## 3. Limitations connues

- **Chaise roulante** : la compatibilité de forme est une vérification AABB (largeur, profondeur,
  hauteur) et de masse ; le centre de gravité est supposé centré sur l'objet, sans simulation de
  déport. La bascule détecte pente/escaliers par raycast et par pièce `Stairs` ; le modèle n'a pas
  de ragdoll articulé après la chute.
- **Combiné filaire** : le combiné est représenté par l'état `handsetOff` et des événements ; le
  câble n'est pas un corps physique séparé. La base reste un objet unique emportable.
- **Caisse et armoire** : les API `OpenChest`, `ChestTake`, `ChestDeposit`, `StoreToolInCabinet`
  et les panneaux HUD sont opérationnels ; les clics du panneau de caisse sont reliés en solo et
  chez l'hôte, la prédiction client d'un clic de menu n'est pas encore relayée par le protocole
  d'entrées.
- **Chariot** : les objets rangés sont des entités indépendantes et ne collisionnent pas entre
  eux ; leur collision avec le décor est assurée par les ridelles et le corps du chariot, pas par
  un maillage exact objet-par-objet.
- **Butin contextuel** : le nombre d'objets cachés par niveau est plafonné pour préserver le
  budget de butin et les performances ; toutes les tables contextuelles restent échantillonnables
  statistiquement.
- Les tests de ronde historique `Vigil.RoundsCoverTheBuilding` reste sensible à un coincement
  de créature contre le décor sur une graine de musée, sans lien avec ces systèmes.
