# Wilds

Seven biomes after SaKeL's Luanti mod *Everness* (code LGPL 2.1, media CC BY-SA 4.0): coral forest, crystal forest,
cursed lands, baobab savanna, forsaken desert, forsaken tundra, frosted icesheet. A hundred blocks, and 32 trees, ruins
and temples converted from its `.mts` schematics.

- `/wild <biome>` (creative) takes you there. They appear in worlds made with the **Biomes** terrain of `vanilla`.
- Ruin chests give their treasure once. Rock with magma burns those who walk on it (`magma_damage`).

`world/biome_rules/rules.json` says in which climate each biome replaces an ordinary one. Stairs in the schematics
become full blocks, slabs and doors are left out. Written by `tools/luanti/import_wilds.py`.
