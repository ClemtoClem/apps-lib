Idées d'ajout :

[ ] Ajouter des détecteurs de présence qui allument les lumières d’une pièce lorsqu’une entité (robot ou créature) y est détectée.

[-] Permettre la réparation de systèmes hydrauliques, électriques ou électroniques à l’aide d’objets récupérés et d’outils trouvés dans des casiers métalliques situés au sein de la zone sécurisée. (Les robots peuvent transporter jusqu’à 4 outils sur eux et les transmettre à d’autres joueurs ; les joueurs peuvent également déposer les outils qu’ils utilisent. Si un robot est heurté par un autre joueur, un objet ou une créature, il risque de faire tomber un outil, qui peut alors rouler — en émettant un bruit lors de sa chute.) Exemples :
- Réactiver un ascenseur pour atteindre un étage autrement inaccessible.
- Réparer un système hydraulique afin de vider l’eau accumulée dans une pièce, permettant ainsi d’accéder à cette zone, puis à d’autres parties de la carte auparavant inaccessibles.

Les boites à outils que l'on trouve peuvent permettre de trouver et stocker des ouitls. Une boites à outils peut trasporter jusqu'à 20 outils, mais son poids augmente plus elle contient d'outils. Comme les boites à outils peuvent aussi être vendues, créer un zone explicite comme une plaforme avec une animation pour réccupérer les objets du chariot et un bouton pour activer cette récuppération. Tout les objets qui ne sont pas sur cette plateforme ne seront pas vendus.

Créer une nouvelle catégorie d'objets : **`ToolKind`** (ou enrichir `ItemKind`), avec des propriétés spécifiques :

- **Type** : `Wrench` (clé), `Screwdriver` (tournevis), `Fuse` (fusible), `Wire` (fil), `ValveKey` (clé de vanne), `Multimeter` (multimètre), `Plunger` (ventouse), etc.
- **Encombrement** : 1 emplacement par outil (le robot peut en porter jusqu'à 4).
- **Durabilité** (optionnelle) : chaque utilisation consomme 1 point ; à 0, l'outil devient inutilisable (ou doit être réparé).
- **Affichage** : icône dans le HUD (via `graphics.ui`), nom et état.

**Stockage par le robot** : ajouter un champ `std::array<ToolSlot, 4> tools` dans `PlayerC`. Les outils ne sont pas des objets physiques lourds ; ils sont « rangés » et n'affectent pas la vitesse. Un appui sur une touche (par exemple `1`–`4`) permet de sélectionner l'outil actif.

**Dépôt et transmission** : un outil peut être déposé au sol (touche dédiée) et pris par un autre joueur avec `E`, exactement comme un objet normal. Il peut aussi être « donné » directement à un coéquipier à proximité (appui maintenu sur `E` en visant un allié).

**Chute en cas de heurt** : si le robot est percuté (par un autre robot, un objet lancé ou une créature), appliquer un **jet de sauvegarde** basé sur l'impulsion du choc. En cas d'échec, un outil aléatoire tombe au sol avec une petite vélocité, déclenchant un événement sonore (`SimEvent::Type::Drop` avec un niveau dB proportionnel au matériau de l'outil). L'outil peut rouler un peu avant de s'arrêter, comme le prévoit votre idée.

Casiers métalliques et génération d'outils

- Les `Locker` existants sont déjà des compartiments ouvrables. Les placer dans la **zone sécurisée du camion** (le `Truck` est déjà un prop) et y pré-générer 2 à 4 outils au début de la mission, selon la difficulté et le nombre de joueurs.
- L'ouverture du casier suit la logique existante (`E` pour ouvrir le compartiment).
- Pour éviter la frustration, garantir que chaque type d'outil nécessaire à une réparation est disponible en au moins un exemplaire dans la zone sécurisée (ou dans des casiers disséminés).

Systèmes réparables et effets

Transformer certains `PropKind` en **« systèmes réparables »** avec une structure de données dédiée (`RepairableSystem`) :

| Champ | Description |
|---|---|
| `systemType` | `Hydraulic`, `Electrical`, `Electronic` |
| `requiredTools` | Liste d'outils requis (ex. `ValveKey` + `Wrench` pour l'hydraulique ; `Screwdriver` + `Fuse` pour l'électrique ; `Multimeter` + `Wire` pour l'électronique) |
| `repairDuration` | Durée de l'interaction prolongée (ex. 3–5 s) |
| `effect` | Effet à déclencher : `OpenElevator`, `DrainWater`, `UnlockDoor`, `RestorePower`… |
| `noiseLevel` | Bruit émis pendant la réparation (pour attirer les créatures) |

**Interaction** : lorsque le joueur vise le système avec l'outil requis sélectionné et maintient `E`, une barre de progression s'affiche. À la fin, l'effet est appliqué et un `SimEvent::Type::Repair` est émis.

**Effets concrets** :

- **Ascenseur** : le système réparé active un `Elevator` (entité cinématique) qui se déplace entre les étages. Cela peut être implémenté en modifiant la position de la plateforme et en mettant à jour la navigation (`nav`).
- **Vidange d'eau** : une `WaterVolume` (volume d'eau) est supprimée ou abaissée, ce qui libère le passage. Cela peut être un simple changement d'état dans le niveau (`level`) et une mise à jour des collisions.
- **Déverrouillage de porte** : un `Door` passe de `locked` à `unlocked`.

