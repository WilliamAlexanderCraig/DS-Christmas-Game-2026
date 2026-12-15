# Rigged character on the DS: the KayKit rogue pipeline

How a rigged, animated glTF character becomes a working DS character, and why
each step exists. Written to be repeatable for any other KayKit model.

## The per-frame polygon cap (the one that cost days)

**The DS geometry engine renders roughly 2048 polygons per frame and silently
drops the rest.** There is no error, no stutter, no partial triangle — the
surplus geometry just never appears. Symptoms look like a *modelling* bug:

* the rigid extras (hood, cape) and the first few meshes draw, the rest vanish;
* reversing the draw order makes a *different* subset appear;
* every piece renders correctly when drawn on its own;
* the object looks "half missing" or "wrong" rather than broken.

That last one is the trap: you go hunting through skinning weights, bone
assignments and buffer layout, when the data is perfect and the hardware simply
refused the overflow.

Diagnosis that proves it in one build: **draw the same meshes in reverse order**.
If the visible set changes, it is a per-frame budget, not corrupt data.

Fix, both applied here:

1. **Decimate at build time** to a triangle budget (`--target-tris 1900`).
   Vertex clustering + representative-vertex selection keeps each surviving
   vertex's original uv/normal/bone weights, so skinning stays correct.
   5,278 -> 1,900 triangles.
2. **Triangle strips** (greedy) to cut vertex submissions from 3 per triangle
   to ~1.4. Combined: 15,834 -> 2,700 submissions.

Side effects, both welcome: frame rate went **33 fps -> 62 fps**, and the baked
frames dropped from 555 KB to 98 KB (ROM 817 KB -> 289 KB).

## The constraint

The DS geometry engine is fixed-function. There is **no vertex shader and no
hardware skinning**, so a rigged glTF mesh cannot be handed to the hardware
as-is. Two options exist:

1. **Rigid per-bone drawing** — split the mesh by dominant joint and drive each
   chunk with the matrix stack (31 slots). Cheap, but only works if the skin is
   essentially rigid. Measured on this pack: only **35%** of vertices are bound
   to a single joint, and **33%** blend across two or more. Rigid binding tears
   at knees, elbows and shoulders.
2. **Bake the deformation** — evaluate the skeleton at build time and ship the
   deformed vertex positions as plain int16 arrays. Costs ROM/RAM, but the
   runtime is trivial and the animation is exact.

This project uses (2). 18 frames × 5,259 vertices = 555 KB of baked positions,
which is comfortable on a 4 MB machine.

## Steps

```sh
# 1. inspect the pack: tri count, joints, clips, atlas
python3 tools/glb_info.py characters/gltf/Skeleton_Rogue.glb

# 2. bake the walk cycle onto the mesh
python3 tools/glb2ds.py \
    --char  characters/gltf/Skeleton_Rogue.glb \
    --anim  Animations/gltf/Rig_Medium/Rig_Medium_MovementBasic.glb \
    --clip  Walking_A --frames 18 \
    --texture texture/skeleton_texture.png \
    --out   ../projects/platformer

# 3. embed the blobs (the Makefile's .bin rule is broken, so go via bin2s)
cd ../projects/platformer/data
for f in skeleton_frames skeleton_idle skeleton_uvs skeleton_tris skeleton_colors; do
    bin2s -a 4 $f.bin > $f.s
done
```

## Details that matter

**Animations live in a separate file.** `Skeleton_Rogue.glb` has no clips; the
motion is in `Animations/gltf/Rig_Medium/Rig_Medium_MovementBasic.glb`
(`Walking_A`, `Walking_B`, `Walking_C`, `Running_A/B`, `Jump_*`, `T-Pose`).
Both use the same 23-joint rig, so clips retarget by **bone name**.

**Non-skinned pieces need the bone-relative transform.** The hood and cape are
separate meshes parented to `head` / `chest`. Their vertices are authored in
their own node space, so feeding them to the skinning formula directly drops
them ~1.1 units below the feet. The rule that works:

    feed the bake  mesh_world_at_bind × vertex
    (the bake then applies bone_now × inverse(bone_bind))

**Colour is baked per vertex, not textured.** The DS 8bpp palette path is
fragile — after `glTexImage2D` + `glColorTableEXT` everything else in the scene
rendered black, including geometry drawn before the character. Instead,
## The canonical bake command: `scripts/bake_character.sh`

