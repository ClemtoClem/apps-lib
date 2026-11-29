# example-ui

Catalogue complet du module `ui` (mode immédiat et retenu), thèmes et langues. Chaque onglet
présente une famille de widgets (contrôles, listes, tableaux, graphiques, code, fenêtres…).

```sh
cpp-maker run example-ui
build/host/release/bin/example-ui --tab=0 --lang=fr --theme=midnight --frames=120 --screenshot=capture.png
```

| Option | Rôle |
|---|---|
| `--tab=N` | onglet affiché au lancement |
| `--lang=fr\|en\|…` | langue |
| `--theme=midnight\|light\|contrast` | thème |

| Touche | Action |
|---|---|
| L | change la langue |
| T | change le thème |
| Échap | quitter |

Les thèmes (`MidnightTheme`, `LightTheme`, `ContrastTheme`) et les traductions (`ui::I18n`) y
sont démontrés (voir [`examples.md`](../examples.md) pour le détail du mécanisme).

![example-ui](../../screenshots/example-ui.png)
