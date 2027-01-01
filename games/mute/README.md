# MUTE

Jeu coopératif d'horreur et d'extraction en C++23, inspiré de *R.E.P.O.* (aucun de ses contenus
n'est repris). Des robots de récupération descendent d'un camion dans un bâtiment abandonné,
chargent des objets fragiles et repartent. Il fait noir, et ce qui vit là écoute.

- **Seul, ou de 2 à 8** : héberger, rejoindre, ou serveur dédié. Voix de proximité et radio.
- **Le bruit compte** : pas, chocs, portes, voix du micro. Un seul modèle acoustique sert aux
  créatures, à la jauge à l'écran et au mixage.
- **Quatorze lieux** sur un à plusieurs étages, reconstruits à partir d'une graine : dépôt, centre
  commercial, immeuble, bureaux, musée, centrale électrique, centre de recherche, station d'épuration,
  maison hantée, château médiéval, ferme, université, crypte et asile. Les trois tailles de carte
  (petite, moyenne, grande) changent dimensions, étages, durée et présence de cabines téléphoniques.
- **Dix nouvelles créatures** : squelette, poupée, faucheuse, masse de chair à têtes détachables et
  explosives, banshee, gargouille, goule, spectre, armure animée et rôdeur.
- **Campagne multi-manches** : 5 à 20 manches, 20 objets par manche en moyenne, objectif global de
  80 % des objets, radar après 40 % d'exploration, cartes et menaces qui grandissent, cycles lunaires.
- **Contenu enrichi** : 20 nouveaux objets à récupérer et 40 meubles ou décors uniques répartis par
  carte ; points d'extraction secondaires, dont des zones sûres, sur les cartes étendues.
- **Sauvegarde** : partie solo reprise depuis le menu, session multijoueur sauvegardée par l'hôte ou
  le serveur dédié et rechargée plus tard.

## Lancer

```sh
cpp-maker build release mute
cpp-maker run release mute            # menu principal
```

| Cas | Commande |
|---|---|
| Mission seul, sans menu | `mute --solo --map museum --difficulty calm` |
| Choisir la taille | `--map-size small|medium|large` (ou dans le salon) |
| Choisir les manches et le palier | `--rounds N` (5 à 20, 0 = auto), `--campaign-level N` |
| Reprendre une sauvegarde | `--load FICHIER` (solo, hôte ou serveur dédié selon le fichier) |
| Héberger et jouer | `mute --host --name Alice` |
| Rejoindre | `mute --connect 192.168.1.20:48700 --name Bob` |
| Serveur dédié sans fenêtre | `mute --dedicated --port 48700 --udp-port 48701 --max-players 6 --rotate` |
| Serveur avec sauvegarde automatique | `--save session.mute` à la place de `--rotate`, `--load session.mute` pour reprendre |
| Jouer un mode personnalisé | `mute --solo --difficulty "Mon mode"` |
| Étalonner la difficulté | `mute --simulate 6 --all-maps --difficulty standard` |

`mute --help` donne toutes les options. Le binaire est `build/host/release/bin/mute`, à lancer depuis
la racine du dépôt.

**Partie sur un même réseau.** L'hôte choisit *Héberger une partie* ; sa partie apparaît seule dans
*Rejoindre une partie* chez les autres. Sinon, il donne l'adresse affichée en haut du salon (un bouton
la copie).

**Partie par Internet.** L'hôte ouvre sur sa box les ports TCP 48700 et UDP 48701 (modifiables dans
*Réglages > Réseau*). La découverte automatique utilise l'UDP 48710 et reste locale.

**Serveur dédié.** La mission part quand tous les présents sont prêts ; avec `--rotate`, un autre lieu
est proposé ensuite. Le même serveur se lance depuis le menu *Serveur dédié*.

## Jouer