Always bake with `scripts/bake_character.sh`, never `glb2ds.py` by hand. It holds
every flag that defines the look and the budget:

* `--target-tris` (1790 + 100 generated bone triangles ~ 1900). Leaving it off keeps
  all 5,278 triangles; the DS silently drops everything past ~2,048 polygons per
  frame and the body vanishes while small pieces remain. The converter now exits
  with an error above 2,000 triangles.
* `--drop-meshes Hood,Cape` removes whole meshes.
* `--drop-cells "Body:31,26,10;LegLeft:31;LegRight:31"` removes triangles by
  **atlas swatch**. The KayKit atlas is an 8x4 grid of flat colours, so a swatch is
  a material: 31 = yellow tunic/trousers, 26 = belt trim, 10 = tan hood/cape/collar,
  17 = the dark bone colour, 27 = teal gloves/boots. Index = row*8 + col. Print the
  swatch histogram per mesh before dropping anything.
* `--fine-cells 17 --fine 0.45 --coarse 1.7` makes the vertex-clustering decimator
  use a finer grid for bone triangles and a coarser one for gloves/boots. With the
  clothes gone the remaining bones are thin and a uniform grid clusters them away.
* `--bone-legs` generates thigh, shin, spine and hip-bar shafts (8/6-sided tapered
  prisms rigidly weighted to the joints, added AFTER decimation). **This rig has no
  bone geometry under its clothes**: the leg meshes are only trousers and boots, and
  the body has no spine or pelvis, so removing the clothes leaves floating boots
  unless these are generated.

Re-baking also needs the `.bin` files turned into `.s` via `bin2s` and `rm -rf build`
before `make` (the script does both).

## Several animations and smooth transitions

`bake_character.sh` bakes five clips back to back into one frame array
(`--clip-spec NAME:file:clip:frames:loop|once[:t0:t1]`, repeatable): WALK (18),
IDLE (12), JUMPSTART (6, trimmed to 0.20-0.50 s so the wind-up delay is skipped),
JUMPAIR (8, loops), JUMPLAND (8). The header gets a `skelClips[]` table
(first frame, count, loop, seconds) and `SKEL_CLIP_*` ids. 52 frames ~ 340 KB.

* **The clip table's `first` offsets are cumulative.** The converter once wrote
  every clip's start as 0 (the offset was read before the frames were appended),
  so idle and jump silently played the walk frames and *screenshots still looked
  plausible*. Always print the generated table (`0, 18, 30, 36, 44`) after a bake.
* Root motion: none of these KayKit clips move the root, only the hips inside the
  pose, so the physics position stays authoritative.
* Pose = weighted mix of up to three clip samples (idle + walk + air). Idle<->walk
  is `walkBlend` (walk is distance-driven so feet stay planted; idle is time
  driven), and the air layer fades in over the top in 4 frames. Positions are
  blended linearly, once per vertex into a scratch buffer, not per strip vertex.
* Air layer states: START (Jump_Start once, 16 frames) -> LOOP (Jump_Idle) ->
  LAND (Jump_Land once, 30 frames) -> fades out. A double jump restarts START.
* **Discrete switches** (jump start, start->loop, double jump, landing) cannot be
  smoothed by layer weights, so `skelFreeze()` snapshots the pose drawn last and
  `skelSetFade()` dissolves it out over 5 frames. The hand matrix goes through the
  same mix and fade, so a carried crate stays on the hand through every blend.
* **Judge smoothness with `tools/anim_sim.py`, not screenshots.** It is a Python
  port of the state machine run over the real baked frames; it reports per-frame
  vertex motion. Reference: steady walk 0.024 mean / 0.22 fastest vertex; a plain
  walk start/stop peaks at 1.8x. Findings that came from it:
  - Jump_Start played over 10 frames moved the body 3.5x the steady walk (the
    source clip stretches crouch -> extended in ~0.1 s). 16 frames: 2.2x.
  - Speeding Jump_Land up 2x when running made a 5-frame crouch dive (3.4x).
    Play it at normal speed and start fading it out after 12% of the clip instead.
  - Take care that `JUMP_*_FRAMES` etc. in `main.c` match the constants in the tool.
* Frame-exact captures: build one ROM per freeze frame with `include/script_cfg.h`
  (`SCRIPT_FREEZE_AT`, `SCRIPT_JUMP1_AT`, `SCRIPT_CAMYAW 8192` for a profile view,
  `SCRIPT_LOOP` for an endless stress cycle). The freeze loop waits two vblanks per
  iteration, so the HUD fps reads 30 there: measure fps with SCRIPT_LOOP instead.
