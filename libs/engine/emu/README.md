# engine.emu

Cadre d'émulation matérielle, inspiré de l'architecture de MAME, en C++23 standard (aucune
dépendance hors `foundation.core`). Espace de noms `emu`.

| MAME | `emu` | Rôle |
|------|-------|------|
| `device_t` | `emu::Device` | Nœud de l'arbre de périphériques : étiquette, enfants possédés (`std::unique_ptr`), cycle `Start` → `Reset` → `Stop`, `State()` |
| `running_machine` | `emu::Machine` | Racine, ordonnanceur, `RunFrame`, `Reset`, `SaveState` / `LoadState`, `StepInstruction` |
| `device_scheduler`, `emu_timer` | `emu::Scheduler` | Temps en tops de l'horloge maîtresse (entier 64 bits), tranches jusqu'au prochain temporisateur, quantum d'entrelacement |
| `device_execute_interface` | `emu::Executable` | Processeur : `Execute()` consomme `m_icount`, diviseur d'horloge, suspension |
| `address_space` | `emu::AddressSpace` | Bus paginé : mémoire directe, gestionnaires, miroirs, banques ; lecture et écriture séparées |
| `save_item` | `emu::StateArchive` | Un seul chemin de code pour sauver et charger ; lecture hors bornes impossible |
| `screen_device`, `sound_stream`, `ioport`, `nvram_device` | `emu::Screen`, `SoundStream`, `InputPort`, `Nvram` | Périphériques génériques |
| `device_state/disasm_interface` | `emu::Debuggable` | Registres nommés, compteur ordinal, désassemblage, bus du programme |
| liste `GAME()` | `emu::SystemRegistry` | Systèmes disponibles : nom, extensions, fabrique de machine |

## Points de conception

- **Temps exact** : un temporisateur armé pendant l'exécution d'un processeur écourte la tranche
  en cours (`AbortSlice`) ; l'évènement tombe au cycle demandé.
- **États robustes** : chaque périphérique a son bloc préfixé de son chemin et de sa taille. Un
  état d'une autre machine, d'une autre version ou tronqué est refusé avant toute modification ;
  si un bloc se révèle incohérent pendant l'application, la machine est réinitialisée.
- **Bus** : une plage alignée sur les pages est un pointeur par page (aucun appel) ; les plages
  partielles ou servies par un gestionnaire passent par une liste de plages de la page.

## Exemple

```cpp
#include <emu/emu.hpp>
#include <emu/system.hpp>

auto machine = emu::SystemRegistry::Create("gbc");   // fabrique d'un système enregistré
machine->Start();
for (int i = 0; i < 60; ++i)
    machine->RunFrame();                              // une image à la fois
machine->SaveState("partie.state");
machine->Stop();
```

Les systèmes concrets (Game Boy / Color, Game Boy Advance, Nintendo DS, NES) vivent dans
[`engine.consoles`](../consoles/README.md), qui place leurs cœurs dans cet arbre `emu`.

## Tests

```sh
cpp-maker test engine.emu
```
