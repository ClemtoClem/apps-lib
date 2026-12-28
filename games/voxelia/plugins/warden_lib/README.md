# Garde (commun)

Bibliothèque des plugins de modération : journal (20 000 lignes gardées) et avertissements, dans la base du monde.

```cpp
#include <warden/warden.hpp>
warden::Log(name, "place", block, cell);
const int count = warden::Warn(name, reason);          // diffuse « player_warned »
for (const warden::Entry &e : warden::History(name)) …
```

Ajoutez `warden_lib` aux dépendances de `plugin.json` et `../warden_lib/include` aux chemins de `plugin.toml`.
