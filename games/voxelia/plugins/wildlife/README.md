# Faune sauvage

Nouvelles espèces animées pour Voxelia, avec leurs modèles articulés (rigs),
leurs peaux, leurs objets et leurs recettes.

- **Cerf** (`wildlife:deer`) : forêts, clairières et taïgas. Farouche, il fuit si
  l'on approche debout ; accroupi (Maj), on peut s'approcher sans l'effrayer.
  Il suit le joueur qui tient une pomme. Laisse `wildlife:venison` (à cuire au
  four) et `wildlife:deer_pelt` (à tanner en cuir).
- **Sanglier** (`wildlife:boar`) : forêts sombres, taïgas et marais. Il charge
  lorsqu'il est provoqué et suit les carottes. Laisse `wildlife:boar_meat`,
  `wildlife:boar_pelt` et `wildlife:boar_tusk`.
- **Naturaliste** (`wildlife:ranger`) : PNJ marchand des clairières et forêts, échange peaux, défenses et plumes contre des émeraudes et vend des viandes rôties.
- **Chouette** (`wildlife:owl`) : forêts la nuit. Elle vole sans gravité, bat des
  ailes et fuit les approches brusques. Laisse `wildlife:owl_feather`, qui
  remplace la plume dans la recette des flèches.

## Recettes

- Cuisson au four : `wildlife:venison` → `wildlife:cooked_venison`,
  `wildlife:boar_meat` → `wildlife:cooked_boar_meat`.
- Artisanat : `wildlife:deer_pelt` → 2 `vanilla:leather` ; `wildlife:boar_pelt` → 3
  `vanilla:leather` ; flèche avec `wildlife:owl_feather` → 4 `vanilla:arrow`.

## Commande

- `/wildlife` ou `/wildlife info` : espèces, nombre d'individus autour du joueur et
  météo en cours.
- `/wildlife spawn <deer|boar|owl|ranger> [1..8]` : fait apparaître des individus près
  du joueur (rôle créatif ou supérieur).
- `/wildlife meteo` : météo et intensité lissée.

## Réglages du plugin

- `flee_distance` (7 blocs) : distance de fuite des animaux farouches.
- `flee_speed` (4 blocs/s) : vitesse de fuite.
- `lure_range` (9 blocs) : portée de l'appât tenu en main.
