# Mission : concevoir et implémenter une station de production musicale (daw) inspirée de *LMMS* en C++23

Tu es un ingénieur C++23 senior spécialisé en audio temps réel, DSP et interfaces audio professionnelles. Tu dois concevoir et implémenter une application de création musicale inspirée de **LMMS** (Song Editor, Beat+Bassline Editor, Piano Roll, Automation Track, FX Mixer, instruments natifs et rack d'effets) dans le dépôt **apps-lib**, en respectant strictement la hiérarchie de dépendances (`foundation → platform → engine → graphics → applications`) et le système de build `cpp-maker`.
Code source de LLMs: /home/clement/Documents/Projects_C_Cpp/lmms
Le format du fichier de projet généré de l'application sera une base de données sql comme pour l'application "scribe" avec une extension de fichier .sounddb
Pour pour scribe l'application devra permettre d'ouvrir plusieurs projet en même temps afin de pouvoir effectuer des copier/coller de sample, pistes et autre entre les projets.

## Contraintes d'architecture & réutilisation existante
- **Langage & build** : C++23 (GCC 15 / Clang 21), `cpp-maker` (`cpp-maker build release`, `cpp-maker test`), shaders SPIR-V précompilés via `tools/compile_shaders.sh` (pas de compilation GLSL à l'exécution).
- **Réutiliser les briques existantes** avant d'en créer de nouvelles :
  - `foundation.core` (`Option`/`Result`, `Ref`, `Wrapper` RAII, `StringView`, horloges, journal).
  - `foundation.math` (courbes, interpolations, vecteurs, RNG).
  - `foundation.dataio` (sérialisation de projets/presets en JSON/XML/binaire, codecs).
  - `foundation.i18n` & `foundation.jobs` (traductions, tâches asynchrones non bloquantes pour l'export/analyse).
  - `foundation.events` (`Signal`, `EventBus`, `NamedEvents`).
  - `engine.audio` (DSP existant : `Oscillator`, `BiQuad`, `DelayLine`, `RingBuffer`, FFT, `Reverb`, `Limiter`, `VoicePool`, `Smoother`, `Envelope`, `StereoGain`).
  - `platform.sdl3` (`AudioStream`, `AudioDecoder`, `EventsManager`, `Window`, `Renderer`/`Canvas`).
  - `graphics.app` & `graphics.ui` (docking `DockLayout`, mode immédiat/retenu, `PlotView`, `Scope`, `SpectrumView`, `NodeGraph`, thèmes, raccourcis `KeyMap`).

## Extensions obligatoires des modules

### 1. Amélioration de `engine.audio` (moteur daw temps réel)
- **Graphe audio modulaire & routage** : pistes instruments, pistes samples/audio, pistes d'automation, bus/retours, envois (sends) et master avec gestion explicite de la latence et des cycles.
- **Échantillonneur & lecture audio** : lecture multi-pistes synchronisée au sample, boucles, pitch/vitesse, fondu d'entrée/sortie (anti-clic), décodage via `AudioDecoder` sans allocation sur le thread audio.
- **Instruments natifs (inspirés LMMS)** :
  - Synthétiseur soustractif/polyphonique (s'appuyant sur `VoicePool`, `Oscillator` PolyBLEP, enveloppes, filtres `BiQuad`),
  - Batterie/percussions (synthèse + samples),
  - Basse/lead simple avec portamento et LFO.
- **Chaîne d'effets & analyse** : rack d'inserts par canal (EQ/filtre, délai, réverbération `Reverb`, saturation/limiteur `Limiter`), mesure de crête/RMS/LUFS simplifié, FFT/spectre en temps réel.
- **Paramètres automatisables & thread-safety** : paramètres atomiques/lissés (`Smoother`), file de commandes lock-free UI → audio, rendu hors ligne (bounce WAV/PCM) déterministe.

### 2. Extensions optionnelles / transversales (si pertinent)
- **Format de projet & presets** : sauvegarde/chargement complet (pistes, motifs, notes, courbes d'automation, réglages d'effets, chemins/archives de samples) via `foundation.dataio` (et `foundation.archive` si paquetage).
- **Collaboration / partage léger (si réutilisation de `platform.net`)** : transfert de stems/presets ou session LAN basique en option, sans bloquer le cœur hors ligne.

## Fonctionnalités cœur (style *LMMS*)
- **Transport & horloge musicale** : BPM, signature rythmique, lecture/pause/stop, boucle de zone, compteur mesures/temps/samples, métronome.
- **Song Editor (arrangeur)** : timeline multipiste avec clips (patterns, audio, automation), découpage, duplication, mute/solo, zoom et snap à la grille.
- **Beat + Bassline Editor** : grille de pas (step sequencer) configurable et liaison rapide vers l'arrangeur.
- **Piano Roll** : édition de notes (hauteur, vélocité, durée, quantification, transposition), pré-écoute au clic, sélection multiple.
- **Automation Track** : courbes linéaires/exponentielles/lissées liées aux paramètres de pistes/effets.
- **FX Mixer** : tranche de console (faders, pan, mute, solo, vu-mètres, slots d'effets, bus master).

## Design de l'interface (UI / HUD) & menus
- **Direction artistique UI** : espace de travail modulaire ancrable (`ui::DockLayout`) inspiré des daw techniques (thèmes sombres/contrastés via `graphics.app`/`graphics.ui`), typographie lisible pour les valeurs numériques (BPM, dB, Hz, notes), hiérarchie claire entre transport, édition et mixage.
- **Barre de transport & en-tête** : Play/Pause/Stop/Record, BPM, signature, position temporelle, CPU/XRUN audio, VU-mètre master, boutons d'ouverture rapide des vues, raccourcis `ui::KeyMap`.
- **Panneaux / vues principales** :
  - **Navigateur latéral** : instruments, samples, presets, projets récents, glisser-déposer (`Draggable`/`DropTarget`) vers les pistes ou racks.
  - **Zone centrale ancrable** : Song Editor, Beat/Bassline Editor, Piano Roll, Automation Editor.
  - **Inspecteur / rack d'instrument** : contrôles de synthèse, enveloppes, LFO, clavier virtuel de test.
  - **Mixer & analyse** : tranches, inserts, oscilloscopes (`Scope`), analyseur spectral (`SpectrumView` / `PlotView`).
- **Menus à créer** :
  - **Fichier** : Nouveau, Ouvrir, Enregistrer / Enregistrer sous, Importer audio, Exporter (WAV/PCM, stems), Projets récents, Quitter.
  - **Édition** : Annuler/Rétablir (si prévu), Couper/Copier/Coller, Sélectionner tout, Quantifier, Raccourcis.
  - **Affichage** : Basculer Song Editor / Piano Roll / Mixer / Navigateur / Analyseurs, Réinitialiser le dock, Zoom.
  - **Audio / Paramètres** : Périphérique de sortie, taille de tampon/latence, fréquence d'échantillonnage, test audio, langue (`foundation.i18n`), thème.
  - **Aide** : Raccourcis clavier, guide rapide, à propos.

## Ambiances sonores, direction audio & ergonomie d'écoute
- **Monitoring & pré-écoute** : audition instantanée dans le navigateur de samples/presets, retours discrets (clic de snap, confirmation d'export) sans polluer le bus master.
- **Ergonomie des potards & faders** : réponse logarithmique pour les fréquences/volumes, lissage `Smoother` pour éviter les clics lors des déplacements, double-clic/réinitialisation, affichage précis en unités (`dB`, `Hz`, `ms`, `%`).
- **Protection & dynamique** : limiteur de sécurité optionnel sur le master, indicateur visuel d'écrêtage (clipping) et de surcharge DSP.

## Livrables attendus
1. **Plan d'architecture & découpage des fichiers** (nouveaux en-têtes/sources, dépendances de couches, graphe audio, format de projet, arborescence UI/dock).
2. **Code C++23 complet et compilable** pour :
   - les extensions `engine.audio` (graphe, instruments, automation, rendu hors ligne, RAII/`Result`),
   - l'application daw (ex. `apps/daw/` ou `apps/lmms_clone/`), ses vues `graphics.ui`, le transport et la sérialisation.
3. **Tests unitaires et d'intégration** compatibles `cpp-maker test` (rendu déterministe d'un motif/automation, absence de NaN/clipping, sérialisation aller-retour de projet, routage de bus).
4. **Guide d'exécution** (build, réglage latence/buffer, export WAV, raccourcis essentiels, limitations connues et hypothèses explicites là où l'API exacte d'un sous-module n'est pas détaillée dans les README).

Procède par étapes claires : commence par l'architecture et les contrats d'API, puis fournis l'implémentation module par module.