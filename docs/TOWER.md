# The tower: a magic portal to a jumping room

`docs/tower.nds` (everything in `arena.nds`, plus this; `arena.nds` is now the same file). Before the arena: git tag `arena-baseline`.

## Getting there
A pale blue stone gateway with a cyan portal stands in the south-west of the meadow, at (-3, 13). Walk through. The tower's own way home is a
gateway in its south wall, on the floor; jump down from anywhere and walk out.

## The room (`buildTower` in `source/tower_scene.inc`)
A 16 x 16 stone room with 11-high walls, a 2 x 2 column in the middle and **14 floating slabs spiralling up around it**, 8.0 high at the top
(a gold summit slab, 3 x 3). Slabs shrink from 2.4 to 1.56 wide and the gaps widen from 0.48 to 0.80 as you climb, 0.57 higher each. A coin sits
on every slab. Standing on the summit pays out 10 coins once and "you made it to the top!" Falling just puts you back on the floor (no damage).

## How it was checked
* `tools/gen_tower.py` places the slabs (a deterministic spiral search) and refuses to write `include/tower_data.h` unless every gap is 0.3-0.8,
  every rise <= 0.6, no slab touches the wall or column and every pair that overlaps in plan view has >= 2.0 of head room.
* `tools/check_tower.py` (written independently, from the rules, by a second agent) simulates each jump with the game's gravity (0.0075), jump
  impulse (0.130) and walking speed (0.030): every jump lands at walking speed, margin 0.34-0.66 units, i.e. the worst jump needs a take-off within
  0.34 of the edge. Sprinting adds about 0.6 more.
* In the emulator, scripted walk-and-jump from the edge of 5 slabs (floor->0, 0->1, 5->6, 11->12, 12->13) all ended standing at exactly the next slab's height.
* Meadow <-> tower ping-pong for 800 frames: no texture leak (meadow 248 KB, tower 36 KB). Polygons 190-330. Net tests (2531 checks) and animation tests pass.

## Limits / not done
* The scene id is now 3 bits in the network packet (bit 15 of `aux`), so up to 8 scenes sync; the guest is drawn in the tower, but the coins and the
  summit reward are per console.
* Level files made in the editor are capped at 8 high (`topMax`), which is why this tower is a hand-built scene and not a `levels/*.json`.
* No moving platforms, no checkpoints: a fall from the top is a long walk back up.

Regenerate the layout: `python3 tools/gen_tower.py` (writes `fieldtest/include/tower_data.h`), check with `python3 tools/check_tower.py`.