| Touche | Action |
|---|---|
| `ZQSD` / `WASD` / flèches | marcher |
| `Maj` | courir : entendu de loin |
| `Ctrl` (maintenu), `C` (bascule) | s'accroupir : presque muet, passe sous les tables |
| `Espace` | sauter |
| `E` ou clic gauche | prendre, poser, ouvrir, fermer ; pousser le chariot, y charger, y monter ; maintenir pour dégager des gravats ou redémarrer un équipier |
| `G` ou clic droit | lancer l'objet porté ; tourner d'un quart le meuble que l'on traîne |
| `T` | saisir un meuble pour le déplacer, puis le lâcher ; sur un objet tenu ou visé, quart de tour autour de Y |
| `Maj+T` / `Ctrl+T` | quart de tour autour de X / Z (refusé pour les contenus fragiles : caisse à outils, livre neuf) |
| `F` | lampe |
| `V` | parler (inutile en transmission continue) |
| `R` | radio : toute l'escouade entend, les créatures proches aussi |
| `F3` | caméra : première personne, de dos, de face |
| `Maj+T` / `Ctrl+T` | rotation d'objet selon X / Z (configurable dans *Réglages > Contrôles*) |
| Manette | stick gauche déplacement, stick droit regard, `A` interagir, `B` lancer, `X` lampe, `Y` saisir, `LB/RB` courir/s'accroupir, croix et boutons configurables |
| `Échap` | pause ; en ligne, la mission continue |

Une mission : salon, trajet en camion (26 s, l'hôte peut l'écourter), fouille, quota atteint, départ
quand toute l'escouade debout reste 6 s dans la zone du camion, puis bilan. Un objet cogné perd de la
valeur, un objet brisé ne vaut rien. Seul, un robot à terre dispose de redémarrages de secours selon la
difficulté.

### Le camion

Sa zone est sûre : aucune créature n'y entre ni n'y frappe (réglable, *Camion sûr*). Un robot hors service
qu'on y ramène repart à neuf en 4 s. Un appui bref sur `E` le prend dans les bras ; maintenu 3 s, il redémarre
sur place, à 40 % de sa santé.

### Le chariot et les charges

- Il attend à côté du camion. Derrière lui, `E` le pousse ; sur le côté, `E` charge l'objet porté, reprend un
  objet, ou fait monter dedans. Il roule sans bruit : on n'entend que vos pas, les chocs et les objets qui
  glissent ou tombent.
- Plus il est chargé, plus il faut d'effort pour le mettre en route, plus il tourne lentement et plus il est
  long à arrêter. Si vous vous retournez, il pivote autour de vous : attendez qu'il soit revenu devant vous.
- Les objets posés dans le bac sont en équilibre instable : ils glissent, se cognent, basculent ou passent
  par-dessus bord dans un virage brusque ou une collision. Accroupi, vous le menez en douceur. Un canard en
  plastique résiste à la chute, un vase en porcelaine se fêle ou se brise.
- Son écran affiche la valeur du chargement et son poids. À la limite (150 kg), le poids passe au rouge.
- Deux robots y tiennent, debout ou hors service, à la place d'une partie des objets. Chacun pèse 40 kg.
- Ramené dans la zone du camion, il se vide seul, et les robots hors service à bord redémarrent.
- Un robot soulève 40 kg. Au-delà (le coffre-fort, 70 kg), il faut être plusieurs à prendre l'objet, chacun de
  son côté. Un objet que l'escouade au complet ne pourrait pas soulever est remplacé par un autre de valeur
  voisine : seul, vous n'en trouvez donc aucun de trop lourd.

Les deux limites se règlent dans *Modes de difficulté > Paramètres > Charges*.

### Meubles à portes et matières

- Tout ce qui a des portes ou des tiroirs s'ouvre avec `E` : armoires, casiers, commodes, classeurs, placards,
  réfrigérateurs, vitrines, armoires électriques, baies, distributeurs, meubles télé, bureaux, paillasses et
  établis. Chaque porte et chaque tiroir s'ouvre séparément : c'est celui que vous visez.