Équilibrage et considérations de gameplay

- **Limite de 4 outils** : cela force des choix et de la coordination (un joueur peut être le « technicien » qui porte les outils, mais il devient vulnérable aux chutes).
- **Usure** : chaque réparation consomme l'outil (ou le dégrade). Les outils deviennent des ressources rares, ce qui incite à l'exploration.
- **Bruit** : réparer un système émet du bruit (cliquetis, grincements), ce qui peut attirer les créatures — un risque à gérer.
- **Chute d'outil** : le bruit de la chute peut alerter les créatures, créant un moment de tension.
- **Dépendances** : certains systèmes peuvent nécessiter une séquence (réparer l'électrique pour alimenter la pompe hydraulique, puis réparer la pompe pour vider l'eau). Cela crée des puzzles coopératifs.
- **Multijoueur** : la transmission d'outils encourage la communication et la coordination. Le serveur autoritaire doit valider les réparations pour éviter les triches.

- **Usine (centrale électrique)** : un `ElectricCabinet` (armoire électrique) est en panne. Il faut un `Screwdriver` et un `Fuse` pour le réparer. Une fois réparé, l'ascenseur de service s'active, permettant d'accéder au sous-sol.
- **Station d'épuration** : un `Pump` (pompe) est bloqué. Il faut une `ValveKey` et une `Wrench`. La réparation déclenche la vidange d'une pièce inondée, ouvrant l'accès à une zone contenant des objets de valeur.
- **Centre de recherche** : un `ServerRack` (baie serveur) nécessite un `Multimeter` et un `Wire` pour être réparé, ce qui déverrouille une porte de sécurité.

1. Un **inventaire d'outils** par joueur (max 4) avec dépôt, transmission et chute.
2. Des **casiers** dans la zone sécurisée générant les outils.
3. Des **systèmes réparables** parmi les props existants (`Generator`, `Pump`, etc.) avec des prérequis d'outils et des effets de déblocage.
4. La **synchronisation réseau** de ces nouveaux états.

Cette mécanique renforce la coopération, le risque lié au bruit et l'exploration, tout en restant fidèle à l'esprit de MUTE (horreur, discrétion, extraction).

[ ] ## 1. Système d'outils et de réparation (rappel et extensions)

### 1.1 Inventaire d'outils (existant à consolider)
- **Capacité** : 4 emplacements par robot (`std::array<ToolSlot, 4>` dans `PlayerC`).
- **Actions** : sélection (touches `1`–`4`), dépôt au sol, transmission directe à un coéquipier (`E` maintenu en visant un allié).
- **Chute** : en cas de heurt, jet de sauvegarde → un outil tombe, roule, et émet un bruit proportionnel au matériau (`SimEvent::Drop` avec niveau dB).

