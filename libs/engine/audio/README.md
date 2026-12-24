# engine.audio

Traitement du signal audio **sans entrée-sortie** (les flux passent par `sdl3::AudioStream`).
Espace de noms `audio`. Trois en-têtes : `dsp.hpp` (oscillateurs, analyse, filtres),
`synth.hpp` (briques de synthèse temps réel), `reverb.hpp` (réverbération Freeverb).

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

audio::Reverb reverb;                    // Schroeder/Freeverb : 8 peignes + 4 passe-tout
float out = reverb.Process(input);
```

## Tests

```sh
cpp-maker test engine.audio
```
