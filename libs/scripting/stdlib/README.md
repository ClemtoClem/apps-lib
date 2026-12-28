# scripting.stdlib

Bibliothèque standard du langage script : des modules natifs (C++) que les scripts importent
comme des modules écrits en script. Elle expose une large part de la bibliothèque (`foundation`,
`engine.audio`, `platform.sdl3`, `graphics.ui`, `graphics.app`) pour écrire de vrais programmes,
avec ou sans interface graphique. L'interpréteur en ligne de commande est
[`scriptx`](../../../apps/scriptx/README.md).

```script
const fs = import "fs"
const json = import "json"
const array = import "array"

let config = json.parse(fs.read("config.json"))
let mesures = array.from(config.valeurs)
print("moyenne :", mesures.mean(), "écart-type :", mesures.std())
```

## Modules

| Module    | Contenu                                                                                     |
|-----------|---------------------------------------------------------------------------------------------|
| `sys`     | `args`, `script`, `platform`, `env`, `setenv`, `exit(code)`, `write`, `eprint`, `input`, `cpu_count`, `pid` |
| `time`    | `now`, `clock`, `ms`, `sleep`, `date`, `format` (strftime), `iso`                            |
| `random`  | `seed`, `random`, `uniform`, `int`, `gauss`, `choice`, `shuffle`, `sample` (reproductible)   |
| `fs`      | `read`, `write`, `append`, `read_lines`, `write_lines`, `read_bytes`, `write_bytes`, `exists`, `is_file`, `is_dir`, `size`, `mtime`, `list`, `walk`, `glob`, `mkdir`, `remove`, `rename`, `copy`, `temp_dir`, `cwd` |
| `path`    | `join`, `dirname`, `basename`, `stem`, `ext`, `with_ext`, `abs`, `normalize`, `relative`, `is_abs`, `split` |
| `json`    | `parse`, `stringify(valeur [, indentation])`                                               |
| `csv`     | `parse`, `records` (tables par en-tête), `format` (listes ou tables)                         |
| `text`    | `replace`, `split`, `join`, `find`, `count`, `pad_left`, `center`, `slice`, `length` (UTF-8)… |
| `re`      | `test`, `match`, `find_all`, `replace`, `split` (ECMAScript, motifs validés avant usage)     |
| `array`   | tableaux `float64` natifs : arithmétique vectorisée, `sum` compensée, `dot`, `std`, `sorted`, `cumsum`, `map`… parallélisés au-delà de 65 536 éléments |
| `sql`     | `open([fichier])` → `exec(requête, paramètres…)`, `script`, `tables`, `save`, `load`      |
| `archive` | `list`, `read`, `extract`, `pack` (ZIP, 7z, TAR, gzip… détectés par les octets)             |
| `pdf`     | `new()` → `page`, `text`, `line`, `rect`, `ellipse`, `image`, `link`, `bookmark`, `save`   |
| `image`   | `new`, `load` → `get`, `set`, `fill`, `rect`, `line`, `circle`, `grayscale`, `resize`, `save` (PNG) |
| `dsp`     | `tone`, `window`, `spectrum` (FFT), `frequencies`, `filter`, `rms`, `peak`, `db`           |
| `noise`   | `seed`, `noise2`, `noise3`, `fbm`, `ridged` (simplex)                                      |
| `process` | `run(commande)` → `{code, out}`, `shell`, `cwd`, `chdir`                                   |
| `gui`     | `run(options, setup, update, draw)` : fenêtre, widgets (`ui.*`), dessin 2D (`Canvas`)        |
| `storage` | fichiers d'un seul dossier (`Options::storage`) : `read`, `write`, `load`/`save` (JSON), `list`… |

Les erreurs (fichier absent, JSON invalide, motif incorrect, tailles différentes…) sont des
erreurs du script, localisées (`fichier:ligne:colonne`), jamais un arrêt du programme hôte.

## Interface graphique

```script
const gui = import "gui"
let n = 0
gui.run({title: "Compteur", width: 480, height: 320}, fn() {
    let label = ui.label("0", {anchor: "center", font_size: 48})
    ui.button("+1", fn(b) { n += 1 ; label.text = str(n) }, {anchor: "bottom", offset: [0, -40]})
}, fn(dt) { }, fn(c) { c.circle(240, 80, 30, "#e07a5f") })
```

Options de `gui.run` : `title`, `width`, `height`, `resizable`, `vsync`, `frames` (arrêt après N
images) et `screenshot` (capture PNG de la dernière image), utiles en intégration continue.

## Profils : code de confiance ou code tiers

| Profil                    | Modules                                                                 | Usage                         |
|---------------------------|-------------------------------------------------------------------------|-------------------------------|
| `Profile::Full` (défaut)  | tous                                                                    | `scriptx`, outils             |
| `Profile::Sandboxed`      | `time` (sans `sleep`), `random`, `json`, `csv`, `text`, `re`, `array`, `noise`, `dsp`, + `storage` si un dossier est donné | plugins de Voxelia, scripts des projets Sandbox |

En profil confiné, aucun module ne touche aux fichiers, aux processus, aux fenêtres ni à
l'environnement, et `print` reste celui de l'hôte. `Options::modules` restreint encore la liste.

Le module `storage` (`Options::storage`, quota `Options::storageQuota`, 64 Mo par défaut) lit
et écrit dans **un seul dossier** : `read`, `write`, `append`, `load` / `save` (JSON), `exists`,
`remove`, `list`, `used`, `quota`. Les noms sont relatifs (`"scores/niveau1.json"`) ; `..`, un
chemin absolu et tout caractère hors `[A-Za-z0-9_.-/]` sont refusés.

```cpp
stdlib::Options options;
options.profile = stdlib::Profile::Sandboxed;
options.storage = worldDir / "script_data";
stdlib::Install(vm, options);
```

## Intégration (C++)

```cpp
#include <stdlib/stdlib.hpp>

script::Interpreter vm;
stdlib::Options options;
options.args = {"--verbose"};
options.gui = false;                                   // refuse les fenêtres (serveur, tests)
options.out = [](std::string_view s) { /* … */ };      // capture de print
auto session = stdlib::Install(vm, options);
vm.SetModuleLoader(stdlib::ProjectLoader({"src", "lib"}));  // import "outils" → src/outils.script

auto r = vm.Run(source, "main.script");
if (!r && stdlib::IsExit(r.Error()))
    return session->exitCode.value_or(0);              // sys.exit(code)
```

## Performances

Les modules natifs travaillent en C++ : un calcul vectorisé avec `array` est environ **10 fois
plus rapide** que la même boucle en Python pur (2 M d'éléments × 20 passes : 0,32 s contre
3,1 s). Le code interprété lui-même (appels de fonctions et de méthodes) reste plus lent que
CPython 3.14 : voir le tableau de [`scriptx`](../../../apps/scriptx/README.md#performances).

## Compilation et tests

```sh
cpp-maker build scripting.stdlib
cpp-maker test scripting.stdlib      # 11 tests : chaque module exercé par des scripts
```