- Des objets y sont cachés. Ils ne comptent pas dans le quota demandé : c'est un supplément. Un objet porté se
  range de même dans un compartiment ouvert, s'il y tient.
- Accroupi, on ouvre et on referme presque sans bruit ; en courant, on claque la porte et ce qu'il y a derrière.
- Sortir un objet accroupi est silencieux et sans risque. Debout, il racle : la tôle et le verre résonnent, et
  peuvent l'abîmer.
- Chaque matière (verre, céramique, métal, électronique, bois, plastique, étoffe, béton) a ses propres sons de
  choc, de bris et de glissement, qui dépendent aussi de la surface touchée : du métal traîné sur du métal
  s'entend de très loin.

### Déplacer les meubles

- `T` saisit le meuble devant vous ; vous le poussez en avançant et le tirez en reculant. `G` le tourne d'un
  quart, `T` ou `E` le lâche : il reste où il est. Chaises, chaises roulantes, tables, bureaux, tonneaux,
  caisses, cartons, gravats, armoires, casiers, étagères, lits, canapés… se déplacent. Ce qui est scellé ou trop
  lourd ne bouge pas : placards de cuisine, distributeurs, baies, machines, statues.
- Plus il est lourd, plus il est lent et bruyant. Des roulettes l'allègent et le font presque taire. Accroupi, on
  le traîne plus lentement et moins fort.
- Ce qui est posé dessus ou rangé dedans l'accompagne. Une secousse fait tomber ce qui est posé dessus.
- Un meuble dans la course du battant bloque une porte, pour vous comme pour les créatures. L'écran nomme ce qui
  la bloque. Une créature sans autre chemin cogne contre la porte ou le meuble, mais ne passe pas.
- Zéro à deux portes par bâtiment sont condamnées dès le départ. Il existe toujours un autre chemin, sans gravats
  à dégager, pour aller libérer la porte.

### Se cacher

- Accroupi sous une table, un bureau, un établi ou une étagère de magasin : la cachette suit le meuble.
- Derrière une porte : ouvrez une armoire, un casier, un placard ou le bas d'un réfrigérateur, puis `E` sur
  l'intérieur vide. La porte se referme sur vous et vous voyez par ses fentes. `E` ou `Espace` pour sortir.
- Une créature qui vous a vu entrer vient ouvrir. Si elle vous cherche tout près, elle peut aussi fouiller. La
  lampe, la voix et la radio vous trahissent comme ailleurs.
- Un robot par compartiment, et seulement s'il est vide.

### Nouvelles cartes, tailles et cabines

- **Maison hantée, château médiéval, ferme et université** : chacun possède son thème, ses matières
  et son extérieur nocturne. Le château donne sur des **douves asséchées** accessibles ; la ferme et
  la maison hantée ont un champ d'herbe haute ; l'université réunit plusieurs bâtiments (amphithéâtres,
  bibliothèque, dortoirs) autour d'une pelouse, d'un parking et d'une route.
- **Crypte et asile** : la crypte aligne caveaux, chapelles et galeries funéraires en pierre de taille
  et dalles d'ardoise ; l'asile propose cellules carrelées, dortoirs médicaux, morgue, laboratoires et
  couloirs d'hôpital. Chacun a ses tables de butin, ses décors et ses créatures propres.
- **Taille de carte** : petite (durée normale 20 min, + 5 min en solo), moyenne (40 min, + 10 min),
  grande (1 h 20, + 20 min). Les tailles moyenne et grande ajoutent des étages (variables selon la
  graine) et du butin. Le salon permet de choisir la taille avec la difficulté.
- **Université** : lampadaires extérieurs faibles ou clignotants ; dans une pièce, un **bouton piège**
  déclenche l'**alarme incendie** et les sprinklers pendant 3 minutes. L'alarme s'atténue et se
  déforme progressivement comme un bruiteur 555 que l'on coupe, tout en attirant les créatures.
