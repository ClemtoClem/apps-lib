# Mission : concevoir et implémenter un jeu coopératif d'horreur/extraction inspiré de *R.E.P.O.* en C++23

Tu es un ingénieur C++23 senior spécialisé dans les moteurs de jeu, l'audio temps réel et le réseau. Tu dois concevoir et implémenter un jeu inspiré de **R.E.P.O.** (exploration coopérative, extraction d'objets fragiles, physique réactive, discrétion sonore et ennemis sensibles au bruit) dans le dépôt **apps-lib**, en respectant strictement la hiérarchie de dépendances (`foundation → platform → engine → graphics → applications`) et le système de build `cpp-maker`. utilise Daw et sandbox avec pilot pour créer les musiques et objet 3D et décor du jeu. Ce jeu d'horreur représente une socitété apocalyptique ou des rebots par en mission pour réccupérer des objets dans des lieux abandonnée et plongée dans l'obscurité ou très peu éclairé dans lequel ce déplasse diférentes espèces de monstres qui sont attiré par le bruit. Il faut régler correctement la difficulté du jeu pour toujours avoir cette sensation de peur, sans que le jeu soit trop simple ou irréalisable. Certain monstre se déplacerons dans la map et il faudra ce cacher sous des tables, ou derrière des objets pour que le monstres ne voit pas les joueur. Certain monstres sont attirés par le bruit et d'autre par la lumière. Un monstre est reconnaissable par le bruit qu'il fait en grognant et en se déplaçant. Parfois les monstres peuvent faire des cris qui résonnent dans un grande partie de la map. Les maps peuvent représenter des centre commerciaux à l'abondons sur plusieurs étages, des immeubles abandonnées, des bureaux entreprises abandonnées, des musées abandonnées, des centrales électrique, des centres de recherches, des centre d'épuration des eaux, avec parfois des parties rongées par la rouille, abimées par la végétation ou les infiltrations d'eau, brûlées par des courts-circuits électrique. Certaine pièces peuvent nécessiter d'ouvrir des portes, qui grinces en les ouvrant ou certain passage sont bloqués par des gravas qu'il faut retirer. Les graphismes doivent être le plus réaliste possible afin de renforcer l'immersion des joueur et maintenir un aspect du jeu liminal space et horreur sans être terrifiant.

