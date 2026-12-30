# engine.disasm

Désassembleur multi-architectures derrière une interface unique : x86-64 et x86 (Zydis),
ARM / Thumb (noyau `engine.consoles`), AArch64, MIPS32 et RISC-V 32/64. Les octets non
reconnus sont rendus en pseudo-instructions de données (`db`, `dcw`, `dcd`, `???`) et les
instructions compressées RVC en `c.insn`.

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
auto line = rea::Decode(code, sizeof(code), 0x1000, rea::Arch::AArch64);
if (line.IsOk())
    std::string_view mnemonic = line.Value().mnemonic;

// Balayage linéaire d'un tampon.
auto lines = rea::Disassemble(code, sizeof(code), 0x1000, rea::Arch::RiscV64);
```

## Architectures

`rea::Arch` : `X86_64`, `X86`, `Arm`, `Thumb`, `AArch64`, `Mips32`, `RiscV32`, `RiscV64`
(voir `rea::ArchName`, `rea::ArchFromName`).

## Tests

```sh
cpp-maker test engine.disasm
```