- **Serpent géant** : nouvelle créature extérieure des lieux ouverts ; il rôde dans le champ, le
  campus ou les douves. Sa masse l'empêche de passer les portes.
- **Cabines téléphoniques** (cartes moyennes et grandes) : on entre et on ferme la porte pour se protéger des
  créatures. À l'intérieur, `T` appelle la cabine suivante, répond ou raccroche. La sonnerie attire
  les créatures ; une fois la ligne ouverte entre deux cabines, les deux joueurs se parlent à
  travers le combiné (voix relayée en canal radio privé entre correspondants).

### Les créatures

| Espèce | Ce qui l'attire | On la reconnaît à | Comment lui échapper |
|---|---|---|---|
| **Listener** | le bruit ; elle est aveugle | claquements de langue, pieds nus qui traînent | ne plus bouger |
| **Moth** | la lumière des lampes | bourdonnement, battements d'ailes | éteindre sa lampe |
| **Watcher** | la vue, de loin | grondement très grave, pas lourds | se cacher derrière ou sous un meuble |
| **Crawler** | le bruit ; rapide, frappe puis s'enfuit | sifflement, griffes | s'éloigner sans courir : les portes ne l'arrêtent pas |
| **Howler** | la vue ; son cri attire les autres | plainte sourde, pas rapides | sortir de sa vue avant le cri |
| **Shade** | la vue, même dans le noir | murmures, étoffe qui traîne | braquer sa lampe sur elle |
| **Serpent géant** | le bruit, la vue et les sonneries | sifflement lourd, frottement écailleux | rester dans les bâtiments ou se réfugier dans une cabine fermée |
| **Squelette** | la vue et le bruit | cliquetis d'os, pas secs | se cacher ou éteindre sa lampe |
| **Poupée** | la vue, même dans le noir | boîte à musique, petits talons de porcelaine | se tenir hors de sa vue ou la surprendre de loin |
| **Faucheuse** | la vue et le bruit | glas, murmure, faux qui s'abat | ne jamais rester à portée de sa faux |
| **Masse de chair** | la vue et le bruit | gargouillis, pas mous et humides | esquiver les têtes détachées : elles filent droit sur vous et éclatent ; une fois ses six têtes parties, la masse s'effondre |
| **Banshee** | la vue et le bruit | lamentation, étoffe portée par le vent | fuir avant son cri qui rameute l'étage |
| **Gargouille** | la vue | pierre qui grince, pas lourds | rester discret : elle dort presque jusqu'au contact |
| **Goule** | le bruit et la vue | cliquetis, course griffue | se taire et couper sa ligne de vue |
| **Spectre** | le bruit et l'obscurité | murmures du vide, souffle presque silencieux | garder ses distances : la lumière ne le chasse pas |
| **Armure animée** | la vue | plaques qui s'entrechoquent, pas métalliques | se cacher derrière un meuble |
| **Rôdeur** | la vue et le bruit | gémissement sourd, pas traînants | marcher sans courir et refermer les portes |
| **Tête détachée** (masse de chair) | file sur le robot le plus proche | glapissement étouffé, bonds visqueux | l'esquiver ou se réfugier au camion avant son éclatement |

### Campagne, manches et radar

- Une mission de campagne demande de récupérer **80 % des objets générés** sur la carte, répartis en
  **5 à 20 manches** (5 petite carte, 8 moyenne, 12 grande par défaut ; le salon et `--rounds`
  permettent de choisir de 5 à 20). Moins de manches signifie moins d'objets sur la carte, donc une
  pression plus forte ; la génération vise une moyenne de **20 objets par manche**.
- Chaque manche réussie se déclenche dès que le total cumulé extrait atteint son seuil chiffré
  (objets et valeur économique). Le compte à rebours est alors **réinitialisé** et la manche
  suivante commence sans retour au camion.
- Après **40 % de la carte explorée**, le prochain objectif de manche atteint débloque un
  **détecteur d'objets** : le HUD indique la distance et la direction de l'objet le plus proche.
