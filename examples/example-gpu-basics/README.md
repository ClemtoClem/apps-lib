# example-gpu-basics

API SDL_GPU brute par le wrapper : shaders SPIR-V, pipelines plein / filaire, tampons, texture
avec mipmaps, trois échantillonneurs et test de profondeur.

```sh
cpp-maker run example-gpu-basics
build/host/release/bin/example-gpu-basics --frames=120 --screenshot=capture.png   # triangle
build/host/release/bin/example-gpu-basics --cube --frames=120 --screenshot=cube.png
```

| Option | Rôle |
|---|---|
| `--cube` | affiche un cube texturé (mipmaps, échantillonneurs) au lieu du triangle |

| Touche | Action |
|---|---|
| Échap | quitter |

![example-gpu-basics (cube)](../../screenshots/example-gpu-basics.png)
