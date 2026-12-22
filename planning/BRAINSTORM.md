# Gift game — brainstorm & scope

Live document. Raw ideas go in section 1 exactly as they arrive; section 2 is what
we agree on; section 3 is what that implies for the other agent to build.

Deadline: 25 Dec 2026. Today: 15 Dec 2026 — 10 days.

## Ground truth as of 15 Dec (read from the repo, not remembered)

The game is `fieldtest/` inside `projects/christmas/` (repo: WilliamAlexanderCraig/DS-Christmas-Game-2026).

- Two scenes with a portal transition: `SC_MEADOW` (textured grass meadow, 18 trees,
  terrace hill with flag, villager girl NPC, shrine, enemy, door, moving platform over
  an animated pool) and `SC_SNOW` (snow yard: snowy pines, cottage, snowman, frozen pond,
  Christmas tree with baubles and star, 19 coins).
- Player: baked skinned skeleton, walk/idle/jump/throw, double jump, sprint, sword (B take,
  X swing, one-hit kill), carry a crate, coins. Enemy: red skeleton with A* navigation.
- Puzzle: rune stone from the hill opens the meadow's east door.
- Tools: level editor (`/editor/`), bug page (`/bugs/`), duo/multiplayer page, art-style demo,
  web player at the Pages site.
- Budgets: 2048 polygons/frame hard cap; ~60 fps both scenes; texture VRAM is the scarce
  resource (256 KB).

## 1. Brain dump (verbatim, as it comes)

### 15 Dec — the pitch

> I want to have a simple story where the main character ( Alice ) goes through a number of
> small mini game levels which are different types of games, sort of like a mario party,
>
> I want there to be a lot of characters which are based on real people in our lives,
>
> I am William , Alice is my girlfriend and the game is for her
>
> Alice sister is Lucy, and her fiance is Wesley, Alices parents are Susie and Andy
>
> My parents are Nicky and Ken, and my sister is Ellie
>
> Alices friends are Genevieve and Taylah
>
> I have a dog Luna, and Alices mum Susie has two puppies Daisy and Dougal
>
> i want all of these people and dogs be part of the game somewhere so maybe make a note of them
>
> I will give some information about each person so we can figure out where they fit

## The cast

Fifteen names to place: 11 people, 3 dogs, and the player. Roles TBD — filled in
as William describes each person.

| name | who they are | role in the game (TBD) |
|---|---|---|
| **Alice** | William's girlfriend, the recipient | **the hero / player character**. Studied financial mathematics. Hobbies: sewing, Rayman-type games, online dress-up games, field hockey, reading |
| William | the maker | **skill: technology / robotics** (studying robotics) — his gadget is the tool |
| Lucy | Alice's sister | **PhD in mathematics (starting soon)**; **owns a real sword**; plays D&D and field hockey; sews with Alice |
| Wesley | Lucy's fiancé | **electrical engineering & physics**; LOTR; video games; **FIFO worker on a minesite**; motorbikes; plays D&D |
| Susie | Alice's mum | **sails**; field hockey; **mahjong**; movies; has the two puppies |
| Andy | Alice's dad | **sails**; field hockey; **cooking, barbecuing and gardening** |
| Nicky | William's mum | **painting**; yoga; reading. With Ken: a **construction hire business, also renting out scaffolding** |
| Ken | William's dad | **cooking, barbecuing and gardening**; drives a **big truck with a crane on it**; construction hire / scaffolding business with Nicky |
| Ellie | William's sister | **crochet → grapple hook or lockpick**; teacher |
| Genevieve | Alice's friend | **lives in another city, calls Alice on the phone; PhD in science** |
| Taylah | Alice's friend | **PhD in science**; plays field hockey |
| Luna | William's dog | **large kelpie mix mutt**; Nicky fostered her, fell in love and kept her |
| Daisy | Susie's puppy | **very young cocker spaniel**, still being trained |
| Dougal | Susie's puppy | **very young cocker spaniel**, still being trained |

## 1b. Brain dump — 15 Dec, second pass

### The structure

