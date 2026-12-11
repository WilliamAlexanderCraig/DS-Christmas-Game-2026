# DS Christmas Game 2026

A Nintendo DS homebrew game, written in C against
[libnds](https://libnds.devkitpro.org/) (devkitPro / devkitARM), built as a
Christmas present and played on a real DS Lite from a
[DSpico](https://github.com/LNH-team/dspico) flashcart.

## ▶ Play in the browser

Every build is playable in a browser tab — no install, no BIOS, no download:

**<https://williamalexandercraig.github.io/DS-Christmas-Game-2026/>**

The page hosts a WebAssembly build of
[melonDS](https://melonds.kuribo64.net/) ([pilas-melonDS](https://github.com/josepilas/pilas-melonds),
GPL-3.0, vendored in `docs/player/`) and boots the ROMs straight from the repo.
Keys are remappable: click **⌨ Controls** inside the player and press the key
you want for each DS button (saved per browser). The touch screen works with a
mouse too — every game draws its own touch controls.

Two frame-rate readouts: the green badge on the top-left of the screen is the
emulator's rate and its speed relative to a real DS (click it to hide; `?fps=0`
starts hidden). `fieldtest.nds` also prints the *game's own* measured rate as
`build HH:MM:SS  fps NN` on the last line of the bottom screen — the number that
matters, because when a frame overruns, a real DS still refreshes at 60 while the
game updates at 30.

Deploys are automatic: everything under `docs/` is served by GitHub Pages, so a
push updates the site in about a minute.

## The builds

| ROM | what it is |
|---|---|
| `fieldtest.nds` | **playable vertical slice** (source in `fieldtest/`) — skeleton with walk/idle/jump/throw animation, double jump, carry a crate in the hand and throw it, fight with the same swing (X), coins from the enemy, sprint (hold Y) with a real run cycle, a hinged door that swings open and shut, a moving platform over an animated-water pool, a big textured meadow with trees, a hill and coin trails, two NPCs to talk to (the villager is a textured, rigged girl model) |
| `christmas.nds` | the original two-screen prototype (title / play / ending) |
| `platformer_chase.nds` | 3D platformer, chase camera |
| `platformer_side.nds` | 3D platformer, sliding side camera |
| `shapes3d.nds` | 3D engine smoke test |

ROMs live in `docs/` (that is what Pages serves) and are copied to the DSpico
card under `games/`.

## Controls (field test)

Hardware: D-pad move · A jump · B use/pick-up/throw · X attack.

In the browser: the left half of the touch screen is a stick (up = walk
forward, left/right = strafe), the right half is X / A / B buttons.
**Left/Right on a keyboard orbits the camera**; the character always turns to
face wherever it is walking.

## Repo layout

```
docs/                 GitHub Pages: landing page + browser player + ROMs
  player/             vendored pilas-melonDS (unmodified) + autoload/controls glue
  CHARACTER_PIPELINE.md  how the rigged character gets onto the DS
source/               game code (libnds C)
include/              headers, generated skeleton data definitions
data/                 baked animation/geometry blobs (bin2s)
Makefile              one source tree, standard libnds template
```

The devkitARM toolchain, the melonDS emulator and the BIOS dumps are
environment, not repo — see `docs/SETUP.md` for how this machine is provisioned.

## Build

```sh
export DEVKITPRO=/opt/devkitpro DEVKITARM=/opt/devkitpro/devkitARM
make -j$(nproc)
```

CI builds on every push (`.github/workflows/build.yml`, `devkitpro/devkitarm`
container) and attaches the ROMs as artifacts.

## Run on hardware

Copy a `.nds` to a FAT32 microSD, boot the DSpico, pick it in Pico Launcher.
Pico Loader auto-patches DLDI, so no card-specific build is needed
(see `docs/DSPICO.md`).

In an emulator, melonDS needs BIOS dumps from a real console
(`bios7.bin`, `bios9.bin`, `firmware.bin`).

## Why the character looks the way it does

The DS geometry engine is fixed-function: no vertex shader, no hardware
skinning, and a hard cap of ~2 000 polygons per frame that *silently* drops
anything beyond it. The KayKit rogue skeleton is therefore decimated (5 278 →
1 900 tris), its walk cycle is baked into per-frame vertex positions by
`tools/glb2ds.py` at build time, and its colour is baked per vertex from the
texture atlas. Full reasoning and numbers:
[`docs/CHARACTER_PIPELINE.md`](docs/CHARACTER_PIPELINE.md).


## Building `fieldtest` from source

```
fieldtest/            the game (libnds, C): source/main.c, source/skeleton.c, baked data in data/
assets/baked/         the character after tools/glb2ds.py: per-frame vertices, colours, hand matrices, upper-body mask
assets/kaykit/        the CC0 KayKit Skeletons files the bake reads (see its License.txt)
tools/glb2ds.py       glTF -> DS converter (decimation, clip baking, mirror/lock, hand attachment)
tools/bake_npc.py     bakes the textured villager (a different rig) with the player's idle retargeted onto it
tools/anim_sim.py     host-side mirror of the animation blend maths
scripts/bake_npc.sh         the villager bake (needs Pillow; the source .glb is deliberately not in this repo)
scripts/bake_character.sh   the canonical bake; run this instead of calling glb2ds.py by hand
```

With devkitARM + libnds on the path: `cd fieldtest && make`. `data/*.s` is already baked, so
`bake_character.sh` is only needed when the character or its animations change (its paths
assume the author's dev box layout, `/opt/data/nds-dev`). Design notes: `docs/CHARACTER_PIPELINE.md`
(animation), `docs/WORLD.md` (collision, door, platform, coins), `docs/DS_NUMBERS.md` (fixed-point types).