## Contraintes d'architecture & réutilisation existante
- **Langage & build** : C++23 (GCC 15 / Clang 21), `cpp-maker` (`cpp-maker build release`, `cpp-maker test`), shaders SPIR-V précompilés via `tools/compile_shaders.sh` (pas de compilation GLSL à l'exécution).
- **Réutiliser les briques existantes** avant d'en créer de nouvelles :
  - `foundation.core` (`Option`/`Result`, `Ref`, `Wrapper` RAII, `StringView`, horloges, journal).
  - `foundation.math` (vecteurs, matrices, quaternions, rayons, octree/AABB).
  - `foundation.ecs` (archétypes, requêtes, `ParEach`, `CommandBuffer`).
  - `foundation.events` (`Signal`, `EventBus`, `NamedEvents`).
  - `foundation.dataio` / `foundation.i18n` / `foundation.jobs`.
  - `engine.physics` (`physics::World`, corps boîtes/sphères, maillages cinématiques, `Raycast`, pont ECS).
  - `engine.audio` (DSP existant : `Oscillator`, `BiQuad`, `DelayLine`, `RingBuffer`, FFT, `Reverb`, `Limiter`, `VoicePool`).
  - `platform.sdl3` (`sdl3::GpuDevice`, `Renderer3D`, `AudioStream`, `AudioDecoder`, `NetContext`, `EventsManager`).
  - `platform.net` (`net::chat` / `SDL_net` existant).
  - `graphics.app` & `graphics.ui` (HUD, menus, réglages audio/réseau, mode immédiat/retenu).

## Extensions obligatoires des modules

### 1. Amélioration de `engine.audio` (et pont `platform.sdl3` si nécessaire)
- **Capture microphone** : acquisition audio temps réel thread-safe (via `AudioStream`/tampons lock-free ou `RingBuffer`), gestion du périphérique, gain, gate/seuil de bruit, format normalisé (mono/sample rate documentés).
- **Audio 3D directionnel immersif** : spatialisation liée à la position/orientation de l'auditeur (HRTF simplifiée ou ITD/ILD + panoramique), atténuation par distance, filtrage passe-bas selon l'occlusion/matériaux (s'appuyant sur des sondes/rayons physiques), réverbération modulée par l'espace (`Reverb` / `DelayLine`).
- **Mesure du niveau de bruit en un point 3D** : API dédiée (ex. `NoiseMeter` / `AcousticField`) capable d'évaluer l'intensité sonore perçue (RMS/dB/crête pondérée) en un point `(x, y, z)` en cumulant :
  - les sources émissives du monde (chocs physiques, chutes d'objets, pas, machines, alarmes),
  - la voix des joueurs (issue de la capture micro / flux réseau),
  - l'atténuation et l'occlusion par le décor (`physics::World` / rayons).

### 2. Amélioration de `platform.net`
- **Serveur multijoueur autoritaire (ou hôte/client)** : au-delà de `net::chat`, ajouter un sous-module dédié (ex. `net::session` / `net::server`) avec gestion des sessions, connexion/déconnexion, synchronisation d'état (joueurs, objets physiques/extractibles, ennemis, objectifs), horodatage/séquences et tolérance aux pertes (TCP fiable pour contrôle/inventaire/états critiques, UDP pour snapshots rapides et audio si disponible dans `SDL_net` / wrapper).
- **Transport audio réseau** : encodage/paquetage léger (trames horodatées, numéro de séquence, ID émetteur, niveau RMS optionnel), gigue/jitter buffer, PLC/masquage simple de perte de paquets, et routage côté serveur (broadcast / proximité spatiale).

## Gameplay inspiré de *R.E.P.O.*
- **Boucle de jeu** : déploiement dans une zone, récupération et extraction d'objets de valeur soumis à la physique (les chocs infligent des dégâts à l'objet et émettent du bruit), quota d'extraction, retour/évacuation.
- **Physique & manipulation** : portée/traction d'objets avec inertie, collisions contre décor et maillages cinématiques (portes), dégâts d'impact.
- **IA sensible au bruit** : machines à états (patrouille, investigation vers le point le plus bruyant, poursuite, attaque) pilotées par les mesures du module audio 3D.
- **Multijoueur & voix** : chat vocal de proximité (et/ou radio), visibilité de l'état des coéquipiers, gestion propre d'un serveur dédié ou d'une partie hébergée.

## Design de l'interface (UI / HUD) & menus
- **Direction artistique UI** : esthétique industrielle/clinique sobre et lisible (typographie monospace/technique, contrastes maîtrisés, transparences discrètes via `graphics.ui`), inspirée d'un terminal de récupération/audit ; éviter l'encombrement visuel pendant l'exploration.
- **HUD en jeu (minimaliste & diégétique)** :
  - **Compteur / jauge de bruit** (dB instantané, seuil d'alerte, indicateur d'émission vocale micro).
  - **Quota & extraction** : valeur collectée vs objectif, distance/direction de la zone d'évacuation, chronomètre/état du chariot.
  - **État joueur & escouade** : vie/intégrité, endurance/poids porté, icônes discrètes des coéquipiers (vivant, à terre, en train de parler, distance relative).
  - **Réticule & manipulation** : valeur estimée, intégrité/fragilité de l'objet ciblé, retour visuel de traction/collision.
  - **Alertes acoustiques subtiles** : indication directionnelle non intrusive quand un pic sonore est détecté (mode accessibilité sourds/malentendants optionnel).
- **Menus à créer** :
  - **Menu principal** : Jouer (Héberger / Rejoindre / Serveur dédié), Paramètres, Crédits, Quitter.
  - **Lobby multijoueur** : liste des pairs/LAN (réutilisation `net::chat`/découverte si pertinent), IP/port manuel, prêt/rôle, sélection de carte/quota, lancement.
  - **Pause / Échap** : Reprendre, Paramètres rapides, Copier l'ID/adresse de session, Abandonner/Déconnexion.
  - **Paramètres** :
    - *Audio* : périphérique micro, gain, noise gate, test micro en direct (VU-mètre + écoute retour optionnelle), volume général/SFX/voix/musique, mode vocal (push-to-talk / détection continue), spatialisation 3D.
    - *Réseau* : pseudo, port, limite bande passante/bitrate audio, jitter buffer.
    - *Gameplay & UI* : sensibilité, FOV, sous-titres/indicateurs visuels de bruit, traductions (`foundation.i18n`).
  - **Écran de fin / Bilan de mission** : quota atteint ou échec, objets extraits vs cassés, bruit total généré, statistiques par joueur, rejouer / retour lobby.

## Ambiances sonores & direction audio
- **Ambiance générale (bed)** : bourdonnements industriels bas niveau (VMC, transformateurs, tuyauterie), résonances métalliques lointaines et silence pesant modulé par la taille/réverbération de la pièce.
- **Écosystème acoustique réactif** :
  - *Objets & physique* : sons distincts selon matériau et vélocité d'impact (verre, céramique, métal, électronique), craquements avant rupture.
  - *Mouvement & environnement* : pas adaptés au sol, grincements de portes cinématiques, déclencheurs mécaniques.
  - *Menace / IA* : respiration, cliquetis ou grognements spatialisés à faible volume hors champ, montée en tension progressive (filtrage/harmoniques) lors de l'investigation ou de la poursuite sans masquer les indices directionnels.
  - *Voix & radio* : différence nette entre voix directe spatialisée (avec occlusion) et canal radio (compression/bande passante filtrée).
- **Musique / stingers** : très parcimonieuse (nappes ambient discrètes en lobby/extraction, courts stingers de validation de quota ou d'alerte critique) avec `Limiter` pour préserver la dynamique.

## Livrables attendus
1. **Plan d'architecture & découpage des fichiers** (nouveaux en-têtes/sources, dépendances de couches, protocoles réseau, formats de trames, arborescence UI/menus et mixage/ambiances).
2. **Code C++23 complet et compilable** pour :
   - les extensions `engine.audio` et `platform.net` (avec gestion d'erreurs `Result`/`Option` et RAII),
   - le cœur du jeu (ex. `games/repo/`), ses systèmes ECS, l'IA acoustique, les menus/HUD (`graphics.ui`) et le contrôleur d'ambiances/mixage.
3. **Tests unitaires et d'intégration** compatibles `cpp-maker test` (capture/tampon audio, calcul de bruit 3D avec occlusion, sérialisation/jitter buffer réseau, boucle serveur/client).
4. **Guide d'exécution** (build, lancement serveur + clients, test micro/calibration noise gate, limitations connues et hypothèses explicites là où l'API exacte d'un sous-module n'est pas détaillée dans les README).

Procède par étapes claires : commence par l'architecture et les contrats d'API, puis fournis l'implémentation module par module.




Idées d'ajout :

[ ] Ajouter des détecteurs de présence qui allument les lumières d’une pièce lorsqu’une entité (robot ou créature) y est détectée.

[ ] Permettre la réparation de systèmes hydrauliques, électriques ou électroniques à l’aide d’objets récupérés et d’outils trouvés dans des casiers métalliques situés au sein de la zone sécurisée. (Les robots peuvent transporter jusqu’à 4 outils sur eux et les transmettre à d’autres joueurs ; les joueurs peuvent également déposer les outils qu’ils utilisent. Si un robot est heurté par un autre joueur, un objet ou une créature, il risque de faire tomber un outil, qui peut alors rouler — en émettant un bruit lors de sa chute.) Exemples :
- Réactiver un ascenseur pour atteindre un étage autrement inaccessible.
- Réparer un système hydraulique afin de vider l’eau accumulée dans une pièce, permettant ainsi d’accéder à cette zone, puis à d’autres parties de la carte auparavant inaccessibles.

[-] Mettre à jour les modèles 3D de l’environnement afin que tout élément doté de portes — comme des meubles, des casiers, des commodes ou des armoires électriques — puisse être ouvert. Des objets peuvent y être dissimulés.

[-] Ajuster la physique du chariot : plus il est chargé, plus il demande d’efforts pour être mis en mouvement et plus il devient difficile à arrêter. Les objets placés dans le chariot sont en équilibre instable et peuvent bouger ou tomber. Les collisions et la chute d’objets génèrent des sons. Selon la nature de l’objet, une chute peut entraîner une perte de valeur ou une casse (par exemple, un canard en plastique restera intact, tandis qu’un vase en porcelaine se brisera sous l’effet d’un choc violent). Le son produit lorsqu’un objet est posé au sol — ou glissé sur une surface — varie en fonction du matériau de l’objet lui-même et de celui de la surface avec laquelle il entre en contact. Retirer un objet d’un casier métallique peut générer du bruit si l’action n’est pas effectuée avec précaution, et risque même d’endommager l’objet. Faire glisser un objet métallique sur une surface métallique produit un bruit important. Créer des effets sonores (SFX) spécifiques pour chaque type de matériau.