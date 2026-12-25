# Faune sauvage

Nouvelles espèces animées pour Voxelia, avec leurs modèles articulés (rigs),
leurs peaux, leurs objets et leurs recettes.

- **Cerf** (`faune:deer`) : forêts, clairières et taïgas. Farouche, il fuit si
  l'on approche debout ; accroupi (Maj), on peut s'approcher sans l'effrayer.
  Il suit le joueur qui tient une pomme. Laisse `faune:venison` (à cuire au
  four) et `faune:deer_pelt` (à tanner en cuir).
- **Sanglier** (`faune:boar`) : forêts sombres, taïgas et marais. Il charge
  lorsqu'il est provoqué et suit les carottes. Laisse `faune:boar_meat`,
  `faune:boar_pelt` et `faune:boar_tusk`.
- **Naturaliste** (`faune:ranger`) : PNJ marchand des clairières et forêts, échange peaux, défenses et plumes contre des émeraudes et vend des viandes rôties.
- **Chouette** (`faune:owl`) : forêts la nuit. Elle vole sans gravité, bat des
  ailes et fuit les approches brusques. Laisse `faune:owl_feather`, qui
  remplace la plume dans la recette des flèches.

## Recettes

- Cuisson au four : `faune:venison` → `faune:cooked_venison`,
  `faune:boar_meat` → `faune:cooked_boar_meat`.
- Artisanat : `faune:deer_pelt` → 2 `core:leather` ; `faune:boar_pelt` → 3
  `core:leather` ; flèche avec `faune:owl_feather` → 4 `core:arrow`.

## Commande

- `/faune` ou `/faune info` : espèces, nombre d'individus autour du joueur et
  météo en cours.
- `/faune spawn <deer|boar|owl|ranger> [1..8]` : fait apparaître des individus près
  du joueur (rôle créatif ou supérieur).
- `/faune meteo` : météo et intensité lissée.

## Réglages du mod

- `flee_distance` (7 blocs) : distance de fuite des animaux farouches.
- `flee_speed` (4 blocs/s) : vitesse de fuite.
- `lure_range` (9 blocs) : portée de l'appât tenu en main.
