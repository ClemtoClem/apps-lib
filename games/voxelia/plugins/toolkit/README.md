# Outils communs

Bibliothèque pour les autres plugins : records enregistrés avec le monde, durées lisibles, décompte à l'écran.

```cpp
#include <toolkit/toolkit.hpp>
toolkit::Submit("race:ring", name, seconds, toolkit::Order::Time);   // vrai si c'est un record personnel
toolkit::Top("race:ring", 5);
toolkit::Countdown(3, players, start);
```

Ajoutez `toolkit` aux dépendances de `plugin.json` et `../toolkit/include` aux chemins de `plugin.toml`. Commande : `/records [tableau]`.
