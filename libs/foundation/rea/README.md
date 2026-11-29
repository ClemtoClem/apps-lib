# foundation.rea

Rétro-ingénierie de binaires x86-64 : chargement et indexation d'un ELF64, désassemblage
(Zydis embarqué), **lifting d'une fonction vers du C** lisible et recompilable, analyses de haut
niveau (chaînes, blocs de base, graphe d'appels, identité du binaire), recherche de signatures
d'algorithmes, et projet sérialisable en JSON. Espace de noms `rea`. Utilisé par l'application
`apps/rea`.

## Charger un ELF

```cpp
#include <rea/rea.hpp>

auto elf = rea::Elf::Load("/chemin/vers/binaire");
if (elf.IsError())
    return 1;

uint64_t entry = elf.Value().EntryPoint();
const rea::ElfSymbol *sym = elf.Value().FindSymbol("main");   // symboles
rea::SecurityReport sec = elf.Value().Security();             // PIE, NX, RELRO, canary…
```

## Désassembler et lifter

```cpp
const rea::ElfSymbol *add = elf.Value().FindSymbol("add");
uint64_t off = 0;
elf.Value().AddressToOffset(add->value, off);
auto insns = rea::Disassemble(elf.Value().Raw().data() + off, add->size, add->value);

rea::Function fn;
fn.name = "add"; fn.address = add->value; fn.instructions = insns;
rea::Signature sig = rea::InferSignature(fn);     // « int add(int a, int b) »
rea::String c = rea::LiftFunction(fn);            // corps C complet
```

## Analyses de haut niveau

```cpp
auto funcs = rea::AnalyzeFunctions(elf.Value());  // blocs de base, appels, xrefs
auto strings = rea::ExtractStrings(elf.Value(), 4);
rea::BinaryIdentity id = rea::DetectIdentity(elf.Value());   // langage, toolchain, stripped…

auto hits = rea::SearchSignatures(elf.Value(), rea::BuiltinSignatures());
```

## Projet (annotations persistées)

```cpp
rea::Project p;
p.binaryPath = "/chemin/vers/binaire";
p.arch = rea::Arch::X86_64;
p.Comment(0x401000, "fonction de démarrage");
p.Rename(0x401000, "start_main");
p.Save("analyse.json");
```

## Tests

```sh
cpp-maker test foundation.rea
```
