# Menagerie

Twenty-one animated animals, with the meshes, skins and sounds of the Luanti mod *Animalia* (ElCeejo, MIT).

- **Farm**: cows give milk (empty bucket), sheep give wool (shears) and take dyes, poultry lays eggs. Two adults of a
  species fed with their favourite food have a young one.
- **Companions**: feeding tames them; they follow, sit and guard.
- **Horse**: tame it, put a saddle on, then ride. Sprint to gallop, sneak to get off.
- **Wild**: predators, birds, fish, bats at night.

`/menagerie <species> [1..12]` (creative) spawns animals. Setting: `growth_time`.

An animal's habits are in the `husbandry` section of `entities/*.json` (`food`, `tame`, `breed`, `milk`, `shear`,
`lays`, `ride`…); `src/main.cpp` reads them. The files are written by `tools/luanti/import_menagerie.py`.