* Cost: measured 60 fps (in-ROM meter) in the SCRIPT_LOOP stress run: walking,
  jumping, three poses blended, crate in hand.

## The throw (an upper-body additive clip)

The pack's `Throw` (Rig_Medium_General) is a full-body, RIGHT-handed overhand throw
whose release is at ~0.68 s (hand speed peaks there). The crate rides the LEFT hand,
and a full-body clip would also freeze the legs mid-walk, so it is used as an
additive upper-body layer:

* **Mirror it** (`+mirror` on the clip spec). With S = diag(-1,1,1) a mirrored pose is
  every node's local transform `S*L*S` taken from the opposite-side bone: translation
  (-x,y,z), quaternion (x,-y,-z,w), left/right tracks swapped. Exact when the rest
  pose is mirror symmetric: check first (this rig: 0.03 deg worst case) rather than
  assume. After baking, verify: mirrored left hand traces the original right hand's
  arc (y 1.40 at t~0.64, then forward) and the last frame returns to the first.
* **Lock the lower body** (`+lock`): hips, root and legs are frozen at their t=0 value
  so the offset below the waist is exactly zero (otherwise the hip and spine shafts
  part at the waist).
* **Bake `THROWREF`** (1 frame, the clip's own first pose) and `THROW` (26 frames,
  trimmed to 0.30-1.366 s: the first 0.3 s is slow wind-up that is pure input lag).
  More frames than other clips because the whip is fast: linear vertex interpolation
  between frames 0.07 s apart would visibly shrink the arm.
* **Per-vertex upper-body mask** (`skeleton_mask.bin`): the share of each vertex's skin
  weight on spine/chest/head/arm/hand bones, 0-255. Smooth at the waist for free
  because skin weights already blend there.
* **Runtime**: `pos += w * mask[v] * (THROW sample - THROWREF)`, applied after the
  walk/idle/jump mix and before the snapshot dissolve; the hand matrix gets the same
  offset (mask = 1). The offset is zero at both ends of the clip, so the layer needs no
  fade-out, only a 5-frame ramp-in. Because it is an offset, it works while walking,
  standing or in the air without any extra blending code.
* **Timing**: `THROW_FRAMES 40` (clip played ~1.6x, ~0.67 s total), release on frame 15
  (clip phase ~0.37 = the hand swinging through). B only starts the throw;
  `releaseCrate()` runs on the release frame, after `updateItem()` so the crate is at
  its hand position.
* **The released crate must start exactly where the held one was drawn.**
  `handWorld()` has to include the held offset (`HELD_OFF_*`, applied along the hand's
  own axes like `glTranslatef` after `glMultMatrix4x3`). The old version used the bare
  hand origin and the crate would jump ~0.2 units at the moment of release.
* Test scenario knobs: `SCRIPT_B_AT`, `SCRIPT_HOLD` (grabs once, at start; it must not
  re-grab every frame or the crate can never leave), `SCRIPT_LOOP` (walk, jump and
  re-grab + throw forever). `tools/anim_sim.py` has throw scenarios: 2.4-2.8x steady
  walk mean motion, the whip itself 1.15-1.27x the walk's fastest vertex.

## Attachment points (carried objects)

The DS has no runtime skeleton, so "parent an empty to a bone" is done at bake
time. `glb2ds.py` writes the rig's own attachment node (`handslot.l`; `handslot.r`
for the other hand) per frame into `skeleton_hand.bin`: 12 x s16 in 4.12 =
three unit axis columns + a position, which is exactly libnds' `m4x3` layout.

At runtime `skelHandMatrix(a, b, lerp, blend, &m)` interpolates between frames
and eases toward the idle pose with the *same* lerp and blend the vertices use.
The held object is then drawn **inside the character's own matrix**:

```
glPushMatrix();  translate/rotate/scale to the character
  skelDraw(...);
  glMultMatrix4x3(&m);      /* now in the hand's space: position AND rotation */
  glTranslatef(hang...);    /* offset in the hand's own axes */
  drawHeldThing();
glPopMatrix(1);
```

Pitfalls this replaced:

* Computing the hand's world position on the CPU and drawing the object
  separately looked one frame behind, because the hand position ignored the
  idle blend (the body eases between idle and walk; a hand taken from the pure
  walk pose lags while starting/stopping). Anything attached must go through
  the same lerp and blend as the mesh.
