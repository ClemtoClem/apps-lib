# Commandes, clavier et manette

## Réglages > Contrôles

Un quatrième onglet dans *Réglages* configure les entrées du jeu :

- **Clavier** : disposition **AZERTY** ou **QWERTY** (les touches gardent la même position
  physique lorsqu'on change de disposition : Z↔W, Q↔A), et pour chaque action une touche par
  geste : **Simple**, **Double** et **Long**.
- **Manette** : détection automatique de la première manette SDL branchée (nom, type), bouton
  *Détecter / tester* (retente l'ouverture et fait vibrer la manette), zone morte des sticks,
  vitesse du regard, inversion de Y, et schéma interactif en temps réel.

### Vue par bouton (image et liste)

La vue par défaut reprend le principe de `SDL/test/gamepadutils.c` :

- l’image de la manette (face avant / face arrière pour les palettes) utilise les images de la
  suite de tests SDL : `assets/textures/gamepad/`. Les boutons, directions de sticks et
  gâchettes s’allument en direct ; un clic sur un élément (ou sur sa case dans la liste)
  le sélectionne ;
- la liste des éléments parcourt chaque contrôle dans l’ordre de SDL : boutons de face,
  croix, directions des deux sticks, boutons de stick, épaules, gâchettes, Retour, Menu,
  Guide, Misc1 et palettes. Les boutons ◀ / ▶ permettent d’itérer sans souris ;
- **Test** affiche l’état, la valeur et les actions déjà associées à l’élément ;
- **Affectation** permet de définir l’évènement MUTE de chaque élément : on choisit une **action**
  (◀ / ▶) et un **type d’appui** (Simple / Double / Long), puis *Affecter et suivre* associe
  l’élément et passe automatiquement au suivant. *Passer* avance, *Détacher* retire toutes
  les associations de l’élément. *Écouter un bouton* attend le prochain appui ou mouvement
  physique pour sélectionner directement l’élément correspondant (`Échap` annule).

### Assistant « Redéfinir tous les boutons » (mapping SDL)

Le bouton *Redéfinir tous les boutons* lance un assistant inspiré de
`SDL/test/testcontroller.c` : il parcourt **les 30 éléments logiques SDL** dans l’ordre de
`s_arrBindingOrder` (A/Sud, B/Est, X/Ouest, Y/Nord, croix, directions des deux sticks,
boutons de stick, épaules, gâchettes, Retour, Menu, Guide, Misc1, palettes) et indique à
chaque étape **quel bouton ou axe presser** (« Appuyez sur le bouton “A/Sud” », « Déplacez
le stick gauche vers la gauche puis relâchez », « Actionnez la gâchette gauche puis
relâchez »). L’élément demandé
est aussi entouré sur le schéma de la manette.

La capture lit les **entrées brutes du joystick** sous-jacent (`SDL_GetGamepadJoystick`) et
non les boutons déjà mappés :

- bouton brut : détecté au front montant, liaison `bN` ;
- chapeau (croix) : direction non centrée, liaison `hN.V` ;
- axe : sortie franche (seuil 16000) puis retour au repos (seuil 10000), liaison normalisée
  comme gamepadutils (`-aN`, `+aN`, `aN`, `aN~`) ;
- la liaison brute est écrite dans le **mapping SDL** de la manette
  (`SDL_SetGamepadMapping`), par exemple `a:b1` pour échanger A et B ou `leftx:a0~` pour
  inverser un stick ; les autres éléments qui utilisaient la même entrée brute sont retirés ;
- le mapping est enregistré immédiatement dans le registre partagé
  `gamepads.json` (champ `mapping` par GUID) et réappliqué à la prochaine connexion de la
  manette.

*Précédent*, *Passer* et *Annuler* sont cliquables à la souris ; `Échap` ou *Annuler*
restaure le mapping d’origine. Pendant toute la durée de l’assistant (comme pendant
*Écouter un bouton* ou la capture d’une case), **la navigation du menu à la manette est
suspendue** : `A` ne valide pas, `B`/Retour ne revient pas en arrière et la croix/le stick
ne déplacent pas le focus. Un bouton ou une direction encore maintenu à la fin de la capture
est ignoré jusqu’à son relâchement.

Le bouton *Par action (tableau)* conserve aussi la grille action × geste ; cliquer une case
passe en capture : la prochaine touche (avec modificateurs Maj/Ctrl/Alt éventuels) ou le
prochain bouton/axe de manette est associé à cette action et à ce geste. `Échap` annule,
`Suppr`/`Retour arrière` efface la touche (côté clavier). Un même élément peut servir pour
des gestes différents ; pour un même geste, l’affectation est unique (réaffecter remplace
l’ancienne action).

## Sémantique des gestes

- **Simple** (`ButtonEvent::Clic`, maintenu comme avant) : l'action est active tant que la
  touche/le bouton/l’axe est maintenu (comme avant pour les interactions longues de MUTE :
  `E` maintenu pour dégager/réparer, `T` maintenu pour la rotation continue, etc.).
- **Double** (`ButtonEvent::DoubleClic`) : deux appuis rapides (fenêtre 0,34 s) ; l'action
  s'active au second appui.
- **Long** (`ButtonEvent::Hold`) : l'action s'active après 0,45 s de maintien, signalée par
  `ButtonGestureTracker::UpdateGestures`.
- Un accord explicite (`Maj+T`, `Ctrl+T`) est prioritaire sur une liaison simple de la même
  touche (`T`), pour que `T` / `Maj+T` / `Ctrl+T` ne se déclenchent pas ensemble.
- `T` garde son double rôle contextuel : il tourne l'objet tenu ou visé (`RotateY`) ; sur un
  meuble, une boîte à outils classique ou dans une cabine téléphonique, il déclenche `Grab`
  (saisir, boîte, appeler/répondre/raccrocher). Les deux actions peuvent être séparées dans le menu.

## Manette en jeu

- **Stick gauche** : déplacement analogique (zone morte réglable).
- **Stick droit** : orientation du regard (vitesse réglable, Y inversable).
- Par défaut : `A/Sud` interagir, `B/Est` lancer, `X/Ouest` lampe, `Y/Nord` saisir un meuble,
  `LB/RB` courir/s'accroupir, `Croix ↑↓←→` sauter / s'accroupir / tourner un objet,
  `Stick gauche/droit` (clic) déposer un outil / basculer l'accroupissement, `Retour` caméra, `Menu` pause.
  Chaque bouton, direction de stick ou gâchette peut être affecté via la vue par bouton ou
  la grille par action.
- **Navigation des menus** : la croix ou le stick gauche déplace le focus (avec répétition en
  maintien), les curseurs et listes se règlent avec gauche/droite, `A/Sud` valide, `B/Est` ou
  `Retour` revient en arrière. Un anneau de focus met en évidence le contrôle courant ;
  les écrans, le HUD et le salon restent utilisables à la souris et au clavier.

## Fichier partagé des manettes (`sdl3::GamepadStore`)

Le module `platform.sdl3` fournit un registre commun à toutes les applications apps-lib :

`$XDG_DATA_HOME/apps-lib/gamepads.json` (par défaut
`~/.local/share/apps-lib/gamepads.json`, via `core::UserDataRoot() / "gamepads.json"`).

Chaque manette utilisée y est référencée par le **GUID SDL** de son modèle, avec son nom,
son type, son mapping SDL, sa date de dernière utilisation et un objet `profiles` par
application. MUTE enregistre automatiquement sa configuration de manette (éléments assignés
aux trois gestes, zone morte, vitesse du regard, inversion Y, activation) sous la clé
`"mute"` lorsqu’une manette est utilisée ou que les réglages changent ; si la manette est
reconnue plus tard, son profil est rechargé. `settings.json` reste la sauvegarde complète
(clavier compris).

## Architecture

- `libs/platform/sdl3/include/sdl3/input/input.hpp` (et `src/input/input.cpp`) : source de
  vérité des entrées — `sdl3::GamepadButton`, `sdl3::GamepadAxis`, `SDL_Scancode`,
  `sdl3::ButtonEvent` / `sdl3::ButtonInput` / `sdl3::ButtonGestureTracker`. Ajouts :
  `Gamepad::Buttons()` / `Axes()` / `GetGuid()`, `IsGamepadButton`, `IsGamepadAxis`,
  `Deadzone`, et `ButtonGestureTracker::UpdateGestures()` qui émet `ButtonEvent::Hold` une
  fois le seuil d'appui long atteint.
- `libs/platform/sdl3/include/sdl3/input/gamepad_store.hpp` : registre partagé
  `sdl3::GamepadStore` (GUID -> nom/type/mapping/profil JSON par application), et accès brut
  `Gamepad::RawJoystick()` / `RawButton()` / `RawAxis()` / `RawHat()` pour le mapping SDL.
- `include/mute/core/controls.hpp` : actions MUTE (`GameAction`), disposition clavier,
  `KeyChord`, `PadElement` (boutons SDL + directions d'axes et gâchettes, même découpage que
  SDL gamepadutils), ordre d'itération, zones de l'image, `ControlsConfig` et conversion
  profil JSON `GamepadProfileToJson` / `GamepadProfileFromJson`.
- `src/app/input.cpp` : capture des accords et `InputMapper`, qui alimente le
  `ButtonGestureTracker` SDL avec des `ButtonInput` clavier/manette (éléments d'axes compris)
  et applique la priorité des accords modifiés (`Maj+T`/`Ctrl+T`).
- `libs/graphics/ui/src/retained.cpp` : `Ui::GamepadNavigate` / `ActivateFocused` (focus
  spatial, répétition stick/croix, validation A, réglage des curseurs) et blocage temporaire
  de la navigation pendant la capture d'un bouton.
- `libs/platform/sdl3/src/core/events_manager.cpp` : suivi des axes de manette en plus des
  boutons, sans changer l'API des évènements existants.
- `src/app/screens.cpp` : onglet *Contrôles*, schéma de manette à partir des images SDL,
  liste des éléments, mode affectation, grille action × geste.
- `src/app/mute_app.cpp` : détection manette, lecture des contrôles, écoute d'un élément,
  synchronisation du registre partagé.

Limites : la vibration n'est pas disponible sur toutes les manettes ; le bouton
*Détecter / tester* l'ignore silencieusement si le pilote la refuse. Les boutons très
exotiques absents de l'ordre SDL standard (touchpad, Misc2–6) restent capturables par la
grille par action mais n'ont pas d'entrée dédiée dans la liste par bouton.
