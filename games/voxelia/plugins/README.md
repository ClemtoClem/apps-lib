# Voxelia plugins

Each plugin is a **directory** under `games/voxelia/plugins/`: JSON definitions, pictures, sounds, models and,
if it needs rules of its own, **C++23 code**. The code is compiled by
`cpp-maker` into a shared library (`games/voxelia/plugins_bin/<id>.so`) that the game loads.

```
games/voxelia/plugins/
  welcome/
    plugin.json        # identity, kind, dependencies, settings
    plugin.toml        # how cpp-maker builds the code
    src/main.cpp       # entry point: VOXELIA_PLUGIN(Init)
    blocks/ items/ recipes/ textures/ sounds/ i18n/ …
    README.md
  vanilla/             # core gameplay (blocks, creatures, dimensions, items)
  backrooms/  edit/  elevators/  karts/  nowhere/  lost/   # normal
  menagerie/  dragons/  cars/  farming/  wilds/  decor/  circuits/    # normal, from Luanti mods
  race/  skyblock/  labyrinth/  bomber/                                # games
  arena/  warden/                                                     # servers only
  toolkit/  warden_lib/                                               # libraries
```

A plugin without a `plugin.toml` only brings content.

**Names are in English**: plugin ids, block and item ids, commands, settings, tags, events, variables. **Visible texts
are i18n keys**, in JSON as in C++ (see *Texts and languages*).

## Kinds and dependencies

```json
{ "id": "skyblock", "kind": "game", "dependencies": ["vanilla"], "optionalDependencies": ["menagerie"] }
```

| `kind` | Active when | Typical use |
|---|---|---|
| `normal` (default) | the player leaves it on | blocks, creatures, tools |
| `library` | an active plugin depends on it (no switch) | shared code or content; `vanilla` is one |
| `game` | the player chose it; **only one game is active at a time** | rules of play |
| `server` | like `normal`, on servers only | moderation, chat |
| `server_library` | like `library`, on servers only | code shared by server plugins |
| `server_game` | like `game`, on servers only; takes the same single slot | game mode of a server |

- **`dependencies`**: without all of them, the plugin stays inactive and the lists say which one is missing.
  Turning a plugin on also turns on what it depends on, and chooses its game if it needs one.
- **`optionalDependencies`**: loaded first when they are active, ignored otherwise. Check them in code with
  `voxel::HasPlugin("menagerie")`. Recipes that use their items are skipped while they are absent.
- **Load order**: dependencies first; then libraries, the game and normal plugins, each by `priority` and identifier.
- **Impossible cases**, listed by `--check` and in the Studio's *Problems* panel: a circular dependency, a game that
  depends on another game, a plugin for everyone that depends on a server plugin.
- Server plugins bring code only: connected players do not have them, so they would not see their blocks or items.
- Each `.so` is private: plugins share behaviour through `voxel::Service` / `voxel::CallService`, not C++ symbols.

## Writing and building a plugin

`src/main.cpp`:

```cpp
#include <voxelia/plugins/sdk.hpp>

using namespace voxelia::sdk;

struct Visits { int count = 0; };                     // state of one game

static void Init() {
	voxel::On("player_join", [](const Event &ev) {
		game::Say(ev.Ent("player"), i18n::Msg("plugin.welcome.msg.welcome"));
	});
	voxel::On("block_use", [](const Event &ev) {
		if (ev.Str("block") != "welcome:bell")
			return true;
		game::Sound("welcome:bell", ev.At().Center());
		++State<Visits>().count;
		return false;                                 // cancels the default action
	});
	voxel::Command("plaza", "/plaza", i18n::Msg("plugin.welcome.command.plaza.description"), {.roles = "creative"}, [](Entity who, const Args &) {
		const Vec3 p = entity::Pos(who);
		const int y = p.Y() - 1;
		world::Fill({p.X() - 5, y, p.Z() - 5}, {p.X() + 5, y, p.Z() + 5}, "vanilla:stone");
		return i18n::Msg("plugin.welcome.msg.plaza");
	});
}

VOXELIA_PLUGIN(Init)
```

`plugin.toml` works like `module.toml`; the difference is that the result is a `.so` written to `out`
(a path from the project root):

```toml
[plugin]
name = "welcome"
version = "0.1.0"
language = "c++"
cxx_standard = "c++23"
out = "games/voxelia/plugins_bin"

[sources]
dirs = ["src"]

[include]
private = ["src", "include", "../../include"]        # the last one holds the SDK

[dependencies]
modules = ["foundation.core", "foundation.math"]      # any module of libs/ can be used

[flags]
cxxflags = ["-fexceptions", "-O2", "-fno-gnu-unique"]
```