> unique feature of each character ie a special skill, or weapon or tool which helps you
> get to the next stage
>
> Alice and i have been playing a number of 2 player games recently, we really enjoyed
> Split Fiction and It Takes Two, which both have this same sort of premise, where there
> are a number of mini games or sections where your characters change and you get
> different abilities and are playing a different sort of game

So: **genre-hopping stages, each with its own rule set and its own character ability**
(the Split Fiction / It Takes Two shape), strung together by a simple story.

### Named minigames so far

1. **Motorbike race** — William, Alice, Lucy and Wesley. All four really ride motorbikes;
   the group plays Mario Kart together. *(4 racers.)*
2. **Platformer** — Alice loves Rayman; grew up on *12 Dancing Princesses* (Barbie, GBA).
3. **Sewing** — like *My Fashion Studio* (DS). Alice and Lucy are both very good at sewing.
   *(Touch-screen stylus game — a natural DS fit.)*
4. **Moving Out** — William and Alice have just moved into their own apartment; they've
   been building furniture and living out of cardboard boxes. A Tetris-inspired / balance
   game: carry boxes into the apartment, pack and stack them. *(Uses the crate-carry
   mechanic that already exists; furniture assembly is the other half of the joke.)*
5. **Dancing / rhythm** — Alice and Lucy are trained ballet dancers; Alice and William took
   ballroom classes together. A simple dance or rhythm game. *(Ties back to 12 Dancing
   Princesses too.)*