- La difficulté progresse à chaque mission réussie (`campaignLevel`) : quotas économiques plus
  élevés, extractions plus bruyantes et charge du chariot réduite, davantage de créatures et de
  poursuites, réactivité et dégâts accrus. Les cartes s'étendent horizontalement et gagnent des
  étages ; chaque palier suit un **cycle lunaire** (nouvelle lune, pleine lune…) qui module la
  pression et s'affiche au HUD.
- Les cartes moyennes et grandes ajoutent des **points d'extraction secondaires** avec leur pupitre
  et leur plateforme. Le premier est une **zone sûre** où les créatures n'entrent pas ; les suivants
  sont exposés et plus bruyants. Les cabines téléphoniques relient les cartes moyennes et grandes.
- Le dépôt (`facility`) reste un terrain d'entraînement à une seule manche ; les treize autres lieux
  participent à la campagne.

### Sauvegarde et reprise

- En pause en solo ou comme hôte, *Sauvegarder la partie* écrit `savegame.mute` (ou
  `$XDG_DATA_HOME/apps-lib/mute/savegame.mute`). Le menu principal propose *Reprendre* dès qu'une
  sauvegarde existe.
- Le serveur dédié accepte `--save FICHIER` : la session est enregistrée automatiquement toutes les
  15 s pendant une mission, et à l'arrêt. `--load FICHIER` la restaure au démarrage.
- Un fichier `MUTESAVE` v2 contient les paramètres de mission, le résumé de progression (manches,
  radar, lune, campagne) et l'instantané complet de la simulation ; la reprise reconstruit le même
  bâtiment à partir de la graine puis restaure les robots, objets et créatures.

### La difficulté

Chaque mode règle à la fois la vitesse des créatures, leur réactivité, leurs trois sens et le bruit des
robots :

| | Calme | Normale | Difficile | Cauchemar |
|---|---|---|---|---|
| Bruit d'un pas, en marchant | 40 dB | 44 dB | 46 dB | 48 dB |
| Vitesse des créatures | 80 % | 90 % | 100 % | 110 % |
| Réactivité | 60 % | 80 % | 100 % | 130 % |
| Sensibilité au son | 50 % | 75 % | 100 % | 125 % |
| Sensibilité à la lumière | 60 % | 80 % | 100 % | 120 % |
| Sensibilité au mouvement | 65 % | 85 % | 100 % | 115 % |
| Créatures au départ, au plus | 1, 2 | 1, 3 | 2, 5 | 3, 6 |
| Missions réussies par des robots joueurs, sur 48 | 48 | 48 | 39 | 19 |

Courir ajoute 12 dB à un pas, s'accroupir en retire 14, et le sol compte (+2 dB sur du carrelage, +4 dans
l'eau, −8 sur de la moquette). À 50 % de sensibilité au son, une créature entend deux fois moins loin.

La dernière ligne vient de `--simulate` : un robot seul, six missions dans chacun des douze lieux. Ces robots
se cachent et contournent, mais ne s'organisent pas et ne parlent pas. Ils servent à comparer les réglages
entre eux, pas à prédire vos chances.

Un *directeur* (`core/director.hpp`) règle la peur plutôt que la seule punition : la tension monte,
culmine, puis les créatures se retirent un moment. Il en envoie une quand tout est silencieux depuis
trop longtemps, lève un siège devant une cachette, et interdit une apparition à moins de 20 m de chemin
d'un robot. Les rondes qu'il ordonne passent à distance de l'escouade (9 à 16 m), jamais droit sur elle.

Entre deux alertes, chaque créature fait sa ronde : elle va à la pièce qu'elle a quittée depuis le plus
longtemps, écoute une à trois secondes, repart, et change d'étage. Si elle rôde près d'un robot qui ne donne plus
signe de vie (ni bruit, ni mouvement, ni lampe, ni voix), elle se lasse en 8 à 14 s, s'en va loin de lui et garde
ses distances pendant 40 s.