### 1.2 **Nouveau : Armoire à outils et repose d'outils**
- **Asset `ToolCabinet`** : placard mural ou armoire sur pied, avec des **emplacements dédiés** (sockets `sock_tool_slot_0..3`).
- **Interaction** : viser l'armoire avec un outil sélectionné et maintenir `E` → l'outil est **reposé** dans le premier emplacement libre. Un `SimEvent::ToolStored` est émis (bruit faible, métallique).
- **UI** : l'armoire expose un **panneau de contenu** (via `graphics.ui`) affichant les outils rangés (icône + nom + état d'usure). Le panneau s'ouvre avec `E` lorsque l'armoire est vide de main.
- **Synchronisation réseau** : l'état des emplacements est répliqué (TCP fiable, car critique pour l'inventaire).

### 1.3 **Nouveau : Menu de la caisse à outils**
- **Asset `ToolChest`** (caisse à outils portative) : peut contenir jusqu'à 6 outils.
- **Interaction** : `E` ouvre un **menu de type inventaire** (réutiliser les widgets `graphics.ui` existants) listant tous les outils présents (nom, icône, durabilité, type).
- **Sélection** : cliquer sur un outil le **prend** (si le robot a un emplacement libre) ; un second clic (ou clic droit) le **repose** dans la caisse.
- **Bruit** : l'ouverture/fermeture de la caisse émet un son métallique court ; **tourner** la caisse (voir §4) produit un **cliquetis** (outils qui s'entrechoquent), utilisable par les créatures.

---

## 2. **Nouveau : Génération procédurale d’objets dans les meubles**

### 2.1 Système de « loot contextuel »
- **Composant `ContainerC`** (déjà présent pour les casiers, à généraliser) : chaque meuble (tiroir, armoire, étagère, table de chevet, table de réunion, meuble TV) reçoit à la génération du niveau une **liste d’items** tirée aléatoirement.
- **Tables de butin par type de meuble** :
  - **Tiroirs de bureau** : fournitures, câbles, outils légers (tournevis, pinces), papiers, **cassettes audio**, **boîtiers DVD**.
  - **Armoires de bureau** : dossiers, **disques de stockage**, **lecteurs DVD**, **box TV**, livres, parfois un outil.
  - **Étagères de bibliothèque** : **livres non abîmés** (voir §3), magazines, classeurs.
  - **Meubles TV** : **télévision** (voir §4), **box TV**, **lecteur DVD**, cassettes, DVD.
  - **Tables de réunion** : **combiné filaire** (voir §5), stylos, blocs-notes, tasses.
- **Probabilités** : configurables par zone (entrepôt → outils, laboratoire → électronique, bibliothèque → livres). Utiliser `foundation.math` (RNG) et un fichier de configuration JSON par niveau.
- **Synchronisation** : le serveur autoritaire génère les contenus et les réplique aux clients (snapshot initial + événements de prise/dépôt).

### 2.2 **Nouveau : Objets ajoutés au catalogue**
Ajouter au registre d’items (`ItemKind` ou `ToolKind` étendu) :
- **Cassette audio** (matériau `plastic`, valeur faible, peut être lue dans un lecteur).
- **Boîtier DVD** (matériau `plastic`, valeur faible).
- **Disque de stockage** (matériau `electronics`, valeur moyenne, fragile).
- **Box TV** (matériau `electronics`, valeur moyenne, émet une lumière/faible bruit si branchée).
- **Lecteur DVD** (matériau `electronics`, valeur moyenne, peut contenir un DVD).
- **Livre non abîmé** (matériau `paper`, valeur moyenne, **ne doit pas être endommagé** pour être revendable — voir §3).
- **Combiné filaire** (matériau `plastic` + `electronics`, valeur faible, émet une tonalité courte si décroché).

---

## 3. **Nouveau : Livres non abîmés dans les bibliothèques**

