# scriptx

Interpréteur du langage script en ligne de commande, à la manière de `python3` : exécute un
fichier, une commande isolée, un projet complet ou une console interactive. Tous les modules de
[`scripting.stdlib`](../../libs/scripting/stdlib/README.md) sont importables (`fs`, `json`, `sql`,
`array`, `pdf`, `gui`…).

```sh
scriptx                                  # console interactive
scriptx outil.script fichier.csv -v      # fichier ; les arguments vont dans sys.args
scriptx -c 'print(1 + 2)'                # commande isolée
scriptx mon_projet                       # projet (scriptx.toml ou main.script)
scriptx -m outils.nettoyage              # module trouvé dans les chemins d'import
cat prog.script | scriptx -              # programme lu sur l'entrée standard
scriptx --new mon_projet                 # crée un projet prêt à lancer
scriptx examples/compteur.script         # application graphique
```

## Options

| Option            | Effet                                                                 |
|-------------------|-----------------------------------------------------------------------|
| `-i`              | ouvre la console après l'exécution (les variables restent accessibles)  |
| `-I dossier`      | ajoute un dossier d'import (répétable)                                |
| `--check`         | analyse la syntaxe sans exécuter (tous les fichiers d'un projet)      |
| `--no-gui`        | interdit l'ouverture de fenêtres                                      |
| `--time`          | affiche la durée d'exécution                                          |
| `--max-steps N`   | arrête un programme au-delà de N étapes                               |
| `--modules`       | liste les modules natifs                                              |
| `-V`, `-h`        | version, aide                                                         |

Codes de sortie : `0` succès, `1` erreur du programme, `2` mauvaise utilisation, `130`
interruption (Ctrl+C), sinon la valeur de `sys.exit(code)`. Un fichier peut commencer par
`#!/usr/bin/env scriptx`.

Les erreurs montrent la ligne fautive :

```
erreur : outil.script:2:13: variable inconnue 'nope'
 2 | let b = a + nope
   |             ^
```

## Imports

`import "outils"` cherche `outils.script` puis `outils/init.script` ; les points désignent des
sous-dossiers (`import "net.http"` → `net/http.script`). Ordre de recherche : dossiers `-I`,
dossier du programme (ou dossiers du projet), puis la variable d'environnement `SCRIPTX_PATH`
(dossiers séparés par `:`). Un nom ne peut pas sortir de ces dossiers (`..` refusé).

## Projets

```
mon_projet/
├── scriptx.toml
├── README.md
└── src/
    ├── main.script
    └── salutations.script
```

```toml
[project]
name = "mon_projet"
version = "0.1.0"
entry = "src/main.script"   # défaut : main.script, sinon src/main.script
paths = ["src"]             # dossiers d'import (défaut : celui de l'entrée et la racine)
args = []                   # arguments par défaut
gui = true                  # false : pas de fenêtre
```

Le manifeste est facultatif : un dossier qui contient `main.script` est déjà un projet.

## Console

Les définitions persistent d'une entrée à l'autre ; la valeur d'une expression est affichée
(pas celle d'une affectation). Une entrée dont un bloc, une liste ou une chaîne n'est pas refermé
continue sur la ligne suivante (`...`). Ctrl+C interrompt l'exécution en cours sans quitter.
Commandes : `:help`, `:quit`, `:modules`, `:vars`, `:symbols [sorte]`, `:load fichier`, `:time`.

Les fonctions, méthodes et classes s'affichent avec leur adresse, qui les identifie :

```
>>> fn f(n) { return n * 2 }
>>> f
<function 0x00005A3C9E4B21F0>
>>> class Vec { fn norme() { return 0 } }
>>> Vec
<class 0x00005A3C9E4B3A80>
>>> Vec().norme
<method 0x00005A3C9E4B3C10>
>>> inspect(0x00005A3C9E4B21F0).name
"f"
>>> :symbols
  0x00005A3C9E4B3A80  class     Vec
  0x00005A3C9E4B21F0  function  f  <console>:1
  0x00005A3C9E4B3C10  method    Vec.norme  <console>:1
```

`id(v)` rend l'adresse (nombre), `inspect(v | adresse | "0x…")` la description (`kind`,
`name`, `address`, `file`, `line`, `params`, `class`, `methods`, `value`…) et `symbols([sorte])`
la liste des fonctions, méthodes et classes vivantes.

```
>>> fn carre(x) {
...     return x * x
... }
>>> carre(12)
144
>>> const json = import "json"
>>> json.stringify({a: [1, 2]})
"{\"a\":[1,2]}"
```

## Performances

Meilleur de 3 exécutions, build release, comparé à Python 3.14.4 sur la même machine :

| Programme                                     | scriptx | python3 | Rapport               |
|-----------------------------------------------|--------:|--------:|-----------------------|
| boucle numérique (5 M itérations)             | 0,42 s  | 0,45 s  | **1,1× plus rapide**  |
| calcul vectorisé (`array`, 2 M × 20 passes)   | 0,32 s  | 3,09 s  | **9,8× plus rapide**  |
| chaînes (200 k `str`, `join`, `split`)        | 0,08 s  | 0,06 s  | 1,2× plus lent        |
| listes                                        | 0,22 s  | 0,19 s  | 1,2× plus lent        |
| appels récursifs (`fib(30)`)                  | 0,21 s  | 0,08 s  | 2,5× plus lent        |
| appels de méthodes (200 k objets)             | 0,16 s  | 0,05 s  | 3,5× plus lent        |

Le démarrage est comparable (moins de 10 ms, ~9 Mo). Les boucles numériques et tout ce qui passe
par les modules natifs sont plus rapides que Python. Les appels de fonctions et de méthodes
interprétés restent plus lents : l'interpréteur parcourt l'arbre syntaxique, alors que CPython
exécute un bytecode spécialisé. Pour combler cet écart, il faudrait un compilateur vers un
bytecode à registres (avec des emplacements indexés pour les champs d'objets).

## Compilation et tests

```sh
cpp-maker build scriptx release
cpp-maker test scriptx      # 7 tests : options, modes, projets, console, Ctrl+C
```
