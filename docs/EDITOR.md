# Level editor

`/editor/` on the Pages site: draw a level on a top-down map, look at it in 3D, and put it in the next ROM.

## From idea to the DS

1. Open the editor. Levels are kept in your browser (local storage), so closing the tab loses nothing; Undo/Redo (Ctrl+Z / Ctrl+Y) cover the last 100 edits.
2. Build the level. Red problems stop export; amber ones are advice.
3. **Add to the repo on GitHub** opens GitHub's "new file" page with `fieldtest/levels/<name>.json` already filled in: press *Commit changes*. (Or **Download .json** and put the file in `fieldtest/levels/`.)
4. Building the ROM (`make -f Makefile.bs` in `fieldtest/`) runs `scripts/bake_levels.py` first. It turns every file in `levels/` into `source/levels_data.c`. A bad file stops the build and names the file and the problem, so a broken level never reaches a cartridge.
5. On the DS: boot menu, **START** (it only appears when there are levels), pick a level with up/down (or touch), **A**. Reaching the exit gate returns to the meadow with "level done! coins x/y".

A ROM cannot download anything, which is why levels travel through the repo and a build instead of being loaded on the DS.

## What can be in a level

| thing | limit | notes |
|---|---|---|
| floor | 8x8 to 40x40 units | four walls are built around it |
| solid blocks + trees | 59 | the game's collision table is 64, 5 are the floor and walls |
| decor (non-solid) blocks + 2 per tree | 64 | |
| trees | 24 | |
| coins | 40 | a coin rests on the highest solid surface under it |
| levels | 8 | the boot menu lists them in file-name order |
| spawn | 1 | position and the way the player faces |
| exit | 0 or 1 | without one the level has no end |

Units: x east, z south, y up. The player is 0.44 wide and 1.5 tall; a jump rises about 1.1, a double jump about 2.2 (the editor warns about blocks nothing can reach). A block may float (*floats above*) for something to walk or jump under.

## Using it

* Tools (keys): Select V, Block B, Tree T, Coin C, Spawn S, Exit E, Delete X. Snap grid 1/4, 1/2 or 1.
* Select: drag to move, drag a white square to resize, drag the yellow dot on the spawn to turn it. Arrow keys nudge (Shift: one whole unit), Ctrl+D duplicates, Delete deletes.
* Pan: right or middle mouse, or hold Space. Zoom: wheel.
* The 3D preview orbits (drag; right-drag or Shift-drag pans; wheel zooms). *As the game sees the spawn* uses the DS camera: 3.6 behind, 4.6 up, 60 degree field of view, and pulled in when a wall is behind the spawn (the same boom test as `applyCamera` in `main.c`).

## How it is built and tested

| file | job |
|---|---|
| `docs/editor/level-lib.mjs` | the format, limits and validation (no DOM) |
| `docs/editor/editor-core.mjs` | hit-testing, snapping, move/resize/add/delete, undo history, the GitHub link |
| `docs/editor/view3d-mesh.mjs`, `view3d.js` | the level as triangles, and the WebGL viewer |
| `docs/editor/editor.js`, `index.html`, `editor.css` | the page |
| `scripts/bake_levels.py` | JSON to C tables; repeats the library's rules in Python |
| `tools/level_fixtures.json` | cases both validators must agree on |

Tests: `node tools/test_levels.mjs`, `python3 tools/test_bake_levels.py`, `node tools/test_editor_core.mjs`, `node tools/test_view3d_mesh.mjs`, and `tools/run_editor_mutants.sh` (each deliberately broken copy of the editor modules must fail a test).

In the game, a level is a scene (`SC_LEVEL`, `buildLevel` in `main.c`). Levels are single-player only: START is on the single-player menu page, and co-op keeps using the meadow and the snow yard.
