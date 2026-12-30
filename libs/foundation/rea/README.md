# foundation.rea

Boîte à outils C++23 de **rétro-ingénierie de programmes compilés**, sans dépendance
externe obligatoire. Le module expose un modèle unifié (`rea::Binary`) qui détecte le format
par ses octets et l'indexe, puis des analyses de haut niveau : fonctions et graphe d'appels,
lifting C x86-64, chaînes, imports/exports, entités spécifiques aux formats, durcissement,
entropie, signatures d'algorithmes, règles YARA-lite, rapports et orchestration d'outils
externes (Ghidra, JADX, apktool, Frida, ADB, binutils…) dont celles de `re-tools`.

Espace de noms `rea`. Utilisé par l'application [`apps/rea`](../../../apps/rea/README.md).

## Formats reconnus

| Famille | Ce qui est extrait |
|---|---|
| **ELF 32/64**, petit ou grand boutiste, toutes machines | segments, sections, symboles, fonctions, imports/exports, notes (build-id…), interpréteur, dépendances `DT_NEEDED`/SONAME/RPATH/RUNPATH, durcissement PIE/NX/RELRO/canary/FORTIFY |
| **PE/COFF 32/64** | sections, imports directs et différés, exports (y compris redirections), ressources, certificats Authenticode, PDB (CodeView), TLS callbacks, symboles COFF, sous-système, ASLR/NX/CFG/SEH |
| **PE/.NET** | métadonnées ECMA-335 : assembly, version, culture, MVID, références d'assemblies, types/classes/interfaces, champs, méthodes et signatures décodées, P/Invoke, ressources, jeton d'entrée |
| **Mach-O 32/64 et universel (fat)** | segments, sections, symboles `nlist`, dylibs/rpath/install name, UUID, plateforme/minos/sdk, `LC_MAIN`/`LC_UNIXTHREAD`, `LC_FUNCTION_STARTS`, signature de code |
| **WebAssembly** | sections, types, imports/exports, fonctions, noms personnalisés (`name`), mémoire/tables/globales, start |
| **Java / JAR** | classe `.class` (pool de constantes, champs, méthodes, `Code`, `SourceFile`) ; archive JAR (manifeste, classes, main-class) |
| **Android DEX / APK** | en-tête DEX, chaînes, types, prototypes, classes, méthodes (flags, code, instructions), manifeste binaire AXML (package, versions, permissions, composants), signatures v1/v2/v3, bibliothèques natives, Flutter |
| **Bytecodes** | Python `.pyc` (version, en-tête, début de désassemblage marshal), Lua 5.1–5.4, Erlang BEAM (atomes, exports/imports, module) |
| **ROM / firmware** | NES (iNES), Game Boy/Color, Game Boy Advance (titre, logo, checksums), Nintendo DS, Nintendo 64 (ordre des octets), Mega Drive/Genesis, PlayStation PS-X EXE, SNES |
| **Archives** | ZIP/JAR/APK, 7z, RAR, TAR(+gzip/xz/bzip2/zstd), ISO via `foundation.archive` : inventaire des entrées |

Les formats inconnus restent accessibles en **données brutes** (`BinaryFormat::Raw`) pour un
désassemblage linéaire avec l'architecture choisie.

## Charger et inspecter n'importe quel programme

```cpp
#include <rea/rea.hpp>

auto loaded = rea::Binary::Load("/chemin/vers/programme");
if (loaded.IsError())
    return 1;
const rea::Binary &bin = loaded.Value();

bin.Format();          // BinaryFormat::Elf, Pe, DotNet, MachO, Wasm, Apk, Firmware…
bin.FormatDetail();    // « ELF64 LE », « PE32+ (.NET) », « DEX 035 »…
bin.Architecture();    // rea::Arch::X86_64, AArch64, Arm, Thumb, Mips32, RiscV32/64…
bin.EntryPoint();
bin.Sections();        // adresse, offset, taille, drapeaux, entropie
bin.Symbols();         // nom, adresse, taille, fonction/objet/import/export
bin.Imports();         // nom, bibliothèque, adresse IAT/PLT, ordinal
bin.Exports();         // nom, adresse, ordinal, redirection
bin.Dependencies();    // needed, soname, dylib, assembly, P/Invoke…
bin.Entities();        // classes, méthodes, champs, ressources, composants, fichiers…
bin.Metadata();        // clé/valeur par groupe (elf, pe, dotnet, macho, wasm, apk, dex…)
bin.Security();        // PIE/ASLR, NX/DEP, RELRO, canary, FORTIFY, CFG, SEH, signature
bin.Hashes();          // CRC-32, MD5, SHA-1, SHA-256
bin.Strings(4);        // chaînes ASCII avec section/adresse/offset

// Traduction d'adresse virtuelle ↔ offset fichier
uint64_t offset = 0;
if (bin.AddressToOffset(bin.EntryPoint(), offset)) { /* bin.Raw().data() + offset */ }

// Analyse unifiée : fonctions, blocs, appels, références de données,
// entropie par section/blocs, signatures, YARA et identité du programme
rea::BinaryAnalysis analysis = rea::AnalyzeBinary(bin);
analysis.identity.language;   // « C », « C++ », « Rust », « Go », « .NET », « Swift »…
analysis.identity.toolchain;  // « GCC 15.2.0 », « rustc 1.100.0 », « MSVC linker 14.0 »…
analysis.functions;           // instruction, blocs, calls, callers, dataRefs, decompilable
analysis.strings;
analysis.signatures;          // AES, SHA-1/256/512, MD5, BLAKE2, ChaCha20, CRC32, Base64…
analysis.yara;                // packers/runtimes détectés ou règles fournies
analysis.entropyRegions;
```