- **Asset `BookPristine`** : livre à couverture rigide, état « neuf » (pas de pages déchirées, pas de taches).
- **Règle de génération** : dans les bibliothèques et étagères, un **pourcentage configurable** (ex. 30 %) des livres générés sont `BookPristine` ; les autres sont des livres abîmés (valeur nulle ou très faible, matériau `paper` dégradé).
- **Condition de valeur** : `BookPristine` conserve sa valeur tant qu’il **n’est pas soumis à un choc violent** (chute > seuil, impact avec force > X). Un livre abîmé perd sa valeur (devient `BookDamaged`).
- **Interaction** : les livres sont **ramassables** comme tout objet ; les livres abîmés peuvent être **déchirés** (action `E` maintenu) pour produire du **papier** (craft/objet de moindre valeur, mais silencieux).

---

## 4. **Nouveau : Meuble TV et télévision indépendante**

### 4.1 Asset `TVStand` (meuble TV)
- **Meuble** : structure basse avec **étagère** (contenant box TV, lecteur DVD, cassettes) et un **plateau supérieur** où repose la télévision.
- **Sockets** : `sock_tv_top` (emplacement de la TV), `sock_shelf_0..2` (étagère), `sock_cable` (arrière pour le branchement).

### 4.2 Asset `Television` (télévision)
- **Entité indépendante** : la TV est un **objet physique distinct** posé sur le meuble via `sock_tv_top` (contrainte d’attache).
- **Détachement** : le joueur peut **saisir la TV** avec `E` (comme tout objet) ; la contrainte est rompue et la TV devient un **corps physique libre** (masse, points de collision, matériau `electronics`).
- **Propriétés** : masse moyenne (ex. 8 kg), fragile (`hp` bas), émet un bruit **électrique** si allumée, peut être **débranchée** (action sur `sock_cable`).
- **Contenu du meuble** : l’étagère du `TVStand` utilise la **table de butin « meuble TV »** (§2.1) pour générer box TV, lecteur DVD, cassettes.

---

## 5. **Nouveau : Combiné filaire sur les tables de réunion**

- **Asset `ConferenceTable`** : table de réunion avec une **zone de pose** (`sock_phone`) au centre.
- **Génération aléatoire** : à la création du niveau, une probabilité (ex. 40 %) place un **`CordedPhone`** (combiné filaire) sur la table.
- **Asset `CordedPhone`** : base + combiné attaché par un **câble** (contrainte de distance).
- **Interaction** :
  - **Décrocher** (`E` sur le combiné) : le combiné se détache de la base, le câble reste attaché à la base (contrainte de longueur maximale). Émet une **tonalité** courte.
  - **Raccrocher** : le combiné retourne sur la base.
  - **Emporter** : la base peut être **ramassée** (avec le combiné attaché) ; l’ensemble devient un objet physique unique.
- **Bruit** : la tonalité et le **raccrochage** émettent des sons discrets mais audibles par les créatures à proximité.

---

## 6. **Nouveau : Chaise roulante comme moyen de transport**

### 6.1 Asset `Wheelchair`
- **Physique** : corps rigide avec **4 roues** (friction, rotation), **dossier**, **assise**, **accoudoirs**, **repose-pieds**.
- **Capacité de charge** : **90 kg maximum** (attribut `maxLoad`).
- **Condition de pose** : un objet ne peut être **posé sur l’assise** que si sa **forme** est compatible :
  - **Boîte englobante** (AABB) de l’objet ≤ dimensions de l’assise (largeur × profondeur).
  - **Centre de gravité** de l’objet doit se projeter **dans** l’assise.
  - Les objets **trop grands**, **trop hauts** ou **de forme irrégulière** (ex. échelle, planche longue) sont **refusés** (message HUD : « Forme incompatible »).
