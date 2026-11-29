# foundation.core

Briques de base du framework, en C++23 standard. Le module fournit le vocabulaire commun
(`Option`, `Result`, `String`…), les emprunts et wrappers RAII, le hachage 64 bits, les clés de
Morton, une table de hachage Robin Hood, une arène générationnelle et l'horloge / le journal.

**Espace de noms** : les types de vocabulaire (`Option`, `Result`, `Some`, `Ok`, `Err`, `NONE`,
`String`, `StringView`, `Ref`, `RefMut`, `Wrapper`, `Error`) sont dans l'**espace global** ; le
reste est dans `namespace core` (`core::RobinMap`, `core::Pool`, `core::morton`, `core::log`…).

## Vocabulaire : `Option`, `Result`, `Ref`, `Wrapper`

- `Option<T>` repose sur `std::optional<T>` ; `Result<T, E>` sur `std::expected<T, E>`.
  Fabriques : `Some(v)`, `NONE`, `Ok(v)`, `Err(e)`.
- `Ref<T>` / `RefMut<T>` : emprunts non propriétaires (`MakeRef`, `MakeRefMut`).
- `Wrapper<T, Deleter>` / `DeviceWrapper<D, T, Deleter>` : RAII de handles C (ressources SDL,
  GPU), `Borrowed<T>` pour les vues.

```cpp
#include <core/core.hpp>

Option<int> opt = Some(42);
int v = opt.Map([](int x) { return x * 2; }).UnwrapOr(0);

Result<int, StringView> parse = String("12").TryParseInt().OkOr(StringView("pas un nombre"));
if (parse.IsOk()) {
    int n = parse.Value();
}
```

## Chaînes : `String`, `StringView`, `unicode`

`String` dérive de `std::string`, `StringView` de `std::string_view`, avec l'API maison
(`Split`, `Join`, `Trim`, `Replace`, `TryParseInt`, `TryParseDouble`, `StartsWith`…).
`namespace unicode` fournit les conversions UTF-8/16/32.

```cpp
String s = "  a,b,c  ";
auto parts = s.Trim().Split(',');
String rejoint = String::Join(parts, "|");      // "a|b|c"
String::Format("{} + {} = {}", 2, 3, 5);
std::u16string u16 = unicode::ToUtf16(s);
```

## Hachage et Morton

- `core::Mix64`, `core::HashBytes`, `core::HashString`, `core::Fnv1a`, `core::Hasher<T>`.
- `core::morton::Encode3(x, y, z)` / `Decode3` (clé Z-order 3D, 21 bits/axe) : deux positions
  voisines ont des clés proches (localité des index et des régions).

## `core::RobinMap<K, V>`

Table de hachage Robin Hood à suppression par décalage arrière : recherche O(1), aucune pierre
tombale. API : `InsertOrAssign`, `Find`, `Contains`, `TryEmplace`, `Erase`, `operator[]`,
itération sur `Entry {key, value}`.

## `core::Pool<T>`

Arène générationnelle contiguë : `Emplace(...)` rend un `Handle {index, generation}` validable
(`operator bool`), `Get` renvoie `nullptr` si le slot est mort.

```cpp
core::Pool<std::string> pool;
core::Handle h = pool.Emplace("hello");
if (std::string *p = pool.Get(h)) { /* ... */ }
pool.Erase(h);
```

## Horloges et journal

`core::Stopwatch`, `core::FrameClock` (dt borné, fps lissé), `core::log::Info/Warn/Error`
(`std::format`, puits configurable via `SetSink`).

## Tests

```sh
cpp-maker test foundation.core
```
