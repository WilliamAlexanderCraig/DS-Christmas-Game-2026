# puppychase — part one of the gift game

Three dogs bolt across the park. Alice rides after them on the motorbike: ride up close to one and
it hops on behind you. Catch all three.

This is the first chapter of the plan in `planning/BRAINSTORM.md`, built as its own project so the
later chapters (moving in, the shop run, the party) can be added one at a time without touching the
fieldtest sandbox it grew out of.

## Play it

<https://williamalexandercraig.github.io/DS-Christmas-Game-2026/player/?rom=../puppychase.nds>

The published ROM is `docs/puppychase.nds` (a BlocksDS build, so it keeps the local-multiplayer
radio for later). On hardware it is `dspico/sdcard/games/puppychase.nds`.

## What is in it

| | |
|---|---|
| the ride | the fieldtest motorbike: throttle/steer/brake, jump, X boost, Y wheelie, 300-triangle LOD |
| the dogs | Luna (a big dark kelpie mix), Daisy and Dougal (small golden spaniels). Boxes — 10 of them each |
| the chase | a dog runs from the bike within 6.5 units, at 2.6 units/s (the bike does 6.9); it slides along solids, turns 45° when cornered, and stays inside the meadow |
| catching | ride within 1.6 units and it is caught: it falls in behind the bike, the first one closest |
| the others | William, Lucy and Wesley ride alongside for the first ten seconds, then peel off and are gone |
| the HUD | `pups # . .` on the top row, `obj: round up the pups 0/3`, a speedometer and the boost state |

## Build

```sh
cd puppychase
env -u LD_LIBRARY_PATH make -f Makefile.bs      # BlocksDS: puppychase_bs.nds  (the one that ships)
make                                            # devkitPro, for the single-player build
```

`DEV_HUD=1` (`-DDEV_HUD=1`) puts the per-stage milliseconds, polygon count, position and build stamp
back on the bottom screen.

`-DSCRIPT_CHASE_AUTO` makes the bike ride itself at the nearest dog — that is how the catch path was
verified in the emulator without a hand on the stick (it has no path finding: it swings 90° when it
stops making progress).

## Why the catch is not a button

The plan said "get close, push a button". The DS touch screen is single-touch: you cannot hold the
throttle with the stylus and press a button at the same time, and the browser player works the same
way. Riding up to the dog IS the verb. B is still the way on and off the bike.

## Where the code is

`source/main.c` is the engine (camera, collision, bike, drawing, HUD) inherited from fieldtest with
the arena, tower, enemy, coins and netcode still present but not called; `source/chase.c` is the
chase itself, in plain C with no libnds, so it can be tested on a PC.