6. **D&D** — Wesley and Lucy play D&D; Ellie plays with her own friends and has hosted a
   D&D event for Alice and Will. Something small and simple, dungeon-flavoured.
   - **Lucy owns a real sword** → the blade in the game.
   - **Alice makes fantasy cloaks and corsets** → her craft is the costume for the D&D stage,
     so sewing and D&D can be one chain: Alice makes the cloak, the cloak (and Lucy's sword)
     are what get you through the dungeon.
7. **Field hockey** — Alice, Lucy, Susie and Andy all play and are quite good. A simple
   hockey game. *(A top-down stylus game on the touch screen is the cheap version:
   drag to swing, flick to shoot.)*
8. **Quiz night** — Ellie and Will are good at guessing songs; the group goes to quiz night
   weekly. *(Needs audio to be a real song quiz — or it becomes a text/lyrics trivia
   round on the touch screen, which is cheap.)*
9. **Physics launcher** (Raft Wars / Angry Birds style) — suggested as **Wesley's** thing
   (physics / electrical engineering). Pull back, launch, knock things down. *(Not sure —
   William's own "im not sure".)*
10. **Baking** — William, Lucy and Alice all enjoy baking (William and Lucy also enjoy
    cooking; Ken and Andy both cook and barbecue). William: "I think there could be
    something there with baking."

### Ability idea

A character's "unique feature" (skill / weapon / tool) is what unlocks the next stage —
so the cast are also the *keys*: each person Alice meets gives her (or is) the thing that
moves her on.

## 2. Refined scope (what we converge on)

### Liked and kept (running)

- **Genevieve = "phone a friend"** — a phone call mechanic, usable in any stage: Alice calls
  Gen (she's in another city) and Gen helps remotely — a hint line, or doing something on
  her end (opening a door, telling you which wire to cut). William: "could become useful in
  the future" → keep it general, not tied to one stage.

## 2b. PROPOSED spine (my cut — not agreed yet)

### The story in one paragraph

Christmas Eve, the new flat. Alice wakes up to a hallway of unopened boxes, no tree up and
no dinner made, and a note from Will: *"Everyone's coming at six. Follow the notes."* Each
note leads to a person and a stage; each stage gives her the thing the next one needs; the
last one is the cake, and the cake is where the message lives.

### The four stages

| # | stage | who is in it | mechanic | cost |
|---|---|---|---|---|
| 1 | **The puppy chase** (race) | Alice, William, Lucy, Wesley + Daisy, Dougal, Luna | see 2c — motorbikes, but the goal is rounding up escaped puppies, not laps | **expensive** — bike, track and speed; but no lap logic or position UI |
| 2 | **Moving in** | Ken (crane), Nicky (paint), Ken & Nicky (scaffolding), Andy (first dinner), Luna (fetches thrown things) | carry and stack boxes, paint a wall, climb scaffolding, put the tree up | **medium** — carry exists; stacking rule, painting and the tree are new |
| 3 | **Getting ready** (was: the dungeon) | Alice (sews/makes her costume), Lucy (arrives with the real sword), Wesley (arrives in costume), Will (in armour) | costume sewing on the touch screen, then dress-up | **cheap** — a costume is a re-tint plus a cape/hat box; sewing is a stylus pattern game |
| 4 | **The party** (was: baking) | everyone — the whole cast arrives; the cake is the message | cake decorating with the stylus; Lucy cuts it with the sword | **cheap** — 2D touch screen, no new 3D |

Cross-cutting: **Gen = phone a friend** (press SELECT in any stage). **Daisy & Dougal** =
puppy-training micro-beat in the finale (they steal the icing, you call them back).

## 2c. The puppy chase — the race, reframed (William's idea)

> "we could combine the racing game with the dogs and puppies and turn it into a 'race to
> get the puppies because they have run loose' game"

Daisy, Dougal and Luna bolt at the start of the Christmas Eve chaos; Alice and the others
go after them on motorbikes.

**What this buys**
- No lap count, no position ladder, no racing-line AI: the win condition becomes a counter
  ("pups caught"), the same kind of thing the game already does with coins.
- All three dogs live in one stage, so the dogs are *in the game*, not in a footnote.
- The race gets a reason to exist in the story instead of being a standalone attraction.

**What it still costs**: the bike (model, riding, animation), the course, and enough speed
to feel like a motorbike at 60 fps. That's the irreducible part — a bike that feels fast is
not cheap on this hardware, and no reframing removes it.

**Open question**: are the other three riders **rivals** (they catch pups too, first to
three wins) or **helpers** (each chases one pup and is off-screen most of the time)?
Rivals are better drama and cost AI pathing at speed; helpers are much cheaper and read
fine because the puppies are the real opponents.

**DECIDED 15 Dec — helpers with a scripted start.** The three of them ride beside Alice for
the first ~10 seconds, peel off in three directions, and each is found later as a scripted
"caught one" (a parked bike with a pup under the arm). No riding AI on the track; the chase
is a solo ride with pups as the targets, and the other riders are story furniture.
If a spare day appears at the end, promote one of them to a real rival.

**Catching a pup — DECIDED: get close, push a button.** Ride within reach of a pup and a
prompt appears; the button scoops it. This is exactly the pattern the game already uses
(`interactTarget()` drives both the on-screen prompt and the action, one shared radius), so
it inherits the existing code instead of adding a rule. It also makes a miss read as "you
were too far away" rather than "the collision glitched".

## 2d. Platforming / transport — and is it just the bike chase again?

> "William likes public transport, trains busses and ferries, so maybe it could be a subway
> surfers / frogger type thing. however this seems like it could be similar to the motorbike
> chase?"

**They are not the same game, but they are close enough that only one can be in the four.**

| | puppy chase | transport platformer |
|---|---|---|
| goal | catch (proximity + button) | reach (don't fall) |
| pace | fast, forgiving | slow, precise |
| failure | pup gets away, you turn round | you fall, you retry the jump |
| camera | behind, moving fast | behind or side, mostly still |

Subway Surfers and Frogger are *lane-dodging*: three lanes, timing, obstacles. That is a third
thing again, and on this hardware it means a 2D renderer on the touch screen — real new code.

**The cheap version of the idea**: a Rayman-ish run across the city where the vehicles are
moving platforms. The engine already has one (the platform on a sine path over the water) and
already has water; a bus, a train and a ferry are long boxes that move on a path. So "Alice
crosses the city by jumping between a bus, a train and a ferry" is mostly *content* using
machinery that exists, and it's how William's transport love gets into the game.

**How it could fit without a fifth stage**: make it the errand that supplies the party — she
has to go out and come back with the tree (or the fabric, or the cake), and the journey is
the platforming. That makes it the connective tissue between moving-in and getting-ready
instead of a separate attraction.

**DECIDED 15 Dec — the errand is the shopping trip.** Alice goes out for cake ingredients and
party snacks; the trip is the platforming (bus, train, ferry as moving platforms) and the
things she picks up are the collectibles (flour, eggs, icing, snacks — the coin counter with
different pictures). Then home: bake the cake, make the costume, host the party.

## 2e. The dungeon becomes a Renaissance fair party (William's idea)

> "the dungeon should instead be a 'getting ready for a renaissance fair party' maybe at the
> apartment after we have moved in, then there can be a short minigame of alice making her
> costume, and lucy can arrive with a sword, wesley can come dressed as something, will can
> come in armour or something"

The party is at the flat, after the move. That single change fixes several problems at once:

- **Sewing becomes a real stage** (Alice's own hobby) instead of an interlude — and the
  stage's win condition is "the costume is finished", which is satisfying, not combat.
- **The cast assembles.** A party is the one scene where 14 people and three dogs can all
  legitimately be in the same room, which is how every name gets on screen without every
  name needing a mode.
- **Gen attends from the other city** — propped up on a video call at the table. Her phone
  ability and her distance both pay off in one image.
- **Lucy's real sword gets its best joke**: she arrives with it, and it cuts the cake.
- **No combat needed.** The red skeleton and the fighting stay in the engine but out of the
  gift's story; the tone stays warm.

**Cost:** costumes are cheap — the character is drawn with per-vertex tint
(`skelDrawTint` exists), so a costume is a re-tint plus one cape/hat box. Sewing is a stylus
pattern game. The party is the existing scene with people added.

**Parked:** the dungeon itself (skeleton fight, lockpick, doors) — good, but the gift is a
warmer game without it. Ellie's crochet hook can still appear as a prop at the party.

### Cast coverage rule

Every one of the 14 names appears at least once **even if their mode is parked** — a line
of dialogue, a portrait, a voice on the phone, a dog that runs across the screen. Nobody
is left out of the gift just because their game didn't make the cut.

### Parked for now (with the reason)

- **Hockey** (Alice, Lucy, Susie, Andy, Taylah) — cheap-ish 2D stylus, but a fifth mode.
- **Dance/rhythm** (Alice, Lucy) — needs audio to be worth anything; audio is not in the build.
- **Quiz night** (Ellie, Will, Gen, Taylah, Lucy) — same audio problem, or it's text trivia.
- **Mahjong** (Susie) — charming and cheap, no place in the spine.
- **Sailing** (Susie, Andy) — nearly free (water exists) but nothing needs it.
- **Physics launcher** — Wesley's, but a whole new aiming mode.
- **Sewing as its own stage** — currently a 20-second interlude inside the dungeon; promote
  it if the clock allows, since it's Alice's own hobby.

### The three questions this leaves

1. ~~**Does the race stay?**~~ **Answered: stays, as the puppy chase, helpers + scripted start.**
2. **Sewing: interlude or stage?** (cheap either way, but a stage costs a win condition)
3. **Where does the story live** — notes from Will, Gen's phone calls, or someone narrating?

_(filled in as the conversation settles things)_

## 3. Options considered and parked

_(ideas that were good but out of scope for 25 Dec, with the reason)_

## 4. Built so far

### Part one — the puppy chase (22 Dec)

Source `projects/puppychase/` (also committed in the repo at `puppychase/`), ROM
`docs/puppychase.nds`, playable at
`player/?rom=../puppychase.nds`.

- **What it is**: Alice starts on the bike in the park. Luna, Daisy and Dougal bolt; ride up to one
  and it is caught and trots along behind the bike, the first one closest. All three and the
  objective line turns green. William, Lucy and Wesley ride alongside for the first ten seconds and
  then peel off in three directions.
- **Deviation from 2c, deliberate**: catching is by proximity, not a button press. The DS touch
  screen is single-touch — you cannot hold the throttle and press B at the same time, and the
  browser player works the same way. Riding up to the dog is the verb; B is only on/off the bike.
- **Found and fixed on the way**: the bike could wedge for good. Steering rotates its 1.9-unit body,
  an end can rotate into a solid without any move being made, and the "nose or tail is blocked"
  rule then refuses every subsequent move. The rule now lets a move through when an end is
  *already* inside, so it can back out.
- **Not in it yet**: the dogs are ten boxes each with no leg animation, there is no sound, no intro
  or ending beat beyond the HUD line, and the park is still the fieldtest meadow (trees, boulders,
  hill) rather than a street.
