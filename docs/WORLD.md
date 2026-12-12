# World, collision and interactables (fieldtest)

## Solids
Everything solid is an axis-aligned `Box {cx, cz, w, d, topY, h}` in one table (`boxes[]`,
indexed by the `BX_*` enum). The player is a box too (`PLAYER_R` either side, `PLAYER_H`
tall, feet at `py`). A box with `BF_HIDDEN` collides but is not drawn (the two talkers).

## Collision rules (the "enter the platform from a jump" bug)
The old rule was written for walking: it only blocked a box taller than "feet + step"
sideways, and it only landed on a box if the feet had been above its top the frame
before. In the air, near the apex of a jump, you could slide sideways into a ledge
(feet still within the step height of the top, or the ledge's top just above your feet)
and then fall through the inside. Now:

1. Horizontal: each axis is moved separately and tested against EVERY box, grounded or not.
   A hit is allowed only as a lip: <= `STEP_UP` standing, <= `AIR_STEP` if you are falling
   and just miss a top (it lifts you onto the top). Rising never climbs. Axes are separate,
   so you slide along walls.
2. Vertical: after gravity, if the player box overlaps anything: falling lands on the
   highest overlapping top; rising stops at the lowest underside (head bump).
3. If something moves into you (door, platform), you are lifted to its top first.
4. Terminal fall speed 0.4 u/frame, so thin boxes cannot be tunnelled.

### How it is tested
`SCRIPT_FUZZ=n` (compile-time, `include/script_cfg.h`) runs the real `updateWorld` +
`updatePlayer` n times per frame with random walking/jumping (half of it aimed at a random
box), random restarts and the door alternately open/closed, and counts every frame in
which the player box overlaps any solid. Results: 0 in 49,200 frames; the old behaviour
(`SCRIPT_MUTANT`) logged 84 in 44,400, so the test can fail.

## Interactables
* **Door**: a leaf hinged on the south edge of the gap in the fence (`DOOR_HZ`), turned by `doorAng`
  (libnds units, 0 = closed, +-8192 = open). `B` from either side opens it AWAY from you (`doorSign`),
  `B` again closes it; the swing takes 36 frames, eased at both ends. It is the one solid that is not an
  axis-aligned box (`BF_DOOR`): the player (a circle) is tested against the rotated rectangle in
  `overlapsDoor()`, and `boxes[BX_DOOR]` holds its bounding box (`doorAabb()`) for the camera boom,
  crates and coins. If the swing would sweep into the player it STALLS where it is (checked: held at 41%
  with the player in its path, player height unchanged) rather than pushing or lifting them.
  Fence pieces and a lintel are separate boxes. Drawn in a rotated frame (`drawDoor()`): leaf, two panels,
  two iron straps on the hinge side, a knob.
* **Moving platform** (`BX_PLAT`): sine path (~3.6 s round trip, flattened at the ends);
  riders (`standBox`) are carried by its x delta; a crate resting on it rides too; anything
  it sweeps into is pushed.
* **Villager** (8 blocks, turns to face you): dialogue depends on progress (nothing done /
  enemy killed / door open / goal reached).
* **Coins**: dropped by the enemy (5) and 3 on the goal ledge. Burst with gravity and bounce,
  collectable after 22 frames, a small magnet once settled. The enemy comes back after 15 s
  if you are > 5 units away from its home.
* `interactTarget()` is the single source for both the on-screen prompt and what `B` does.

## Budgets and culling
Polygon RAM is 2048 per frame; the hardware silently drops the rest. HUD: `poly used/2048 max`.
Measured at spawn: **952** (was 1971 before the skeleton was back-face culled).

* **Skeleton back-face culling** (`POLY_CULL_BACK`): halves its cost (1960 -> ~950). It needs
  consistent winding, so the bake (`glb2ds.py`) now orients every triangle outward against its
  vertex normals (174 of 1874 were inverted by the source mesh / vertex clustering) and the
  stripifier only joins triangles whose winding fits the strip's alternating parity (a hardware
  strip flips every second triangle; the old one ignored this). The bake asserts that the strips
  reproduce the oriented triangles exactly. Checked against the un-culled render in 7 poses and
  angles (front, back, sides, attack, jump): only edge pixels differ (0.3-0.7%).
