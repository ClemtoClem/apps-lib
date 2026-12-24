# scripting

Bindings of the library for the script language: importable native modules (files, JSON, SQL, archives, PDF, images, DSP, numeric arrays, GUI) and the standalone runtime

Couche dédiée au langage script (`foundation.script`) : elle donne aux scripts l'accès au
reste de la bibliothèque. Elle vient après `graphics` dans l'ordre des couches, car elle peut
s'appuyer sur toutes les autres.

| Module | Rôle |
|--------|------|
| [`stdlib`](stdlib/README.md) | bibliothèque standard : `sys`, `fs`, `json`, `sql`, `array`, `pdf`, `image`, `dsp`, `gui`… |

L'interpréteur en ligne de commande est l'application [`scriptx`](../../apps/scriptx/README.md).

```sh
cpp-maker add module scripting <nom>     # ajouter un module
cpp-maker build scripting.*               # compiler tous ses modules
cpp-maker test scripting.*                # exécuter leurs tests
```
