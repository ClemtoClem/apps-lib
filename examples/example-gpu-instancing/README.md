# example-gpu-instancing

Instanciation massive : jusqu'à 100 000 objets statiques et 20 000 dynamiques, élimination par
cellules, **un appel instancié par matériau** et mesures CPU.

```sh
cpp-maker run example-gpu-instancing
build/host/release/bin/example-gpu-instancing --statics=100000 --frames=120 --screenshot=capture.png
```

| Option | Rôle |
|---|---|
| `--statics=N` | nombre d'objets statiques |

| Touche | Action |
|---|---|
| Échap | quitter |

![example-gpu-instancing](../../screenshots/example-gpu-instancing.png)
