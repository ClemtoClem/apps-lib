# Voxelia mods

Each mod is a **directory** under `games/voxelia/mods/`. Its entry point is the
`init.script` file; any additional files in `scripts/*.script` are loaded after
it, in name order. Script files use the `.script` extension.

```
games/voxelia/mods/
  welcome/
    init.script            # entry point (hooks, commands, settings)
    scripts/build.script   # shared functions, loaded after init.script
    README.md
  core/                    # core gameplay (blocks, creatures, dimensions, items)
  backrooms/
  edit/
  elevators/
```

The Script interpreter (module `foundation.script`) runs every mod file in a shared
global environment, in load order (`core` first, then by `priority` and name).

## Names the engine expects

The engine does not guess. A mod must follow these rules, and `voxelia --check` lists every mistake.

- **Pictures**: the name is the path under `textures/blocks` (or `textures`, `textures/items`,
  `textures/environment`), without `.png`. A sub-folder is part of the name:
  `core:furniture/oak_shutter`.
- **Combined pictures** go in `textures/assets.json`, never in a block file.
- **Sounds** must be listed in `sounds/assets.json`:
  `{"type": "sound", "id": "door_open", "paths": ["sounds/door_open.ogg"]}`. The first path is played.
- **Materials**: a block with `"sounds": "core:wood"` uses the sounds `core:wood_place`,
  `core:wood_hit`, `core:wood_dug` and `core:wood_footstep`.
- **Biomes**: `world/biomes.json` names them; `world/biome_rules.json` says which climate gives which
  biome. The first matching rule wins, and a later mod's rules are read first.
- **Names the game needs** are in `config.json`: terrain blocks and first animals (`terrain`), event
  sounds (`sounds`), first items (`player.hotbar`), cracks (`mining`). Furnace recipes are in
  `recipes/*.json`: `{"type": "smelting", "id": "smelt_sand", "input": "core:sand", "result": "core:glass"}`.
  Without an `id`, scripts cannot see the recipe.
- **Fuel**: an item tagged `fuel` burns 15 s in a furnace; `"burnTime": 80` sets another time. With
  `"emptiesTo": "core:bucket"`, the empty item stays.
- **Script names**: all the scripts of one mod share their global names. Prefix yours.

## Dimensions

A dimension is a separate world inside a save. Describe it in `world/dimensions.json` (label, sky, time,
gravity, light) and name its generator. The engine only opens, saves and swaps worlds; everything else
is script:

- `voxel.generator(id, fn(ox, oy, oz, seed), {spawn, biome})` builds the terrain.
- `player.travel(dimension [, x, y, z])` goes there; `dimension_changed(player, to, from)` follows.
- `import "core:worldgen"` gives three ready generators described in JSON: `islands`, `noise`, `caverns`.
- A block with `"portal": {"dimension": "core:void", "delay": 1.2}` is a portal. `@return` goes back,
  `@main` goes to the ordinary world.
- `"enterOnDeath": ["suffocation"]` sends the player there after such a death.

Fast calls for a whole chunk: `gen.map`, `gen.columns`, `gen.carve`, `gen.surface`, `gen.ores`,
`gen.spots`, `gen.structure`.

## Storage windows and climbing

- `game.open_ui(player, "slots", {id, title, columns, slots, items: [[slot, item, count], …], labels})`
  opens a window of slots. `labels` is the text shown in each empty slot. Calling it again refreshes the window. `slots_changed(player, id, items)` is sent at each change, then `slots_closed`.
- A block with `"container": {"slots": 27, "columns": 9, "title": "Chest"}` is a storage block
  (`core/scripts/containers.script`). A block with
  `"furnace": {"title": "Oven", "off": "core:furnace", "lit": "core:furnace_lit", "speed": 1}` cooks
  (`core/scripts/furnace.script`). A block tagged `climbable` is a ladder (`climbing.script`).
- `player.eye()` gives the point the player aims from.
- `player.input()` gives the keys held now: `{forward, right, jump, sneak, sprint}`.
- A block you walk through needs `"gameplay": {"solid": false}`.

## Animated textures