### Vos propres modes

*Modes de difficulté*, dans le menu principal ou au salon, liste les modes intégrés et les vôtres. Un mode
intégré ne se modifie pas : copiez-le.

- **Graphiques** : une toile d'araignée pour le robot (vitesse, discrétion, endurance, solidité, force,
  lampe) et une par créature (vitesse, ouïe, lumière, mouvement, réactivité, force). Tirez un sommet, ou
  déplacez le curseur de l'axe ; la valeur réelle (m/s, dB, m) s'affiche à côté.
- **Paramètres** : bruit d'un pas en dB, portée de la voix, et les ratios en pourcentage appliqués à toutes
  les créatures ; nombre et rythme des arrivées, quota, durée, charges d'un robot et du chariot.

Les deux se multiplient : le tracé ambre d'une créature montre ce que les ratios font de son graphique.
Les modes sont enregistrés dans `modes.json`, à côté des réglages. En ligne, celui de l'hôte est envoyé aux
invités, qui n'ont rien à installer.

## Régler le micro

*Réglages > Son et micro* :

1. Choisir le périphérique d'entrée. *Essai du micro* montre le niveau en direct.
2. Se taire. Monter le **seuil** jusqu'à ce que la barre reste sous le trait ambre, bruit de pièce et
   clavier compris.
3. Parler à voix normale. Si la barre ne dépasse pas le trait, monter le **gain**.
4. Activer *S'entendre*, avec un casque, pour vérifier qu'aucun début de mot n'est coupé.

Sous le seuil, rien n'est transmis et les créatures n'entendent rien. Au-dessus, votre niveau réel
devient un bruit dans le jeu : chuchoter est utile. Sans micro, tout le reste fonctionne.

Accessibilité : sous-titres des bruits audibles avec leur direction, arcs sonores renforcés, luminosité,
champ de vision, sensibilité. Interface en français et en anglais (`i18n/*.json`).

## Architecture

```
foundation   core · math · ecs · dataio · jobs · i18n
platform     sdl3 (fenêtre, GPU, audio) · net (session, instantanés, voix, réseau local) · remote (JSON)
engine       physics · audio (acoustique, spatialisation, effets) · generator
graphics     app · ui · remote_ui
────────────────────────────────────────────────────────────────────────────
games/mute   core  ←  net  ←  app
             core  ←  audio, render  ←  app
```

`core` ne connaît ni fenêtre, ni son, ni réseau : c'est elle que testent les tests et que joue le
serveur dédié. `libs/` ne contient rien de propre à MUTE.

| Dossier | Contenu |
|---|---|
| [`core`](include/mute/core) | `MissionSimulation` (entités, physique), règles et modes de difficulté, bâtiments, navigation, créatures, directeur, robots joueurs |
| [`net`](include/mute/net) | `HostRuntime`, `ClientRuntime`, chaîne de la voix |
| [`audio`](include/mute/audio) | banque de sons synthétisés, moteur sonore, micro, sons du monde |
| [`render`](include/mute/render) | modèles, textures peintes par calcul, squelettes, vue du monde, cabine du camion |
| [`app`](include/mute/app) | partie (`Match`), écrans, HUD, application, serveur dédié |

### Contrats

**Simulation** (`core/world.hpp`), autoritaire chez l'hôte, prédictive chez un client :

```cpp
MissionSimulation sim;
sim.Reset(setup, GameMode::Host);      // lieu + graine + difficulté : même bâtiment partout
sim.AddPlayer(id, name);
sim.BeginTransit();                    // BeginMission() quand le trajet s'achève
sim.SetPlayerInput(id, input);         // intentions seulement : jamais une position
sim.SetPlayerVoice(id, db, active);
sim.Step(kSimDt);                      // 60 Hz
for (const SimEvent &e : sim.TakeEvents()) …   // sons, sous-titres, messages
```

