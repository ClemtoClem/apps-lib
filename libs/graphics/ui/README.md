# graphics.ui

Interface graphique en deux volets : un mode **immédiat** (`ui::Context`) et un mode
**retenu** (`ui::Ui`, arborescence de widgets), sur le canvas 2D de `platform.sdl3`. Espace de
noms `ui`.

## Mode immédiat (`ui::Context`)

```cpp
#include <ui/ui.hpp>

ui::Context &u = app.Ui();
u.BeginColumn(area);
u.Label("Titre", u.Style().textStrong, 18);
if (u.Button("OK"))
    /* … */;
u.EndColumn();
```

Widgets immédiats : boutons, champs, bascules, curseurs, listes, tableaux, arbres, menus
(`MenuBar`, `ContextMenu`), fenêtres flottantes, modales, infobulles, sélecteurs de couleur et
de date, éditeur de code, graphiques (`PlotView`, `Scope`, `SpectrumView`), graphe de nœuds
(`NodeGraph`), vue 3D (`Viewport3D`)… La mise en page se fait par colonnes / lignes / zones
défilantes, ou par feuilles de style CSS.

## Mode retenu (`ui::Ui`)

Arborescence déclarative de widgets (inspirée de Flutter), reconstruite à chaque image.

```cpp
ui::Ui ui;
ui.Root("app").Column([&](ui::Builder &b) {
    b.Text("titre", "Mon application");
    b.Button("bouton", "Action").OnPressed([] { /* … */ });
});
ui.Begin(input, dt);
ui.Render();
ui.End();
```

## Fonctions transversales

- **Thèmes** : `ui::Theme` (couleurs) + feuilles CSS (`ui::StyleSheet::Load`, `ui.Sheet`) ;
  `graphics.app` fournit `MidnightTheme` / `LightTheme` / `ContrastTheme`.
- **Traductions** : `ui::I18n` (fichiers JSON par langue, clés `id`, `id.tooltip`, `id.N`…),
  `ui.SetTranslator`, `ui::Tr`.
- **Dock** : `ui::DockLayout` (régions ancrables à onglets déplaçables, Godot / Blender).
- **Raccourcis** : `ui::KeyMap` / `ui::KeyChord` (registre d'actions reconfigurables).
- **Catalogue** : `ui::CatalogEntry` + liste filtrable (aide intégrée).
- **Encadrement de fenêtre** : `ui::WindowFrame`, `ui::WindowChrome` (barre de titre dessinée).
- **Interface des scripts** : `ui::ScriptUi` (interface pilotée par le langage `foundation.script`).

## Tests

```sh
cpp-maker test graphics.ui
```

`tests/test_layout.cpp` met réellement en page (renderer logiciel) et simule la souris.