A picture made of frames stacked from top to bottom is animated in the game (water, lava, any
`*_animated.png`). Speed and number of frames are set in the Studio (**UV** tab) and saved next to
the picture in `<picture>.png.anim.json`: `{"fps": 8, "frames": 0}` (`0`: guessed from the size,
negative `fps`: still picture). `assets.json` entries also accept `"animation": {"fps", "frames"}`.

## Breaking blocks

`core/scripts/blocks.script` decides everything: chips (`core:break_particles`) and the small cube
to pick up (`core:block_drops`). Events: `block_hit(x, y, z, block, progress)` and
`block_broken(x, y, z, block, item, actor)`. Calls: `world.particles(x, y, z, block, {count, speed,
size, life})`, `world.drop(item, count, x, y, z)`. Loot comes from the block's `gameplay.drops`.

## Liquids and light

`world.param(x, y, z)` gives the state of a liquid: `0` is a source, `1` to `15` is flowing water
(a bigger number is further from the source), `16` is falling water. A source never empties itself.
Worlds saved before this rule get their drained seas back once, when opened: only empty cells under
open sky or water are filled again, so a covered room stays dry. The old files are kept in
`regions.avant_liquides`.

`world.sky_light(x, y, z)` is the daylight reaching a cell (0 to 15) and `world.light(x, y, z)` the light
given by blocks.

## Adding blocks to an existing mod

Worlds store block names (`blocks.txt`), so new blocks never shift old ones. Worlds saved before
this file existed are repaired once when opened; list the blocks added since then in `mod.json`
(`"addedBlocks": ["fire"]`).

## Terrain generators written in script

A mod can generate terrain. Declare the generator in `mod.json` so players can pick it
when creating a world (and so `voxelia --new --generator mod:id` accepts it):

```json
"generators": [
    {"id": "islands", "name": "Îles flottantes", "description": "…", "base": "empty"}
]
```

`base` is the terrain the engine generates first: `empty` (sky only), `normal`, `flat`,
`amplified` or `archipelago`. Then implement it in a script:

```script
voxel.generator("islands", fn(ox, oy, oz, seed) {
    let size = gen.size()                          # 32: side of a chunk
    for (lx in range(0, size)) { for (lz in range(0, size)) {
        let x = ox + lx
        let z = oz + lz
        if (gen.fbm(x, z, 0.012, 3) > 0.2) { gen.fill(x, 70, z, x, 80, z, "core:stone") }
    } }
}, {spawn: fn(seed) { return [0, 90, 0] }})       # optional spawn point of a new world
```

The function runs once for every **new** chunk (chunks read back from the save are never
regenerated), on the main thread, after the base terrain. The `gen` module is bound to that
chunk: `set`, `get`, `fill` (world coordinates, writes outside the chunk are ignored), `noise`,
`noise3`, `fbm` (simplex, seeded by the world), `random(x, y, z)` (deterministic), `size`,
`origin`, `seed`. Results must depend only on coordinates and seed: unmodified chunks are not
saved and are generated again on the next visit. A generator that raises an error is disabled
for the session (one message in the log). Example: `core/scripts/islands.script`.

## Modules (`lib/`) and the standard library

Because every script shares one global environment, two files that define the same
function name silently replace each other. Put shared helpers in **modules** instead:
files under `<mod>/lib/` are never run automatically; they are imported, run once in
their own scope, and returned as a table.

```script
# mods/core/lib/tags.script
fn list_has(list, wanted) { … }
fn entity_has(e, tag) { return list_has(entity.tags(e), tag) }

# mods/core/scripts/creatures.script
const taglib = import "core:tags"
if (taglib.entity_has(other, "hostile")) { … }
```

- `import "mod:name"` reads `<mod>/lib/name.script`; dots are sub-directories
  (`"core:world.biomes"` → `lib/world/biomes.script`), and a directory uses its
  `init.script`. Without a prefix, the module comes from the mod being loaded.
- A mod imports only itself and the mods listed in its `mod.json` `dependencies`;
  disabled mods cannot be imported.