* **World boxes**: back-face culled, skipped beyond `DRAW_RANGE`, and **frustum culled** on the
  horizontal view planes (`inView()`, also used for villager, shrine, enemy, crate, coins).
  The GPU already discards off-screen polygons, so this does NOT change the poly counter
  (identical at 8 camera angles, and the render is pixel-identical); it saves transforming
  and clipping ~20% of the boxes each frame (17 -> 13.5 submitted on average).

## Camera
Boom distance `CAM_DIST` 4.7, height `CAM_HEIGHT` 2.05. It walks outward from the player,
stops short of the first solid (retracts at once, eases back out at 0.06/frame).

## Fighting
`X` plays the throw swing (the same upper-body clip as the crate throw). The hit is decided on its release frame (`THROW_RELEASE_FRAME`, ~0.25 s in), using the positions then, so the damage lands when the arm swings through. The swing cannot be restarted while it plays.

## Animated water (the pool)
The gap between the two yard slabs is a pool (`WATER_*`) with the moving platform floating on it. The
texture is a flipbook: `water.c` generates 8 frames of 64x64 once at start-up (three travelling sine waves
per pixel; spatial frequencies are whole cycles per tile and temporal ones whole cycles per 8 frames, so it
tiles in space and loops with no seam; bright lines where two waves cancel read as caustics), uploads each
as its own texture, and drawing just binds the next one every 6 game frames (plus a slow UV drift). Nothing
is uploaded per frame; one polygon. The girl's texture fills VRAM bank A, so the frames live in bank B
(`vramSetBankB(VRAM_B_TEXTURE)` before `glInit()`; `waterOk()` reports whether they all fitted). Falling in
respawns you at once ("splash!") instead of falling for seconds under the surface. Checked by diffing water
pixels between frames 6 game-frames apart: ~50% differ.
To animate something else the same way: generate or bake N frames, one `glTexImage2D` each with
`GL_TEXTURE_WRAP_S|T` if it tiles, and bind `tex[(tick / ticksPerFrame) % N]` before drawing.

## The meadow (the big area)
West of the start there is now a 31.5 x 36 unit meadow (x -26..5.5, z -18..18; the old arena was 11 x 9) with a 2.4-high hedge
around it and the fence extended along the whole east side so the door still matters. Run speed is 1.8 / 3.0 units/s, so
crossing it takes 10-17 s. The game now starts facing west, out over it.

* **Floor: one textured quad.** `grass.c` generates a 128x128 tile at start-up (colour patches from a wrapping lattice + per-pixel hash
  noise + a few 2x2-texel flowers) and repeats it with the texture repeat mode every 5 units: 1 polygon whatever the size, and
  something for the eye to slide past while sprinting. The quad is a unit quad scaled by the matrix (v16 only holds +-8).
  Water frames (64 KB) + grass (32 KB) fit in VRAM bank B; if the grass did not fit, `grassOk()` is 0 and the floor is a plain box.
* **Content** (`initMeadow()`, tables at the top of it; edit freely): 18 trees (a solid trunk in `boxes[]`, a crown and top in the
  non-solid `deco[]` list, crown bottom 2.7 above the floor so the camera never sits inside it), 7 boulders (0.6-1.15 high), a
  4-tier terraced hill (each tier 0.7 = one jump) with a flag on top, and 26 coins: a trail, a ring round the hill, and a staircase of
  coins up it. `MAX_COINS` is 48. The villager mentions it.
* **Layout was checked by script before it was typed in**: spacing between solids, margins from the hedges, and which coins would land
  inside a tree or rock (they were moved or dropped).

