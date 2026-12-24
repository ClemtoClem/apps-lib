# foundation.script

Langage de script interprété pour les mods : valeurs, fermetures, classes avec héritage
multiple (une classe parente de script, plusieurs bases natives), modules (`import`),
`async`/`await`, énumérations, interfaces. Espace de noms `script`. Aucune exception :
l'interpréteur rend `Result<Value, ScriptError>`.

## Exécuter du code

```cpp
#include <script/script.hpp>

script::Interpreter vm;
auto r = vm.Run(R"(
    fn double(x) { return x * 2 }
    let v = double(21)
)", "demo.script");
if (r.IsOk()) {
    double v = r.Value().AsNumber();
}
vm.Check(source, file);          // analyse seule (diagnostic, sans exécution)
vm.RunFile("mods/core/init.script");
```

## Fonctions natives typées

`Bind` convertit une fonction C++ en fonction de script ; `Binder` enregistre un module.

```cpp
script::Binder(vm, "obj")
    .Fn("move", [&](double dx, double dy, double dz) { /* … */ })
    .Fn("name", [&] { return std::string("caisse"); });
```

## Classes natives C++ (`ClassBinder<T>`)

L'hôte expose une classe C++ au langage ; l'instance de script porte un état natif
(`std::shared_ptr`).

```cpp
struct Corps { double masse = 1.0; };
auto corps = script::ClassBinder<Corps>(vm, "PhysicsBody")
    .Method("push", [](Corps &c, double v) { /* c... */ })
    .Method("mass", [](Corps &c) { return c.masse; })
    .Class();
```

Côté script, les classes dérivent et appellent `this` / `super` :

```
class Caisse extends PhysicsBody {
    fn OnUse() { this.push(3.0); return this.mass(); }
}
```

Côté hôte, `Instantiate(cls, args, prepare)` prépare l'état natif avant `init`, puis
`CallMethod(instance, name, args)` invoque une méthode.

## Valeurs

`Value` couvre `Nil`, `Bool`, `Number`, `Text`, `Array` (liste), `Table` (map), `Function`,
`Class`, `Object` (instance), `Future` (promesse). Accès typé tolérant : `AsNumber(def)`,
`AsInt`, `AsString`, `AsList`, `AsMap`, `Get(key)`.

## Identité par adresse

Les fonctions, méthodes, classes et objets s'affichent avec leur adresse mémoire, sur la
largeur d'un pointeur (`FormatAddress`) : `<function 0xEFAB0458>` en 32 bits,
`<method 0x00005A3C9E4B3C10>`, `<class 0x…>`, `<builtin 0x…>`, `<Vec 0x…>`. Une méthode liée
(`obj.m`) porte l'adresse de la méthode de sa classe : elle reste la même d'un accès à l'autre.

| Script                       | C++ (`Interpreter`)    | Rôle                                                    |
|------------------------------|------------------------|---------------------------------------------------------|
| `id(v)`                      | `Value::Identity()`    | adresse (nombre), nil pour un scalaire                  |
| `inspect(v)`                 | `Inspect(v)`           | description : `kind`, `name`, `address`, `file`, `line`, `params`, `class`, `methods`, `value`… |
| `inspect(0x…)`, `inspect("0x…")` | `FindAddress(a)`   | retrouve la fonction, méthode, classe ou objet vivant à cette adresse |
| `symbols([sorte])`           | `Symbols(sorte)`       | liste des fonctions, méthodes et classes vivantes (`"all"` : natives comprises) |

## Tests

```sh
cpp-maker test foundation.script
```
