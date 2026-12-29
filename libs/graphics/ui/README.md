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

Le builder retenu (`ui::WidgetBuilder`, `include/ui/builder.hpp`) expose aussi des fabriques
`ui::Row()`, `ui::Column()`, `ui::Box()`, `ui::Button(label)`, `ui::Text(...)`,
`ui::ProgressBar(...)`, `ui::Scroll()`, `ui::Custom(...)`, etc. Les widgets peuvent être liés
à l'état de l'application (`.Ref(...)`, `.Bind(...)`) et retrouver leur état (défilement,
focus, glissé, joystick) d'une reconstruction à l'autre via `CarryState`.

### Une interface inerte ne coûte presque rien

L'arbre se construit une fois avec les fabriques (`Column`, `Row`, `Label`…) ; ensuite
`Present` ne refait que le nécessaire :

- **style** : seulement pour un widget modifié ou dont l'état change (survol, focus…), et pour
  ses enfants s'ils en dépendent ;
- **mise en page** : seulement si un texte, un style géométrique, une visibilité, un défilement
  ou la taille de la zone change ; une couleur ne déplace rien ;
- **dessin** : seulement les widgets qui recoupent la zone visible ;
- **pointeur** : seulement les branches sous la souris ; un widget rogné ne reçoit pas de clic.

Pour en profiter :

- modifier l'arbre par `Widget::SetText`, `AddClass`, `SetVisible`… ou lier une variable
  (`Bind`, `BindVisible`) plutôt que le reconstruire ;
- lire avec `Widget::Peek()` ; `Get()` et `->` donnent un accès en écriture et forcent le
  recalcul du style du nœud ;
- donner à `Rebuild(clé, fabrique)` une clé qui ne change qu'avec la **structure**, jamais un
  compteur d'images, et construire l'arbre dans la fabrique ;
- ne pas garder de `Node *` après un `Root`, `Rebuild` ou `Patch`.

Une variable liée (`Bind`) est lue au début de l'image et réécrite à la fin si le widget l'a changée. Un rappel
(`OnClick`, `OnSubmit`…) peut y écrire : sa valeur l'emporte et le widget la montre à l'image suivante.

`Slider`, `SpinBox`, `VectorField` et les champs de `Form` acceptent un `math::F32Parameter` (défaut, bornes, pas,
décimales, unité). Un curseur suit alors le pas du réglage ; sans pas, il est continu.

`LastRenderStats()` donne `restyled`, `laidOut`, `rendered` et `culled` pour la dernière image.

## Joystick virtuel réutilisable

`include/ui/joystick.hpp` fournit les types et fonctions purs, testables sans UI :

```cpp
#include <ui/joystick.hpp>

// dx vers la droite, dy vers le bas (coordonnées écran), radius = course du bouton.
ui::JoystickValue v = ui::JoystickAxis(dx, dy, radius, /*deadzone=*/0.15f);
// v.x ∈ [-1, 1] (droite), v.y ∈ [-1, 1] (haut/avant), v.active
ui::JoyVec3 dir3 = ui::JoystickTo3D(v, /*vertical=*/0.f); // X droite, Z avant, Y vertical
```

- `JoystickAxis` inverse `dy`, applique la zone morte avec ré-étalement linéaire (pas de saut)
  et borne la magnitude à 1 dans le disque.
