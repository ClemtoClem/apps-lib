# foundation.events

Diffusion d'événements pour le jeu et les plugins : `Signal` (diffusion immédiate à priorités),
`EventBus` (files typées doublement tamponnées) et `NamedEvents` (événements nommés par hachage
64 bits). Espace de noms `events`.

## `Signal`

Diffusion immédiate, ordonnée par priorité ; un gestionnaire qui rend `true` consomme
l'événement (les suivants ne sont pas appelés). `Connection` est un jeton RAII.

```cpp
#include <events/events.hpp>

events::Signal<int> changed;
auto a = changed.Connect([](int v) { /* basse priorité */ }, 0);
auto b = changed.Connect([](int v) { return v > 5; }, 10);   // true = consommé
changed.Emit(9);      // b reçoit d'abord et consomme ; a n'est pas appelé
b.Disconnect();
```

## `EventBus`

Publication thread-safe, livraison par lot sur le fil principal (`Dispatch`).

```cpp
struct Damage { int amount; };
events::EventBus bus;
auto sub = bus.Subscribe<Damage>([](std::span<const Damage> evs) {
    for (const Damage &d : evs) { /* … */ }
});
bus.Publish(Damage{1});
bus.Dispatch();
```

## `NamedEvents`

Événements nommés (pour les plugins), clés hachées en 64 bits.

```cpp
events::NamedEvents<std::string> hooks;
auto c = hooks.On("world_load", [](const std::string &s) { /* … */ });
hooks.Emit("world_load", std::string("ok"));
```

## Tests

```sh
cpp-maker test foundation.events
```
