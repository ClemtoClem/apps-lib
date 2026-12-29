# foundation.math

Mathématiques de jeu, `constexpr` quand possible, dans la convention Vulkan / SDL_GPU
(profondeur [0, 1], matrices colonne-majeure). Espace de noms `math`. Aucune dépendance hors
`foundation.core`.

## Vecteurs, matrices, quaternions

`FVector2/3/4`, `IVec2/3`, `FMatrix4`, `FQuaternion`, `FAABB`, `FPlane`, `FFrustum`, `FRay`,
ainsi que les fonctions libres de forme GLSL (`Dot`, `Cross`, `Length`, `Normalize`, `Reflect`,
`TRS`, `Slerp`, `Radians`, `Degrees`…).

```cpp
#include <math/math.hpp>
using namespace math;

FVector3 a{1, 0, 0}, b{0, 1, 0};
FVector3 n = Cross(a, b);                       // {0, 0, 1}

FQuaternion q = FQuaternion::AxisAngle({0, 1, 0}, PI * 0.5f);
FMatrix4 trs = TRS({1, 2, 3}, q, {2, 2, 2});

FMatrix4 vp = FMatrix4::Perspective(1.2f, 1.6f, 0.1f, 100.f)
            * FMatrix4::LookAt({0, 0, 0}, {0, 0, -1}, {0, 1, 0});
FFrustum frustum = FFrustum::FromMatrix(vp);
bool visible = frustum.Intersects(FAABB{{-1, -1, -10}, {1, 1, -8}});
```

## Réglages

`math::F32Parameter` et `math::I32Parameter` (`math/parameter.hpp`) réunissent la valeur par défaut, les bornes, le pas,
les décimales et l'unité d'un réglage. Une valeur par défaut hors des bornes ou un pas nul ne compile pas.

```cpp
inline constexpr math::F32Parameter kRadius{0.06f, 0.005f, 0.5f, 0.005f, 3, " m"};
float r = kRadius.Clamp(read);   // hors bornes : ramené ; NaN : valeur par défaut
r = kRadius.Snap(r);             // défaut ± un nombre entier de pas
```

## Bruit et hasard

`math::SimplexNoise` (bruit simplex 2D/3D, `Fbm` pour le bruit fractal, `Ridged` pour les crêtes)
et `math::Rng` (xoshiro256\*\*).

```cpp
math::SimplexNoise noise(seed);
float h = noise.Fbm2(x * 0.01f, z * 0.01f, 6);   // relief
math::Rng rng(42);
int de = rng.NextInt(1, 7);
```

## Couleurs et dégradés (`math/color.hpp`)

`Color` (RGBA 8 bits, `FromHex`), `Hsv`/`Hsl` et conversions, gamma sRGB↔linéaire,
`ColorGradient` (dégradé multi-points). Les couleurs nommées viennent de
`sdl3::Color::FromName()` (une seule palette pour toute la bibliothèque).

```cpp
math::Color tomato = *math::Color::FromHex("#ff6347");
math::ColorGradient g;
g.AddPoint({0.f, {255, 0, 0}});
g.AddPoint({1.f, {0, 0, 255}});
math::Color mid = g.Sample(0.5f);                // violet
```

## Courbes et géométrie

- `math/bezier.hpp` : `Bezier`, `BezierDerivative` (de Casteljau), carreaux `Bezier2`.
- `math/curve.hpp` : `Curve` à clés `Constant`/`Linear`/`Cubic` (courbes d'animation).
- `math/octree.hpp` : `Octree` (requêtes rayon / AABB / sphère / point) pour le picking.
- `math/polygon.hpp` : aire signée, point dans un polygone, triangulation (avec trous, et 3D
  planaire).
- `math/rect.hpp` : `Rect<T>` (géométrie 2D, `Intersects`, `Inflate`, `ClipBy`).
- `math/range.hpp` : `NumericRange<T>` (bornes normalisées, `Clamp`, `Sample`).

## Tests

```sh
cpp-maker test foundation.math
```