| Command | Effect |
|---|---|
| `cpp-maker build welcome` | compiles the plugin |
| `voxelia --test-plugins welcome` | loads it (and its dependencies) in a throwaway world, runs 20 seconds without a window, exits with 1 on error |
| `… --exec "/plaza" --exec "wait 5"` | then runs commands, or waits, in that world |
| `voxelia --check` | lists the mistakes in the definitions |

The Studio does the same with its **Build** (F5) and **Test** (Shift+F5) buttons, shows the output in its terminal,
and creates a complete starter plugin (**New plugin**). The game itself builds a plugin whose sources are newer
than its library when it starts, and reloads it when a source is saved. Without `cpp-maker`, it uses the library as it is.

Rules to know:

- **State**: use `State<T>()`, not global variables. The state belongs to one game and is
  destroyed when the game closes or the plugin reloads. What must survive goes through `world::SetData` /
  `world::Data` (saved with the dimension) or `entity::SetProp` (saved with the entity).
- **Errors**: an exception (`Fail("…")`, or an unknown block name) is caught at the edge of the plugin, logged, and the
  system, behaviour, block tick or generator that raised it is turned off for the session (an event handler stays on). A crash, however, takes the game down: a plugin is native code. Only install plugins you trust.
- **Version**: after a change to the SDK, the game refuses a library built for another version and asks for a rebuild.
- **Sharing between plugins**: a plugin does not link to another one. It offers a service, `voxel::Service("elevators:shaft", fn)`,
  called with `voxel::CallService("elevators:shaft", …)`, or emits an event with `voxel::Emit`.

