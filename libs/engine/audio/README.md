# engine.audio

Traitement du signal audio **sans entrée-sortie** (les flux passent par `sdl3::AudioStream`).
Espace de noms `audio`, en deux étages :

- les briques : `dsp.hpp` (oscillateurs, analyse, filtres), `synth.hpp` (synthèse temps réel),
  `reverb.hpp` (réverbération Freeverb), `meter.hpp` (crête, RMS, LUFS simplifié), `spsc.hpp` (file
  sans verrou) ;
- le moteur musical : `parameter.hpp`, `instrument.hpp`, `effect.hpp`, `sample.hpp`, `soundfont.hpp`,
  `mixer.hpp`, `engine.hpp` et `offline.hpp`.

`convolution.hpp` (convolution partitionnée, suréchantillonnage) sert aux deux.

## Moteur musical

L'interface décrit le morceau par un `Plan` immuable et le publie ; le thread audio l'adopte entre
deux blocs, sans couper les notes en cours. `Engine::Render` ne verrouille pas, n'alloue pas et
n'attend jamais.

```cpp
#include <audio/engine.hpp>
#include <audio/offline.hpp>

audio::Engine engine(48000.f);
engine.Publish(std::move(plan));       // pistes, canaux, automation, tempo, boucle
engine.Play();
engine.Render(interleaved);            // rappel du périphérique
engine.Collect();                      // une fois par image, côté interface : libère les anciens plans

auto mix = audio::RenderToBuffer(std::move(plan));   // hors ligne, déterministe
```

- **Paramètres** (`ParamInfo`, `ParamSet`) : décrits par un identifiant, des bornes, une échelle et une
  unité ; valeurs atomiques, lissées par qui les lit. L'automation passe par-dessus sans effacer la
  valeur de base ; un `AutomationSegment` peut rejouer un passage de sa courbe (`math::RepeatZone`).
- **Instruments** (`MakeInstrument`) : synthétiseur polyphonique, percussions, synthé mono, échantillonneur, lecteur
  SoundFont.
- **SoundFont 2** (`soundfont.hpp`) : `SoundFont::Open` lit les tables d'une banque `.sf2`, `Load` en
  tire un programme autonome que joue `InstrumentKind::SoundFont`, `EncodeSoundFont` le réécrit en
  petite banque standard. Fichiers tenus pour hostiles ; `.sf3` refusé.
- **Effets** (`MakeEffect`) : égaliseur, filtre, écho, réverbération, saturation, compresseur, chorus,
  limiteur.
- **Types ajoutés** (`RegisterEffect`, `RegisterInstrument`) : une application inscrit les siens, par
  exemple ceux d'un plugin, avec leur fiche (`NodeInfo` : réglages, mesures, emplacements de sons) et
  une fabrique. Remplacer un type ne touche pas les nœuds en service ; en retirer la fabrique le laisse
  connu mais indisponible. À appeler hors du thread audio.
- **Mesures** (`OutputInfo`, `OutputSet`) : valeurs et courbes publiées par un nœud, lues sans verrou par
  l'interface.
- **Mixage** (`MixGraph::Build`) : canaux, effets et départs triés une fois ; un cycle est refusé, les
  latences des chemins parallèles sont compensées.
- **Hors ligne** (`RenderOffline`, `RenderToBuffer`, `WavHeader`) : même moteur que le temps réel.

La préécoute et le métronome sortent à côté du master et ne figurent pas dans les rendus.

## DSP (`audio/dsp.hpp`)

```cpp
#include <audio/dsp.hpp>

// Oscillateur à accumulateur de phase (carré / dents de scie PolyBLEP, bruit xorshift).
audio::Oscillator osc;
osc.Configure(audio::Waveform::Sawtooth, 440.0, 48000);   // forme, Hz, fréquence d'échantillonnage
float sample = osc.Next();

// Analyse spectrale : fenêtre + FFT radix-2 + spectre en dB.
audio::ApplyWindow(buffer, audio::WindowFunction::Hann);
auto spectrum = audio::MagnitudeDb(fftOut, floorDb);

// Filtre biquad RBJ, écrêtage doux, ligne de retard, tampon circulaire.
audio::BiQuad lowpass;
lowpass.Configure(audio::BiQuadKind::LowPass, 1000.0, 0.7071, 48000);
audio::DelayLine echo;
audio::RingBuffer ring(48000);          // 1 seconde d'analyse
```

