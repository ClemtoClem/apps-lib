# platform.sdl3

Wrapper C++ de SDL3 et de ses bibliothèques compagnes, l'**unique dépendance externe** du
projet. Il couvre le contexte, la fenêtre, les événements, l'audio, les entrées, les
entrées-sorties (dont le réseau `SDL_net` et les processus), le rendu 2D (`Renderer`, `Canvas`)
et **le rendu 3D sur SDL_GPU** (shaders SPIR-V embarqués, `Renderer3D`, scènes, maillages).
Espace de noms `sdl3`.

## Organisation

| Dossier | Contenu |
|---|---|
| `sdl3/core/` | `SdlContext`, `Window`, `EventsManager`, `time`, `thread`, `system`, `power`, `locale`, `log`… |
| `sdl3/input/` | `input` (clavier/souris/manette), `gamepad_store` (registre partagé des manettes par GUID), `audio` (`AudioStream`, `AudioDecoder`), `mixer`, `joystick`, `touch`… |
| `sdl3/io/` | `filesystem`, `iostream`, `process` (création de processus), `command_runner` (suite de commandes en arrière-plan), `net`, `storage`, `dialog`, `tray`… |
| `sdl3/render/` | `render` (`Renderer`), `canvas` (`Canvas`, atlas de glyphes), `gpu` (`GpuDevice`), `render3d` / `renderer3d` / `scene3d` / `mesh3d` (rendu 3D), `ttf`, `image`, `svg`… |

`SDL3_image`, `SDL3_ttf`, `SDL3_mixer` et `SDL3_net` sont intégrés au wrapper.

## Contexte et fenêtre

```cpp
#include <sdl3/sdl3.hpp>

sdl3::SdlContext ctx;
sdl3::Window window = sdl3::Window::Create("Démo", 1280, 720);
sdl3::EventsManager events;
// boucle : events.Update(); events.KeyScan(SDL_SCANCODE_ESCAPE)…
```

## Rendu 2D et canvas

`sdl3::Renderer` dessine des lots (rectangles, texte via l'atlas de glyphes `sdl3::Font`,
géométrie par sommet) ; `sdl3::Canvas` en est une façade pratique.

```cpp
sdl3::Canvas canvas(renderer);
canvas.FillRect({0, 0, 1280, 720}, sdl3::Rgba(20, 24, 32));
canvas.Text({10, 10}, font, 16, sdl3::Rgba(255, 255, 255), "Bonjour");
canvas.Present(dt);
```

## Manettes et registre partagé

`sdl3::Gamepad` expose les boutons, les axes normalisés et le GUID stable du modèle.
`sdl3::GamepadStore` enregistre chaque manette utilisée par sa référence GUID dans le fichier
commun à toutes les applications apps-lib `$XDG_DATA_HOME/apps-lib/gamepads.json` (par défaut
`~/.local/share/apps-lib/gamepads.json`) : nom, type, mapping SDL de la manette et profils
JSON par application (`SetProfile` / `Profile`). Les applications retrouvent ainsi la
configuration d’une manette déjà utilisée ailleurs.

```cpp
sdl3::GamepadStore store;
store.Remember(gamepad);                                  // GUID, nom, type, mapping SDL
store.SetProfile(gamepad.GetGuid(), "mon-app", R"({"deadzone":0.25})");
```

## Lecture audio

`AudioStream::OpenPlayback(spec, périphérique, fill, user)` ouvre un flux dont SDL réclame le son au fil de
la lecture : latence minimale, sans file à remplir d'avance. `fill` s'exécute sur le thread audio (ni verrou
ni attente) et `user` doit vivre plus longtemps que le flux. La lecture démarre par `Resume`.

## Rendu 3D (SDL_GPU)

`sdl3::GpuDevice` crée un device SDL_GPU (SPIR-V) partageable avec le renderer 2D ;
`sdl3::Renderer3D` rend des maillages (`sdl3::MeshData`), lumières, ombres et environnement.

```cpp
sdl3::GpuDevice gpu;
sdl3::Renderer3D renderer(gpu, window);
renderer.AddMesh(sdl3::MeshData::Box(1.0f));
renderer.Render(camera);
```

- **Segments** : `Line`, `DashedLine` et `WireBox` prennent un `LineStyle` (couleur d'écran, opacité,
  épaisseur en pixels, `onTop` pour rester visible derrière un objet). Le trait est lissé et garde son
  épaisseur à toute distance ; un trait large puis un plus fin donnent un liseré.
- **Textures** : `CreateTexture(…, srgb)` pour une photo ou un dessin (convertis en lumière linéaire),
  `ReplaceTexture` pour en changer le contenu, `ReleaseTexture` pour rendre l'identifiant.
- **Relief** : `Material::bump` (mètres) lit la hauteur dans le canal alpha de la texture. La silhouette
  ne change pas, et le relief est sans effet en `triplanar`.
- **Lampes** : `PointLight::box` arrête la lumière aux murs d'une pièce ; `SpotLight::castShadow` donne
  des ombres portées à un spot (atlas de quatre cartes).
- **Occlusion ambiante** : `AmbientOcclusion` (`strength`, `radius`) assombrit les angles et les fentes ;
  il faut une profondeur relisible (`DepthSampleable`) et une caméra en perspective.

Les shaders GLSL (`libs/platform/sdl3/shaders/`) sont compilés hors ligne en SPIR-V embarqué par
`tools/compile_shaders.sh` : aucune compilation à l'exécution.

## Ressources RAII

Le vocabulaire du wrapper (`Option`, `Result`, `String`, `Ref`, `Wrapper`) vient de
`foundation.core` ; les handles SDL sont enveloppés par `Wrapper` / `DeviceWrapper`.

## Tests

```sh
cpp-maker test platform.sdl3
```

## Polices

`sdl3/render/font_catalog.hpp` choisit les fichiers dans des listes ordonnées de candidats :
polices de `assets/fonts`, puis Linux, Android, Windows et macOS.

| Usage | Police livrée |
|---|---|
| interface | Noto Sans, Noto Sans Bold |
| code | JetBrains Mono |
| japonais, chinois simplifié | Noto Sans JP, Noto Sans SC (`assets/fonts/Noto/CJK`, licence OFL) |

Un caractère absent de la police du texte est cherché dans `FallbackChain()` puis ajouté à
l'atlas existant. `SetTextLanguage("zh-CN")` choisit la variante des idéogrammes. Les variables
`APPS_LIB_FONT` et `APPS_LIB_MONO_FONT` remplacent la police d'interface et celle du code.
