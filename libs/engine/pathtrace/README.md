# engine.pathtrace

Traceur de chemins sur CPU : des images finales (lumière indirecte, ombres douces, reflets,
transparences, profondeur de champ) d'une scène de triangles, sans GPU ni fenêtre. Matériaux, ciel
et lampes reprennent les noms et les valeurs de `sdl3::Renderer3D` : une scène réglée en temps réel
garde son ambiance.

```cpp
#include <pathtrace/pathtrace.hpp>

pathtrace::Scene scene;
const int red = scene.AddMaterial({.color = {0.8f, 0.1f, 0.1f}, .roughness = 0.4f});
scene.AddMesh({positions, normals, uvs, indices, red}, transform);
scene.Build();

pathtrace::Film film(1280, 720);
for (int i = 0; i < 128; ++i)
	pathtrace::RenderPass(scene, camera, {}, film); // une passe = un échantillon par pixel
const std::vector<uint8_t> rgba = film.Resolve(exposure);
```

| Sujet | Choix |
|-------|-------|
| Accélérateur | BVH binaire, heuristique de surface sur 12 tranches |
| Surfaces | diffus de Lambert et GGX (normales visibles), Fresnel de Schlick, texture, relief |
| Verre | paroi mince : reflet de Fresnel, traversée droite teintée, sans réfraction |
| Lumières | ciel, soleil à disque réel, lampes et projecteurs, triangles émissifs (MIS) |
| Déterminisme | une graine par pixel et par passe : même image quel que soit le nombre de threads |

`Film` s'affiche à tout moment ; `RenderPass` accepte un drapeau d'annulation (`std::atomic<bool>`)
et laisse alors l'image intacte.

Limites : pas de réfraction ni de caustiques, une seule diffusion entre microfacettes (un métal très
rugueux est plus sombre que dans la réalité), pas de débruiteur, brouillard appliqué au premier
rayon seulement.
