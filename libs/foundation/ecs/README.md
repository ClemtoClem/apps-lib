# foundation.ecs

ECS à archétypes orienté débit : composants en colonnes contiguës (SoA) alignées sur 64 octets,
requêtes avec cache incrémental d'archétypes, `ParEach` parallèle, création en masse, tampons de
commandes et ressources. Espace de noms `ecs`.

## Composants et entités

```cpp
#include <ecs/ecs.hpp>

struct Position { float x, y, z; };
struct Velocity { float x, y, z; };
struct Frozen {};

ecs::World world;
ecs::Entity e = world.Spawn(Position{1, 2, 3});
world.Add(e, Velocity{2, 0, 0});
world.Add(e, Frozen{});

// Création en masse (une réservation, une boucle par colonne).
world.SpawnBatch(200'000, Position{0, 0, 0}, Velocity{1, 2, 3});
```

Un **archétype** est un ensemble exact de composants ; `Add<T>` / `Remove<T>` retrouvent
l'archétype cible en O(1) après la première transition (graphe d'arêtes). Le relogement des
types trivialement copiables est un `memcpy`.

## Requêtes

`MakeQuery<A, const B>().Without<C>()` ne réexamine que les nouveaux archétypes à chaque appel.

```cpp
auto q = world.MakeQuery<Position, const Velocity>().Without<Frozen>();
q.Each([](Position &p, const Velocity &v) { p.x += v.x * 0.016f; });
q.ParEach([](Position &p, const Velocity &v) { p.y += v.y; });   // lots de 8 192, pool de jobs
size_t n = q.Count();
```

## Modifications différées

Pendant une itération, on enregistre dans un `CommandBuffer` (un par fil) puis `World::Apply`,
ou `World::Defer` (verrou).

```cpp
ecs::CommandBuffer cb;
world.MakeQuery<Position>().Each([&](ecs::Entity ent, Position &) { cb.Despawn(ent); });
world.Apply(cb);
```

## Ressources et ordonnanceur

```cpp
world.SetResource<int>(42);
int *r = world.GetResource<int>();

ecs::Schedule schedule;
schedule.Add("physique", physics::StepSystem);
schedule.Run(world, dt);
```

## Tests

```sh
cpp-maker test foundation.ecs
```
