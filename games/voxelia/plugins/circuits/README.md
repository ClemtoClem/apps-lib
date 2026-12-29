# Circuits

Redstone circuits, after the Luanti modpack *Mesecons* (Jeija and others): its ideas, pictures and sounds; the code is new.
Current is on or off and never fades, so there is nothing to count: a wire reaches as far as `maxLength` allows.

- **Wire**: right click the top of a block with redstone in hand. Wires climb one step, unless a block sits above the lower one.
- **Sources**: lever, button (1 s stone, 1.6 s wood), pressure plate (stone: creatures and players; wood: dropped items too), daylight
  sensor, player detector, clock, block of redstone. A lever, button or plate also powers whatever touches the block that carries it.
- **Logic**: the redstone torch is on while the block carrying it is off. The gates (NOT, AND, NAND, OR, NOR, XOR) send their
  output the way their arrow points. The repeater waits 0.1 to 0.4 s: right click to change it.
- **What obeys**: lamps, pistons (12 blocks at most), sticky pistons (they pull one block back), doors, trapdoors and shutters,
  TNT, note blocks (right click for the next note; the block underneath picks the instrument).

Four features turn parts of it off or tune them: `wires`, `pistons`, `openings`, `sensors`.

| File | Role |
|---|---|
| `src/network.cpp` | the current: wires, gates, delays, clocks and sensors, saving |
| `src/pistons.cpp` | moving blocks and whoever stands in the way |
| `src/inputs.cpp` | placing, clicks, plates, blocks changed near a circuit |
| `config.json` | roles given to blocks of other plugins, instruments, blocks a piston cannot push |

To make a block take part, give it a `circuit` section (see `schemas/block.json`): `role`, `on`, and `other`, the block it becomes when it
switches. For a block of another plugin, add it to `circuits.blocks` in `config.json`.

`tools/luanti/import_circuits.py` writes everything except `src/`, `plugin.json`, `plugin.toml`, `schemas/` and this file: change the blocks
there, or stop running it.
