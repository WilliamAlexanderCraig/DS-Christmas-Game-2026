# Alice pose editor (`/poser/`)

A web page for posing Alice's skeleton on the motorbike. three.js, no build step, runs from GitHub Pages; the pose is saved in
the browser as you go and downloaded as `pose.json`.

* **Select** a bone by clicking its dot in the view or its name in the list. **Rotate** it with the ring, the sliders (degrees,
  in the bone's own axes), or type a number. **Move** (T) works on the hips (sitting height / position).
* **Blue squares** are the hands and feet: drag one and the arm or leg follows (two-bone IK, elbows and knees keep the way they bend).
  "Keep hand / foot angle" stops the wrist or ankle twisting while you drag.
* **Mirror L/R** (M) copies every change to the other side; switch it off for an asymmetric pose. **Copy L→R** does it once.
* **Alice on the bike** moves her relative to the bike (game units, +Z forward). The game will use these numbers.
* **Rough seat preset** is a starting point built from the bike mesh (grips at +-0.31, 0.80, 0.35; saddle top 0.72; pegs at
  +-0.21, 0.40, 0.06), not the answer.
* Undo / redo (Ctrl+Z / Ctrl+Y), views (right, left, front, back, top, 3/4), bike and Alice opacity, wireframe, and "unlit" (the DS has no lighting).

## The file

```json
{ "format": "alice-pose", "version": 1, "name": "ride", "hips": [dx, dy, dz],
  "rot": { "Spine": [x, y, z, w], ... }, "rider": [x, y, z] }
```
`rot` holds only the bones that moved: each is a LOCAL rotation applied on top of that bone's bind rotation (x y z w quaternion).
`hips` is the pelvis offset in metres, `rider` where Alice sits on the bike in game units.

## How it reaches the game

`tools/bake_alice.py: apply_pose()` turns the file into the world rotation deltas the baker already uses, and `Hero.skin()` produces the
vertices. `tools/check_pose_parity.py` proves the page and the baker pose Alice identically (worst difference 0.002 mm over a
seat preset and a random 18-bone pose, 70 cm of vertex movement). Next step: bake one `RIDE` frame from `pose.json` into
`alice_data.c` and draw it in `drawRiderOn()` in place of the jump-crouch placeholder.

## Rebuilding the page data

`python3 tools/export_poser.py docs/poser` writes `alice.json` (skeleton in metres, skin weights, per-corner UVs), the three atlases,
and `bike.json` + `bike_tex.png` (read back out of `bike_data.c`, so it is exactly what the ROM contains). `docs/poser/vendor/` is three.js r160
(MIT) with OrbitControls and TransformControls.
