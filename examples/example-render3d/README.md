# example-render3d

Trois scènes `sdl3` (rendu 3D du wrapper) : un cube ; géométries, PBR et lumières ; ombres, ciel,
verre, instances et particules — avec réglages en direct.

```sh
cpp-maker run example-render3d
build/host/release/bin/example-render3d --scene=0 --frames=120 --screenshot=capture.png
```

| Option | Rôle |
|---|---|
| `--scene=N` | scène : `0` cube, `1` géométries/PBR/lumières, `2` ombres/ciel/verre/instances/particules |

| Touche | Action |
|---|---|
| Échap | quitter |

![Scène 0 — cube](../../screenshots/example-render3d-scene0.png)

![Scène 1 — géométries, PBR, lumières](../../screenshots/example-render3d-scene1.png)

![Scène 2 — ombres, ciel, verre, particules](../../screenshots/example-render3d-scene2.png)