## Synthèse (`audio/synth.hpp`)

Briques à la manière d'un graphe Web Audio :

```cpp
#include <audio/synth.hpp>

audio::Noise noise(audio::NoiseColor::White);
audio::Smoother gain(1.0f);             // paramètre lissé (pas de clic)
audio::Envelope env;                     // percussive : attack / release
audio::StereoGain pan(0.5f);             // panorama à puissance constante
audio::Limiter limiter;                  // crête stéréo bornée
audio::VoicePool<8> voices;              // réservoir de voix (la plus ancienne volée)
```

## Réverbération (`audio/reverb.hpp`)

```cpp
#include <audio/reverb.hpp>

audio::Reverb reverb(48000.f);                          // Schroeder/Freeverb : 8 peignes + 4 passe-tout
reverb.SetMix(1.f);                                     // bus d'envoi : signal réverbéré seul
reverb.SetRoomSize(audio::Reverb::RoomSizeFor(1.2f));   // queue de 1,2 s (−60 dB)
reverb.Process(samples, n);                             // sur place
out = dry + samples[i] * amount / reverb.WetGain();     // `amount` : part réelle du son direct
```

Les huit peignes s'additionnent : sans la division par `WetGain()`, la queue sort 20 à 30 dB au-dessus
de l'entrée.

## Convolution et suréchantillonnage (`audio/convolution.hpp`)

`Convolver` applique une longue réponse impulsionnelle par blocs, à coût régulier ; `Oversampler`
exécute une distorsion à fréquence multipliée pour en écarter le repliement.

## Capture microphone (`audio/capture.hpp`)

`CaptureProcessor` reçoit des blocs du périphérique (thread audio) via une file SPSC sans verrou,
normalise en mono, puis applique gain, passe-haut (70 Hz par défaut), **noise gate à hystérésis**
(seuil, hystérésis, attaque/relâchement), limiteur doux et publie des métriques atomiques
(`rmsDb`, `peakDb`, `outputDb`, ouverture du gate, échantillons perdus, clip).

```cpp
audio::CaptureProcessor capture;
capture.Configure({.sampleRate = 48000, .gain = 1.5f, .gateThresholdDb = -42.f});
capture.PushInterleaved(interleavedStereo, 2);        // thread audio
auto n = capture.Pop(mono);                           // thread jeu
auto frame = capture.ProcessMono(std::span(mono).first(n));
if (frame.voiceActive) { /* envoyer la voix */ }
```

## Spatialisation 3D (`audio/spatial.hpp`)

`Spatializer::Evaluate` (pur) et `SpatialVoice` (filtres + lignes de retard) calculent distance,
panoramique ILD à puissance constante, retard interaural ITD (largeur de tête 17,5 cm), coupure
passe-bas d'occlusion, envoi réverbération et canal **radio** centré filtré.

```cpp
audio::SpatialVoice voice;
audio::SpatialSource src{.position = {2.f, 1.f, 0.f}, .gain = 0.8f, .occlusion = 0.4f};
voice.Process(src, listenerPose, 48000.f, monoIn, outL, outR);
```

`SpatialVoice` passe progressivement d'une position à la suivante au cours du bloc (gains et retards) : une
source ou une tête qui bouge vite ne produit pas de clic.

## Champ acoustique 3D (`audio/acoustic.hpp`)

`AcousticField` mesure le niveau de bruit en un point `(x, y, z)` en cumulant les sources
(impacts, pas, voix, machines, alarmes…) avec atténuation par distance, directivité, et
**occlusion** par rayons dans `physics::World` (3 rayons centre + largeur de tête, perte par mur
ou par propriétaire de triangle configurable, passe-bas d'occlusion). Il expose le niveau total,
le niveau par type, la source dominante (position/direction pour l'IA) et le point le plus
bruyant.

```cpp
audio::AcousticField field;
field.SetWorld(&world);
field.SetSource({.id = 7, .position = pos, .levelDb = 86.f, .kind = audio::NoiseSourceKind::Impact});
const auto ev = field.Evaluate(listenerPos);   // ev.totalDb, ev.dominantPosition, ev.dominantKind…
```

## Tests

```sh
cpp-maker test engine.audio
```
