# Local wireless multiplayer: research and plan

Goal: two DSes in the same room, one gift game, **two of the main character in the same world**. This document is the
research (what the hardware, the SDK and the emulators can actually do), then the design and the tests.

Short version: the DS side is a solved problem *if* we replace one library; the emulator supports the hardware path; the
browser player already has a Wi-Fi bridge that can do local play between tabs.

## 0. Baseline to revert to

The single-player game, before any multiplayer work, is git tag **`sp-baseline`** (commit `66deece`, ROM
`docs/fieldtest.nds` md5 `30adf1cd4cdd664798abaa6bb19747db`, 60 fps, 598-triangle character, A* enemy).
Rebuild it with `git checkout sp-baseline && cd fieldtest && make`, or restore the ROM from the tag. Every phase below must
keep that ROM reachable: multiplayer code is compiled in but never started in single-player.

## Progress log

**Phase 0a (BlocksDS port): done.** The game builds with BlocksDS (`make -f Makefile.bs` -> `fieldtest_bs.nds`) and runs: meadow and snow yard, 60 fps, `poly 654/2048`, worst frame 7.3 ms - the same numbers as the
devkitPro build. A frozen-frame pixel diff of the two toolchains' builds: 94 % of pixels identical, the rest differ by one
5-bit colour step in the textures (different RGB888->RGB555 rounding), geometry and characters bit-identical.
Three things the port needed:
* `iprintf` does not exist in picolibc: `DEFINES := -Diprintf=printf` in `Makefile.bs`.
* `sys/default_arm7/arm7.elf` already contains the wifi code (`Wifi_BeaconSetup`, `Wifi_BBInit`, ...): no custom ARM7 build.
* ndstool writes a power-of-two capacity in the header; a small ROM must be padded to it (`truncate -s 262144`) or melonDS
  reads past the end and shows a blank window.

**Phase 0b (NiFi smoke test): half done, and the half that matters is good.** `nifitest/` (in the repo) builds two
ROMs from one source (`make ROLE=host` / `ROLE=client`). Under melonDS:
* host: `wifi init ok`, `host mode ready`, `beacon on ch 6`, tx counting up (10 Hz);
* client: `wifi init ok`, `client mode ready`, `assoc 1 Searching`, waiting.

So the library, the ARM7 core and the emulated wifi hardware all work. **The two-instance association is not yet proven**: it
needs melonDS's LAN/multiplayer UI, which cannot be driven on this headless Xvfb (no window manager, menus do not open), so it
moves to the hardware test - or to a window-manager-enabled session.

**Phase 1 (link layer): done.** `include/net.h` + `source/net.c`: 14-byte packets, sequence numbers, HELLO/STATE/EVENT/BYE,
join/leave counters, peer timeout, and a transport vtable (`send`/`recv`) so the same code runs over NiFi, a fake link, or a
test. `tools/test_net.c` runs two sessions in one process over a link with configurable loss, latency and reordering:
34 checks, 0 failures - join, state sync, 30 % loss, reordering (old packets dropped), timeout + rejoin, BYE, 40 packets/s =
560 bytes/s for two players, events, one-sided start. Mutants prove it bites: removing the sequence check fails the reorder
test, removing the timeout fails the rejoin test.

**Phase 2 (co-op, started).** `include/peer.h` + `source/peer.c`: the remote character is a target + an eased drawn body
(~90 ms time constant), with the walk phase taken from the sender so its feet match its speed, and an idle/walk blend from
its own motion. `skeleton.c` now has a palette table (0 = player, 1 = red enemy, 2 = teal guest) and `skelDrawGuest()`.
`main.c` draws the guest before the player (so the player's hand matrix stays the last one built). `SCRIPT_MPGHOST` drives a
scripted guest in a circle so the drawing, interpolation and gait can be tested with no radio at all - screenshot verified:
a teal skeleton walking around the player, 60 fps, polygons 654/2048, worst frame 6.4 ms.

**Phase 2b: host authority for coins, and the NiFi transport wired in.**

* `source/nifi.c` implements the `NetLink` vtable over dswifi's local multiplayer: start (host beacon on channel 6 /
  client scan+join), a per-frame `nifiPoll` for the client's association, an IRQ-safe 4-slot ring between the packet
  handler and the main loop, and send/receive (host addresses the first live client by AID). Compiled only under BlocksDS
  (`__BLOCKSDS__`); every other build gets stubs, so the devkitPro single-player build cannot even initialise wifi.
