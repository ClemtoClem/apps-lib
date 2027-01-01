# Nouveaux systèmes de MUTE

Ce document décrit l'architecture, l'utilisation et les limites des systèmes ajoutés : butin
contextuel, outils et caisses, livres, télévision et combiné filaire, chaise roulante, slots
indépendants du chariot, rotation manuelle, nouveaux lieux et tailles de carte, serpent géant,
alarme incendie, cabines téléphoniques, dix nouvelles créatures, crypte, asile et synchronisation
réseau.

## 1. Plan d'architecture

### Composants de simulation

- **`ItemC`** (`src/core/world_impl.hpp`)
  - `rotation` / `localRotation` (`math::FQuaternion`) : orientation complète d'un objet et
    orientation locale lorsqu'il est arrêté dans un slot de chariot (`localRotation` est relative
    au lacet du chariot).
  - `oriented` : un objet tourné à la main ne réoriente plus son lacet sur le regard du porteur.
  - `plugged`, `powered`, `handsetOff`, `socketProp` : état des appareils électriques et du combiné.
  - `wheelchair` : rang du meuble qui porte l'objet lorsqu'il est posé sur l'assise.
  - `chestOpen` : ouverture animée du couvercle de la caisse à outils (0 … 1), pilotée par
    `openChest` et répliquée dans les instantanés ; le modèle `Loot_tool_chest` a une partie
    `lid` pivotant sur la charnière arrière (`make_loot.py`).
  - `tools` reste la liste des outils contenus pour `Toolbox` (20 emplacements) et `ToolChest`
    (6 emplacements) ; `IsToolBox` et `BoxSlots` centralisent la distinction.
- **`PlayerC`** (`RotationState` intégré) : axe actif, temps de maintien, secteur angulaire depuis
  le dernier quart de tour sonore, `rotationRefused`, caisse ouverte (`openChest`), livre en cours
  de déchirure (`tearItem`/`tearTime`) et objet maintenu pour l'emport (`holdItem`).
  - Outils : `hand` (outil en main, 0 si vide), `tools[4]` (outils rangés dans les emplacements
    1 à 4) et `slot` (dernier emplacement sélectionné). Les touches 1 à 4 (`kInputSlotSelect`)
    échangent `hand` et `tools[slot]` : prendre l'outil du slot, permuter avec celui en main, ou
    ranger l'outil en main dans un slot vide. Quatre outils au total (`ToolCount`), la main et les
    slots sont distincts dans les vues, le HUD et les modèles.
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
- **Nouveaux lieux et extérieurs** (`types.hpp`, `level.hpp`, `building.cpp`) :
  `MapId::HauntedHouse`, `MapId::Castle`, `MapId::Farm`, `MapId::University`. `Room::outdoor`
  marque les pièces sans plafond (`TallGrass`, `Parking`, `Road`, `Moat`). L'université ajoute deux
  bâtiments annexes (amphithéâtre/dortoirs et bibliothèque/laboratoires) autour du campus ; le
  château ouvre sur les douves asséchées. `LevelData::night` signale les lieux nocturnes ;
  `PropKind::StreetLamp`, `PhoneBooth`, `PropKind` modélisés dans `make_props.py`.
- **Taille de carte** (`MapSize::Small/Medium/Large`, `MissionSetup::mapSize`) : largeur,
  profondeur, butin et étages varient ; `MissionDurationSeconds` donne 20/40/80 min en mode normal
  et +5/+10/+20 min en solo. `MissionState::mapSize` est transmis sur le réseau (protocole v9,
  v10 pour les nouvelles espèces/lieux, v11 pour la campagne multi-manches et le radar).
- **Serpent géant** (`Species::Serpent`) : spawn extérieur garanti sur les lieux qui possèdent
  `outdoorEnemySpawns` (`Deploy`), grand collisionneur, sons propres et modèle
  `Monster_serpent` (`make_characters.py`).
- **Alarme incendie** (`FireAlarmState`, `FireAlarmView`) : bouton piège `LevelData::trapButton`
  placé dans une pièce de l'université (`Aim::Kind::FireAlarm`). `TriggerFireAlarm` déclenche
  sprinklers et bruiteur pendant 180 s ; `FireAlarmView` expose `volume` (atténuation progressive)
  et `distortion` (déformation du buzzer 555). `SoundId::FireAlarm`/`Sprinkler` bouclent côté audio.
