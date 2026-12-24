# example-renderer

API brute de `sdl3::Renderer` dessinée dans une **texture cible** : rectangles, lignes, cercles
et géométrie colorée par sommet. Montre aussi le clavier, la souris, la molette, les fichiers
déposés et un journal lisible.

```sh
cpp-maker run example-renderer
build/host/release/bin/example-renderer --frames=120 --screenshot=capture.png
```

| Touche | Action |
|---|---|
| ZQSD / WASD / flèches | déplacer les éléments |
| Espace | action |
| Molette / dépôt de fichiers | interactions démontrées |
| Échap | quitter |

![example-renderer](../../screenshots/example-renderer.png)
