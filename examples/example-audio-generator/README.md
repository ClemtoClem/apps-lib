# example-audio-generator

Quatre oscillateurs PolyBLEP (`engine.audio`), choix du périphérique, oscilloscope, spectre et
vumètres. Démonstration du traitement du signal sans entrée-sortie (`audio::Oscillator`, FFT,
niveaux) branché sur un `sdl3::AudioStream`.

```sh
cpp-maker run example-audio-generator
build/host/release/bin/example-audio-generator --frames=120 --screenshot=capture.png
```

| Touche | Action |
|---|---|
| 1–4 | sélection d'un oscillateur |
| Espace | action |
| Échap | quitter |

![example-audio-generator](../../screenshots/example-audio-generator.png)