* Coins are now the host's decision for **both** players: `updateCoins` tests the guest's last position as well, with the
  same height rule, and the host sends an EVENT for every coin taken. The client never decides: `handleNetEvents` removes
  the live coin nearest to the event's position (so a dropped coin with a different index cannot desync the count).
* The HUD shows `coins N p2 M` and an `mp` line (`host/client`, `link/wait/norad`, plus the guest position).
* Verified on one console, no radio, with two scripted links (test builds only):
  - `SCRIPT_MPLOOP` - the game runs as **host** with a fake link that walks a scripted peer to the coins: the teal guest
    walked, the host awarded it **13 coins** (`coins 0 p2 13`), 60 fps;
  - `SCRIPT_MPLOOPC` - the game runs as **client** with a fake host that sends STATE and one coin EVENT: the client showed
    `mp C link`, the guest appeared, and its own counter went to `coins 1` when the event arrived.
* Cost of the second character in a typical view: polygons 1044 -> 1336 (+292 in that frame, up to 598 when fully visible),
  frame still 60 fps. The net layer itself is 40 packets/s = 560 bytes/s for two players.

Next: the join menu (1 player / 2 players), the remaining shared state (door, crate, scene change, enemy target), and the
hardware test of the radio with two consoles.

## 1. What the hardware offers

| | |
|---|---|
| radio | 802.11b, 1 and 2 Mbps only (no 5.5/11), channels 1-13 |
| local mode | "NiFi": one console is a **host/AP**, up to **15 clients** associate to it, no router, no WEP/WPA |
| frames | normal 802.11 frames; Nintendo's MP uses CMD/REPLY slots so clients reply in turn without CPU involvement (contention-free period) |
| range | same room, a few metres; channel must match on every console |
| bandwidth | 2 Mbps PHY, shared: fine for 2-4 players at 20-30 Hz, not for streaming |

