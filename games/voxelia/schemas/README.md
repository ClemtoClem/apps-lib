# Schémas des données des plugins

Un fichier par genre de définition. Le Studio (panneau **Données**) en tire ses listes, ses
formulaires et ses contrôles : ajouter une clé ici suffit pour la rendre modifiable. Un plugin ajoute ou
complète des genres avec ses propres fichiers dans `<plugin>/schemas/` (même `kind` : les groupes s'ajoutent).

| Clé | Rôle |
|---|---|
| `kind` | identifiant du genre (nom affiché : `schema.kind.<kind>`) |
| `order`, `icon` | place et icône (Material Icons) dans la liste |
| `folder` | dossier des définitions ; tous ses `*.json` sont lus (`"recursive": false` : sans sous-dossiers) |
| `single` | un seul fichier par plugin, à sa racine (`plugin.json`, `config.json`), à la place de `folder` |
| `types` | valeurs de la clé `type` qui désignent ce genre ; absente : tout le dossier |
| `newFile` | fichier où le Studio écrit une nouvelle définition ; `{id}` : son nom |
| `sample` | définition de départ (l'`id` est ajouté) |
| `groups` | champs, par groupe (titre : `schema.group.<groupe>`) |

Types d'un champ : `text`, `longtext`, `message` et `longmessage` (texte visible : le JSON contient une clé i18n, le Studio montre et écrit la traduction), `bool`, `color`, `color1` (composantes de 0 à 1), `any`, `function` (fonction C++ déclarée par
`voxel::Function`), `texture`, `sound`, `file DOSSIER`, `int MIN MAX`, `float MIN MAX`, `vec2`, `vec3`,
`vec4`, `ivec2`, `ivec3`, `ivec4`, `range` (deux nombres, chacun facultatif), `ref GENRE` (plusieurs genres :
`ref block,item`), `tag` (étiquette ou bloc), `choice A B C`. `=VALEUR` à la fin donne la valeur prise en
son absence.

Composés : `["TYPE"]` est une liste, `{"clé": …}` un objet, `{"*": …}` un dictionnaire à clés libres,
`{"oneOf": [A, B]}` plusieurs écritures possibles.

Une clé absente du schéma reste visible et modifiable (« Autres propriétés »). Libellés et aides :
`schema.<genre>.<chemin>`, sinon `schema.field.<clé>` ; aide : même clé suivie de `.help`.
