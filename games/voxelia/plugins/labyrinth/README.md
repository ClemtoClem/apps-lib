# Labyrinth

A **game** plugin after ExeVirus's Luanti game *Labyrinth* (code MIT, media CC BY-SA). Create a world with the **Mazes**
terrain, choose a setting (classic, garden, glass, cave, club, manor) and a size, then find the edge of the maze and
leap into the void. The best time of each maze type is kept.

`/maze` opens the menu, `/maze <setting> [easy|medium|hard]` starts at once.

The maze is worked out from the world's seed and its plot (`src/main.cpp`): nothing is saved. Blocks and music are
written by `tools/luanti/import_labyrinth.py`.
