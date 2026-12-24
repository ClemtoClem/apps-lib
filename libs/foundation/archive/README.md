# foundation.archive

Lecture et écriture en **flux** d'archives et de formats compressés : ZIP, 7z, RAR (lecture
seule), TAR (+ gzip / xz / bzip2 / zstd), gzip, bzip2, xz/LZMA/LZMA2, Zstandard, ISO 9660, avec
chiffrement AES. Espace de noms `archive`. Autonome (aucune dépendance hors `foundation.core`),
aucune exception : erreurs typées `ArchiveError`.

Points clés : détection du format par les **octets** (jamais par l'extension), extraction à débit
constant (une entrée de plusieurs Go s'extrait avec quelques Mo de mémoire), arborescence
virtuelle (`VirtualFs` + `Navigator`).

## Lecture

```cpp
#include <archive/archive.hpp>

auto archive = archive::Archive::Open("jeux.7z");
if (archive.IsError())
    return 1;

archive::Navigator &nav = archive.Value().Nav();
nav.ChangeDirectory("roms/gba");
for (archive::VirtualFs::NodeId id : nav.Glob("*.gba")) {
    const archive::VirtualFs::Node &n = archive.Value().Fs().Get(id);
    auto bytes = archive.Value().Read("/" + n.info.path);   // en mémoire
}

// En flux (une ROM lue directement, sans copie complète).
auto stream = archive.Value().OpenFile("roms/gba/jeu.gba");

// Extraire tout un dossier.
archive::ExtractStats stats = archive.Value().ExtractAll("sortie").Value();
```

## Écriture

```cpp
archive::VirtualFs fs;
fs.AddDiskPath("sauvegardes");               // ajoute un dossier du disque

archive::WriteOptions options;
options.compression = archive::Compression::LZMA2;
options.encryption  = archive::Encryption::AES256;
options.password    = "secret";

archive::WriteArchiveFile("sauvegardes.7z", archive::Format::SEVEN_ZIP, fs, options);
```

`PackPath` compacte un chemin du disque vers une archive ; `ConvertTo` convertit un format vers
un autre ; `Archive::SetPassword` déverrouille les entrées protégées.

## Flux binaire (`iostream.hpp`)

`archive::IOStream` (fichier, mémoire fixe ou extensible) expose des lectures / écritures
typées boutistes (`ReadU16Le`, `ReadU64Be`…), `Seek`, `Tell`, `ReadAll`. Il est réutilisable
seul comme flux binaire portable.

## Tests

```sh
cpp-maker test foundation.archive
```