### What a bigger world cost, and what paid for it
The DS has no FPU: every float compare or multiply is a library call, and the world went from 19 to 52 solids.
* `buildNear()` lists the solids within 2 units of the player once per frame; `hitAny/hitsTop/hitsBottom` walk only that list
  (the camera boom builds its own list of solids within the boom's reach).
* World boxes send only the faces that point at the eye (`boxFaces()`): half the vertices through the geometry engine; the
  hardware would have culled the others after transforming them. `drawBox` uses integer vertices (it was converting 72 float constants
  per box per frame).
* Coins skip their pickup maths unless the player is within 1.5 units.
* Result: the frame rate while sprinting through the meadow is the same as before (about 55 in the emulator), polygons 361-1,356
  in play (peak 1,422 in the fuzz).
* Checked: collision fuzz over the whole meadow (random walking/jumping/sprinting, half aimed at solids): 0 bad in 69,240 frames; the
  old-rule mutant: 87 bad in 68,940.

## Optimisation pass 2: profile first, then fix what the numbers pointed at
`main.c` has a per-stage profiler (`profMark`, hardware TIMER0 at 32.7 kHz) printed on the bottom screen:
`u c w o` = update, camera, world boxes, other actors; `plr bld sub` = the player, split into the software pose blend and the
vertex submit; `fl hud`; and `worst frame` (16.7 ms is one frame). Use it before and after every change.

| stage, ms/frame, sprinting | before | after |
|---|---|---|
| world boxes (cull + draw) | 2.1 - 2.9 | 0.4 - 0.5 |
| camera boom | 1.0 - 1.6 | 0.2 |
| update | 1.0 | 0.7 |
| HUD (average) | 0.8 | 0.2 |
| **worst single frame** | **18.0 - 20.8** | **10.3 - 14.8** |
| fps (emulator) | 53 - 54 | 60 |

* **The HUD was the frame-dropper, not the world.** It cleared the console and re-printed ~20 lines every 8th frame: about
  6 ms in one frame, so 7 frames a second blew the 16.7 ms budget even though the average was 12.5 ms. Now the fixed text is
  drawn once, and at most 2 rows whose contents changed are redrawn per frame (`hudKey()` fingerprints each row).
  `iprintf` costs ~0.3 ms a line.
* **World boxes in fixed point** (`BoxFx`): positions/extents in 8.8, matrix translate/scale in 20.12, the six face colours
  pre-shaded to RGB15, all built once (`fxBuildAll`). Culling, face selection, the camera boom, `buildNear` and the coin test run
  on integers; one `glBegin` per box, not per face. The moving platform and the door re-build their entry when they move.
  Rounding changes 0-13 pixels in 49,152 against the float version (edge pixels).
* **The culling bug**: a bounding circle of radius `(w+d)*0.355` is about half the true half-diagonal of a long thin box, so a
  31-unit hedge or the 17-unit fence vanished while up to ~15% of it (a piece at the screen edge) was still visible. Now a safe
  circle `(w+d)/2` first, then for long boxes an exact test: the footprint is outside the view only if all four corners are
  outside the same plane. Checked by rendering 5 worst-case poses three ways (old test / new test / no culling): old test lost
  600-2,800 pixels, new test 0. `OLD_BOX_CULL` rebuilds the old test for that comparison.
* **What is left**: the player's skeleton is ~5 ms of the ~7-9 ms frame, and ~4 ms of that is the GPU chewing 1,900 vertices
  (CPU tricks cannot reduce it). A lower-poly re-bake (1,874 -> ~1,400 triangles) would save about 1 ms.
* Re-checked: collision fuzz 0 bad in 126,800 frames; old-rule mutant 150 bad in 126,780.

## Camera, tree LOD, crate friction
* **Camera**: `CAM_DIST 3.6` (along the ground) and `CAM_HEIGHT 4.6` look down at ~45 degrees (was ~13), so the horizon is gone and the
  visible ground ends ~14 units ahead. The follow is a lerp: `CAM_FOLLOW_XZ 0.12`, `CAM_FOLLOW_Y 0.08` (was 0.25/0.20), and the *view yaw*
  chases the yaw the L/R buttons ask for (`camYawGoal`) by 1/4 of the gap per frame along the shorter way round. Movement uses the smoothed
  yaw too, so the stick always matches what you see. Measured by scripting a 10-frame RIGHT hold: view 188 -> 207 -> 212 deg against a goal of 193 -> 213.
* **Frustum**: the old horizontal wedge is wrong for a camera that looks down (the ground footprint is a trapezoid), so culling is a real
  5-plane frustum (`setupFrustum`, `fxAabbIn`): a box is out if, for any plane, `dist(centre) + |n|.halfSize < -slack`. Exact for AABBs.
  Checked 167,500 box/pose cases in Python (0 visible-but-culled, 81% culled) and 8 rendered poses culling on vs off (0 pixels differ);
  a deliberately narrow frustum (`FR_TH_SCALE 0.45f`) is caught in 3 of them.
* **Tree LOD**: beyond `TREE_LOD_DIST` (9.5 units from the CAMERA) a tree is one camera-facing quad (`tree.c`, a 64x128 1-bit-alpha
  texture painted at start-up, 16 KB) instead of trunk + crown + top (up to 9 quads). The trunk's collision box is unchanged.
  `treeOk()` is 0 if the texture does not fit and every tree stays 3D. Worst frame in the tree area 10.3 -> 7.9 ms.
* **See-through crowns**: with the camera this high a crown can sit between the camera (or round it) and the player. Any crown the
  eye->player line passes within `TREE_FADE_R` of, at crown height, is drawn at alpha 9/31. **The DS ignores polygon alpha unless
  `glEnable(GL_BLEND)` is on**: without it the "see-through" crown was an opaque slab filling the screen.
* **Crate friction**: a crate on a surface keeps `ITEM_FRICTION 0.90` of its speed per frame. Thrown from the same spot it used to slide
  12.5 units (to the hedge, 364 frames); now 2.75 units in total and stops 54 frames (0.9 s) after release.

## Scenes: two areas, a doorway, load/unload
The game has two scenes, `SC_MEADOW` (everything before) and `SC_SNOW` (a 24 x 20 snow yard: textured snow floor, snowy pines, a cottage,
a snowman, a frozen pond, a Christmas tree with baubles and a star, 19 coins). A stone gateway south of the start (0, 7: turn left from the spawn and walk straight on) leads
to the yard; the yard's gateway (0, -8) leads back. Walk into the glowing gap.

**What a transition does** (`checkPortal` -> `stepTransition` -> `loadScene`): fade to black over 14 frames with input ignored, wait one
vblank so the GPU is idle, save the old scene's coins, `glResetTextures()` (frees ALL texture memory), build the new scene's solid table,
decoration and coins, upload only its textures, put the player at the other gateway, fade in. A scene is data: a solid table, decoration, a coin table,
a spawn, one `Portal` (trigger rectangle + destination + arrival pose), a texture set. The meadow's door, platform, water, villager, shrine and enemy are guarded
by `inMeadow()`. The crate is one object: carried, it comes with you; otherwise it stays in the scene it is in. Collected coins stay collected (per-scene snapshot).
Angles: 0 = +x, 8192 = +z, 16384 = -x, 24576 = -z.

| | meadow | snow yard |
|---|---|---|
| texture VRAM resident | 240 KB (girl 128, water 64, grass 32, tree 16) | 48 KB (snow 32, pine 16) |
| load time (fade hides it) | 331 ms | 48 ms |
| solids / decoration boxes | 58 / 38 | 32 / 49 |
| sprint profile, worst frame | 10.5 ms | 7.4 - 7.5 ms |

* **Is scene loading needed, or is culling enough?** Culling (back-face, frustum) only decides what the GPU draws; it frees no memory
  and does not stop code looping over everything. At this size culling is enough for speed: 60 fps in both scenes. What forces scene
  loading is **texture VRAM**: 256 KB is mapped for textures (banks A+B; C is the sub-screen console) and the meadow already uses 240 KB (94%),
  so the yard's textures cannot be resident alongside it (288 KB). Main RAM is not the limit (1.06 of 4 MB). CPU is the third reason:
  collision, culling and the camera loop over every solid each frame (58 boxes cost ~0.5 ms); a much bigger world would need streaming.
  The 2,048-polygon limit is about what is visible at once, so neither culling nor loading changes it.
* **Checks**: 200 alternating loads ended with 240 KB / 48 KB resident and fully textured scenes (a leak would have failed an upload);
  collision fuzz 0 bad in ~150,000 frames in each scene (and 134,580 after the gateway moved), the old-rule mutant 166 and 184 bad; a coin-persistence round trip; fade frames photographed.
* **Bug found on the way**: `glEnable(GL_TEXTURE_2D)` was inside `npcInit()`; a scene without the girl drew every textured polygon flat white.

## The enemy: a red skeleton that cannot walk through walls
The enemy is the player's mesh in a red palette (built once at start-up from the per-vertex colours: luminance -> red of the
same brightness, the dark skull against the light limbs survives; glowing eyes become hot yellow-orange). It is drawn with
`skelDrawEnemy`, which saves and restores the player's throw overlay and fade, so the enemy can swing the same throw clip
(`SKEL_CLIP_THROW`, relative to `SKEL_CLIP_THROWREF`, weighted in over `THROW_RAMP`) without disturbing the player.

