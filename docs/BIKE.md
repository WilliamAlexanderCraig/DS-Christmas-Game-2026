# The motorbike

Walk up to it and press **B** (prompt: "B: ride the bike"). On the bike: **up** = throttle, **down** = brake, **left/right** = steer,
**A** = jump, **B** = get off (to the left, then right, behind, in front, whichever is free). The camera follows the bike; the
walking scheme's left/right camera orbit is off while riding. X (attack) is off too. The touch stick works the same way
(sideways steers, up is the throttle, down brakes). Hands must be empty: B puts a sword or stone down first.

| | units per frame | units per second | vs walking |
|---|---|---|---|
| walk | 0.030 | 1.8 | 1x |
| sprint | 0.050 | 3.0 | 1.7x |
| bike | 0.115 | 6.9 | 3.8x (2.3x the sprint) |

* The bike keeps its speed through a door; if you fall or are defeated it is parked near the start.
* Collision: the player's body at the middle plus two probes 0.62 ahead and behind, a step-height up (so a low lip does not stop
  the nose, while the middle still climbs it). A hit scrubs the speed; a head-on stop is dead.
* Leaning: the bike and rider roll about the heading by up to 26 degrees, proportional to steering x speed.
* Co-op: the bike is NOT shared yet. `NET_F_RIDE` tells the other console to draw you as a rider on a bike, but each console has its
  own parked bike (host-authoritative parked-bike state is the next step).
* Rider pose: made in the web pose editor (`/poser/`, `docs/POSER.md`), saved as `fieldtest/poses/ride.json` and baked as ONE extra frame (`ALICE_RIDE_FRAME`, index 95, after the 95 clip frames) by `scripts/bake_alice.sh`. `drawRiderOn()` draws it at `ALICE_RIDE_X/Y/Z` on the bike. The skeleton build (`-DPLAYER_SKELETON`) keeps the jump-crouch placeholder. To change the pose: re-pose in the editor, replace `ride.json`, run `scripts/bake_alice.sh`, rebuild.

Data: `tools/bake_bike.py` -> `bike_data.c/.h` (600 triangles, 128x128 texture quantised to 256 colours = 16 KB + palette,
positions s16 4.12, UVs as texels x 16). Draw: `bike.c`. Tuning: `BIKE_*` at the top of `main.c`. Test hooks:
`SCRIPT_RIDE_AT`, `SCRIPT_BIKE_STEER_FROM/TO`, `SCRIPT_MPGHOST_RIDE`.

Texture memory: the water flipbook was converted to 8 bpp (a 16 x 16 palette of wave height x caustic strength, 4 KB a frame
instead of 8), freeing 32 KB; the meadow holds 240 KB of 256 with the bike.


## Boost, wheelie and level of detail

* **X: boost** (while riding). For 1.2 s the top speed rises 75% (6.9 -> 12 units/s) and the bike pushes toward it even with the throttle
  released. It eases in fast (90% of the gain in 6 frames = 0.1 s) and out slowly (half gone after 0.5 s, 90% gone after 1.5 s). After it ends there
  is a 2.5 s cooldown (the HUD label dims: `boost..`). Getting off and on does not reset the cooldown. Braking still wins. Steering and
  lean are the same as at full speed, not harder.
* **Y: wheelie** (hold, while riding and moving faster than about a walk). The nose lifts to 37 degrees about the rear wheel and the rider goes with it;
  let go and it settles back (quicker than it rose). It cannot be held in the air or at a standstill. On the touch screen the Y zone is held like the button.
* **LOD:** the 600-triangle bike is drawn with 300 triangles (its own 16-colour 128x128 texture, 8 KB) when it is more than 9 units
  from you (`BIKE_LOD_FAR` in `bike.h`), and back to 600 inside 8.2. It applies to the parked bike and to the other player's bike in co-op; your own is always the full one.
  Costs 8 KB of texture VRAM (248 of 256 KB in the meadow).
* The speedometer (row 19 of the lower screen, `speed 6.9 boost 0%`) replaces the animation name while riding.
* Numbers live in `include/bikephys.h` (plain C, no DS headers) and are checked on a PC: `gcc -I fieldtest/include tools/test_bike.c -lm -o t && ./t`
  (141 checks: ease-in under 8 frames, ease-out 4x slower, monotone envelope, cooldown, brake beats boost, wheelie limits, airborne/standstill).
* Not synced in co-op yet: the other console sees your bike but not the wheelie angle or the boost.