- **Cabines téléphoniques** (`PhoneBoothState`, `PhoneBoothView`) : `PropKind::PhoneBooth` est un
  compartiment ouvrable/cachable (`Enter` referme la porte) que les créatures ne forcent pas.
  `UsePhoneBooth`/`CallPhoneBooth`/`HangupPhoneBooth` gèrent appel, sonnerie (bruit périodique qui
  attire les créatures) et conversation ; `OnPhone`/`PhonePartner` permettent de relayer la voix
  entre les deux correspondants. Les états sont synchronisés par des `ObjectState`
  (`kPhoneObjectBase`, `kFireAlarmObject`).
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
- `SoundBank` ajoute `SurfaceMaterial::Paper` (`ImpactPaper`, `BreakPaper`, `SlidePaper`),
  `PhoneTone`, `PhoneHangup`, `PhoneRing`, `FireAlarm`, `Sprinkler` et les sons du serpent, hors
  des plages d'identifiants historiques testées.
- `HudState` transporte les panneaux de contenu (`chestTools`/`chestOpen`, `cabinetTools`/
  `aimCabinet`, `aimInterior`/`aimCompartment`), l'outil en main (`hand`) séparé des quatre
  emplacements (`tools`), l'état de la chaise visée, les appareils et le message de rotation
  refusée.
  `Hud::Build` monte les panneaux `graphics.ui` de la caisse (6 emplacements) et de l'armoire
  (4 emplacements) avec icône, nom et usure.
- Touches : `T` tourne l'objet tenu ou visé autour de Y ; `Maj+T` autour de X ; `Ctrl+T` autour
  de Z. Sur un meuble, `T` garde la prise/dépose historique ; sur une boîte à outils classique
  (`Toolbox`), `T` garde l'usage de la boîte.
- Les messages HUD explicitent les refus : « Contenu fragile — rotation limitée », « Forme
  incompatible », « Charge trop lourde pour la chaise roulante ».

### Réseau et persistance

- Instantanés (`libs/platform/net/snapshot.hpp`, protocole `v9`, étendu en v10 et v11) : `MissionState` porte
  `mapSize`, `ItemState` porte le
  quaternion complet, les drapeaux `kItemPlugged`/`kItemPowered`/`kItemHandsetOff`, `socketProp`
  et l'ouverture `chestOpen` du couvercle de caisse à outils ; `PlayerState` porte `hand` en plus
  des `pockets` (slots 1 à 4). L'entrée réseau `kInputSlotSelect` transmet la touche 1 à 4.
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

- **Extérieurs** : les pièces extérieures n'ont ni plafond ni murs de séparation internes ; un
  muret scelle leurs bords libres. Les lampadaires de l'université sont fixes et leur clignotement
  est purement visuel/lumineux.
- **Cabines téléphoniques** : la voix entre cabines réutilise le canal radio existant et filtre
  côté application les trames pour les seuls correspondants ; deux appels simultanés restent
  possibles, mais aucun standard automatique n'est simulé au-delà de l'appel à la cabine suivante
  libre (ou à une cabine choisie via `CallPhoneBooth`). La porte fermée protège des créatures, qui
  ne la forcent pas, mais un autre joueur peut toujours l'ouvrir de l'extérieur.
- **Chaise roulante** : la compatibilité de forme est une vérification AABB (largeur, profondeur,
  hauteur) et de masse ; le centre de gravité est supposé centré sur l'objet, sans simulation de
  déport. La bascule détecte pente/escaliers par raycast et par pièce `Stairs` ; le modèle n'a pas
  de ragdoll articulé après la chute.
- **Combiné filaire** : le combiné est représenté par l'état `handsetOff` et des événements ; le
  câble n'est pas un corps physique séparé. La base reste un objet unique emportable.
