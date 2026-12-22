# Gift game — design & build plan

Status: draft, awaiting two content decisions (concept + who it's for).
Deadline: 25 Dec 2026 — 14 days from 11 Dec.

## What already exists (grounded, measured)

`projects/fieldtest` is a working 3D vertical slice, ~920 lines of C:

- third-person chase camera, walk/run, double jump, step-up collision on boxes
- pick up / carry / throw a crate (crate rides the baked hand bone, no lag)
- NPC shrine you talk to (B), 3 rotating lines
- an enemy that chases, hits, takes 3 hits, dies
- touch controls: left stick (camera-relative), right-side X/A/B buttons
- HUD text console on the sub screen, fps meter, build stamp

Budget measured on this machine: one 1,900-tri baked character ≈ 59–60 fps;
a second skinned actor drops it to ~30 fps. So: **one skinned player, everything
else boxes.** A "box" is 12 tris, so scenery is effectively free — the entire
arena is currently 7 boxes and costs nothing.

`projects/christmas` is only the old 16-bit-color text prototype (title / play /
ending). It is the repo name and the Pages site; the code that matters is
fieldtest.

Note: `docs/fieldtest.nds` is stale (different md5 from the fresh build).
Every publish step must copy the ROM or the site serves an old build.

## The shape of a gift game

Not a game jam entry — a 5-minute thing that says something to one person.
That means the priority order is:

1. **It runs on the real DS the first time** (the point is playing it on the
   sofa, not downloading a ROM).
2. **The ending lands.** A final card with their name and a few honest lines
   is worth more than any mechanic.
3. **It is legible in 30 seconds** — objective on screen at all times, one verb.
4. Mechanics are the vehicle: reuse what's built, add content, not systems.

## Candidate concepts

All four reuse the existing slice; they differ in what the 5 minutes *do*.

**A. The Gift Run** *(recommended)*
Three wrapped presents are scattered in a snowy clearing; carry each to the tree
at the centre. A gift-thief (the existing shard enemy) knocks one loose if it
catches you, so you have to actually deal with it. Drop the third gift and the
tree lights up; the camera drifts into a slow orbit while the ending card
prints your message.
Uses: carry ✓, throw as a decoy ✓, enemy ✓, shrine as the hint-giver ✓.
Cost: mostly content — tree geometry, three gift spawns, a delivery check,
a win state, a second camera mode.

**B. Climb to the star**
Stack of ledges, reach the top, plant a star. Turns the slice into a pure
platformer — double jump and step-up already work. Cheapest to build, but it's
the least personal: it could be anyone's game.

**C. Snowball fight**
Throw crates as snowballs at three snowmen. Fun 60 seconds, then thin; throw
aiming is the weak link right now (no arc preview, no lock-on).

**D. Five memories**
Walk a small grove, talk to five shrines, each prints one line about the person;
the last one opens the ending. Highest sentiment, lowest gameplay — best if the
recipient doesn't play games and the gift is the message.

**Recommendation: A, with D's ending.** Mechanics you can fail at (so winning
means something) plus a final card that is only about them. B and C become
fallbacks if the clock gets tight — B in particular is a day's work.

## Christmas dressing — cheap, high-yield

- Palette: night-blue sky (already `glClearColor(20,24,40)`), warm yellows for
  lights, snow-white ground. Per-face shading already does the work.
- Tree: stacked boxes tapering upward, ~6 boxes / 72 tris. Lights = thin
  emissive quads in saturated colors; they read as bulbs at 256×192.
- Wrapped gifts: the existing crate plus two thin "ribbon" boxes strapped
  across it. One function, ~36 tris.
- Snow: 30–40 billboarded quads drifting and wrapping — well inside budget,
  and it sells "Christmas" harder than anything else per line of code.
- Ending: freeze input, orbit the lit tree, print the card. No new systems.
- Sound: last, and only if everything else is done. Maxmod needs an asset and
  a second build path; a wrong jingle is worse than silence.

## Build order

- **P0 — lock content** (needs the two open questions): recipient's name, tone,
  the final message. Fork fieldtest into the shipping tree so the gift stops
  carrying test scaffolding (debug pos/HUD, scripted-freeze code, `__TIME__`
  stamp moves off the HUD).
- **P1 — the loop**: winter palette, tree, three gifts, delivery check, win
  state, objective line that updates ("2 gifts left"). Playable end to end with
  placeholder text.
- **P2 — the framing**: title screen with their name, snow, ending camera orbit,
  ending card text, tree lights.
- **P3 — harden**: cold boot on the DSpico (no file access, no save dependency),
  tap through every state in melonDS, rebuild and copy the ROM to `docs/` and the
  card staging in the same step, verify the Pages URL serves the new bytes.
- **P4 — buffer**: the user plays it and names what feels wrong. Reserve the last
  2–3 days for that; it always produces the biggest improvements.

Definition of done: one ROM, cold-boots on a DS Lite from the DSpico, 5 minutes of
play, an ending that says their name, no way to get stuck or crash.
