# Mission : concevoir et implémenter un jeu coopératif d'horreur/extraction inspiré de *R.E.P.O.* en C++23

Tu es un ingénieur C++23 senior spécialisé dans les moteurs de jeu, l'audio temps réel et le réseau. Tu dois concevoir et implémenter un jeu inspiré de **R.E.P.O.** (exploration coopérative, extraction d'objets fragiles, physique réactive, discrétion sonore et ennemis sensibles au bruit) dans le dépôt **apps-lib**, en respectant strictement la hiérarchie de dépendances (`foundation → platform → engine → graphics → applications`) et le système de build `cpp-maker`[cite: 1].

## Contraintes d'architecture & réutilisation existante
- **Langage & build** : C++23 (GCC 15 / Clang 21), `cpp-maker` (`cpp-maker build release`, `cpp-maker test`), shaders SPIR-V précompilés via `tools/compile_shaders.sh` (pas de compilation GLSL à l'exécution)[cite: 1, 2].
- **Réutiliser les briques existantes** avant d'en créer de nouvelles :
  - `foundation.core` (`Option`/`Result`, `Ref`, `Wrapper` RAII, `StringView`, horloges, journal)[cite: 1].
  - `foundation.math` (vecteurs, matrices, quaternions, rayons, octree/AABB)[cite: 1].
  - `foundation.ecs` (archétypes, requêtes, `ParEach`, `CommandBuffer`)[cite: 1].
  - `foundation.events` (`Signal`, `EventBus`, `NamedEvents`)[cite: 1, 5].
  - `foundation.dataio` / `foundation.i18n` / `foundation.jobs`[cite: 1].
  - `engine.physics` (`physics::World`, corps boîtes/sphères, maillages cinématiques, `Raycast`, pont ECS)[cite: 1, 3].
  - `engine.audio` (DSP existant : `Oscillator`, `BiQuad`, `DelayLine`, `RingBuffer`, FFT, `Reverb`, `Limiter`, `VoicePool`)[cite: 1, 4].
  - `platform.sdl3` (`sdl3::GpuDevice`, `Renderer3D`, `AudioStream`, `AudioDecoder`, `NetContext`, `EventsManager`)[cite: 1, 2, 6].
  - `platform.net` (`net::chat` / `SDL_net` existant)[cite: 1, 6].
  - `graphics.app` & `graphics.ui` (HUD, menus, réglages audio/réseau, mode immédiat/retenu)[cite: 1, 7].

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

## Livrables attendus
1. **Plan d'architecture & découpage des fichiers** (nouveaux en-têtes/sources, dépendances de couches, protocoles réseau et formats de trames).
2. **Code C++23 complet et compilable** pour :
   - les extensions `engine.audio` et `platform.net` (avec gestion d'erreurs `Result`/`Option` et RAII),
   - le cœur du jeu (ex. `games/repo/`), ses systèmes ECS, l'IA acoustique et l'UI minimale (`graphics.ui`).
3. **Tests unitaires et d'intégration** compatibles `cpp-maker test` (capture/tampon audio, calcul de bruit 3D avec occlusion, sérialisation/jitter buffer réseau, boucle serveur/client).
4. **Guide d'exécution** (build, lancement serveur + clients, test micro, limitations connues et hypothèses explicites là où l'API exacte d'un sous-module n'est pas détaillée dans les README).

Procède par étapes claires : commence par l'architecture et les contrats d'API, puis fournis l'implémentation module par module.