Pour un binaire x86-64 stripé, `AnalyzeBinary` découvre aussi les fonctions à partir des
appels (`call rel32`), des prologues `endbr64` et du point d'entrée, puis construit le graphe
d'appels. Les fonctions sont limitées aux sections exécutables et les tailles sont bornées.

## Lifting C et signatures

```cpp
const rea::Function *f = /* … */;
rea::Signature sig = rea::InferSignature(fn);   // convention System V AMD64
rea::String code = rea::LiftFunction(fn);        // pseudo-C lisible et recompilable

auto hits = rea::SearchSignatures(bin, rea::ExtendedSignatures());
```

## Règles YARA-lite

```cpp
auto parsed = rea::ParseYaraRules(R"(
    rule PackerDemo : packer {
        meta:
            author = "analyse"
        strings:
            $m = { 4D 5A ?? 90 }
            $s = "UPX!" nocase
            $w = "wide" wide
        condition:
            any of them
    }
)");
if (parsed.IsOk()) {
    auto matches = rea::MatchYaraRules(bin, parsed.Value());
    // all of them, any of them, N of them, $a and not $b, parenthèses…
}
auto builtins = rea::BuiltinYaraRules(); // UPX, MPRESS, VMProtect, Themida, PyInstaller…
```

Les motifs texte acceptent `nocase`, `wide` et `ascii`; les motifs hexadécimaux acceptent
`??`, `?A`, `A?` et les sauts `[n]` / `[n-m]`.

## Outils externes (`re-tools` inclus)

`rea::DetectTools()` inventorie sans les lancer les outils présents dans `$RE_TOOLS_DIR`,
`re-tools/bin`, les sous-dossiers de `re-tools` (Ghidra, JADX, apktool, frida, adb,
il2cppdumper…) et `$PATH`. Les commandes sont construites en listes d'arguments (jamais de
shell) et exécutées avec délai maximal, sortie bornée et arrêt du groupe de processus.

```cpp
for (const rea::ExternalTool &t : rea::DetectTools())
    if (t.available) std::printf("%s %s → %s\n", t.id.c_str(), t.version.c_str(), t.path.c_str());

// Décompilation Java/Kotlin (APK, DEX, JAR, classe) → dossier
auto r1 = rea::DecompileWithJadx("/tmp/app.apk", "/tmp/app-jadx");

// Décodage APK (manifeste, ressources, smali) → dossier
auto r2 = rea::DecodeApkWithApktool("/tmp/app.apk", "/tmp/app-apktool");

// Ghidra headless : écrit DecompileAll.java puis décompile toutes les fonctions en C
auto r3 = rea::DecompileWithGhidra("/tmp/binaire", "/tmp/ghidra-work", "/tmp/binaire.c");

// Commande personnalisée / processus direct
rea::ProcessResult out = rea::RunProcess({"/usr/bin/readelf", "-h", "/bin/ls"}, {}, 5000);
```

`BuildJadxCommand`, `BuildApktoolCommand`, `BuildGhidraDecompileCommand`,
`BuildFridaTraceCommand` et `BuildAdbDevicesCommand` exposent les lignes de commande
construites.

## Rapports

```cpp
std::string md = rea::BuildMarkdownReport(bin, analysis, &project);
std::string js = rea::BuildJsonReport(bin, analysis, &project);
rea::ExportReport(bin, analysis, "/tmp/rapport.json", "json", &project);
```

Le rapport JSON contient format, architecture, empreintes, durcissement, sections/segments,
symboles, imports/exports, dépendances, entités, métadonnées, fonctions (instructions et
pseudo-C), chaînes, signatures, YARA, entropie et annotations.

## Désassemblage multi-architectures (`engine.disasm`)

`engine.disasm` expose `rea::Decode`/`rea::Disassemble` pour **x86-64 et x86**, **ARM**,
**Thumb**, **AArch64**, **MIPS32** et **RISC-V 32/64**. Les opcodes inconnus ou les
instructions compressées RVC non décodées sont rendus en données brutes.

## ELF détaillé et projet

L'API historique reste disponible : `rea::Elf::Load` (désormais ELF 32/64, LE/BE),
`rea::AnalyzeFunctions`, `rea::ExtractStrings`, `rea::DetectIdentity`, `rea::LiftFunction`,
`rea::ExportC`, `rea::SearchSignatures`, et `rea::Project` (annotations JSON).

```cpp
rea::Project p;
p.binaryPath = "/tmp/binaire";
p.Comment(0x401000, "fonction de démarrage");
p.Rename(0x401000, "start_main");
p.Save("/tmp/analyse.json");
```

## Dépendances

`foundation.core`, `foundation.dataio` (JSON du projet et des rapports),
`foundation.archive` (lecture des archives et empreintes SHA/CRC). Aucune exception
(`Result<T, String>`), aucune bibliothèque externe obligatoire.

## Tests

```sh
cpp-maker test foundation.rea
```
