# engine.disasm

Désassembleur multi-architectures derrière une interface unique : x86-64 (Zydis), ARM / Thumb
(noyau `engine.consoles`) et MIPS32 (interprétation d'opcodes). Les octets non reconnus sont
rendus en pseudo-instructions de données (`db`, `dcw`, `dcd`).

> **Espace de noms** : les fonctions vivent dans `namespace rea` (types partagés avec
> `foundation.rea`), malgré le nom du module : `rea::Decode`, `rea::Disassemble`, `rea::Line`,
> `rea::Arch`.

## API

```cpp
#include <disasm/disasm.hpp>

struct Line { uint64_t address; uint8_t size; std::string mnemonic; std::string operands; };
```

```cpp
// Décoder une instruction.
auto line = rea::Decode(code, sizeof(code), 0x1000, rea::Arch::Mips32);
if (line.IsOk())
    std::string_view mnemonic = line.Value().mnemonic;

// Balayage linéaire d'un tampon.
auto lines = rea::Disassemble(code, sizeof(code), 0x80000000, rea::Arch::Mips32);
```

## Architectures

`rea::Arch` : `X86_64`, `Arm`, `Thumb`, `Mips32` (voir `rea::ArchName`, `rea::ArchFromName`).

## Tests

```sh
cpp-maker test engine.disasm
```