- **Interaction** : `E` sur la chaise → **pose** de l’objet tenu (si compatible et < 90 kg). `E` sur l’objet posé → **reprise**.
- **Physique en mouvement** : la chaise + son chargement forment un **ensemble** (contrainte d’attache) ; le joueur peut **pousser** la chaise (force appliquée) ou la **tirer** (si équipé d’une corde/attache).
- **Escaliers** : si la chaise est poussée dans une **pente** ou des **escaliers** (détection par raycast vers le bas), elle **bascule** et **tombe** (physique libre, objets éjectés, bruit fort). Implémenter un **seuil d’inclinaison** (ex. > 30°) déclenchant la chute.

---

## 7. **Nouveau : Correction de la physique du chariot (objets indépendants)**

### 7.1 Problème actuel
Le chariot (`Cart`) utilise probablement un **conteneur unique** ou une **contrainte rigide** qui fusionne les objets posés, provoquant des disparitions ou des positions non conservées.

### 7.2 Solution : « slots physiques indépendants »
- **Composant `CartC`** : contient un **tableau de slots** (`std::array<CartSlot, N>`), chaque slot ayant :
  - une **position locale** (relative au chariot),
  - une **orientation locale** (quaternion),
  - un **`EntityId`** optionnel (l’objet actuellement posé).
- **Pose d’un objet** :
  1. Le joueur dépose l’objet (relâche `E`) **au-dessus** du chariot.
  2. Un **raycast** depuis l’objet vers le bas détecte le **slot le plus proche** (distance < seuil).
  3. L’objet est **attaché** au slot via une **contrainte de position/orientation** (pas de fusion ECS), **mais** reste une **entité indépendante** avec son propre corps physique (masse, collisions).
  4. **Conservation de l’orientation** : l’objet est placé **exactement** comme le joueur l’a orienté (utilisation du quaternion de l’objet au moment du dépôt).
- **Stabilité** : les objets dans les slots **ne collisionnent pas entre eux** (filtrage de collision par groupe), mais **collisionnent** avec le décor et le chariot.
- **Retrait** : `E` sur un objet du chariot le **détache** (redevient libre) ; le slot est libéré.
- **Synchronisation réseau** : le serveur réplique l’état des slots (index, `EntityId`, position/orientation locales) ; les clients appliquent les contraintes localement pour un rendu fluide.

---

## 8. **Nouveau : Rotation manuelle des objets (T / Shift+T / Ctrl+T)**

### 8.1 Commandes
- **`T`** : rotation de **+90° autour de l’axe Y** (lacet, vue de dessus).
- **`Shift + T`** : rotation de **+90° autour de l’axe X** (tangage, bascule avant/arrière).
- **`Ctrl + T`** : rotation de **+90° autour de l’axe Z** (roulis, bascule latérale).
- **Appui maintenu** : rotation **continue** (vitesse angulaire constante) tant que la touche est enfoncée ; relâcher **arrête** la rotation.
- **Portée** : l’objet **tenu** (dans les mains) ou **visé** (si un mode « rotation à distance » est activé via un modificateur) est tourné.

### 8.2 Contraintes de rotation
- **Objets « non retournables »** : certains objets ont un attribut `rotatable = false` sur un ou plusieurs axes (ex. **caisse à outils** : ne peut pas être **retournée** (X/Z) car les outils s’en échapperaient ; **livre pristine** : ne peut pas être **retourné** (X/Z) pour ne pas **abîmer** le contenu).
  - Si le joueur tente une rotation interdite, **l’objet ne tourne pas** et un **message HUD** explique pourquoi (« Contenu fragile — rotation limitée »).
- **Bruit de rotation** : les objets **bruyants** (caisse à outils, armoire à outils, objets métalliques contenant d’autres objets) émettent un **son de cliquetis** à chaque pas de rotation (90°). Le niveau dB dépend du matériau et du contenu (`ToolChest` → bruit métallique modéré ; `ToolCabinet` → bruit plus fort si des outils sont à l’intérieur).