**Partie** (`app/match.hpp`) : une seule interface pour solo, hôte et client. L'application n'a pas à
savoir où tourne la simulation.

```cpp
auto match = Match::Host(options);     // ou Solo, Connect
match->Update(nowMs, dt);
match->SetInput(input);  match->SendVoice(packet);
match->Sim();                          // lecture seule, pour l'image et le son
```

**Écrans** (`app/screens.hpp`) : `BuildScreen(shell)` décrit l'état avec le constructeur statique de
`graphics.ui` ; un clic dépose une `Command`, exécutée entre deux images. Chaque écran se teste donc
avec un `Shell` rempli à la main.

**Bruit** (`audio::AcousticField`) : une source a une position, un niveau en dB à 1 m et une durée.
`QueryOcclusion` ajoute distance et murs.

### Réseau

| Canal | Contenu |
|---|---|
| TCP | arrivée, liste des joueurs, prêt, mission, trajet, messages, entrées des clients, instantané de réparation, bilan |
| UDP | instantanés de l'hôte (20 Hz, fragments de 1 100 octets), voix |
| UDP 48710 | annonces des parties sur le réseau local, une par seconde |

Un client prédit son propre robot et se corrige à chaque instantané. Les données reçues sont toutes
bornées et validées avant usage. La voix part par trames de 20 ms à 16 kHz, en ADPCM (64 kbit/s) ou
sans compression (256 kbit/s), avec tampon de gigue et masquage des pertes. L'hôte ne la relaie qu'aux
joueurs à portée, ou à tous par radio.

### Mixage

`WorldAudio` traduit les évènements de la simulation en sons placés : le niveau en dB donne le volume, resserré
et plafonné pour le casque. Le champ `PlayOptions::reverb` est le niveau de la queue en proportion du son
direct (0,25 : 12 dB dessous). Elle dure de 0,6 s dans un placard à 1,4 s dans un hall. Les pas dans l'eau et
les gouttes ont leur propre atténuation : faits de bruit, ils sonnent plus fort à crête égale.

## Contenus

Tout est produit dans le dépôt, en pilotant ses deux éditeurs par [`pilot`](../../apps/pilot).

| Quoi | Outil | Script | Résultat |
|---|---|---|---|
| Structures, mobilier, objets, créatures, camion, chariot | Sandbox | `tools/make_{structures,props,loot,characters,vehicle,cart}.py` | `assets/models` |
| Nouveaux meubles et objets (armoire/caisse, TV, combiné, chaise, livres, médias) | Sandbox | `tools/make_props.py`, `tools/make_loot.py` | `assets/models/props.*`, `loot.*` |
| 20 objets à récupérer et 40 meubles/décors uniques | Sandbox | `tools/make_props.py`, `tools/make_loot.py` | `assets/models/props.*`, `loot.*` |
| Tables de butin contextuel par lieu | JSON | `assets/world/loot/*.json` | butin des compartiments |
| Ambiances, musiques, jingles | DAW | `tools/make_music.py [nom]` | `assets/music` |

Les projets d'origine sont dans `assets/projects`. Les bruitages (pas, portes, chocs, voix des
créatures) sont synthétisés au démarrage par `audio/sound_bank.cpp`.

| Musique | Moment | Durée | Tempo |
|---|---|---|---|
| `theme` | menu principal | 2 min 13 | 72 |
| `lobby` | salon, en attendant les joueurs | 2 min 10 | 74 |
| `transit` | trajet en camion | 2 min | 64 |

Les trois partagent un motif de quatre notes. `sting_join` signale une arrivée au salon et
`sting_launch` le départ.

## Piloter le jeu

`mute --remote` (ou `pilot launch mute`) accepte des requêtes JSON, utiles pour les captures et les
vérifications. Les menus se pilotent par `ui.*` ; `game.drive` tient les commandes du robot. En solo,
`scenario.place`, `scenario.monster`, `scenario.furniture`, `scenario.door`, `scenario.cart` et `scenario.mate` mettent une scène en place. Dans `game.drive`, la touche `move` saisit un meuble. Dans ce mode la souris n'est jamais
capturée.