Sources: [BlocksDS Wi-Fi tutorial](https://blocksds.skylyrac.net/tutorial/advanced/wifi/),
[DSWifi local multiplayer guide](https://blocksds.skylyrac.net/dswifi/md_documentation_2local__multiplayer__mode.html),
[GBATEK Download Play / MP](http://problemkaputt.de/gbatek-ds-wifi-nintendo-ds-download-play.htm).

## 2. What homebrew can use today (this decides the SDK question)

| option | local multiplayer? | notes |
|---|---|---|
| **devkitPro dswifi 2.1.0 (installed here)** | **No.** | `libdswifi9.a` exports exactly six `Wifi_` functions (`InitDefault`, `ConnectAP`, `DisconnectAP`, `AutoConnect`, `AssocStatus`, `GetIP`). No `Wifi_Multiplayer*` in `dswifi9.h`. Internet only. |
| **BlocksDS dswifi** | **Yes**, documented | `Wifi_InitDefault(INIT_ONLY|WIFI_LOCAL_ONLY)` (local-only saves **>100 KB RAM**), `Wifi_MultiplayerHostMode(max_clients, host_pkt, client_pkt)`, `Wifi_BeaconStart(ssid, game_id)`, `Wifi_MultiplayerAllowNewClients`, `Wifi_SetChannel`, `Wifi_LibraryModeReady`, packet handlers (`WIFI_MPTYPE_REPLY`/`DATA`), `Wifi_MultiplayerClientToHostDataTxFrame` / `...HostToClientDataTxFrame`, `Wifi_IdleMode`. Two transfer modes: optimised MP slots (fixed packet sizes, best for 3+ players) or **direct transfers** (any size, best for 2 players). |
| **jpenny1993/dswifi fork** | **Yes**, devkitPro-compatible | Adds a NiFi layer (from CTurt/dsgmLib) on top of the *devkitPro* dswifi: `NiFi_Init(channel, timer, "GAME")`, `NiFi_CreateRoom()`, `NiFi_ScanRooms()`, `NiFi_JoinRoom()`, `NiFi_SendBroadcast()`, `NiFi_BroadcastPosition()`, spectator mode, host migration; event hooks run in interrupt context; circular RX buffers drop stale packets (right call for a game). |
| CTurt/dsgmLib | Yes, old | the origin of the NiFi code both of the above derive from. |

Consequence: **the game cannot ship local multiplayer on the stock devkitARM dswifi.** Two ways forward — and the first
one was tried, so it is no longer a guess:

* **A. drop-in replacement — TRIED, REJECTED.** `jpenny1993/dswifi` was cloned and built here (it is dswifi **0.4.2** with
  the NiFi layer added). It does not compile against libnds 2.0.2: `fifoSetValue32Handler`, `FIFO_DSWIFI`, `TIMER3_DATA`,
  `TIMER3_CR` were all removed or renamed, and the fork's ARM7 half targets the old ARM7 core, which libnds 2.x ships
  prebuilt. Porting it means resurrecting an old ARM7 core, not patching a few calls. Not worth it.
* **B. move to BlocksDS (chosen).** A maintained SDK with MP support in its dswifi — verified in its header:
  `Wifi_MultiplayerHostMode`, `Wifi_MultiplayerClientMode`, `Wifi_BeaconStart`, `Wifi_MultiplayerHostToClientDataTxFrame`,
  `Wifi_MultiplayerClientToHostDataTxFrame`, `Wifi_MultiplayerClientReplyTxFrame`, `Wifi_MultiplayerGetClientMask`,
  `Wifi_MultiplayerKickClientByAID`, `Wifi_MPPacketType { CMD, REPLY, DATA }`, `WIFI_LOCAL_ONLY`. It is libnds-compatible
  (there is an official "Migrating from devkitARM" guide) but the toolchain and Makefile change, so the game has to be
  rebuilt and verified there. Install (no root needed; it lives in a prefix):

```sh
# Wonderful Toolchain first, then BlocksDS from its repo
export PATH=/opt/wonderful/bin:$PATH
wf-pacman -Syu wf-tools wf-config
wf-config repo enable blocksds
wf-pacman -Syu
wf-pacman -S blocksds-toolchain        # + blocksds-docs for the examples
source /opt/wonderful/bin/wf-env       # sets BLOCKSDS / BLOCKSDSEXT
```

Its high-level API is text-shaped (a command + 6 × 32-char strings), so the plan is to call its *low-level* frame send /
receive and put our own binary framing on top, or patch the fork. Either way we own the packet format.

## 3. Does the emulator support it? Yes — with a caveat

**melonDS implements the MP hardware path generically**, not per game. `src/Wifi.cpp` has the host/client MP state
(`IsMP`, `IsMPClient`, `MPClientMask`, `MPClientReplies`), the CMD/REPLY slots, association IDs and the beacon logic, and
calls out to `Platform::MP_SendCmd/MP_SendReply/MP_RecvReplies`. Anything that drives those registers — a commercial game
or our homebrew — goes through the same code.

How to use it (melonDS 1.1, the build in `tools/`):

* same machine: **System → Multiplayer → Launch new instance** (melonDS 1.0+ runs instances in one process);
* across machines: **System → Multiplayer → Host LAN game** / **Join LAN game** on the same LAN.

Caveats: both instances should use the same firmware/BIOS dumps; the emulator is not a DS — its MP timing is approximate.

**Unverified, and the first thing to test:** whether our homebrew build actually associates and exchanges frames under
melonDS. That is Phase 0 below, and it gates everything else. If it fails there, the fallback is real hardware for
multiplayer testing (two DS Lites, two DSpico cards) and the web bridge for the demo.

## 4. The web player: better than expected

The vendored pilas-melonDS player already contains a **Wi-Fi bridge**, and the melonDS core inside it exposes the MP
interface (`_pilas_push_wifi_rx`, `_pilas_wifi_tx_pending/type/len/ptr/timestamp/aid/drop`,
`_pilas_set_wifi_bridge_enabled`). The UI (Advanced options → Wi-Fi) has four modes:

| mode | what it does | use |
|---|---|---|
| **Local tabs** | `BroadcastChannel("pilas-melonds-wifi")` between tabs of the same page | **two tabs on one machine = two DSes.** No server. |
| WebSocket | raw MP packets to a `ws://` URL | remote players (needs a tiny relay) |
| Browser internet | fake AP + a JS IPv4/TCP shim for WFC internet | irrelevant here |
| Off | no bridge | default |

So the Pages demo can show real local multiplayer **without any backend**: open the player twice, set Wi-Fi → Local tabs
in both, start the ROM in both. Caveats: same browser profile/origin for `BroadcastChannel`; cross-machine play needs the
relay; the bridge adds JS per packet, so keep the update rate modest.

## 5. Design: two characters, one world

### 5.1 Roles

**Host = the DS that started the session.** It owns the world; the client owns nothing but its own character's motion.

| thing | owner | replicated? |
|---|---|---|
| own position/yaw/animation state | each console (locally simulated, no waiting) | sent 20 Hz, 12 bytes |
| coins (spawn, pickup, count) | host | events only ("coin 7 taken by P2") |
| crate (held/thrown position) | whoever holds it; on throw the thrower sends the release state | 10 Hz while moving, event on grab/throw |
| enemy | host | 10 Hz (pos, yaw, state, hp flash) |
| door / platform / water | host | event on change |
| scene transitions | host decides, client follows | event + fade |
| camera, HUD text, walk/run/sprint blend | nobody | derived locally from movement |

No prediction/reconciliation for the remote body: a co-op gift game tolerates 100 ms of lag on the *other* character far
better than it tolerates rubber-banding. The local character is never delayed.

### 5.2 Packet format

One frame type, 16 bytes max, little-endian, on top of NiFi's raw send:

```
u8  type      // 1 HELLO, 2 STATE, 3 EVENT, 4 WORLD, 5 BYE
u8  seq       // wraps; older than the last accepted = drop
u8  player    // 0 host, 1 client
u8  flags     // bit0 grounded, bit1 sprinting, bit2 attack, bit3 carrying, bit4 dead
s16 x, z      // 8.8 fixed point, world units
u16 yaw       // DS angle units
u16 animPhase // walk cycle phase, 0..4095 (lets the far character's feet match its speed)
u16 aux       // event id / coin index / scene id, by type
```

STATE goes out every 3rd frame (20 Hz), EVENT immediately and twice (fire-and-forget, then ack via the next STATE's event
id), WORLD at 10 Hz. On a 2 Mbps link a 16-byte frame at 20 Hz × 2 players is ~6 kbit/s: nothing.

Remote character: keep a 3-sample buffer, draw 100 ms in the past, interpolate position linearly, slerp the yaw in angle
units, drive `walkPhase` from the received phase so the gait matches, and reuse the existing `skelDrawMix` path. The
second character already exists as code: the enemy is the same baked mesh with a palette swap and its own overlay
(`skelDrawEnemy`); generalise the palette to a parameter (`0 player, 1 enemy red, 2 guest teal`) and give the guest its
own overlay for attacks.

### 5.3 Session flow

1. Title screen (bottom): **[ A ] 1 player   [ X ] 2 players**.
2. Host: `NiFi_CreateRoom()` on channel 6 (fall back to 1, 11), beacon "GIFT"/game id, show "waiting…" with the channel.
3. Client: `NiFi_ScanRooms()`, list rooms, join the first with our game id; on accept, host sends WORLD (seed, scene,
   coins, crate) and both fade into the meadow at two spawn points 2 units apart.
4. If the client drops: pause overlay on the client, host shows "P2 left" and keeps playing.
5. Single-player must be bit-for-bit the game we ship today, with the wifi library not even initialised.

### 5.4 Cost

The enemy (a second skinned character with the same mesh) measured **+1 ms** and the frame still ran 60 fps. Wifi adds
the ARM7 library's timer/DMA and per-packet ARM9 work: assume **1-2 ms**. The current worst frame is 6.9-10 ms of a
16.7 ms budget, so 2 players + wifi is expected to fit, but it must be measured, not assumed.

## 6. Plan, with gates

| phase | work | gate (must pass before moving on) |
|---|---|---|
| **0a. BlocksDS port (1 day)** | install BlocksDS in a prefix; build the current game there unchanged; keep devkitARM for reference builds | the BlocksDS build boots both scenes, same visuals (screenshot diff), same fps within 1; if it does not, fix or abandon the SDK move before writing any netcode |
| **0b. NiFi spike (½ day)** | `projects/nifitest`: two consoles exchange a counter and a touch position over `Wifi_MultiplayerHostMode`/`ClientMode`; HUD prints peers, rx, tx | two melonDS instances (LAN) both show a rising RX count and the peer's value. **This is the gate for the whole feature.** If it fails: hardware-only multiplayer testing, and the web demo stays single-player. |
| **1. link layer (1-2 days)** | `include/net.h` + `source/net.c`, plain C (no libnds) with a transport vtable: `send(bytes,len)`, `recv()`, `now()`. Session FSM, sequence numbers, 200 ms timeout, ring buffers, role handoff. Host tests with a fake transport that injects loss/latency/reorder | host test: 10,000 frames through 20 % loss/80 ms jitter, no state corruption, reconnect in <1 s |
| **2. co-op in the world (2-3 days)** | second actor struct + palette, remote interpolation, host authority for coins/enemy/door/crate/scene, spawns, HUD "P2" indicator, join menu | two melonDS instances: walk both characters around, pick up the same coin (only one gets it), throw the crate, open the door, walk through the gateway together (both scenes), enemy chases the nearer player |
| **3. hardening (1 day)** | dropout/rejoin, packet loss bursts (walk behind a wall), 30-minute soak, profile with wifi on | 0 desyncs, 0 crashes, worst frame < 16.7 ms, fps ≥ 60 in both scenes |
| **4. web (1 day)** | player: Wi-Fi → Local tabs in both tabs; a "2-player" note on the landing page; optional `relay/` Worker for WebSocket mode | two tabs of the live player join, see each other, complete the same checks as phase 2 |
| **5. hardware (user)** | two DS Lites + DSpico, one ROM on both | the real test: join, play, no lag spikes |

Effort: about 1.5 weeks of sessions for phases 0-4 (the BlocksDS port is the tax for real local multiplayer), which is
why phase 0 exists: each half can kill the plan cheaply, before any game code is touched.

## 7. Test plan in detail

* **Host tests (no emulator):** the net module is plain C, so two endpoints can run in one process over a fake link
  (`tools/test_net.c`, like `tools/test_nav.c`): sequence handling, loss, reorder, timeout, role change. Assert on the
  resulting state, not on log text.
* **Emulator, two consoles:** **two Xvfb displays** (`:99`, `:100`), one melonDS each, joined through **LAN multiplayer**
  (loopback sockets), so each screen can be screenshotted independently and each window driven by its own mouse. Scripted
  build `SCRIPT_MPTEST`: instance A auto-hosts, instance B auto-joins at frame 60, both walk a fixed route, HUD prints
  `mp host/client peers rx tx pos(remote) lag`. Compare the two screenshots frame by frame.
* **Determinism/desync check:** both consoles log their world state (coin mask, crate position, enemy position) every 60
  frames; the test diffs the two logs. A divergence names the exact event.
* **Hardware:** two DS Lites, two DSpico cards, same ROM. Try both channels 1 and 6, both rooms, walk out of range and
  back, lid close/open.
* **Web:** two tabs, Wi-Fi → Local tabs, screenshot both tabs (they are separate browser targets), same acceptance as
  phase 2. Then the WebSocket mode through a local relay to prove the remote path.
* **Regression:** single-player fuzz (`SCRIPT_FUZZ`), the collision fuzz and the existing profiler must be unchanged with
  multiplayer code compiled in but not started.

## 8. Risks

| risk | mitigation |
|---|---|
| the BlocksDS port changes behaviour (frames, timing, gl quirks) | phase 0a parity check against the devkitARM build before any netcode |
| BlocksDS dswifi's MP timing differs from melonDS's expectations | phase 0b with two instances; worst case hardware-only multiplayer |
| melonDS's MP path rejects our frames | test at Phase 0 with two instances; document hardware-only testing |
| wifi library costs more frame time than expected | measure with the existing stage profiler; `WIFI_LOCAL_ONLY` (>100 KB RAM saved); lower the update rate to 15 Hz |
| interrupt-context callbacks in the NiFi fork | keep handlers to buffer copies + a flag; all work happens in the main loop |
| two DSes on the same channel as the neighbours' routers | channel scan, fall back 6 → 1 → 11 → 13 |
| browser `BroadcastChannel` only works in one browser | documented; WebSocket relay for anything else |

## 8b. Playing two tabs as two DSes (the web demo)

The vendored player has a Wi-Fi bridge with a **Local tabs** mode: packets are relayed between tabs of the same page on
the same browser via `BroadcastChannel("pilas-melonds-wifi")`, no server involved. The ROM now has the front-end for it
(A one player / X host / B join), so:

1. Open the player twice, in **two windows side by side** (not background tabs: Chrome pauses `requestAnimationFrame` in a
   hidden tab, and a paused host stops beaconing):
   `https://williamalexandercraig.github.io/DS-Christmas-Game-2026/player/?rom=../fieldtest.nds`
2. In **both**: Advanced options -> Wi-Fi -> **Local tabs** -> Connect Wi-Fi. The status must read `local`.
3. Both boot into the GIFT menu. In one press **[ X ] host a game**, in the other **[ B ] join a game** (or tap the
   on-screen buttons).
4. The host HUD shows `mp H wait`, then `mp H link` when the guest arrives; the guest shows `mp C link`. Each screen
   draws the other player in teal (the guest) and plain (the host).

What can and cannot be checked where:
* A **remote** game needs the WebSocket mode and a relay: `tools/mp_relay.py` (aiohttp, ~60 lines, broadcasts each binary
  frame to every other client). **`ws://` is blocked as mixed content on an `https://` page**, so that mode only works if
  the player is served over `http://` locally, or with a `wss://` relay behind a TLS certificate.
* This headless test browser cannot run the two-console test end to end: a second tab of the working session never loads
  the ROM, and a fresh browser profile never starts the emulator loop (fps stays 0), even with `pilas.renderer=webgl2`.
  The relay itself was verified independently (a binary frame sent by one WebSocket client arrived at the other). The
  two-tab join therefore still needs a real browser on the user's machine - the game side is ready for it.

## 8c. The two-console page (`docs/duo/`) and what testing it found

`/duo/` runs two copies of the player side by side (each in an iframe with `?embed=1`), each with its own key map, linked
over the player's Wi-Fi bridge. **Start 2-player** presses [X] (host) on console 1, then [B] (join) on console 2 1.5 s
later. Link choices: *this page* (private `BroadcastChannel` room, no server), *relay* (WebSocket via `tools/mp_relay.py`,
for two computers: open `/duo/?only=a` on one and `/duo/?only=b` on the other with the same `?relay=wss://…&room=…`).

Key bindings: `docs/duo/duo-keys.js` is pure logic (no DOM). One key drives at most one DS button on one console; rebinding
displaces the old owner; focus loss releases everything. `tools/run_duo_mutants.sh` runs 24 checks and six mutants.
Relay: `tools/run_relay_mutants.sh` runs 15 tests (isolation, order, size/type limits, room cap, origin allow-list, a stalled
client cannot stall others, flood keeps the newest frames) and six mutants. Both suites pass and every mutant is caught.

Bugs the end-to-end testing found (all fixed):

| Bug | Symptom | Fix |
|---|---|---|
| Every emulated console had Wi-Fi MAC `00:09:BF:11:22:33` | two consoles could never associate | `duoAssignMac()` patches the firmware MAC per console (a = …:33, b = …:34) |
| Host picked AID 16 when nobody had joined (mask bit 0 is the host itself) | dswifi error path leaks its spinlock; host froze on its first hosted frame | `nifiSend` masks bit 0 and returns -1 with no client |
| Host handler argument order: `onFromClient(type, aid, base, len)`, not `(type, base, len, aid)` | host ARM9 data-aborted on the first client packet | signature corrected (also in `nifitest`) |
| Local player never published to the net layer | peer drawn at (0,0) | `netSetMe()` every frame |
| Client authenticated the instant it saw a beacon | host sometimes missed its post-beacon window and went deaf | client waits 2 s of steady beacons first (`NIFI_SETTLE_FRAMES`) |
| Host deaf after answering a client that never sent a packet | no link until reboot | host watchdog restarts the radio after 7 s (`NIFI_HOST_STALL_FRAMES`) |
| Bridge lost frames during bursts (8 per pump) | CMD retries dropped | 32 per pump |
| Relay disconnect left the console offline | silent | WebSocket bridge reconnects with 0.5 s to 8 s back-off |
| `ndstool` writes a short file under a 1 MB header | melonDS "bad ROM size" | `Makefile.bs` pads to the capacity in the header |

Honest status of the browser link: the radio emulation is timing-sensitive (melonDS even has a hack for it, "extend the
post-beacon interval"), and frames crossing a browser are far slower than two DSes a metre apart. After the fixes the link
formed on the first try in 10 of 11 fresh-browser runs; the one failure was stuck "waiting for peer", which is why Start
retries automatically (reset both, start again, up to 3 tries). The retry path itself was tested with `?forcefail=1`
(first attempt declared failed, second linked). Real-hardware behaviour is unverified: it needs two DS Lites.

Debug builds: `make -f Makefile.bs DEFINES='-Diprintf=printf -DNIFI_STATS'` puts ARM7 counters on the HUD; `-DNIFI_TRACE`
prints phase markers; `?wifitrace=1` on the player records the first 400 frames in `window.__wifiTrace`.

## 8d. Second round: one shared enemy, fixed colours, the black screen

Reported after the first duo release, all fixed and tested (`tools/run_net_mutants.sh`: 60 checks, 9 of 9 mutants caught;
two-console runs on `/duo/`):

| Report | Cause | Fix |
|---|---|---|
| The two DSes cannot see each other's enemies | each console simulated its own enemy | **The host owns the enemy.** It runs the AI and the fights and sends a `NET_ENEMY` snapshot (x, z, yaw, walk phase, state, swing frame, hit points) with every state tick. The client only draws it, eased like the other player. A client's blow is an event to the host (`EV_HIT_ENEMY`), the enemy's blow on the client is an event to the client (`EV_HURT`), and a kill sends `EV_ENEMY_DIED` with a seed so BOTH consoles drop the same coin burst. The enemy chases whichever player is nearer. |
| Each console's own character was the same colour, only the remote one differed | the local player was always the original palette and the guest always teal | Player 1 (host) is always the original palette and player 2 (client) always teal, on both consoles (`skelSetPlayerPalette`, `skelDrawPlayerAs`). |
| Screen goes black after hosting with nobody joined | **my own host "watchdog"** restarted the radio every 7 s (`WSTAT_TXPACKETS` is non-zero for a host that has only beaconed); the restart blocks and the screen stays black | Removed from real builds (`NIFI_HOST_WATCHDOG`, off). Reproduced first: the build with it on is black after ~30 s alone as host, the shipped build is alive after 45 s with "waiting for player 2...". |
| Enemy at the spawn | home was (-3, 0.6), 3 units from the start | Home is now (-21.5, 5.0), the far west end: 22 units from the spawn, outside his 5.5 notice radius and the 9 leash. Checked with an overview render and a chase test from the far side. |

Found while auditing the two-player code (also fixed):

* **A client never drew the host.** `netPeerState(&net, 1)` was read on both consoles; the host is player 0, so the client was
  looking at its own empty slot. Now `1 - mpNet.player`.
* **Coins were counted into the wrong player.** A pickup incremented `coinCount` on BOTH consoles, and the host also awarded the
  guest's coins from a guessed position. Now each console decides its own pickups (it knows its own height) and sends `EV_COIN`
  with the coin's position and scene; the other console removes that coin and counts it for the other player (HUD: `coins 2  p2 1`
  on the host, `coins 1  p1 2` on the client).
* **Events were fire-and-forget.** The radio has no acknowledgements, so one lost packet was one lost hit or coin. Every event now goes out
  four times (now and on the next three state ticks) and is de-duplicated on arrival (a recycled seq number expires after 1 s, tested).
  At 30% loss each way 197 of 200 events arrived, each exactly once.
* **Scenes.** A STATE packet now carries the sender's scene. A player in the snow yard is not drawn in the meadow, coin events from
  another scene only count, and the enemy is frozen (flag `NET_E_AWAY`, "he sleeps: the host is away") while the host is not in the
  meadow, because the enemy's collision and path grid are the meadow's. Tested with host in the snow yard and client in the meadow.
* The client spawns 0.8 beside the host instead of inside him. The radio rx ring is 16 deep (a STATE, an ENEMY and repeated events can land in one frame).
* The status row says what the link is doing: `mp H waiting for p2..`, `searching..`, `joining..`, and a message when the other player joins or leaves.

How it was tested on two consoles (all on the duo page, production ROM unless noted):

1. Lone host for 45 s: alive, "waiting for player 2...". The same ROM built with `-DNIFI_HOST_WATCHDOG` is black.
2. Linked: both screens show the original-palette player 1 and the teal player 2; HUD counters mirror each other.
3. A test ROM with the enemy back at the spawn (`-DENEMY_HOME_X=-3.0f -DENEMY_HOME_Z=0.6f`): both consoles show him in the same place; player 2 killed him in three
   blows; both enemy bars empty, the same coins on both screens, `everKilled` on both ("open the east door" objective).
4. Same ROM, player 1 walked away: the enemy went for player 2, whose console applied the blows and respawned him ("he got you").
5. `-DSCRIPT_START_SCENE=SC_SNOW` host with a meadow client: no ghost players, enemy frozen, no crash.

## 9. Decisions needed from the user

1. **2 players only, or up to 4?** (2 is much cheaper: direct transfers, one remote actor to draw and interpolate.)
2. **Web demo:** two tabs on one machine is enough for a demo, or do you want remote play over the internet (needs a
   small relay, ~50 lines of Worker)?
3. **Co-op shape:** two characters exploring the same world (the plan above), or something competitive (coins race)?

## 8e. Animation sync (both players, same clip, same moment)

**Before:** the far player's feet followed his *position* and his jump/swing clips were guessed from the flags, so a swing or a
jump started up to 50 ms late (the next 20 Hz packet), a remote jump never left the ground, the walk/sprint blends were a
separate copy of the logic, and two players standing still breathed out of step.

**Now:** one pure-C state machine (`include/anim.h`, `source/anim.c`, no libnds) runs for the local player AND for the remote
one. The local player steps it from input; the remote steps the same struct from the other console's packet.

| What | How it crosses the radio |
|---|---|
| walking / sprinting | `NET_F_MOVING`, `NET_F_SPRINT` flags; gait phase (12 bit) nudges the far feet toward the sender's |
| jump layer (start / loop / land) | `aux` bits: air state (2), clip time (5); the far side takes the sender's time + `NET_ANIM_LAT_FRAMES` |
| swing / throw | `aux` bits: frames since the swing began + 1 (6). Starts the clip at once, re-aligns only if it drifts > 3 frames |
| feet height | new `y` field (8.8): a remote jump really leaves the ground |
| idle breathing | new 6-bit `idle` cycle so both consoles breathe together |
| carried crate | `NET_F_CARRY`, drawn on the remote hand of THEIR pose (`skelDrawPlayerAs(..., &handOut)`) |

Packet is now `NET_PKT_BYTES 16` (was 14). **A change of animation state is sent immediately** (`NET_URGENT_MS 16`, not more
than once per frame) instead of waiting for the next 50 ms tick; a running timer (swing counter, jump time) is not part of the
"urgent" key, so steady play is still 20 Hz. The enemy gets the same treatment: his STATE goes out on its own clock, and his
swing timer and idle cycle are aligned like the players'.

`peer.c` also extrapolates the drawn position at the sender's last velocity (<= 100 ms, only while the sender says it is
moving), and height eases faster than x/z, so a jump is drawn WITH its animation.

**Tests (no hardware needed):** `tools/test_anim.c` runs the real `anim.c`/`net.c`/`peer.c` as sender and receiver over a
simulated radio (1-frame link; 3 frames + 20 % loss + jitter; 5 frames + 35 % loss) through a script of walk, sprint, jump,
double jump and swings, and compares the two animation states every frame. 21 checks; `tools/run_anim_mutants.sh` breaks the
code 9 ways (no urgent send, no latency compensation, over-compensation, no snap, no gait nudge, no idle sync, no
extrapolation, slow height, no moving flag): all caught. `test_net.c` grew to 682 checks (packing round trips, urgency, height
and idle fields; 13/13 mutants).

Measured on a 1-frame link: a swing or take-off starts on the far console within 1 frame of the sender's; the clip clocks
match exactly (0 frames apart); sprint/walk blend within 2 steps; idle phase < 0.02 of a cycle.

**Emulator check:** a debug build (`-DANIM_DEBUG`) prints the local (L) and remote (G) animation state on the bottom
screen. With the duo page paused at an arbitrary moment: P2's swing read `s12` on P2's console and `s11` on P1's, `s15` /
`s14`; P2's jump read `a1.08` vs `a1.06`, and the land/air states agreed. The consoles are paused one after the other
so +-1 frame in the read-out is the pause, not the link.

## 8f. "The link drops after a minute or two" (emulator stall; not Pages, not the DS build)

**Symptom:** about 70-80 s after two consoles link on the duo page, both HUDs go back to "waiting for p1/p2" and stay there.

**What it is (measured, every ROM tried: round 1, round 2, the animation build; any packet rate, 8/s to 40/s):** the *joining*
console's emulated radio stops transmitting while it still receives the host's beacons. The DS-wifi debug counters on the
joiner show `WSTAT_DEBUG = 0x8008` (TX slot LOC3 enabled and BUSY, never completing) while the host is healthy (`d0`, its
queue drains, its beacons carry on). The joiner's last transmit timestamp freezes at about 68.6 s of emulated time and the
two emulated clocks were within 33 ms of each other until then, so it is not clock drift. The game layer then times the peer
out after 1.5 s (that is the "waiting for..." text), which is correct behaviour.

**Why it is not GitHub Pages:** Pages only serves the files; the two consoles and the radio link between them all run inside
the visitor's browser (`BroadcastChannel`). It reproduces from `http://127.0.0.1` the same way.
**Why it should not hit real DSes:** the stuck state is in the emulator's model of a multiplayer *client* transmitter (melonDS
Wifi.cpp, TX slot never finishing); a DS has a real radio. I have not run two real DS Lites, so that stays unverified.

**What changed**
- `duo.js` notices "was linked, now this console hears the other but sends nothing for 4 s" and reboots just that console and
  presses its join button again (about 15 s later the session is back). It is a test-page convenience.
- **Real bug found while testing the rejoin (applies to hardware too):** the host answered the *first set bit* of the client
  mask. After a client leaves, the library keeps its AID in the mask and a returning player gets a new AID, so the host kept
  talking to a ghost and both sides sat in HELLO for ever. `nifi.c` now answers the AID of the client it last *heard*
  (`onFromClient`'s `aid`), falling back to the first live bit.
- The bridge keeps `lastRxTs`/`lastTxTs` (emulated timestamps) for diagnosis.
