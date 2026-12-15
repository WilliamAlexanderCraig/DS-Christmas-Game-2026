# The arena: a magic portal to a hall of skeletons

`docs/arena.nds` (everything in `bike.nds`, plus this). Revert point for before it: git tag `arena-baseline` (`563aedb`, `docs/bike.nds`).

## Getting there
A dark violet stone gateway stands in the meadow 9 units north of the start (the snow yard's gateway is 7 south): flames on the posts, a red-magenta
curtain that flickers and throws embers up. Walk through. You can ride the bike in. The arena's own gate (behind your spawn) brings you
back out in front of the gateway. It is a magic portal in the code too: `Portal.fx = 1`; a scene can now have several portals (`portals[]`).

## The hall (`buildArena`, scene `SC_ARENA`)
28 x 28 of dark stone, walls too tall to jump, a ring of eight pillars (alternately whole and broken: the broken ones are a jump), a low dais with a
glowing slab, two cover walls, braziers in the corners. All boxes: no texture of its own (36 KB of texture VRAM in total, the meadow is 248).

## The horde (`Grunt`, 14 of them)
* Asleep where they stand; within 6 units one wakes and the others within 3.4 of it wake too (they come as a pack). Beyond 13 they give up and stand still.
* Walk straight at you, slide along walls, sidestep pillars. No route finding (the hall is open ground). 0.93 units/s: you walk at 1.8, so you can run.
* Same swing as the meadow skeleton, 1 heart, a 70-frame gap between swings, a shove-back when hit.
* Two hits to kill (fist X), one with the sword, which also sweeps everything in front of you. A bike at speed (> 0.06/frame) runs them over.
* Each kill drops 2 coins; the last one drops 12 in the middle and "the hall falls silent". Die and the survivors go home to sleep; the dead stay dead.
  Come back after clearing it and they are all back.
* HUD: hearts and `foes N` on the top row.

## Cost (measured in melonDS, all 14 awake and around the player)
A full skeleton is ~2.2 ms of CPU and ~265 polygons, so only the 5 nearest (4 on the bike) are drawn as the real model; the rest are a
five-block husk (legs swing while it walks). Worst frame 15.5 ms of 16.7, 1654 / 2048 polygons; on the bike (4 full) 15.3 ms and 1635. Fewer is cheaper: 4 walking = 13.7 ms / 1377; 3 on the bike = 13.4 ms / 1366; 5 on the bike (17.0 ms, 1912 polys) does not fit. `GR_FULL` / `GR_FULL_RIDE` in main.c.
Measured with 5 full: 15.5 ms / 1654 polys walking, 17.0 ms / 1912 polys on the bike (over budget, frames would drop), so 5 does not fit;
4 on the bike is 15.1 ms. Change `GR_FULL` / `GR_FULL_RIDE` in source/main.c to move the limit.

## Not done
* Co-op: each console runs its own horde (the other player is drawn, nothing here is sent). Syncing 14 skeletons needs a bigger packet.
* The meadow enemy is still the only one with route finding.

Test knobs: `SCRIPT_START_SCENE SC_ARENA`, `SCRIPT_GR_ALLAWAKE`, `SCRIPT_GR_KILLALL_AT n`, `SCRIPT_GR_NODRAW`, `SCRIPT_GR_DEBUG` (a stats line on HUD row 19),
`SCRIPT_TYAW`, `SCRIPT_X_SPAN`, `SCRIPT_PING_B SC_ARENA` (scene leak test), `SCRIPT_RIDE_X/Z/YAW`.