* Position-only tracking gives no rotation, so the object never turns with the
  wrist. Bake the full matrix.
* Inside the character matrix everything is scaled by `SKEL_SCALE`, so
  compensate (`0.32f / SKEL_SCALE`) when drawing a world-sized object.
* The CPU-side hand position (`handWorld`) is still needed for gameplay (the
  throw origin), but it must use the blended matrix too.

`glb2ds.py --texture` samples the atlas at each vertex UV and multiplies by a
lambert term from the bind-pose normals, emitting one RGB15 per vertex. No
texture, no palette, no VRAM, and the painted detail survives.

**Animation phase is driven by distance, not time.** In `main.c`:

    walkPhase += distanceThisFrame / SKEL_STRIDE_WORLD;

so the feet plant at the rate the character actually covers ground, at any
walk speed. `SKEL_STRIDE_WORLD = SKEL_STRIDE × SKEL_SCALE` where SKEL_STRIDE
(0.784 model units/cycle) is *measured* by the converter from how far the foot
travels through the cycle.

Standing still eases to an idle pose. **Use a real frame (frame 0), never the
arithmetic mean of the cycle** — averaging vertex positions across a skinned
animation collapses limbs towards the body, because rotations do not average.
Symptom: at rest the body/head shrink into a blob *inside* the hood while the
rigid hood and cape (single-bone, unaffected) still render at full size, so it
looks exactly like "the base mesh is missing but the hood renders".

## Isolating pieces

`skelMeshes[]` in `skeleton_data.h` carries each piece's triangle range and an
`external` flag (hood/cape). `skelDrawMask(...)` takes a per-mesh visibility
array. In the demo the bottom 40 px of the touch screen is a debug strip: the
left third steps backwards through "all → no hood/cape → each mesh solo", the
right third forwards, the middle toggles hood/cape. The HUD prints the current
mode, so a screenshot identifies what is on screen without guessing. Every one
of the ten pieces renders solo; nothing is dropped when all are submitted.

**Submit the pose in batches.** One `glBegin(GL_TRIANGLES)` covering all 5,146
triangles overruns the geometry FIFO; `BATCH_TRIS 96` with `glEnd()/glBegin()`
between batches keeps it stable.

## Numbers (Skeleton_Rogue + Walking_A)

| quantity | value |
|---|---|
| triangles | 1,900 (decimated from 5,278 for the frame budget) |
| vertices | 925 |
| joints | 23 |
| clip | `Walking_A`, 1.067 s |
| baked frames | 18 |
| stride | 0.784 model units / cycle |
| model height | 2.364 units (scaled by `SKEL_SCALE` = 0.86) |
| ROM | 289 KB |

## Facing, camera and the cape

**The model is authored facing +Z, and libnds `glRotateY` turns +Z towards
-X**, so the offset that makes a yaw-0 actor face +X (screen right, and the
direction a chase camera sits behind) is `glRotateY(yaw + 8192)`. Get the sign
wrong and the *chase* camera ends up looking at the character's face — which
looks like "the hood is empty and the body is missing" at 256x192. Verify
facing with the chase cam, not the side cam: from behind you must not see the
emissive eyes.

**The cape hides the torso completely from behind.** It is a rigid slab pinned
to the chest with no cloth simulation, so a back view is hood + cape + hands
with no visible body. It is hidden by default (`showMode 0`) and one touch tap
restores it.

**Camera framing matters more than it looks.** These are chibi models: the head
and hood are ~50% of total height. A chase camera above head height looks down
onto the hood and the character reads as a blob. Keep the eye near the
character's chest height (camera Y +1.0 for a 1.9-unit character) and aim
slightly down.

## Debugging notes

Instrument the HUD, don't guess — `main.c` prints phase and blend, and the
skeleton module exposes counts. Two real bugs found this way:

* the idle pose was a single point (a broken nested comprehension in the
  converter) — the character rendered as a *dot*, which looked like a camera
  or vertex-format bug for a long time;
* `bin2s`/linkage was fine, index and UV blobs were fine — the give-away was
  `emit 15438` in the HUD while nothing appeared on screen.


## Winding and back-face culling
The skeleton is drawn with `POLY_CULL_BACK`, which halves its polygon count (a culled polygon never
reaches polygon RAM). That only works if every triangle winds counter-clockwise from outside:
`glb2ds.py` `orient_tris()` flips each triangle whose geometric normal opposes its vertex normals,
and `stripify()` keeps winding (directed-edge map, forward-only extension, because hardware strips
flip every second triangle and prepending a vertex would flip them all). Before this, culling
punched holes in the head and torso. The bake asserts strips == oriented triangles.


