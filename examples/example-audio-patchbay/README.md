# example-audio-patchbay

Graphe audio complet : oscillateur, bruit coloré, clavier polyphonique, lecteur OGG / MP3
(SDL3_mixer), entrée et sortie au choix du périphérique, filtre, gain, mélangeur, retard,
écrêtage, réverbération, limiteur et visualisations.

```sh
cpp-maker run example-audio-patchbay
build/host/release/bin/example-audio-patchbay --frames=120 --screenshot=capture.png
```

| Touche | Action |
|---|---|
| Ctrl | modificateur de connexion |
| Espace | action |
| Échap | quitter |

![example-audio-patchbay](../../screenshots/example-audio-patchbay.png)