The whole API is in [`sdk.hpp`](../include/voxelia/plugins/sdk.hpp) (`voxel`, `world`, `entity`, `player`, `game`, `content`,
`features`, `i18n`, `sql`, `structure`, `formula`) and [`gen.hpp`](../include/voxelia/plugins/gen.hpp) (terrain). Events are
listed in [`guide.md`](../guide.md#47-code-c).

## Texts and languages

Nothing a player reads is written in the code or in a definition: both hold a **key**, and `i18n/<language>.json` holds the text.

```json
{ "id": "bell", "displayName": "block.welcome.bell.name", "description": "block.welcome.bell.description" }
```
```json
{ "locale": "en", "language": "English", "strings": { "block.welcome.bell.name": "Bell", "plugin.welcome.msg.welcome": "Welcome, {}!" } }
```

| Where | Key |
|---|---|
| definition | `<kind>.<plugin>.<id>.name`, `.description`, `.profession` (`block`, `item`, `entity`, `biome`, `dimension`, `feature`…) |
| `plugin.json` | `plugin.<id>.name`, `.description`, `.category`; `plugin.<id>.setting.<setting>.label`, `.description`, `.group`, `.unit`; `generator.<plugin>.<id>.name` |
| `config.json` | any key: `effect.darkness.name`, `recipe.category.tools`, `plugin.<id>.…` |
| C++ | `i18n::Msg("plugin.<id>.msg.hello", name)` |

- `i18n::Msg` travels to each player, who reads it in their own language. `i18n::Tr` is the text of this machine only.
- `content::Text("block", id)` is the name of a definition, ready to send. `i18n::Text(value)` does the same for a key read from
  `config.json`.
- **Adding a language**: Studio, *Translations* tab, **+** button. Choose a language or type its code (`pt-BR`); it creates the
  file for the game and all plugins, then *Next text to translate* walks through what is missing. Missing texts are shown in English.
  By hand, a new `i18n/<code>.json` is enough: the game finds it by itself.
- In the Studio, a definition's *Name* and *Description* show the text and write it to the current language's file; the
  definition keeps its key.
- `python3 tools/i18n_check.py` lists missing keys, wrong `{}` fields and texts written in clear.

## Names the engine expects

The engine does not guess. A plugin must follow these rules, and `voxelia --check` lists every mistake.

- **Pictures**: the name is the path under `textures/blocks` (or `textures`, `textures/items`,
  `textures/environment`), without `.png`. A sub-folder is part of the name:
  `vanilla:furniture/oak_shutter`.
- **Combined pictures** go in `textures/assets.json`, never in a block file.
- **Sounds** must be listed in `sounds/assets.json`:
  `{"type": "sound", "id": "door_open", "paths": ["sounds/door_open.ogg"]}`. The first path is played.
- **Materials**: a block with `"sounds": "vanilla:wood"` uses the sounds `vanilla:wood_place`,
  `vanilla:wood_hit`, `vanilla:wood_dug` and `vanilla:wood_footstep`.
- **Biomes**: `world/biomes/*.json` names them; `world/biome_rules/*.json` says which climate gives which
  biome. The first matching rule wins, and a later plugin's rules are read first.
- **Names the game needs** are in `config.json`: terrain blocks and first animals (`terrain`), event
  sounds (`sounds`), first items (`player.hotbar`), cracks (`mining`). Furnace recipes are in
  `recipes/*.json`: `{"type": "smelting", "id": "smelt_sand", "input": "vanilla:sand", "result": "vanilla:glass"}`.
  Without an `id`, plugin code cannot see the recipe.
- **Fuel**: an item tagged `fuel` burns 15 s in a furnace; `"burnTime": 80` sets another time. With
  `"emptiesTo": "vanilla:bucket"`, the empty item stays.
- **Short names**: in a recipe, a name without a prefix (`"motor"`) is an item of the same plugin.

## Dimensions

A dimension is a separate world inside a save. Describe it in `world/dimensions/*.json` (label, sky, time,
gravity, light) and name its generator. The engine only opens, saves and swaps worlds; everything else
is plugin code:

- `voxel::Generator(id, fn, {.spawn, .biome})` builds the terrain.
- A generator used only by a dimension is declared in `plugin.json` with `"hidden": true`: it is not offered for new worlds.
- `voxel::CallService("vanilla:travel", player, dimension)` goes there and remembers the way back, for a `@return` portal.
- `player::Travel(dimension [, at])` goes there; the event `dimension_changed` (`player`, `to`, `from`) follows.
- A block with `"portal": {"dimension": "vanilla:void", "delay": 1.2}` is a portal. `@return` goes back,
  `@main` goes to the ordinary world.
- `"enterOnDeath": ["suffocation"]` sends the player there after such a death.

Helpers for a whole chunk: `gen::Carve`, `gen::Ores`, `gen::Spots`, `gen::Structure`; `gen::Chunk().voxels` gives direct
access to its blocks.

## Storage windows and climbing

- `game::OpenUi(player, "slots", {id, title, columns, slots, items: [[slot, item, count], …], labels})`
  opens a window of slots. `labels` is the text shown in each empty slot. Calling it again refreshes the window. `slots_changed` (`player`, `id`, `items`) is sent at each change, then `slots_closed`.
- A block with `"container": {"slots": 27, "columns": 9, "title": "block.welcome.crate.name"}` is a storage block
  (`vanilla/src/containers.cpp`). A block with
  `"furnace": {"title": "block.welcome.oven.name", "off": "vanilla:furnace", "lit": "vanilla:furnace_lit", "speed": 1}` cooks
  (`vanilla/src/furnace.cpp`). A block tagged `climbable` is a ladder (`climbing.cpp`).
- `player::Eye()` gives the point the player aims from.
- `player::GetInput()` gives the keys held now (forward, right, jump, sneak, sprint).
- A block you walk through needs `"gameplay": {"solid": false}`.

## Animated textures

A picture made of frames stacked from top to bottom is animated in the game (water, lava, any
`*_animated.png`). Speed and number of frames are set in the Studio (**UV** tab) and saved next to
the picture in `<picture>.png.anim.json`: `{"fps": 8, "frames": 0}` (`0`: guessed from the size,
negative `fps`: still picture). `assets.json` entries also accept `"animation": {"fps", "frames"}`.

## Connected glass

`"graphics": {"texture": "vanilla:glass", "material": "TRANSLUCENT", "connected": true, "frameWidth": 1}`

Neighbouring blocks of the same kind then share a single frame: the engine draws the 46 other pictures it needs from
the block's own picture, whose frame is `frameWidth` sixteenths of a block wide (1 by default). It works with any full
cube, opaque or not. Players can turn it off (*Settings, Graphics, Connected glass*).

## A new plugin, or an existing one?

Improve what exists first; a second version of the same thing is never the answer.

- It already exists somewhere: improve it there. Expected everywhere, no rule of its own: `vanilla` or the plugin of that theme.
- Useful to several plugins: the engine or the SDK.
- A whole theme one may want to switch off, or another licence: a new plugin. Rules of a match: a `game` plugin.
- Your creature is a better version of someone else's: `"spawn": {"replaces": "vanilla:cow"}`. As long as your plugin is
  on, the other one no longer appears naturally; those already in the world stay.

## Models from files

`models/*.json` describes a mesh (`.obj`, `.b3d`) for creatures and vehicles:

```json
{"type": "model", "id": "cow", "format": "b3d", "path": "models/cow.b3d", "unitsPerBlock": 10,
 "clips": [{"name": "walk", "from": 70, "to": 110, "fps": 40, "loop": true}]}
```

- `unitsPerBlock`: size of a block in the file. `clips`: named parts of the file's animation. `idle`, `walk` and the
  like follow the creature's pace; `entity::Animate(e, "clip")` plays any of them.
- `"format": "assembly"` puts several files together. Each of its `pieces` has `name`, `path`, `position`, `rotation`, `scale`,
  `materials` (which entity picture each material of the file uses, −1 hides it) and `bones` (`[{"bone", "part"}]`:
  what the bone carries becomes a part of its own, a wheel for instance).
- In the entity, `materials` gives the picture of each material and `offset` moves the model.
  `entity::SetScale(e, 0.5)` and `entity::SetSkin(e, id)` change a single individual, and are saved with it.

`tools/luanti/` holds the scripts that made `menagerie`, `dragons`, `cars`, `farming`, `wilds`, `decor`, `labyrinth`, `bomber` and `circuits`
out of Luanti mods. Look at a mod's licence before importing it.

## Breaking blocks

`vanilla/src/blocks.cpp` decides everything: chips (`vanilla:break_particles`) and the small cube
to pick up (`vanilla:block_drops`). Events: `block_hit` (`x`, `y`, `z`, `block`, `progress`) and
`block_broken` (`x`, `y`, `z`, `block`, `item`, `actor`). Calls: `world::Particles(cell, block, {.count, .speed,
.size, .life})`, `world::Drop(item, count, at)`. Loot comes from the block's `gameplay.drops`.

## Liquids and light

`world::Param(x, y, z)` gives the state of a liquid: `0` is a source, `1` to `15` is flowing water
(a bigger number is further from the source), `16` is falling water. A source never empties itself.
Worlds saved before this rule get their drained seas back once, when opened: only empty cells under
open sky or water are filled again, so a covered room stays dry. The old files are kept in
`regions.avant_liquides`.

`world::SkyLight(cell)` is the daylight reaching a cell (0 to 15) and `world::Light(cell)` the light
given by blocks.

## Adding blocks to an existing plugin

Worlds store block names (`blocks.txt`), so new blocks never shift old ones. Worlds saved before
this file existed are repaired once when opened; list the blocks added since then in `plugin.json`
(`"addedBlocks": ["fire"]`).

## Terrain generators

A plugin can generate terrain. Declare the generator in `plugin.json` so players can pick it
when creating a world (and so `voxelia --new --generator plugin:id` accepts it):

```json
"generators": [
    {"id": "islands", "name": "generator.vanilla.islands.name", "description": "generator.vanilla.islands.description", "base": "empty"}
]
```

`base` is the terrain the engine generates first: `empty` (sky only), `normal`, `flat`,
`amplified` or `archipelago`. Then write it:

```cpp
#include <voxelia/plugins/gen.hpp>

static void Generate() {
	const auto &c = gen::Chunk();                       // origin c.x, c.y, c.z
	const BlockId stone = world::Id("vanilla:stone");
	for (int x = c.x; x < c.x + gen::kSize; ++x)
		for (int z = c.z; z < c.z + gen::kSize; ++z)
			if (gen::Fbm(x, z, 0.012, 3) > 0.2)
				gen::Fill({x, 70, z}, {x, 80, z}, stone); // cells outside the chunk are ignored
}

// in Init():
voxel::Generator("islands", Generate, {.spawn = [] { return Cell{0, 90, 0}; }});
```

The function runs once for every **new** chunk, on the main thread, after the base terrain. Results must depend
only on coordinates and seed (`gen::Noise`, `gen::Noise3`, `gen::Fbm`, `gen::Random` do): unmodified chunks are not
saved and are generated again on the next visit. A generator that raises an error is disabled
for the session (one message in the log). Example: `vanilla/src/islands.cpp`.

## Writing plugins for multiplayer

On a server, one process runs the plugins for **all** players. Keep state and messages
**per player**:

- **Per-player systems**: `voxel::System(id, fn, {.perPlayer = true})` runs the system once per
  connected player, with the `player` API acting for that player. Use it for
  hunger, ambience, portals, sky limits, containers or furnaces — anything with a clock or a
  window that belongs to one player. A plain `voxel::System(id, fn)` runs once for the whole
  world (time, weather, creature AI…).
- **Command roles**: `voxel::Command(id, usage, description, {.roles = "survival"}, fn)` means
  « this role and above » (survival, creative, developer, admin). `.cheat = true` marks it as a cheat, so it is cut when the server turns
  « commands and cheats » off. The administrator can change these defaults later (`/perm`).
- **Speaking to one player**: `game::Say(player, "…")` sends to
  that player only (`game::Say("…")` reaches everyone). `game::OpenUi(player, "form", …)`
  and `game::CloseUi(player)` show and close a window on that player's screen.
- The functions of `player::` read and
  write the **current** player (the one a per-player system is acting for).

## Refusing an action

`return false` from these events cancels what is about to happen:

| Event | Fields |
|---|---|
| `block_place`, `block_break` | `x`, `y`, `z`, `block`, `actor` |
| `block_use`, `entity_click` | the block or entity clicked, `actor` |
| `entity_damage` | `entity`, `amount`, `source`, `cause` (creature or player; not the void) |
| `explosion` | `x`, `y`, `z`, `radius` |
| `player_chat` | `player`, `name`, `text` |

`block_placed`, `block_broken` and `entity_damaged` follow once it is done. `player_leave` is sent **before** the player is saved:
what a plugin gives back then is kept. `world_save` is the moment to write what you keep in memory.

## Timers, panels and titles

- `voxel::After(seconds, fn)` and `voxel::Every(seconds, fn)` return a `Timer` for `voxel::Cancel`. They stop while the game is paused.
- `game::Board(player, id, title, {{left, right}, …})` shows a panel on the right of the screen; only changes are sent.
  `game::ClearBoard` removes it. `game::Title(player, text, subtitle, seconds)` writes in the middle of the screen.
- `game::Gauge(player, id, value, {.max, .unit, .label})` shows a dial at the bottom left (speed, fuel…); `game::ClearGauge` removes it.
- `toolkit` adds saved records, readable durations and a countdown (`toolkit/include/toolkit/toolkit.hpp`).

## Vehicles

`entity::Mount(rider, vehicle, seat)` seats a player; crouching gets off (`player_dismounted`).

A wheeled vehicle is an entity with a `vehicle` section. The engine computes speed, steering, grip and suspension: each wheel
pushes from the ground it finds, so the body leans with the terrain, when turning and when braking, and tips over an edge.
The plugin only passes the controls, at every step of a behaviour:

```cpp
const player::Input in = player::GetInput(rider);
entity::Drive(e, {.throttle = in.forward, .steer = in.right, .handbrake = in.jump});
const entity::Driving now = entity::DrivingOf(e); // speed, slide, impact, pitch, roll, contacts, tipping…
```

```json
"vehicle": {
	"wheels": [{"part": "tyre_front_left", "steered": true, "driven": false}, …],
	"engine": {"topSpeed": 15, "reverseSpeed": 5, "acceleration": 9, "braking": 22, "coasting": 5},
	"steering": {"angle": 30, "response": 7, "highSpeed": 0.6, "part": "wheel"},
	"tyres": {"grip": 1.5, "drift": 0.3},
	"suspension": {"frequency": 2.6, "damping": 0.45, "travel": 0.15},
	"chassis": {"centreOfMass": [0, 0.35, 0.1], "size": [1.7, 1, 2.5], "clearance": 0.12, "maxTilt": 60, "slopeEffect": 0.35, "stepHeight": 0.6}
}
```

- Units: blocks, seconds, degrees. Axes: +x right, +y up, −z forward; the origin is on the ground, in the middle.
- `wheels`: place and radius come from the model `part`; without one, give `position` and `radius`. The part spins, steers and moves with its spring.
- `tyres.grip` is a share of gravity; `drift` is what remains with the handbrake. `steering.highSpeed` is the share of the angle kept at top speed.
  `steering.tilt` is the lean of the column (degrees) and `steering.ratio` how much the steering wheel turns for the front wheels.
- `suspension.frequency`: low is soft. `damping`: 0 bounces, 1 does not. `travel`: play before the stop.
- `chassis.centreOfMass`: higher leans more. `maxTilt` limits the lean: a vehicle never rolls right over. `slopeEffect`: how much slopes slow or pull.
- A block's `physics.surface.grip` (1 by default, 0.55 for grass) is the plugin's to read and pass as `.grip`.

The collision box stays upright: only the model, the seat and the rider lean. Example: `karts/src/main.cpp`. For anything else
(boat, creature), drive by hand with `entity::SetVelocity`, `entity::Spin` and `entity::SetPhysics`.

The rider can aim at parts of the vehicle's model (wheel, lever…). Declare them in the entity:

```json
"controls": [{"id": "wheel", "part": "wheel", "label": "plugin.karts.control.wheel"}]
```

`part` is a part of the rig, `label` the i18n key shown under the crosshair. A click (or E) reaches your
`voxel::Interact` handler and `entity_click` with `control` set to the id.

## Slopes and triangular boxes

A box of `physics.collision.fixed` or of a `nodebox` can lose one edge and become a wedge. `cut` names the removed edge by its two sides:

```json
"physics": {"collision": {"fixed": [{"box": [0, 0, 0, 1, 0.5, 1], "cut": "up north"}]}}
```

- The box's proportions give the angle: 1×1 is 45°, 0.5 high is 27°, 0.25 high is 14°. Stack a full box under a wedge to go on climbing in the next block.
- Two cuts, `["up north", "up west"]`, make a roof corner. Plain `[x0, y0, z0, x1, y1, z1]` boxes still work.
- In a `nodebox` the wedge is drawn and the collision follows it.
- Players, creatures and vehicles glide on slopes up to 63°; steeper ones are walls.
- In the Studio: 3D workshop, a box's cut and the slope templates. For series, see `vanilla/tools/gen_slopes.py`.

## Moderation

On a dedicated server: `server::Kick`, `server::Mute`, `server::Unmute`; `server::Dedicated()` tells where the plugin runs. `warden_lib`
shares a log and warnings between plugins (`warden_lib/include/warden/warden.hpp`).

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
- `world::Toggle(x, y, z)` opens or closes a block from code.
- **Double doors**: `vanilla/blocks/double_doors.json` holds a mirrored copy of each door. After changing a door,
  run `vanilla/tools/gen_double_doors.py` again (`vanilla/src/doors.cpp` uses the copies).

## Dressed characters and creature accessories

An entity that walks on two legs can use the player's body, clothes and animations. Add an `appearance` section; every
field takes one value, or a list from which each individual draws its own.

```json
"appearance": {
	"variants": 8,
	"species": "human", "gender": ["masculine", "feminine"], "hair": ["short", "bun"], "beard": ["none", "full"],
	"palette": {"skin": [[241, 201, 165], [92, 58, 40]], "primary": {"color": [122, 91, 58], "material": "fabric"}},
	"wear": ["under_tshirt", ["tunic", "vest"], "pants", {"piece": "fedora", "chance": 0.4, "color": [60, 70, 90]}],
	"held": {"right": "vanilla:iron_sword"},
	"armor": {"chest": "vanilla:iron_chestplate"},
	"animations": ["idle_hero"]
}
```

- `variants` is the number of different individuals. Those that draw the same number share one mesh and one picture, so
  keep it small. The draw is saved with the entity and sent to clients.
- `look` takes a whole character instead: a file exported by the avatar studio (`"my_plugin:characters/captain.voxavatar"`).
- `skin: true` wears the entity's own picture on the body; `proportions` takes numbers or `[min, max]`.
- `entity::Animate(e, "attack")` swings the arm; the name of one of its `animations` plays that one.

Any other creature can wear pieces of the same library with `accessories`. Each one is fitted to a part of its model:

```json
"accessories": {"variants": 8, "wear": [[{"piece": "hat_straw", "chance": 0.35}, {"piece": "bow_tie", "part": "head", "chance": 0.2}]]}
```

`position`, `rotation`, `scale` and `turn` adjust the piece. Both sections are forms in the Studio (**Data** → entity →
**Character**), and each world can turn them off: `vanilla:npc_bodies`, `vanilla:creature_accessories`.

## Music, pictures and creatures

- `game::Ambient(sound, volume, options)`: with `music`, the game's own
  playlist goes silent until this sound ends. One channel plays one sound.
- A cube shows its pictures **mirrored on its east and north sides**. For text, give those sides a flipped
  picture (`"compose": "…^flip(1, 0)"`) and set `"orientation": {"auto": false}`.
- `behaviors` run in order, and the first that returns `true` stops the others. Put powers before `vanilla:chase`.