## The villager: a second rig, textured, with the player's idle retargeted onto it
`tools/bake_npc.py` (run via `scripts/bake_npc.sh`) bakes a *different* character: Mixamo-style bone names,
an A-pose, an armature scaled 0.01, 600 triangles, a face painted into a 2048^2 atlas. Differences from the player:

* **Textured, not vertex-coloured.** A painted face cannot live in 686 vertex colours, so she uses a real DS
  texture: 256x256 RGB555 (128 KB, VRAM bank A). The atlas is downscaled averaging ONLY texels the mesh uses
  (a plain box filter drags the black background into island edges), then unused texels are filled from their
  neighbours. Per-vertex shade (same light as the player) modulates it. `npc.c` binds her texture for her strips and
  `glBindTexture(0, 0)` afterwards; the world and the player stay untextured.
* **Idle from the player's rig (`Idle_A`), retargeted.** Torso, legs and head: the donor's WORLD rotation relative to
  its own bind pose, applied on top of her bind rotation (both upright, +Z facing, so the axes agree). Arms: T-pose vs A-pose
  means rotation deltas would fold the arm through the body, so each arm bone is *swung to point where the donor's arm points*
  (swing only, no twist) and the hand follows the forearm. Hips: donor displacement scaled by the height ratio.
  Verify the pose in the software preview (`--preview`) before touching the DS. `--arms additive` is the alternative.
* **Same height as the player.** `NPC_SCALE = 1.750 / NPC_HEIGHT`: the player's idle is 1.750 game units tall
  (measured from the baked frames), hers 1.730 in model units. Measure it; do not trust a constant.
* **Facing.** Both rigs face +Z, so the same `glRotateYi(8192 - yaw)` as the player turns her to face `yaw`.
* **Culling.** Back-face culled (600 -> ~300 polygons); checked against an unculled render from four sides.
* Gotcha: `glb2ds.m_inv` assumes a rigid matrix. With a scaled armature it returns nonsense joint positions. Use
  the node-chain world matrices (and test the rig by skinning the rest pose and comparing with the raw vertices).


## Sprint and the run gait
Hold **Y** (web player default: the `A` key, remappable under Controls) to sprint; on the touch screen, tap the
`[ Y ]` button to latch sprint on/off (the DS touch screen is single-touch, so it cannot be held while the touch stick is
being used; the latch survives standing still until you have moved with it, and lets go once you stop for 40 frames). Speed eases from `WALK_SPEED` 0.030 to `SPRINT_SPEED` 0.050
(1.67x, about 3 units/s) over ~10 frames through `sprintBlend`; the same value drives the walk-to-run cross-fade.

* **A real run clip, not the walk sped up.** The game's walk already plays its cycle ~3x faster than the clip's natural rate
  (0.030 units/frame over a 0.63-unit stride is a cycle every 0.35 s); another 1.67x would be a scurry. The pack's
  `Running_A` is baked as the last clip (`RUN`, 16 frames, so no existing frame index moved) and is distance-driven like the
  walk: `runPhase += dist / RUN_STRIDE_WORLD`. At sprint speed it plays ~1.5 cycles/s against a natural 1.25.
* **Stride of a run.** glb2ds's `2 x foot excursion` is exact for a walk but undercounts a run (it has a flight phase). A planted
  foot moves backwards relative to the body at exactly the body's speed, so `tools/clip_gait.py` measures that over the foot's
  lowest frames: 2.45 model units per cycle (+-4% with the contact threshold; it prints the spread).