The standard library ([`scripting.stdlib`](../../../libs/scripting/stdlib/README.md)) is
available in its **sandboxed** profile: `json`, `csv`, `text`, `re`, `array` (fast numeric
arrays), `noise` (simplex, fbm, ridged), `random`, `dsp`, `time` (no `sleep`), plus
`storage`, which reads and writes files only inside the world folder
(`<world>/script_data/`, 64 MB quota). Prefix storage names with your mod id
(`storage.save("elevators/state.json", …)`). Mods have no access to the file system,
processes or the environment.

The full host API (hooks, systems, commands, `world.*`, `entity.*`, `game.*`,
`content.*`, `sql.query`) and the list of game events are documented in the
[`guide.md`](../guide.md#api-script). Functions of the original
Voxelia API that this engine does not implement (structures, formulas, sounds, forms,
inventory) exist but return `nil`; their first call is reported in the console.

Example (`welcome/init.script`):

```script
voxel.on("world_load", fn() {
    let p = pos()
    let x = math.floor(p.x)
    let z = math.floor(p.z)
    let y = surface_height(x, z) + 1
    fill(x - 5, y, z - 5, x + 5, y + 1, z + 5, "core:stone")
    sphere(x, y + 3, z, 2, "core:glowstone")
    notify("Welcome plaza ready")
})
```

In the game console (`T`), Script snippets and `/commands` (including those registered
by mods) are executed directly.

## Writing mods for multiplayer

On a server, one process runs the scripts for **all** players. Keep state and messages
**per player**:

- **Per-player systems**: `voxel.system(id, fn, {each: "player"})` runs the system once per
  connected player, with `pos()` and the player API acting for that player. Use it for
  hunger, ambience, portals, sky limits, containers or furnaces — anything with a clock or a
  window that belongs to one player. A plain `voxel.system(id, fn)` runs once for the whole
  world (time, weather, creature AI…).
- **Command roles**: `voxel.command(id, usage, description, fn, {roles: "survival"})` means
  « this role and above » (survival, creative, developer, admin) ; `roles: ["admin", "developer"]`
  lists exact roles. `{cheat: true}` marks it as a cheat, so it is cut when the server turns
  « commands and cheats » off. The administrator can change these defaults later (`/perm`).
- **Speaking to one player**: `game.say(player, "…")` and `game.notify(player, "…")` send to
  that player only (the no-argument forms reach everyone). `game.open_ui(player, "form", …)`
  and `game.close_ui(player)` show and close a window on that player's screen.
- `entity.nearest_player(e)`, `entity.players` and `player.*` still work, but they read and
  write the **current** player (the one a per-player system is acting for).

## Doors and other swinging blocks

The front of a block is its **north** side (−Z). A placed block turns its front to the player. Its shape,
pictures, collision and extra cells (`parts`) all turn with it.

```json
"interact": {
  "toggle": "oak_door_open", "turn": 1, "swingTime": 0.25,
  "swing": [{"pivot": [-0.40625, 0, -0.40625], "axis": "y", "angle": 90}]
}
```

- `turn`: quarter turns added when the block becomes `toggle`.
- `swing`: one entry for each moving leaf. `box` limits it to some boxes (two shutters).
- The leaf must end exactly on the other state's shape; a test checks it.
- Studio: open the block in « Modélisation », tab « Élément », section « Mouvement ». The orange line is the
  hinge, the green frame is where the leaf must end. « Jouer » shows the motion.
- `world.toggle(x, y, z)` opens or closes a block from a script.
- **Double doors**: `core/blocks/double_doors.json` holds a mirrored copy of each door. After changing a door,
  run `core/tools/gen_double_doors.py` again (`core/scripts/doors.script` uses the copies).

## Music, pictures and creatures

- `game.ambient(sound, volume, {channel, loop, fade_in, fade_out, music: true})`: with `music`, the game's own
  playlist goes silent until this sound ends. One channel plays one sound.
- A cube shows its pictures **mirrored on its east and north sides**. For text, give those sides a flipped
  picture (`"compose": "…^flip(1, 0)"`) and set `"orientation": {"auto": false}`.
- `behaviors` run in order, and the first that returns `true` stops the others. Put powers before `core:chase`.
