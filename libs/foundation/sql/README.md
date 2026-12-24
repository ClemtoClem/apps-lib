# foundation.sql

Base de données embarquée sans dépendance : tables en colonnes typées, un sous-ensemble SQL
(requêtes préparées, planificateur), index de hachage (clé primaire) et **B+arbre** (index
secondaires), instantané binaire avec CRC-32, et un **`RegionStore`** de blobs partitionné par
régions de Morton. Espace de noms `sql`.

## Tables et index

```cpp
#include <sql/sql.hpp>

sql::Database db;
db.ExecuteScript(R"(
    CREATE TABLE player (id INT PRIMARY KEY, name TEXT, level INT INDEX, score REAL);
    INSERT INTO player VALUES (1, 'Ada', 12, 1520.5), (2, 'Bob', 7, 830.0);
)");
```

Une table est une colonne typée (`int64`, `double`, `string`, `Blob`) + un masque de NULL ;
identifiants de lignes stables (emplacements libres réutilisés). Index : clé primaire en
`RobinMap`, index secondaires en B+arbre (nœuds de 64 entrées, feuilles chaînées).

## SQL et planificateur

Le plan est choisi automatiquement : égalité sur clé primaire → hachage ; égalité / plage sur
colonne indexée → B+arbre ; `ORDER BY` sur colonne indexée → lecture ordonnée avec arrêt
anticipé. Le plan choisi est rendu dans `ResultSet::plan`.

```cpp
auto r = db.Execute("SELECT name FROM player WHERE level >= 10 ORDER BY score DESC");
if (r.IsOk()) {
    std::string_view name = r.Value().At(0, 0).AsText();
    std::string plan     = r.Value().plan;      // ex. "btree range(level)"
}

auto ins = db.Prepare("INSERT INTO player VALUES (?, ?, ?, ?)");
db.Execute(ins.Value(), {sql::Value(3), sql::Value("Cyd"), sql::Value(15), sql::Value(2210.0)});
```

## `RegionStore`

Partitionnement par région de Morton, journal en ajout seul par région, compaction triée par
clé, API asynchrone sur le pool : `Load`, `Save`, `Erase`, `LoadAsync`, `SaveAsync`,
`Flush`. `MortonBoxRanges` découpe une boîte en intervalles de clés Z contigus pour interroger
le B+arbre par plages.

```cpp
sql::RegionStore store;
store.SaveAsync(pool, key, blob);
store.Flush();
```

## Instantané

`SaveSnapshot(path)` / `LoadSnapshot(path)` écrivent une image CRC de la base (écriture
atomique) — c'est le format `.docdb` de `engine.document` et `world.vqdb` de Voxelia.

## Tests

```sh
cpp-maker test foundation.sql
```
