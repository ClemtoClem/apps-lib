# Menagerie

Twenty-four animals and a trader. Twenty-one species come with the meshes, skins and sounds of the Luanti mod
*Animalia* (ElCeejo, MIT); the deer, the boar, the owl and the naturalist are Voxelia's own, on JSON rigs.

- **Farm**: cows give milk (empty bucket), sheep give wool (shears) and take dyes, poultry lays eggs. Two adults of a
  species fed with their favourite food have a young one.
- **Companions**: feeding tames them; they follow, sit and guard.
- **Horse**: tame it, put a saddle on, then ride. Sprint to gallop, sneak to get off.
- **Wild**: predators, birds, fish, bats at night.
- **Deer** (`menagerie:deer`): forests, clearings and taigas. It flees a player who walks up to it, not one who sneaks
  (Shift), and follows an apple. Leaves venison and a pelt.
- **Boar** (`menagerie:boar`): dark forests, taigas and swamps. It charges when provoked and follows carrots. Leaves
  meat, a pelt and a tusk.
- **Owl** (`menagerie:owl`): forests at night, as shy as the deer. Leaves `menagerie:owl_feather`.
- **Naturalist** (`menagerie:ranger`): buys pelts, tusks and feathers for emeralds, sells roasted meat.

## Recipes

- Furnace: `venison` → `cooked_venison`, `boar_meat` → `cooked_boar_meat`.
- Crafting: `deer_pelt` → 2 `vanilla:leather`, `boar_pelt` → 3 `vanilla:leather`; an `owl_feather` replaces the feather
  of the arrows.

## Commands (creative)

- `/menagerie <species> [1..12]` spawns animals; without a species, it lists them.
- `/menagerie info` counts the animals within 128 blocks and gives the weather.

## Settings

`growth_time` (seconds before a young one is adult), `flee_distance` and `flee_speed` (shy animals, unless their entity
sets its own `range` and `speed`), `lure_range` (distance at which food in hand attracts).

## Files

An animal's habits are in the `husbandry` section of `entities/*.json` (`food`, `tame`, `breed`, `milk`, `shear`,
`lays`, `ride`…); `src/main.cpp` reads them. `tools/luanti/import_menagerie.py` writes the Animalia species and leaves
the rest alone: `deer`, `boar`, `owl`, `ranger`, the items and the recipes are edited by hand, and
`tools_gen_textures.py` draws their pictures.
