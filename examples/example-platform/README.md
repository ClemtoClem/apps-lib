# example-platform

Application complète sur `graphics.app` : des carrés rebondissent dans la fenêtre, la simulation
avance par **pas fixes** (réglables de 10 à 240 Hz) et le rendu **interpole** entre les deux
derniers états — le mouvement reste fluide même avec une simulation lente. Un panneau affiche
les mesures en direct (FPS, fréquence, interpolation).

```sh
cpp-maker run example-platform
# essai automatique :
build/host/release/bin/example-platform --frames=120 --screenshot=capture.png
```

| Touche | Action |
|---|---|
| ↑ / ↓ | fréquence de simulation (10 → 240 Hz) |
| I | bascule l'interpolation (la désactiver à 10 Hz montre la différence) |
| Espace | change les couleurs |
| Échap | quitter |

La barre de titre personnalisée porte des boutons ; l'horloge (`FixedStepClock`) est celle de
`app::Application`.

![example-platform](../../screenshots/example-platform.png)
