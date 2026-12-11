# DS numbers: what the platform supports, and what bit us

Measured on hardware/emulator with `projects/numprobe` (a ROM that prints the
trig values and draws orientation probes), not copied from documentation.
Re-run it whenever a rotation or coordinate looks wrong.

## The fixed-point types (libnds, `videoGL.h`)

| type | format | 1.0 = | range | used by |
|---|---|---|---|---|
| `f32` | 20.12 | 4096 | ±512 | matrices, `glTranslatef32`, `glScalef32` |
| `v16` | 4.12 signed | 4096 | ±8 | `glVertex3v16` |
| `t16` | **12.4** | **16** | ±2048 | `glTexCoord2t16` |
| `fixed12d3` | 12.3 | 8 | — | `glClearDepth` |
| angles | s16, 32768 = 360° | — | ±180° | `sinLerp`, `cosLerp`, `glRotateYi` |

### The two traps

1. **`t16` is 12.4, not 4.12.** Texture coordinates have only 4 fractional
   bits: 1.0 = 16. Our baked UV blobs (`skeleton_uvs.bin`) are stored v16-style
   (1.0 = 4096) because they were written when the character was going to be
   textured. If texturing is ever re-enabled, the UVs must be divided by 256
   first — otherwise every coordinate wraps into the first texel.

2. **`floattov16(n)` is `(v16)((n) * 4096)` — a C cast, i.e. truncation toward
   zero.** Measured: `0.5 → 2048`, `-0.5 → -2048`, `0.001 → 4`, `-0.001 → -4`.
   Half the time you want rounding (`(v16)((n) * 4096 + (n < 0 ? -0.5f : 0.5f))`),
   but at 12 fractional bits the error is 1/4096 unit and invisible at 256×192.
   The same cast-truncates rule applies to `floattof32`.

## Trig and rotation conventions (measured)

`sinLerp` / `cosLerp` take an angle where **32768 = 360°**:

```
sinLerp( 8192) = +1.0   cosLerp( 8192) =  0.0
sinLerp(16384) =  0.0   cosLerp(16384) = -1.0
sinLerp(24576) = -1.0   cosLerp(24576) =  0.0
sinLerp(-8192) = -1.0   cosLerp(-8192) =  0.0
```

So `(cosLerp(a), sinLerp(a))` is the unit vector at bearing `a`, standard
maths convention, 0 = +X, 8192 = +Z.

### The bug that caused every "character spins" report

**`glRotateY(float)` takes DEGREES. `glRotateYi(int)` takes libnds units
(32768 = 360°).** libnds defines
`glRotateY(a) { glRotateYi((int)(a * 32768 / 360.0)); }`. Passing libnds units
to `glRotateY` rotates 91× too far: a yaw change of 1 unit turned the model 1°.
Any easing step, camera-follow snap or orbit therefore spun the character
hundreds of degrees per frame. The constant offset only *looked* right by luck
(24576° mod 360 = 96°, close to 90°), and an earlier "measurement" of the
rotation sign in numprobe was wrong for the same reason.

Rule: **angles in libnds units always go to the `…i` functions**
(`glRotateXi/Yi/Zi`). The float `glRotateX/Y/Z` exist for degrees only.

`glRotateYi(θ)` writes the 3×3 columns (cos,0,−sin), (0,1,0), (sin,0,cos), so
a model's local +Z axis ends up along `(sin θ, cos θ)`.

Consequences:

* a model authored facing +Z, which should face `(cos yaw, sin yaw)`, needs
  `glRotateYi(8192 - yaw)`;
* "camera-right" for a camera looking along `(cos φ, sin φ)` is
  `(−sin φ, cos φ)`, **not** `(sin φ, −cos φ)`. Using the latter mirrors strafe
  controls: push left, walk right. That mirror was live in the field test for
  a day and felt like "the character spins in crazy directions";
* anything that mixes a `cosLerp/sinLerp` direction vector with a
  `glRotateYi` angle needs the `8192 - yaw` conversion. Write it once, here,
  and copy it.

## Integer truncation in hand-rolled maths

`>> 12` and C integer division truncate toward zero, so interpolated offsets
are biased toward zero for negative values. Seen in the character's
frame-to-frame lerp (`x += ((fb - x) * lerp) >> 12`) — sub-unit error,
invisible. What is *not* invisible:

* easing by `dy / N` with integer division **stalls** when the residual error
  drops below N — the character stopped a few degrees short of its target and
  sat there rotated. Always add a minimum step (`if (step == 0 && dy) step = sign(dy)`).
* easing by a *fraction of the remaining error* with no cap whirls: a
  half-turn started at `16384 / 4 = 45°/frame`. Cap the step
  (`if (step > 180) step = 180`) or the character spins several rotations
  before easing to a stop.

## The polygon budget, again because it is silent

The geometry engine renders ~2 048 polygons per frame and drops the rest
without any signal. Every "half the model is missing" bug so far was either
this or the idle-pose averaging bug — see `CHARACTER_PIPELINE.md`.
