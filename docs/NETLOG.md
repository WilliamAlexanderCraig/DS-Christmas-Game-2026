# NETLOG: the SD-card flight recorder for local multiplayer

The radio can only be tested on two real consoles, so each console writes down what it saw, to its own SD card, and
`tools/netlog_merge.py` reads the two files together afterwards.

## Using it

1. Put `tower.nds` (a build from 2026-12-20 or later) on both cards, as before. **The card must be writable and not full.**
2. Start a session as usual (X = host, B = join). The bottom screen shows a purple line, `log 001_host.txt 12K`, that grows
   while it records. `log: no SD card` / `log: card error` means nothing is being recorded (the game still plays).
3. Play. When something goes wrong, press **SELECT**: a `MARK` line goes into the file and the file is synced, so you can find
   "the problem was just now" later. Press it as often as you like.
4. Switch off, take the cards out, and copy `giftlog/NNN_host.txt` and `giftlog/NNN_join.txt` to the computer.
   (One file per session; the number is the first one not used yet, so old sessions are never overwritten.)
5. `python3 tools/netlog_merge.py 001_host.txt 001_join.txt -o report.md --timeline merged.csv`
   (one file works too: you get that console's half of the report). Send me `report.md`, or the two `.txt` files.

## What it costs, and what it can lose

* Nothing is written from the radio interrupt. Lines are formatted into a 32 KB RAM ring and trickled to the card, at most
  one sector (512 B) per frame (2 KB if the ring is a quarter full), and `fsync`ed every 5 s and on join / leave / MARK.
* A busy session is about 3-4 KB/s, i.e. ~13 MB an hour.
* **If the console freezes or loses power, the last ~5 seconds are not on the card.** The card is synced every 5 s, so the
  file ends shortly before the crash. A `MARK` pressed just before the failure is safe.
* The time the card takes is itself logged (`W` lines, and `wmax` in the `S` lines), so a hitch that the logger caused can be
  told from a real one. If the ring ever overflows, a `LOST` line says how many lines are missing.
* Only the BlocksDS build (the one the multiplayer needs) records; the devkitPro build has no SD code at all.
* The game still starts a session with no card: the log is simply off.

## File format

Plain text, one event per line: `KIND ms frame fields...`. `ms` is real time since that console's log was opened (a hardware
timer, 1 µs resolution inside the console); `frame` is the game's frame counter. **The two consoles' clocks are not
synchronised**; the merge tool aligns them from the packets (see below). Comment lines are `# ms frame text`.

| kind | fields | meaning |
|---|---|---|
| `TX` | `type seq player flags x z y yaw aux` | a packet this console sent (the transport accepted it) |
| `TXF` | same | the transport refused it (radio not ready) |
| `RX` | same | a packet received and used |
| `DR` | `reason` + the same fields (or just `bad`) | a packet received and thrown away: `old` (older than / a repeat of the last one from that player), `self` (our own id), `role` (an ENEMY packet this side must not take), `dupev` (a repeated copy of an EVENT already seen), `bad` (too short) |
| `JOIN` | `player=N seq=N` | the peer became live |
| `LEAVE` | `bye\|timeout player=N [lastseq=N]` | the peer said goodbye / went silent for 1.5 s (game time) |
| `RADIO` | `phase=P ready=R fail=F` | the radio changed state (client phase 0 host, 1 scanning, 2 connecting, 3 joined; start failure code) |
| `H` | `dt=MS.D` | a hitch: one game frame took longer than 25 ms (normal 16.7) |
| `W` | `write bytes=N us=N` / `sync us=N` | the logger's own card write took long (>3 ms) / every fsync |
| `S` | `key=value ...` | once a second, see below |
| `MARK` | `n=K` | SELECT was pressed |
| `N` | text | a note from the game (e.g. `scene 3`) |
| `LOST` | `n` | n lines could not be recorded (the ring was full) |

Packet fields: `type` 1 HELLO, 2 STATE, 3 EVENT, 4 BYE, 5 ENEMY; `seq` 0-255 (wraps; STATE, HELLO and EVENT share one counter,
ENEMY has its own); `player` 0 host / 1 client; `flags` hex (see `net.h`); `x z y` 8.8 fixed point world units (divide by 256);
`yaw` 0-32767; `aux` hex (for STATE: scene is bits 0-1 and bit 15). EVENT packets are sent 4 times with the same `seq`.

`S` line keys: `loops` game loops this second (60 = full speed), `hmax` slowest frame in 0.1 ms, `wmax` slowest card write in
0.1 ms, `rxsec` packets received this second, `quiet` ms since the last received packet, `tx rx drop evdup` the link layer's
counters, `ringdrop` frames the radio dropped because the game was too slow to take them out of the receive ring, `radiocb`
radio callbacks so far, `lastlen` length*10+type of the last radio frame, `state` (0 idle 1 waiting 2 joined), `live` peer
live, `me=x,z scene=S` local player, `peer=x,z scene=S` what this console believes the other player is doing, `pend` bytes
waiting in the ring, `lost` lines lost so far, `radio=` the ARM7 radio counters.

## What the merge tool reports (`tools/netlog_merge.py`)

Per console: how long, packet counts and rates by type, STATE inter-arrival percentiles (jitter), the worst gaps, sequence
gaps (packets that never arrived), drops by reason, hitches, slow card writes, joins / leaves / marks / notes.
For the pair: the clock offset and one-way latency (from matched packets in both directions, assuming the radio is
symmetric), delivery and loss per direction and type, EVENTs that were never delivered, and for each silent gap whether the
SENDER stopped sending (a stall on that console) or the air lost the packets. `--timeline` writes both logs merged on one
time axis as CSV.

Format version: `giftlog 1` (the first header line).
