# engine.physics

Physique de jeu simple et robuste : corps mobiles (boîtes alignées sur les axes, sphères)
contre un décor de triangles statiques et des maillages cinématiques qui suivent une
transformation. Espace de noms `physics`. Dépendances : `foundation.math`, et
`foundation.ecs` pour le pont optionnel (`physics/ecs.hpp`).

## Concepts

| Élément | Rôle |
|---|---|
| **Décor statique** | soupe de triangles rangée dans une grille de hachage (`AddTriangles`) |
| **Maillages cinématiques** | triangles dans leur repère local, placés par une matrice que l'application change à chaque image (`AddMesh` + `SetTransform`) : porte qui tourne, plateau qui monte ; les corps les heurtent avec leur forme exacte |
| **Corps** | boîte (test des axes séparateurs contre un triangle, 13 axes) ou sphère (point le plus proche) ; sortie le long de l'axe de moindre pénétration |
| **Corps contre corps** | séparation selon les masses et impulsion avec rebond ; seules les paires dont les boîtes se recouvrent sont testées (balayage trié sur X) |
| **Pas fixe** | `Step(dt, gravité)` avec sous-pas : pas d'effet tunnel aux vitesses de jeu |

Les propriétaires (`UserId`) relient corps et triangles aux objets de l'application
(groupe d'un document, entité ECS : `Entity::Bits()`) ; `kWorld` désigne le décor sans
propriétaire.

## Corps (`Body`)

Un corps se configure par ses champs : `center`, `half` (demi-dimensions d'une boîte),
`velocity`, `shape` (`Box` / `Sphere`), `radius`, `mass`, `bounce`, `friction`,
`stepHeight` (> 0 : franchit les marches de cette hauteur sans sauter), `gravityScale`
(0 : flottabilité neutre, poisson), `drag` (frein du milieu, 1/s), `dynamic`
(faux : immobile, placé par l'application), `ghost` (traversable : signale seulement ses
contacts), `ignoreUser` (propriétaire dont les corps sont traversés : un objet porté et son porteur),
`enabled`. Après le pas : `grounded` et `touching` (propriétaires touchés).

## Exemple

```cpp
#include <physics/world.hpp>

physics::World world;

// Décor : le sol (deux triangles).
const math::FVector3 sol[] = {
    {-100, 0, -100}, {100, 0, -100}, {100, 0, 100},
    {-100, 0, -100}, {100, 0, 100}, {-100, 0, 100},
};
world.AddTriangles(sol);

// Un corps qui tombe.
auto b = physics::Body::MakeSphere({0, 5, 0}, 0.5f);
b.bounce = 0.3f;
auto id = world.AddBody(b);

// Simulation à pas fixe.
world.Step(1.0f / 60.0f, {0, -9.81f, 0});
const physics::Body &res = world.GetBody(id);
bool auSol = res.grounded;

// Rayon (picking, sonde du sol).
auto hit = world.Raycast({{0, 10, 0}, {0, -1, 0}}, 50.0f);
```

## Pont ECS (`physics/ecs.hpp`)

Le monde physique peut être une ressource d'un `ecs::World` : `AttachBody` / `AttachMesh`
créent le corps et ajoutent les composants `RigidBody` / `KinematicMesh` (+ `Position`) ;
`StepSystem(world, dt)` place les corps immobiles et les maillages, avance le monde, puis
recopie les corps dynamiques. Gravité : ressource `Gravity` (défaut −9,81 m/s² en Y).

```cpp
physics::AttachBody(world, e, physics::Body::MakeSphere({0, 5, 0}, 0.5f));
schedule.Add("physique", physics::StepSystem);
```

## Tests

```sh
cpp-maker test engine.physics
```

Fonctions de contact utilisables seules : `BoxTriangle`, `SphereTriangle`,
`ClosestOnTriangle`, `BodyOverlap`, `RayTriangle`.