**It has a body.** `ENEMY_R 0.28`, `ENEMY_H 1.4`: it cannot enter any solid taller than a step (`STEP_UP`) and it is tested
against the real boxes, not only the grid. A box it can step over, or one above its head (the gateway lintel), does not count.

**Movement is axis by axis**, so it slides along a wall. The slide rule: if the diagonal is blocked but one axis is free, the
free axis gets the WHOLE step in the direction wanted (capped at the step it asked for). Without that, a heading almost along
a wall slides at a crawl and it stands pinned against a post corner; that exact bug showed up walking to the meadow gateway,
enemy at (0.42, 6.45) against the right post at x 0.95 +- 0.25, steering at (0.25, 9.75), moving 0.0003 per frame.

**Three layers, cheapest first** (`enemyAlive`):
1. line of sight clear on the nav grid -> walk straight at you; no search at all (the common case);
2. otherwise follow an A* path (`source/nav.c`, header `include/nav.h`): a plain-C, fixed-point 64 x 74 grid of 0.5-unit cells
   (`NAV_X0 -26`, `NAV_Z0 -18.5`), built from the solids in `enemyBuildNav` and inflated by the enemy's radius. The search is
   **spread over frames** (`NAV_BUDGET` 100 cells), redone every `ENEMY_REPATH` 45 frames. The path is **string-pulled**: it walks
   at the farthest path cell it can see, so it cuts corners instead of tracing the grid. The door is blocked as shut (only you can open it).