### 8.3 Implémentation
- **Système de rotation** : dans `world_players.cpp`, ajouter un **état de rotation** (`RotationState`) avec l’axe actif et la vitesse.
- **Application** : modifier le **quaternion** de l’objet tenu (ou de la contrainte de slot si l’objet est dans un chariot) à chaque frame.
- **Collision** : après rotation, vérifier les **collisions** avec le décor ; si l’objet tourné **pénètre** un mur, **annuler** la rotation (ou repousser l’objet).
- **Synchronisation** : envoyer les **quaternions** mis à jour dans les snapshots réseau (UDP pour la fluidité, avec interpolation côté client).

---

## 9. Intégration réseau et persistance

- **États critiques (TCP)** : contenu des armoires à outils, caisse à outils, états des slots de chariot, rotation des objets **non retournables**, valeur des livres `BookPristine`.
- **Snapshots rapides (UDP)** : positions/orientations des objets en mouvement, rotations en cours, chutes d’outils.
- **Autorité serveur** : toutes les actions de **prise/dépôt/repose/rotation** sont validées par le serveur ; les clients anticipent localement (prédiction) et corrigent en cas de rejet.

---

## 10. Tests et validation (`cpp-maker test`)

Ajouter des tests unitaires et d’intégration pour :
- **Génération de butin** : vérifier que chaque type de meuble produit des items de sa table, avec les bonnes probabilités (tests statistiques sur 1000 générations).
- **Chaise roulante** : tests de compatibilité de forme (AABB, centre de gravité), limite de 90 kg, bascule dans les escaliers.
- **Chariot** : pose de 3 objets, vérification qu’ils restent **entités indépendantes** et conservent leur orientation ; retrait et re-pose.
- **Rotation** : tests des commandes `T`/`Shift+T`/`Ctrl+T`, refus de rotation pour `ToolChest`/`BookPristine`, émission de bruit.
- **Réseau** : scénario client/serveur avec pose d’outil dans l’armoire, rotation d’objet, chute d’outil ; vérification de la convergence des états.

---

## 11. Livrables attendus

1. **Plan d’architecture** : nouveaux composants (`ContainerC` étendu, `CartC`, `RotationState`), tables de butin JSON, contrats réseau pour les nouveaux événements.
2. **Code C++23** : modifications dans `mute/core/props`, `world_players`, `world_containers`, `world_physics`, `mute/render` (HUD/panneaux), `mute/audio` (sons de rotation/outils), `mute/net` (synchronisation).
3. **Assets 3D** (à créer dans `sandbox`) : `ToolCabinet`, `ToolChest`, `TVStand`, `Television`, `ConferenceTable`, `CordedPhone`, `Wheelchair`, `BookPristine`, `Cassette`, `DVDBundle`, `StorageDisk`, `TVBox`, `DVDPlayer`.
4. **Tests** : suites `cpp-maker test` pour les points du §10.
5. **Guide d’exécution** : commandes de build, lancement serveur + clients, calibration des probabilités de butin, limitations connues (ex. compatibilité de forme de la chaise roulante).

[ok] Mettre à jour les modèles 3D de l’environnement afin que tout élément doté de portes — comme des meubles, des casiers, des commodes ou des armoires électriques — puisse être ouvert. Des objets peuvent y être dissimulés.

[ok] Ajuster la physique du chariot : plus il est chargé, plus il demande d’efforts pour être mis en mouvement et plus il devient difficile à arrêter. Les objets placés dans le chariot sont en équilibre instable et peuvent bouger ou tomber. Les collisions et la chute d’objets génèrent des sons. Selon la nature de l’objet, une chute peut entraîner une perte de valeur ou une casse (par exemple, un canard en plastique restera intact, tandis qu’un vase en porcelaine se brisera sous l’effet d’un choc violent). Le son produit lorsqu’un objet est posé au sol — ou glissé sur une surface — varie en fonction du matériau de l’objet lui-même et de celui de la surface avec laquelle il entre en contact. Retirer un objet d’un casier métallique peut générer du bruit si l’action n’est pas effectuée avec précaution, et risque même d’endommager l’objet. Faire glisser un objet métallique sur une surface métallique produit un bruit important. Créer des effets sonores (SFX) spécifiques pour chaque type de matériau.