* **Cross-fading two gaits.** Blending legs from different stride phases smears them, so while `0 < sprintBlend < 4096` the follower
  clip's phase is slaved to the leader: `runPhase = walkPhase + RUN_PHASE_OFF` when speeding up, the reverse when slowing
  (offset = difference of the clips' right-foot touch-down phases, 0.500 - 0.346). `gait.h` holds these numbers.
* `SkelMix` holds 4 samples now (walk, run, idle, air).
* Measured: 60 frames of walking cover 1.8 units, of sprinting 3.0 (ramp included). Collision fuzz with half the random walks
  sprinting: 0 bad frames in 57,300.

## Triangle budget: the 598-triangle bake
The character was 1,874 triangles, which costs ~5 ms a frame including the GPU vertex submit. The budget now is ~600, and the
mesh is **598 triangles**: skull 199, arms 64 each, ribs 70, legs 54 each.

* **How it is made**: not uniform decimation. `glb2ds.py` takes `--swatch-scale` and `--mesh-scale` (a per-swatch grid scale and
  a per-mesh multiplier), and `scripts/bake_character.sh` fits them per part: a random search on the per-part triangle budgets,
  then the scales that hit them. The fitted values are the script's defaults (`SKEL_TARGET 540`, `SKEL_LEG_SIDES 5`, and the
  `SKEL_SWATCH` / `SKEL_MESH` strings). The skull gets the largest share and the legs the smallest, because the head is what you
  read from the camera. The original 1,874-triangle recipe is one line in the script:
  `SKEL_TARGET=1790 SKEL_LEG_SIDES=8 SKEL_SWATCH= SKEL_MESH= bash scripts/bake_character.sh`.
* **Why 300-400 was rejected**: at ~395 the hands and the rib cage lost their shape; 598 keeps them. The user judged close-up
  renders before it was baked in.
* **What the bake regenerates**: the clip frame count and `SKEL_CLIP_*` indices (`skeleton_data.h`). The hand matrix and the crate
  still align (same bone, same clip), and back-face culling still works because the bake re-orients the winding.
* **Measured**: player `plr 1.7 ms` (build + submit) against ~5 ms before; both scenes still 60 fps.

## Alice as the player (tools/bake_alice.py)

`fieldtest` draws the player and the co-op guest as Alice (the Meshy biker, 390 triangles) instead of the skeleton; the red enemy
stays the skeleton. Build with `-DPLAYER_SKELETON` to get the skeleton back as the player.

* **Same clips, same frame numbers.** `bake_alice.py` bakes the SAME eight KayKit clips (walk, idle, jump start/air/land,
  throw ref + throw, run: 95 frames, the table in `skeleton_data.h`) onto the biker's Mixamo rig, so the animation code and
  the network packets (which carry clip phases, not poses) did not change. Output: `alice_data.c/.h` (positions per frame as
  s16, the hand-slot matrix per frame, the upper-body mask, per-part triangles and per-corner UVs, three textures).
* **Retarget.** Torso/head: the donor's world-rotation delta from its bind pose. Arms: swung from the biker's A-pose
  direction to wherever the donor's segment points (the donor stands in a T-pose, so rotation deltas would fold the arm into
  the body). Legs: two-bone IK to the donor's ankle path scaled by the leg reach ratio, knee facing where the donor's does,
  because the biker's shin is twice the donor's and copying knee angles lifted the foot three times too high. Hips: the
  donor's displacement x the same ratio. Contact phase of the walk comes out 0.342 against the skeleton's 0.346.
* **Stride.** The biker's legs reach 1.69x further per cycle (`ALICE_STRIDE_K`, leg reach ratio x model scale), so
  `PLAYER_STRIDE_WORLD` / `PLAYER_RUN_STRIDE_WORLD` are the skeleton's times that; the enemy keeps `SKEL_STRIDE_WORLD`.
* **Textures.** Face 64x64, jacket 128x128, rest 64x64, each 16 colours (4 bpp + palette in VRAM bank E): 12 KB, against 48 KB
  in direct colour. The palette is a weighted k-means (count^0.5) because median cut drops the 12 blue eye texels. The meadow
  total is 252 KB of 256 (HUD "tex"). Texture coordinates are TEXELS x 16; triangles go out in batches of 48 (geometry FIFO).
* **Guest.** The same mesh with a teal colour multiplier (`usePalette == 2`).
* **Holding things.** Alice's fist sits a little outside her hand-slot (measured from the baked hand vertices over the clips:
  about (0.01, 0.03, 0.07) in the slot's axes), so `FIST_*` in `main.c` is that point and the crate / stone centre is placed from it
  (`HELD_OFF_*` = fist + (0, 0.07 forward, 0.15 inward): the fist is buried ~0.05 into the crate's side face at mid-height).
  The sword's origin goes to the fist with the grip's middle on it (`glTranslatef(0, 0.10, 0)` in sword units) and the blade is lifted
  up-and-forward with `SWORD_HAND_RZ` (-6000, about 33 degrees). Test scaffolds: `SCRIPT_HOLD`, `SCRIPT_HOLD_SWORD`, `SCRIPT_HOLD_STONE`.
