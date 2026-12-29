# Bomber

A **game** plugin after the Luanti game *Blockbomber* (MisterE, threehymns and others; code MIT, media CC0). Create a world with
the **Bomber arenas** terrain: 23 arenas follow one another, and the last one standing wins the round. The computer fills the empty
places, so it can be played alone.

- **Drop a bomb**: right click, or crouch. It blows up after 3.5 seconds and bars the way until then.
- **Bricks** (or bushes) may hide a power-up, **crates** (or acorns) always do. The hotbar shows what you hold.
- **Kick**: walk into a bomb. **Throw**: jump while standing on one. Arrows push bombs, mortars throw them somewhere else.
- After three minutes, or once every player is out, bombs rain until one fighter is left.

`/bomber` opens the menu (arena, setting, opponents, skill), `/bomber <arena>` starts one, `/bomber next` skips, `/bomber list` names them.
`/records bomber:wins` shows the wins.

| File | Role |
|---|---|
| `config.json` | arenas drawn as text, weight of each power-up, names of the opponents |
| `src/arena.cpp` | choice and building of the arena, what each block means |
| `src/bombs.cpp` | bombs, flames, power-ups that appear |
| `src/rivals.cpp` | the computer's opponents |
| `src/match.cpp` | rounds, powers, eliminations, panels |

An arena is a list of two layers (ground, then walls), north at the top: `.` floor, `#` wall, `b` bricks, `c` crate, `~` ice, `m` mortar,
`^>v<` arrows, space for the void. `spawns` holds `[column, 1, row]`. `tools/luanti/import_bomber.py` writes everything except `src/`,
`plugin.json`, `schemas/` and this file: change the arenas there, or stop running it.