[ ] Ajouter des cabines téléphonique qui permettent d'appeler une autre cabine téléphonique positionnée sur la map afin de pouvoir communiquer avec un autre joueur sur des map qui sont trop grande.
La sonnerie du téléphone peut attirer les créatures. Les cabines téléphonique ont une porte qui ce ferme, ce qui permet de ce protéger des créatures.

[ ] Le réseau filaire des cabines peut-être défectueux, avec des outils il est possible de réparer un boitier relais qui relie les cabines téléphonique.

[ ] Choisir la taille de la map: Petite (taille actuelle) (durée de jeu: 20 min + 5 min en solo en mode normal), Moyenne (durée de jeu: 40 min + 10 min en solo en mode normal), Grande (durée de jeu: 1h20 + 20 min en solo en mode normal). Le nombre d'étages peut varier aléatoirement en fonction de la taille de la map.

[ ] Customiser son robot (couleur du capot, modif, couleur de la lumière)

[ ] Créez 20 nouveaux objets à récupérer ainsi que 40 meubles ou éléments décoratifs uniques pour chaque carte, afin de renforcer l'immersion. Affinez le système de mission du jeu, dont l'objectif consiste à récupérer au moins 80 % des objets présents sur une carte au fil de plusieurs manches (entre 5 et 20, selon les paramètres ; moins il y a de manches, moins il y a d'objets sur la carte, ce qui accroît la difficulté). Chaque manche est considérée comme réussie une fois qu'un objectif chiffré spécifique est atteint. Ces objectifs sont calculés en fonction des objets générés sur la carte, avec une moyenne de 20 objets par manche. Une fois 40 % de la carte explorée, un détecteur d'objets (type radar) est obtenu lors de la collecte réussie suivante. La difficulté ne repose pas sur un simple choix entre « Facile » et « Difficile » ; elle progresse au fil de chaque mission à partir du niveau de difficulté de la première mission, intégrant des quotas économiques, des contraintes logistiques liées à l'extraction, des cartes plus vastes et une densité accrue de menaces. À mesure que les missions sont accomplies, les cartes s'étendent, tant horizontalement que verticalement. Pour éviter que le jeu ne devienne impossible, le compte à rebours est réinitialisé à chaque manche réussie (c'est-à-dire lorsque le total cumulé atteint ou dépasse le seuil requis). Les cartes plus grandes proposent davantage de points d'extraction, dont certains peuvent se situer au sein de « zones sûres » et des téléphones qui permettent de communiquer d'un point à l'autre de la map. Concrètement, cela oblige les joueurs à parcourir davantage de zones, à gérer plus d'allers-retours et à faire face au bruit généré durant les extractions — ce qui attire les créatures à proximité. Cartes, modificateurs et monstres : la disposition et l'échelle évoluent ; les cartes deviennent de plus en plus complexes et étendues au fil de la partie, prolongeant ainsi les périodes d'exposition au danger. Rotation des menaces : le jeu passe de rencontres relativement prévisibles — impliquant des combinaisons de monstres simples — à des scénarios caractérisés par des comportements plus punitifs (tels que des poursuites, des embuscades, ou des dégâts directs et de zone). Étapes clés et événements : selon la version du jeu ou la mise à jour, atteindre des paliers avancés entraîne des changements dans l'atmosphère ou le niveau de pression, comme l'introduction de cycles lunaires. Ajoute aussi la possibilité de sauvegarder une partie solo ou sauvegarder une session multi-joueur par le serveur afin de pouvoir la continuer une autre fois.

[ ] Pouvoir ajouter des fonctionnalité hadware au robot d'un autre joueur, en l'ouvrant de l'arrière et en mettant à jour son firmware à partir d'un motieur que l'on branchérait et de cassette que l'on brancherait à ce moniteur qui contiendrait un programme spécifique. Ou ajouter des modules électronique dans le robot d'un autre joueur en l'ajoutant, et le connectant.