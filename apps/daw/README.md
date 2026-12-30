# daw

Station de travail audio : on compose des motifs, on les arrange sur une ligne de temps, on
automatise les réglages, on mixe et on exporte. L'organisation du travail s'inspire de LMMS ; le
code est original et ne reprend rien de ses sources.

- [Construire et lancer](#construire-et-lancer)
- [Prise en main](#prise-en-main)
- [Instruments](#instruments)
- [Banques SoundFont](#banques-soundfont)
- [Plugins](#plugins)
- [Raccourcis](#raccourcis)
- [Latence et tampon](#latence-et-tampon)
- [Exporter](#exporter)
- [Architecture](#architecture)
- [Format `.sounddb`](#format-sounddb)
- [Tests](#tests)
- [Hypothèses et limites](#hypothèses-et-limites)

## Construire et lancer

```sh
cpp-maker build release daw      # à préférer pour jouer : la version debug calcule bien plus lentement
cpp-maker build release acoustic convolution dynamics equalizers filters glitch metering \
                        modulation rhythm samplers saturation stereo synths vocal
cpp-maker run release daw
cpp-maker test daw engine.audio graphics.ui
```

Sans la deuxième ligne, l'application compile elle-même les plugins à son premier lancement.

Le binaire accepte des fichiers (`.sounddb`, ou des sons à importer) et des options :

| Option | Effet |
|---|---|
| `--demo` | ouvre le morceau de démonstration |
| `--play` | lance la lecture à l'ouverture |
| `--view=song\|beat\|pianoroll\|automation\|mixer\|analysis\|plugins` | panneau montré |
| `--lang=fr\|en\|ja\|zh-CN`, `--theme=midnight\|light\|contrast` | langue et thème |
| `--export=sortie.wav [--stems]` | rendu hors ligne, sans fenêtre |
| `--plugins=<dossier>` | autre dossier de plugins |
| `--test-plugins[=a,b]` | essaie des plugins sans fenêtre, puis quitte |
| `--silent` | aucun périphérique audio |
| `--isolated` | n'utilise ni ne modifie les préférences |
| `--remote[=dossier]` | accepte les requêtes JSON des programmes de l'utilisateur |

## Prise en main

1. **Choisir un son.** Dans le navigateur (à gauche), un clic fait écouter, un double-clic ou `+`
   ajoute une piste. On peut aussi glisser l'élément sur une piste, un canal ou un beat.
2. **Écrire des notes.** Double-clic dans une piste du morceau pour créer un extrait, double-clic
   sur l'extrait pour l'ouvrir dans le piano roll. Le clavier de l'ordinateur joue l'instrument
   choisi ; `Page préc.` / `Page suiv.` changent d'octave.
3. **Faire un rythme.** L'onglet *Beats* donne une case par pas. *Placer dans le morceau* ajoute le
   beat à l'arrangement ; tirer son bord droit le répète.
4. **Automatiser.** Clic droit sur presque n'importe quel réglage (piste, instrument, effet, départ,
   tempo), puis *Automatiser*. Les points se relient par une droite, une exponentielle, une courbe
   douce ou un palier.
5. **Mixer.** Chaque piste sort dans un canal, chaque canal vers le général ou d'autres canaux par
   ses départs. Cliquer sur un effet ouvre ses réglages dans l'inspecteur.
6. **Enregistrer** (`F12`). Une piste audio enregistre le micro, une piste instrument enregistre les
   notes jouées.

Le **morceau de démonstration** (`--demo`, ou menu *Fichier*) montre tout cela à la fois : cinq minutes à
122 BPM, avec couplets, pré-refrains, trois refrains, un pont et une coda. Il emploie neuf beats, des
envois vers deux réverbérations et un écho croisé, des doublures aux deux bords et neuf
automations. Sans les plugins, il reste complet : leurs effets laissent alors passer le son.

Plusieurs projets s'ouvrent côte à côte, un onglet chacun. Le presse-papiers est commun : copier une
piste, un extrait ou des effets dans l'un et coller dans l'autre emporte aussi les sons utilisés.

Le globe, à droite de la barre de titre, change la langue ; la liste est aussi dans *Réglages → Langue*.

Les panneaux se déplacent par leurs onglets ; *Affichage → Rétablir la disposition* remet tout en
place.

## Instruments

Le navigateur les range par famille ; la recherche porte sur leur nom traduit.

| Famille | Ce qui est livré |
|---|---|
| Claviers | 12 modèles : pianos droit, à queue, feutré, préparé, bastringue, électriques, clavecin, clavicorde, clavinet, jouet |
| Guitares, basses et cordes pincées | 31 modèles, du luth au guzheng, avec trémolo joué |
| Orchestre | 44 pupitres et solistes : cordes, bois, cuivres, chœurs, vents du monde |
| Claviers à percussion | 21 modèles : marimba, vibraphone, cloches, gamelan, handpan, timbales… |
| Orgues | 10 modèles à neuf jeux, percussion et haut-parleur tournant |
| Percussions | 4 ensembles, 76 sons : latin (touches General MIDI), africain, asiatique, orchestral |
| Synthèse | soustractive, FM, tables d'ondes, granulaire, additive, ensemble à cordes, voix chantée, puce 8 bits |
| Ambiances | 20 scènes : pluie, orage, mer, vent, oiseaux, feu de camp, applaudissements, train… |

Ce sont des modèles calculés : ils évoquent l'instrument sans valoir un enregistrement. Pour de vrais
échantillons, utiliser une banque SoundFont.

## Banques SoundFont

L'application lit les banques `.sf2`. Elle propose celles de son dossier `soundfonts` (à côté des
préférences) et celles du système (`soundfonts` et `sounds/sf2` sous chaque dossier de
`XDG_DATA_DIRS`), ainsi que celles de LMMS (`lmms/samples/soundfonts` dans le dossier personnel,
*Documents* ou *Musique*). Pour en ajouter d'autres, déposer une banque ou un dossier entier dans la
fenêtre, ou utiliser les deux boutons au bas de la section *Banques SoundFont* du navigateur. Un
dossier est relu à chaque lancement, sous-dossiers compris (trois niveaux).

- Chaque programme se comporte comme un son du navigateur : clic pour écouter, double-clic ou
  glisser pour l'ajouter. L'inspecteur change ensuite de banque et de programme.
- La *molette de hauteur* plie les notes tenues et s'automatise. *Réverbération* et *chorus* dosent chaque
  région selon l'envoi écrit dans la banque ; à zéro, ils ne coûtent rien.
- Le projet embarque les programmes qu'il joue, pas la banque : il s'ouvre à l'identique sur une
  machine qui ne l'a pas. Un préréglage enregistré garde de même son programme à côté de lui.
- Les banques compressées `.sf3` sont refusées avec un message : les convertir en `.sf2`.

## Plugins

Effets et instruments supplémentaires sont des plugins C++ que l'on peut lire, modifier et créer
dans le panneau *Plugins* (`F11`). Les 48 types livrés couvrent égalisation, dynamique, convolution,
saturation, modulation, filtres, glitch, voix, stéréo, mesure, synthèse, échantillonneurs,
instruments acoustiques et boîte à rythmes. Ils apparaissent dans le navigateur et les menus à côté
des types intégrés.

Écrire le sien : [plugins/README.md](plugins/README.md).

## Raccourcis

Tous se modifient dans *Réglages → Raccourcis clavier*.

| Touche | Action |
|---|---|
| `Espace` / `Échap` / `Origine` | lecture ou pause / arrêt / retour au début |
| `F12`, `Ctrl+L`, `Ctrl+M` | enregistrer, boucler la zone, métronome |
| `Ctrl+.` | couper toutes les notes |
| `Ctrl+Z` / `Ctrl+Maj+Z` | annuler / rétablir |
| `Ctrl+X` `Ctrl+C` `Ctrl+V` `Ctrl+D` `Suppr` | couper, copier, coller, dupliquer, supprimer |
| `Ctrl+A`, `Ctrl+U` | tout sélectionner, quantifier |
| `Maj+↑↓`, `Ctrl+Maj+↑↓` | transposer d'un demi-ton, d'une octave |
| `Ctrl+N` `Ctrl+O` `Ctrl+S` `Ctrl+W` | nouveau, ouvrir, enregistrer, fermer |
| `Ctrl+I`, `Ctrl+E` | importer un son, exporter |
| `Ctrl` + molette, `Maj` + molette | zoom, défilement dans le temps |
| `F1`, `F11` | guide rapide, panneau Plugins |

À la souris : `Ctrl` + glisser copie, `Maj` + glisser encadre, le clic droit efface (piano roll,
automation). Sur la règle, les marqueurs de boucle se tirent, le clic droit amène le plus proche et
`Maj` + glisser trace une nouvelle zone. Double-clic sur un bouton
rotatif ou un fader : valeur par défaut.

### Taper une valeur

Clic droit sur un bouton rotatif, un fader ou le tempo → *Saisir la valeur*. L'unité est facultative et
la virgule acceptée : `-7,5 dB`, `42 %` (gain), `1.2 kHz`, `120 ms`, `30 L`, `C#4`. La bulle affiche ce
qu'elle a compris et les bornes du réglage ; Entrée ou un clic ailleurs valide, Échap abandonne.

### Dessiner une automation

- Le bouton en forme de grille coupe l'aimantation ; `Alt` la suspend le temps d'un geste. Un point déjà
  hors de la grille y reste quand on ne change que sa hauteur.
- Double-clic sur un point : taper sa valeur, dans l'unité du réglage, et sa position,
  `mesure.temps.tick` depuis le début de l'extrait (48 ticks par noire).
- `Maj` + glisser encadre des points, `Ctrl+D` les répète sur la graduation suivante,
  `Ctrl+C` / `Ctrl+V` les copie, même vers un autre réglage.

### Répéter un motif d'automation

Dans l'éditeur d'automation, `Maj` + glisser sur la règle encadre un motif entre deux marqueurs. Étirer
l'extrait dans le morceau le rejoue alors, comme un beat ; un trait marque chaque reprise.

- Les marqueurs se tirent à la souris ; le clic droit amène le plus proche.
- Ce qui précède le premier marqueur n'est joué qu'une fois, en introduction.
- Le bouton de répétition, ou *Répéter* dans l'inspecteur, allume et éteint le motif sans perdre les
  marqueurs. Sans marqueurs, il prend les points sélectionnés (deux au moins), sinon tout l'extrait.
- Rogner, couper ou prolonger l'extrait à gauche garde le motif en phase.

Exemple, le « Pompage des accords » de la démo : clic droit sur le fader du canal → *Automatiser* ; un
point à `42 %` en `1.1.0`, forme *Douce* ; un second à `0 dB` en `1.1.30`, forme *Palier* ; la grille sur
1/4, `Maj` + glisser sur la règle de `1.1` à `1.2` ; puis ajuster la longueur de l'extrait.

## Piloter par requêtes JSON

Avec **Réglages → Pilotage par des programmes** (ou `--remote`), un script ou une IA peut composer, mixer,
capturer la fenêtre, ouvrir, enregistrer et exporter. [`pilot`](../pilot/README.md) sert d'intermédiaire :

```sh
pilot launch daw
pilot call daw track.add '{"kind": "instrument", "preset": "electric_piano"}'
pilot describe daw notes.          # paramètres des méthodes « notes.* »
```

Les positions sont en temps (noires), les réglages se désignent par un chemin (`track:3/volume`,
`effect:12/mix`) et acceptent un nombre ou un texte avec unité (`"-6 dB"`). Chaque requête qui modifie le
projet est une étape d'annulation. L'état du pilotage est affiché dans la barre du bas.

`document.export` accepte `gain_db` (±48 dB) pour rehausser ou baisser le mixage rendu avant
encodage (sans modifier le projet), en plus de `format`, `sample_rate`, `stems`, `loop_only`,
`limiter`, `raw`, `tail` et `overwrite`.

## Latence et tampon

*Réglages → Réglages audio* choisit la sortie, l'entrée, la fréquence et la taille du tampon. La
barre d'état affiche la latence de ce tampon seul ; le pilote et le matériel ajoutent la leur.

- **256 échantillons** (5,3 ms à 48 kHz) est le réglage de départ.
- Craquements, ou compteur `XRUN` qui monte : agrandir le tampon, ou alléger le projet.
- `CPU` mesure le temps de calcul du son rapporté à sa durée : à 100 %, le son se coupe.

Le limiteur de sécurité protège l'écoute à la sortie de l'application, en dehors du mixage. Il
s'applique aussi aux exports, sauf s'il est désactivé.

## Exporter

`Ctrl+E` : WAV en 16 bits, 24 bits ou flottant 32 bits, de 44,1 à 96 kHz, pour le morceau entier ou
la zone de boucle, en un fichier ou un par piste. L'option *PCM brut* écrit les mêmes échantillons
sans en-tête. Les extinctions (réverbération, échos) sont conservées.
En ligne de commande, un plugin du projet qui n'est pas chargé est signalé : son effet manque au rendu.

Le rendu est hors ligne et déterministe : le même projet donne le même fichier, octet pour octet, sur
une même version de l'application.

## Architecture

```
foundation   core · math (courbes) · sql · dataio · i18n · jobs
platform     sdl3 (périphériques, décodage, fenêtre)
engine       audio  → paramètres, instruments, effets, table de mixage, séquenceur, rendu hors ligne
graphics     ui     → fabrique de widgets, éditeurs temporels, mesures, dock · app (boucle)
applications daw    → modèle du morceau, fichier, historique, panneaux
```

`engine.audio` ne connaît ni SDL ni l'application ; `graphics.ui` ne connaît ni le son ni le
morceau : les nouveaux widgets sont réutilisables tels quels.

### Fichiers

| Fichier | Rôle |
|---|---|
| `project` | modèle du morceau : pistes, extraits, canaux, sons ; validation d'un projet reçu |
| `storage` | lecture et écriture du `.sounddb` |
| `document` | historique d'annulation, presse-papiers entre projets |
| `plan_builder` | traduit le modèle en `audio::Plan` et garde les nœuds vivants d'une édition à l'autre |
| `presets`, `demo`, `demo_song` | préréglages d'usine et personnels, projet vierge, morceau de démonstration |
| `soundfont`, `soundfont_view` | banques `.sf2` : recherche, extraction d'un programme, choix dans l'inspecteur |
| `audio_io` | sortie et entrée SDL, décodage, export |
| `plugin_host`, `plugin_test` | compilation, chargement et essai des plugins |
| `settings` | préférences |
| `app` | cycle de vie, projets ouverts, liaison des modèles de vue |
| `transport`, `actions`, `params` | lecture et enregistrement, commandes et raccourcis, réglages automatisables |
| `interface` | habillage : menus, barre de transport, dock, boîtes |
| `remote`, `remote_song`, `remote_json` | API JSON : application, projets et catalogues ; contenu du morceau ; conversions |
| `editor_views`, `mixer_view`, `browser_view`, `inspector_view`, `plugins_view` | un panneau ou un groupe de panneaux chacun |

### Du geste au son

```
interface ── modifie ──► Project ── Commit ──► Document (annulation)
                                       │
                                  PlanBuilder ──► Plan immuable ──► file sans verrou ──► thread audio
interface ── bouton tourné ──► ParamSet (atomiques) ─────────────────────────────────────►    │
interface ◄── niveaux, position, charge (atomiques) ◄─────────────────────────────────────────┘
```

Le thread audio ne verrouille pas, n'alloue pas et ne libère rien : un plan remplacé lui revient par
une seconde file et l'interface le détruit. Instruments et effets survivent au changement de plan :
une édition pendant la lecture ne coupe ni les notes ni les échos.

Un plugin rechargé inscrit un nouveau type dans `engine.audio` et le plan suivant l'emploie.
L'ancienne bibliothèque reste en mémoire : un nœud peut encore s'en servir.

### Graphe audio

```
piste : notes → instrument ─┐
        extraits sonores ───┴─► tranche (volume, panoramique, vumètre)
                                   └─► canal : effets → tranche ─► départs ─► autres canaux
                                                                     └─► général : effets → tranche
général ─► limiteur de sécurité ─► sortie
préécoute et métronome ──────────► sortie   (hors du mixage et des exports)
```

Un départ qui fermerait un cycle est refusé. La latence des effets qui anticipent (limiteur) est
compensée entre les chemins parallèles.

### Interface

Toute l'interface est écrite avec la fabrique statique de `graphics.ui`. Chaque panneau est
reconstruit seul, quand ses données changent ; valeurs, aiguilles et vumètres sont liés par
fonctions et ne reconstruisent rien.

```
menus
transport   lecture · position · tempo · signature · portée · vues · charge · niveau général
projets     un onglet par projet
dock ─ gauche  navigateur
     ─ centre  morceau | beats | piano roll | automation
     ─ droite  inspecteur (piste, instrument, extrait | canal, effets, départs)
     ─ bas     mixage | analyseurs | plugins
état        messages · voix · clavier · périphérique
```

### Traductions

Tous les textes sont des clés (`daw.…`) de `i18n/{fr,en,ja,zh-CN}.json`. Pour ajouter une langue,
copier `fr.json` sous un nouveau code et le traduire : elle apparaît dans la liste des langues. Un
test refuse une clé manquante ou un emplacement `{}` différent. Chaque plugin apporte son propre
catalogue.

## Format `.sounddb`

Une base SQL (`foundation.sql`), autonome : les sons y sont inclus, sans perte.

| Table | Contenu |
|---|---|
| `meta` | version du format, titre, signature, zone de boucle |
| `tracks`, `clips`, `notes`, `points` | pistes, extraits (et leur motif d'automation répété), notes, points d'automation |
| `channels`, `effects`, `sends` | table de mixage |
| `params` | réglages, par nom : un réglage ajouté plus tard prend sa valeur par défaut |
| `samples` | sons compressés ; un programme SoundFont y est une petite banque `.sf2` |

Les types de plugins y figurent par leur nom : un projet ouvert sans l'un d'eux garde ses réglages.

Un fichier est relu avec méfiance : références perdues, valeurs hors bornes et cycles sont réparés ;
un fichier illisible est refusé avec un message. L'écriture passe par un fichier temporaire.

## Tests

`cpp-maker test daw` couvre l'aller-retour des projets, la découpe des extraits, le routage, la
lecture des beats et de l'automation, l'export, l'historique, le presse-papiers, les traductions et
les plugins livrés, à compiler d'abord. `test_interface.cpp` pilote l'application entière à la souris
et au clavier, sans écran ni son.

`DAW_BUILD_PLUGINS=1 build/host/debug/tests/daw-tests --filter CreateBuild` vérifie en plus le cycle
d'un auteur : créer un plugin, le casser, le réparer, le voir remplacé.

## Hypothèses et limites

- Le tempo est global et automatisable ; la signature est unique pour tout le morceau.
- Changer la hauteur d'un extrait sonore change aussi sa durée (pas d'étirement temporel).
- La lecture démarrée au milieu d'une note ne la joue pas ; un extrait sonore, lui, reprend au bon
  endroit.
- Les fichiers par piste passent par les effets du général : avec un compresseur ou un limiteur sur
  le général, leur somme n'est pas exactement le mixage.
- `XRUN` est une estimation : blocs calculés trop tard et tampons trouvés vides.
- Un plugin s'exécute dans l'application : s'il plante, elle s'arrête avec lui.
- Pas de MIDI, de greffons aux formats VST ou LV2, de sauvegarde automatique ni de partage réseau.
- L'enregistrement n'est pas corrigé de la latence d'entrée : une prise peut être à recaler.