3. the real movement is always tested against the real boxes, so a stale or slightly wrong grid can never put it inside a wall;
   if something moved onto it (the door), `navNearestFree` pushes it out.

**Attack** reuses the throw swing; the hit lands on `THROW_RELEASE_FRAME` if you are within `ENEMY_REACH` 1.15 and within 0.9 of its
height, 1 heart and knockback, `invuln` 70 frames, cooldown 40 frames after the swing. Death: topples backwards over 22 frames and lies there
for the rest of `edieTimer`, drops a coin, respawns at its home after 900 frames if you are more than 5 units away.

**Cost** (598-triangle skeleton, circle-sprint run, same camera): player alone `plr 1.7 ms` (was ~5 ms with the 1,874-triangle
mesh); with the enemy also on screen and chasing, polygons 497 -> 331? no: 331 without the enemy, 497 with, `plr` still 1.7 ms,
worst frame 6.9 ms either way. The second skinned character fits in a 60 fps frame.

**Tests**
* `tools/test_nav.c` builds on the host (`gcc -O1 -Ifieldtest/include tools/test_nav.c fieldtest/source/nav.c -o t && ./t`):
  2,400 random searches against a brute-force Dijkstra - optimal cost every time, no invalid path, same result at search budgets
  1/7/64/unlimited, unreachable cases all reported unreachable, `navBlockRect` and `navLos` checked against their definitions.
  A heuristic multiplied by 3 makes it report 1,708 wrong paths, so the test does catch a broken search.
* `SCRIPT_EFUZZ` (frozen-frame build): drops the enemy and a target on random free nav cells, `ENEMY_SPEED * 2.5`, aggro
  everywhere, damage off; checks every step with the PLAYER's collision test (a separate implementation, smaller radius - if it
  overlaps by that much the enemy is really inside a wall). Results: **0 frames inside a solid in 77,000 steps**, 81 targets reached,
  1 timed out (that timeout was the sliding bug above). Mutants: old straight-line walking, and collision without any pathfinding.
* Frozen frames: the wall-detour route (enemy starts east of a 3.4-long wall, player west of it) and the gateway walk-through
  (enemy at (0.4, 5.2), player at (0.7, 10.1) beyond the gap). Both photographed frame by frame; the enemy goes round the wall
  and through the gateway.