- **Caisse et armoire** : les API `OpenChest`, `ChestTake`, `ChestDeposit`, `StoreToolInCabinet`
  et les panneaux HUD sont opérationnels ; les clics du panneau de caisse sont reliés en solo et
  chez l'hôte, la prédiction client d'un clic de menu n'est pas encore relayée par le protocole
  d'entrées. Dans l'armoire, le pointeur (rayon du viseur) distingue la porte (ouvrir/fermer sans
  déposer) de l'intérieur d'un casier (déposer l'outil en main dans ce casier précis) ; la
  profondeur est représentée par une porte battante et une ouverture, sans collision de l'outil
  dans le volume.
- **Chariot** : les objets rangés sont des entités indépendantes et ne collisionnent pas entre
  eux ; leur collision avec le décor est assurée par les ridelles et le corps du chariot, pas par
  un maillage exact objet-par-objet.
- **Butin contextuel** : le nombre d'objets cachés par niveau est plafonné pour préserver le
  budget de butin et les performances ; toutes les tables contextuelles restent échantillonnables
  statistiquement.
- Les tests de ronde historique `Vigil.RoundsCoverTheBuilding` reste sensible à un coincement
  de créature contre le décor sur une graine de musée, sans lien avec ces systèmes.

## 4. Dix nouvelles créatures, la crypte et l'asile

- **Espèces** (`Species`) : `Skeleton`, `Doll`, `Reaper`, `FleshMass`, `Banshee`, `Gargoyle`,
  `Ghoul`, `Spectre`, `AnimatedArmor`, `Zombie`, plus `FleshHead`, la tête détachée interne de la
  masse de chair (poids de spawn nul dans `SpeciesWeight`, jamais tirée par le directeur).
  Chacune a sa fiche (`SpeciesDef`), ses sons procéduraux de grognement, d'alerte, de pas et de
  souffle (`SoundBank`), son modèle riggé dans `make_characters.py` (`Monster_*`) et ses clés i18n.
- **Masse de chair** : `MonsterC::heads` commence à 6. En poursuite, elle détache une tête toutes
  les 4,5 s (trois têtes actives au plus) : la partie `head_i` correspondante disparaît du modèle
  (`MonsterView::heads`, synchronisé dans `EnemyState::health` pour la masse) et une entité
  `FleshHead` file vers le robot le plus proche. Elle explose au contact ou après 3,4 s : bruit
  `FleshBurst` (100 dB), dégâts de zone et événement `SimEvent::Type::FleshBurst`. Les entités
  disparues sont retirées des instantanés côté client. Quand les six têtes sont parties, la masse
  s'affaisse 2,6 s puis éclate à son tour.
- **Crypte et asile** (`MapId::Crypt`, `MapId::Asylum`) : nouvelles pièces `Crypt`, `Chapel`,
  `Cell`, `Ward`, `Morgue`, thèmes, décors (cierges, lustres, toiles, tapisseries, âtres,
  extincteurs), tables de butin dédiées (`assets/world/loot/crypt.json`, `asylum.json`) et
  répartition des espèces adaptée à chaque lieu. L'asile espace les rangées de lits et de paillasses
  pour laisser des allées praticables.
- **Réseau** : protocole `v10` (porté à `v11` par le lot campagne/sauvegarde), l'instantané
  transporte les nouvelles espèces et le nombre de têtes restantes de la masse de chair.
- **Vérification visuelle** : modèles et pièces inspectés via `pilot` (captures des dix créatures,
  de la tête détachée, des salles de l'asile et de la crypte).

## 5. Objets, décors, campagne multi-manches et sauvegarde

- **20 nouveaux objets** (`ItemKind` de `MarbleBust` à `Spyglass`) : définitions, valeurs, masses,
  demi-boîtes, clés i18n `mute.item.*` et modèles `Loot_<id>` dans `make_loot.py` (61 modèles de
  butin au total). Chaque carte les propose via `assets/world/loot/<map>.json` et
  `NewCurioForMap` ; les 40 `PropKind` ajoutés (`IndustrialFan` … `AnatomyPoster`) ont leurs
  modèles `Prop_<id>` dans `make_props.py` (120 meubles au total) et sont répartis par
  `DecorateUnique` à raison de plusieurs éléments signature par lieu.
- **Manches et objectif global** (`MissionState`, `world.cpp`) : `rounds`, `round`,
  `campaignLevel`, `lunarPhase`, `radar`, `explored`, `totalObjects`, `requiredObjects`,
  `roundTarget`, `roundValueTarget`. En campagne (`setup.quota == 0` et au moins 20 objets),
  `MakeLevel` complète le butin à `rounds × 20` objets (`TopUpLoot`, de préférence sur les
  surfaces des meubles puis au sol loin des passages et des portes), `requiredObjects` vaut
  `ceil(0,8 × totalObjects)` et les cibles cumulées de chaque manche sont proportionnelles à
  l'avancement. À chaque seuil atteint (objets et valeur économique), `CompleteRound` incrémente
  la manche, réinitialise `timeLimitSeconds` et émet `RoundComplete` ; la dernière manche passe en
  phase d'extraction. Le mode historique à quota explicite reste disponible pour compatibilité.
- **Exploration et radar** : `UpdateExploration` échantillonne les cellules marchables proches des
  robots (toutes couches) ; à 40 % `radarPending` est armé et le prochain `CompleteRound` accorde
  `radar = 1` avec l'événement `RadarFound`. Le HUD affiche la distance et l'angle de l'objet de
  valeur le plus proche (`HudState::radarDistance`/`radarAngle`).
- **Progression de campagne** : `Rules::Campaign(campaignLevel, lunarPhase)` durcit quotas,
  dégâts, réactivité, vitesse, nombre de chasseurs et rythme des arrivées, tout en réduisant la
  charge utile du chariot ; `LunarPhaseFor(niveau) = (niveau / 2) % 8` parcourt le cycle lunaire
  (nouvelle lune, croissant, pleine lune, dernier croissant…) et `LunarPhaseName` fournit les clés
  `mute.lunar.*`. `Builder` étend largeur, profondeur, étages et butin selon `campaignLevel` ;
  `NextMission(..., succeeded)` n'avance le palier qu'après une mission réussie.
- **Points d'extraction secondaires** : `ExtraExtractions` place 1 à 4 points sur les cartes
  moyennes/grandes et les paliers avancés. `LevelData::extraExtractions` porte centre, demi-boîte,
  pupitre et drapeau `safe` ; le premier point est une zone sûre (`InExtraction`), les autres sont
  exposés. Chaque point a son bouton (`Aim::Kind::Button`, `StartPlatform(id, point)`), sa
  plateforme peinte et son bruit propre (plus fort avec le palier et hors zone sûre). La cabine
  téléphonique reste le moyen de communication à distance sur les grandes cartes.
- **Sauvegarde** (`core/save.hpp`, `core/save.cpp`) : format binaire `MUTESAVE` v2. `SaveMission`
  écrit `MissionSetup`, le résumé de progression et `net::GameSnapshot` encodé ; `ReadSave` valide
  magie, version et bornes ; `LoadMission` reconstruit le niveau par `Reset` puis applique
  l'instantané (`RestoreSnapshot`, qui marque tous les robots comme distants avant de rendre la
  main à l'autorité locale). `Match::Save`, `Match::ResumeSolo`, `Match::ResumeHost`,
  `HostRuntime::SaveSession`/`LoadSession`, `DedicatedServer` (`--save` périodique,
  `--load` au démarrage) et `mute --load` exposent la reprise solo, hôte et serveur dédié.
- **Réseau** : protocole `v11` (`kProtocolVersion = 11`, `kLanApp = "mute/11"`), instantané borné à
  512 objets (`kMaxItemsInSnapshot`). Les nouveaux champs de `MissionState` sont encodés et validés ;
  `ApplyMission` reconstruit la carte côté client lors d'un changement de manche/campagne.
- **Interface** : le salon règle les manches (`rounds`) et affiche le palier de campagne ; le HUD
  montre manche, objectif chiffré, radar et phase lunaire ; le menu de pause propose la sauvegarde
  et le menu principal la reprise.

### Limites de ce lot

- Le dépôt d'entraînement (`MapId::Facility`) garde son plan fixe et son fonctionnement à une
  manche ; les points d'extraction secondaires ne sont générés que sur les bâtiments procéduraux.
- La sauvegarde serveur conserve les identifiants et positions des robots présents au moment de
  l'enregistrement ; un joueur qui se reconnecte reprend la place libre correspondant à son
  identifiant de session. Le trajet en cours n'est pas rejoué : on reprend au salon ou en mission.
- Le radar indique l'objet de valeur le plus proche dans un rayon de 60 m, sans distinction de type
  ni de pièce ; il ne remplace pas les indices sonores.