## Tests

```sh
cpp-maker test mute                    # règles, bâtiments, réseau, voix, sons, écrans, traductions
cpp-maker test platform.net engine.physics engine.audio graphics.ui
```

`Runtime` et `Match` ouvrent de vraies connexions locales. `Interface` monte chaque écran en deux
langues et deux tailles et refuse tout texte coupé, hors de l'écran ou non traduit.

## Commandes et manette

*Réglages > Contrôles* permet de choisir la disposition **AZERTY/QWERTY**, d'assigner une touche
par action pour les gestes **simple, double et long**, et de configurer visuellement une manette :
schéma interactif à partir des images SDL (face avant/arrière), liste de tous les boutons,
directions de sticks et gâchettes à parcourir un par un, mode **Affectation** pour associer
chaque élément à une action et à un geste, écoute d'un bouton physique, assistant
**Redéfinir tous les boutons** inspiré de testcontroller (parcourt les 30 éléments SDL et
demande un par un le bouton/axe à presser, met à jour le mapping SDL de la manette et le
sauvegarde dans `gamepads.json`, navigation du menu à la manette suspendue pendant la
capture), zone morte et sensibilité. Les profils de manette sont enregistrés par référence **GUID** dans le fichier
partagé `~/.local/share/apps-lib/gamepads.json`, commun à toutes les applications apps-lib.
Les menus se parcourent aussi à la croix/au stick et se valident avec `A` ; `B`/Retour revient
en arrière. Voir [`docs/commandes_manette.md`](docs/commandes_manette.md).

## Nouveaux systèmes

Les outils peuvent être reposés dans une **armoire à outils** (4 casiers ciblables au viseur :
pointeur sur un casier = dépôt dans ce casier, pointeur sur la porte = ouvrir/fermer sans déposer)
et une **caisse portative** (6 emplacements, menu `E`, couvercle animé à l'ouverture/fermeture).
L'outil en main est distinct des quatre emplacements 1 à 4 : les touches 1 à 4 prennent l'outil du
slot sélectionné et rangent celui qui était en main dans un slot disponible, ou rangent l'outil en
main dans le slot vide sélectionné. Les meubles génèrent un butin contextuel par niveau
(`assets/world/loot/*.json`) : livres neufs/abîmés, cassettes, DVD, disques, box TV, lecteurs,
combiné filaire. Les livres neufs s'abîment au choc violent ; un livre abîmé se déchire en papier
en maintenant `E`. Une télévision indépendante se pose sur son meuble TV, se débranche et
bourdonne une fois branchée. Une chaise roulante (90 kg max, forme compatible) transporte un objet
et bascule dans les escaliers au-delà de 30°. Le chariot conserve des slots physiques indépendants
et l'orientation complète de chaque objet. Voir [`docs/nouveaux_systemes.md`](docs/nouveaux_systemes.md)
pour l'architecture, le réseau, la calibration et les limites.

## Limites et hypothèses

- Les sons et les musiques ont été contrôlés par la mesure (niveaux, saturation, raccords de boucle),
  jamais à l'oreille. Le mixage reste à juger en jouant.
- Les parties réseau ont été essayées sur une seule machine, pas à travers Internet.
- Les manettes n’ont pas été essayées avec un matériel physique dans cet environnement : la couche de saisie et les tests sont simulés ; la vibration dépend du pilote.
- La voix n'utilise pas Opus : à qualité égale, elle demande plus de débit.
- Aucun chiffrement ni compte : n'ouvrez vos ports qu'à des gens que vous connaissez.
- Le bâtiment se construit pendant un fondu au noir ; sur une machine lente, ce noir dure plus longtemps.
- Les objets ne basculent pas : la physique garde les corps droits et ne tourne que leur orientation.