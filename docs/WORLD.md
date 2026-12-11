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
* **Door**: `B` within `DOOR_REACH` of its west face; it sinks 0.05/frame into the floor and
  stops colliding. Fence pieces and a lintel are separate boxes.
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
