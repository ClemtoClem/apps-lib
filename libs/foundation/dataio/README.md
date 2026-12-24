# foundation.dataio

Lecture et écriture de formats de données (JSON, XML, YAML, INI, TOML, CSV, CSS, HTML,
glTF 2.0) à travers un **arbre commun `dataio::Node`** indépendant du format, plus des flux
binaires (varint / zigzag, CRC-32, RLE), Base64 et l'export de maillages (OBJ / MTL / STL /
PLY). Espace de noms `dataio`. Aucune exception : les opérations risquées rendent
`Option<T>` / `Result<T, E>`.

## Arbre commun `Node`

`Node` (objet ou tableau) manipule des `NodePtr` (`std::shared_ptr`). Fabrication par
`Node::MakeObject()`, `MakeArray()`, `MakeString`, `MakeInt`, `MakeFloat`, `MakeBool` ;
lecture tolérante par `AsInt(def)`, `AsString(def)`, `AsBool(def)`…

```cpp
#include <dataio/dataio.hpp>

dataio::JsonDocument doc;
doc.DecodeStr(R"({"app":{"name":"Demo","version":1}})");
dataio::NodePtr root = doc.GetRoot();
root->Get("app")->Set("version", dataio::Node::MakeInt(2));
String out = doc.EncodeStr();          // reflète la mutation
```

## Codecs et registre

`dataio::DocumentFactory` : `CreateByName`, `CreateByFilename` (choix du codec par extension) ;
chaque codec (`JsonDocument`, `XmlDocument`, `YamlDocument`, `IniDocument`, `TomlDocument`,
`CsvDocument`, `CssDocument`, `HtmlDocument`) décode et encode le même arbre.

```cpp
auto yml = dataio::DocumentFactory::Instance().CreateByFilename("scene.yaml");
yml->DecodeFile("scene.yaml");
dataio::JsonDocument json;
json.SetRoot(yml->GetRoot());
String js = json.EncodeStr();
```

## JSON de commodité

`ParseJson` / `LoadJsonFile` rendent `Result<NodePtr, ParseError>` ; `WriteJson` / `SaveJsonFile`
sérialisent avec indentation. `ReplaceJsonArrayElement` réécrit un élément sans toucher aux
commentaires ni à la mise en forme du reste (utilisé par Voxelia Studio).

## Flux binaires et utilitaires

```cpp
dataio::ByteWriter w;
w.PutVarUint(n).PutString("id").PutBlob(bytes);
auto data = w.Take();

dataio::ByteReader r(data);
uint64_t n = r.GetVarUint();
String id = r.GetString();

uint32_t crc = dataio::Crc32(data);                       // CRC-32
std::string b64 = dataio::Base64Encode(data);             // Base64
```

## glTF 2.0 et export de maillages

- `dataio::gltf` : lecture (`ParseJson`, `LoadBuffers`, accès aux buffers / accesseurs /
  nœuds / scènes) et écriture (`gltf_writer` : `SceneDescription`, `MeshDescription`,
  `AnimationDescription`, `SaveScene`).
- `dataio::mesh_export` : `EncodeObj` / `EncodeStlBinary` / `EncodePly`, `SaveMesh`.

## Tests

```sh
cpp-maker test foundation.dataio
```