- `JoystickTo3D` projette l'axe sur le plan horizontal d'un monde 3D usuel (`X = x`,
  `Z = y`, `Y` fourni par l'appelant).
- `MakeJoystickGeometry` / `MakeJoystickGeometryAt` partagent la géométrie (disque de base,
  bouton, rayon, course) entre le dessin et la lecture du pointeur ; la variante `At` borne
  une base flottante dans le rectangle de contenu.

Widget retenu `wt::joystick` / fabrique `ui::Joystick()` :

```cpp
float joyX = 0.f, joyY = 0.f;

ui::Joystick()
    .Position(ui::Position::Absolute)
    .Left(16.f).Bottom(16.f)
    .Width(150.f).Height(150.f)
    .Deadzone(0.14f)
    .FloatingBase(true)      // base recentrée au point d'appui
    .JoystickVertical(0.f)   // composante Y de la sortie 3D
    .BindJoystick(joyX, joyY)
    .OnMove([](const ui::JoystickValue &v) { /* v.x, v.y, v.active */ })
    .OnMove3D([](const ui::JoyVec3 &v) { /* v.x, v.y, v.z */ });
```

Comportement : l'appui initialise le glissé (base flottante au pointeur, bornée dans la zone),
le glissé émet l'axe normalisé et déplace le bouton affiché, le relâchement ou la sortie
ramène au centre et émet un vecteur nul une fois. Le widget est focusable, a une taille
intrinsèque 120×120 et dessine un disque translucide avec anneau, repères cardinaux et bouton
ombré. `.BindJoystick(x, y)` synchronise la sortie vers les variables de l'application à
chaque image ; l'état est conservé lors des reconstructions de l'arbre.

## Adaptation responsive (`ui::Viewport`)

`include/ui/responsive.hpp` fournit `DetectViewport`, `MakeViewport`, `Breakpoint`
(`Compact`, `Medium`, `Expanded`), `Viewport::Scaled`, `TouchTarget`, `IsCompact`,
`IsExpanded`, ainsi que les helpers suivants :

| Helper | Rôle |
|---|---|
| `GetOrientation()`, `IsPortrait()`, `IsLandscape()` | orientation logique (`portrait` = hauteur ≥ largeur) |
| `Bounds()` | rectangle de travail (safe-area si valide, sinon écran complet) |
| `Insets()` | marges `SafeInsets` (gauche, haut, droite, bas) entre bord et safe-area |
| `BoundedContent(maxWidth, maxHeight = 0.f)` | rectangle centré borné dans `Bounds()` (0 = hauteur complète) |
| `Choose(portrait, landscape)` | choix de valeur selon l'orientation |
| `Columns(compact, medium, expanded)` | nombre de colonnes selon le breakpoint |
| `Gutter(compact, regular)` | marge adaptée au breakpoint, multipliée par `scale` |
| `Orientation` / `SafeInsets` | énumération d'orientation et structure de marges |

```cpp
const ui::Viewport vp = ui::MakeViewport(area.w, area.h, canvas.Scale(), area);
const float margin = vp.Gutter(10.f, 16.f);
const int columns = vp.Columns(1, 2, 3);
const float cardW = vp.Choose(area.w - margin * 2.f, 340.f);
```

Les applications calculent marges, colonnes et tailles de contrôles à chaque image ; rien
n'est mis en cache entre deux redimensionnements. Les safe-areas sont détectées depuis la
fenêtre SDL3 et transmises par `DetectViewport`.

## Fonctions transversales

- **Thèmes** : `ui::Theme` (couleurs) + feuilles CSS (`ui::StyleSheet::Load`, `ui.Sheet`) ;
  `graphics.app` fournit `MidnightTheme` / `LightTheme` / `ContrastTheme`.
- **Traductions** : module `foundation.i18n` (dossiers `i18n/` ou `lang/` découverts
  automatiquement, un JSON par langue, clés sémantiques) exposé par `ui/i18n.hpp`
  (`ui::I18n`, `ui.SetTranslator`, `ui::Tr`, `ui::TrF`, `ui::SystemLanguages`).
- **Factory builder** : tous les widgets sont disponibles en mode retenu (`ui::WidgetBuilder`), y
  compris les feuilles personnalisées (`ui::Custom`), le sélecteur de couleur avec identifiant
  (`ColorPicker(id, couleur, hauteur)`), l'indicateur de chargement animé (`ui::Spinner()`), les
  onglets avec icônes (`TabIcons(...)`), le glisser-déposer (`Draggable` / `DropTarget`, cible
  remontée aux ancêtres) et la mise à jour ciblée (`Ui::Patch(id, builder)`, `Ui::Rebuild(clé,
  builder)`, `Widget::SetText / SetChecked / SetColor / SetVisible / SetEnabled`). Les
  constructeurs acceptent `std::string_view` (`Placeholder`, `Tooltip`, `Title`, `Url`…).
- **Dock** : `ui::DockLayout` (régions ancrables à onglets déplaçables, Godot / Blender).
- **Raccourcis** : `ui::KeyMap` / `ui::KeyChord` (registre d'actions reconfigurables).
- **Catalogue** : `ui::CatalogEntry` + liste filtrable (aide intégrée).
- **Encadrement de fenêtre** : `ui::WindowFrame`, `ui::WindowChrome` (barre de titre dessinée).
- **Interface des scripts** : `ui::ScriptUi` (interface pilotée par le langage `foundation.script`).

## Tests

```sh
cpp-maker test graphics.ui
```

`tests/test_layout.cpp` et `tests/test_responsive.cpp` mettent réellement en page (renderer
logiciel) et simulent la souris. Suite actuelle : **100 tests**, dont :

- `Layout_JoystickGeometryAndAxis` — géométrie et conversion d'axe/deadzone 2D→3D ;
- `Retained_JoystickDragResetsAndMaps3D` — glissé, relâchement, retour au centre, callback 3D ;
- `Retained_JoystickFloatingBase` — base flottante bornée au rectangle ;
- `Responsive_OrientationAndHelpers` — orientation, safe-area, contenu borné, colonnes,
  gouttières, `Choose`.

> **Note** : les règles CSS `@media`/orientation ne sont pas interprétées par `css.cpp` ;
> l'adaptation responsive se fait dans le code de l'application via `ui::Viewport`.
