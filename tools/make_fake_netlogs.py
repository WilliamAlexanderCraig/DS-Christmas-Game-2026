#!/usr/bin/env python3
"""make_fake_netlogs.py - synthesise a pair of netlog files (docs/NETLOG.md) with known problems planted in them.

    python3 make_fake_netlogs.py OUTDIR

writes OUTDIR/host.txt, OUTDIR/join.txt and OUTDIR/truth.json, and prints truth.json.

Why: the merge/analysis tool has to be checked against answers we already know. Two consoles play a 60 s session
(real time T = 0..60000 ms). The host's log clock reads T; the join console's log clock reads T + 40000, so the true
offset is +40000 ms. Everything is driven by random.Random(1234): the same OUTDIR content on every run.

The planted truth (also in truth.json):
  1. AIR BURST      T 20000..21200, every host->join packet (STATE and ENEMY) is lost, host keeps sending.
  2. JOIN STALL     T 40000..41000, the join console sends nothing (no TX); one 'H ... dt=1000.0' hitch at T=41000.
  3. LOST EVENT     T=30000, host EVENT aux 0705, 4 copies (same seq) at 30000/30050/30100/30150, all lost.
  4. REPEATED EVENT T=35000, join EVENT aux 0901, 4 copies at 35000/35050/35100/35150: copies 1-2 lost, copy 3 is
                    an RX at the host, copy 4 a 'DR ... dupev'.
  5. EXTRA DUPLICATE at about T=10000, the host gets a join STATE twice, 3 ms apart; the second is 'DR ... old'.

Simulation rules: STATE (type 2) every 50 ms from T=0 (host) / T=10 (join), flags 01, aux 0000, player = own id;
the host also sends ENEMY (type 5) every 50 ms with flags 30 and its own seq counter. STATE and EVENT share the other
counter, 0..255 wrapping; a 4-copy EVENT takes its seq once. Each packet is a TX line at its send time; unless lost it
is an RX line on the receiver at send + 8 + randint(0,10) ms, in either direction; 4% of the rest is lost at random.
Every S line is consistent with the lines around it: tx / rx / drop are the cumulative TX / RX / DR line counts of that
log, rxsec counts RX arrivals in the 1000 ms before the S line, evdup counts DR dupev, quiet is the ms since the last
RX, me is the console's own position, peer the last position it received. (DR lines count as drop, not as rx.)
"""
import json
import math
import os
import random
import sys

SEED = 1234
OFFSET_MS = 40000          # join log clock minus host log clock
LAT_MIN_MS = 8             # one-way, both directions
LAT_JITTER_MS = 10         # extra random 0..10 ms
LOSS_RATE = 0.04           # random loss, each direction
T_END = 60000
TICK = 50

AIR_BURST = (20000, 21200)
JOIN_STALL = (40000, 41000)
LOST_EVENT_T = 30000
REPEAT_EVENT_T = 35000
DUP_NEAR_T = 10000

BUILD = "Dec 20 2026 12:00:00"
RADIO = "q1 t1 m1 d0"

rng = random.Random(SEED)


def frame_of(ms):
    """the game's frame counter for a log timestamp: int(own_ms * 60 / 1000)"""
    return ms * 60 // 1000


def pos(player, t):
    """a plausible, smooth 8.8 fixed point position + yaw for a player at real time t (ms)"""
    ph = 0.0 if player == 0 else 2.1
    x = int(round(1024 + 900 * math.sin(t / 2600.0 + ph)))
    z = int(round(1536 + 700 * math.cos(t / 2100.0 + ph)))
    y = 0
    yaw = int((t * 7 + (0 if player == 0 else 16384)) % 32768)
    return x, z, y, yaw


class Pkt:
    __slots__ = ("sender", "typ", "seq", "flags", "aux", "x", "z", "y", "yaw", "send_t", "rx_t", "lost")

    def __init__(self, sender, t, typ, seq, flags, aux):
        self.sender = sender
        self.typ = typ
        self.seq = seq
        self.flags = flags
        self.aux = aux
        self.x, self.z, self.y, self.yaw = pos(sender, t)
        self.send_t = t
        self.rx_t = None
        self.lost = False

    def fields(self):
        # TX/RX/DR packet fields: type seq player flags x z y yaw aux
        return "%d %d %d %02x %d %d %d %d %04x" % (
            self.typ, self.seq, self.sender, self.flags, self.x, self.z, self.y, self.yaw, self.aux)


# ----------------------------------------------------------------------------- the two consoles' send schedules

host_pkts = []   # host -> join
join_pkts = []   # join -> host

# host: STATE + ENEMY every 50 ms from T=0; the lost EVENT takes a shared seq at T=30000, copies follow.
shared = 0
enemy = 0
ev_seq = None
for t in range(0, T_END + 1, TICK):
    if t == LOST_EVENT_T:
        ev_seq = shared
        host_pkts.append(Pkt(0, t, 3, ev_seq, 0x01, 0x0705))
        shared = (shared + 1) & 0xFF
    elif ev_seq is not None and t in (LOST_EVENT_T + 50, LOST_EVENT_T + 100, LOST_EVENT_T + 150):
        host_pkts.append(Pkt(0, t, 3, ev_seq, 0x01, 0x0705))       # repeat copy: same seq, no counter step
    host_pkts.append(Pkt(0, t, 2, shared, 0x01, 0x0000))
    shared = (shared + 1) & 0xFF
    host_pkts.append(Pkt(0, t, 5, enemy, 0x30, 0x0000))
    enemy = (enemy + 1) & 0xFF

# join: STATE every 50 ms from T=10; stalled 40000..41000 (nothing sent). The repeated EVENT at T=35000 is on its
# own ticks (not aligned with the join's STATE ticks): it takes one seq from the shared counter between the STATE
# sent at 34960 and the one sent at 35010, and its 4 copies all use it.
shared = 0
ev_seq = None
for t in range(10, T_END + 1, TICK):
    if JOIN_STALL[0] <= t <= JOIN_STALL[1]:
        continue                                                    # join stall: no TX lines at all
    if t > REPEAT_EVENT_T and ev_seq is None:
        ev_seq = shared
        shared = (shared + 1) & 0xFF
    join_pkts.append(Pkt(1, t, 2, shared, 0x01, 0x0000))
    shared = (shared + 1) & 0xFF
for k in range(4):
    join_pkts.append(Pkt(1, REPEAT_EVENT_T + k * TICK, 3, ev_seq, 0x01, 0x0901))

host_pkts.sort(key=lambda p: p.send_t)
join_pkts.sort(key=lambda p: p.send_t)


# ----------------------------------------------------------------------------- air: delay and loss

def forced_lost(p):
    t = p.send_t
    if p.sender == 0:
        if AIR_BURST[0] <= t <= AIR_BURST[1]:
            return True                                             # (1) air burst: host -> join, all types
        if p.typ == 3:
            return True                                             # (3) all 4 copies of the lost EVENT
        return False
    if p.typ == 3:
        return t < REPEAT_EVENT_T + 100                             # (4) copies 1 and 2; 3 and 4 arrive
    return False


for p in host_pkts + join_pkts:                                     # one fixed draw order => repeatable
    delay = LAT_MIN_MS + rng.randint(0, LAT_JITTER_MS)
    roll = rng.random()
    p.rx_t = p.send_t + delay
    p.lost = forced_lost(p) or roll < LOSS_RATE
    if not p.lost and p.rx_t > T_END:
        p.lost = True                                               # would arrive after the log was closed: not in the file


# ----------------------------------------------------------------------------- build the two files' lines

host_lines = []
join_lines = []
_counter = [0]


def add(lines, ms, prio, text):
    _counter[0] += 1
    lines.append((ms, prio, _counter[0], text))


for role, lines in (("host", host_lines), ("client", join_lines)):
    add(lines, 0, 0, "# 0 0 giftlog 1")
    add(lines, 0, 0, "# 0 0 role " + role)
    add(lines, 0, 0, "# 0 0 build " + BUILD)

# radio state at start: the host is already host, the join console is already joined
add(host_lines, 0, 1, "RADIO 0 0 phase=0 ready=1 fail=0")
add(join_lines, OFFSET_MS, 1, "RADIO %d %d phase=3 ready=1 fail=0" % (OFFSET_MS, frame_of(OFFSET_MS)))

# --- TX
for p in host_pkts:
    add(host_lines, p.send_t, 5, "TX %d %d %s" % (p.send_t, frame_of(p.send_t), p.fields()))
for p in join_pkts:
    own = p.send_t + OFFSET_MS
    add(join_lines, own, 5, "TX %d %d %s" % (own, frame_of(own), p.fields()))

# --- RX / DR (everything that survived the air)
host_rx_ms, host_dr_ms, host_evdup_ms, host_peer = [], [], [], []
join_rx_ms, join_dr_ms, join_evdup_ms, join_peer = [], [], [], []

join_delivered = [p for p in join_pkts if not p.lost]              # pack -> host
host_delivered = [p for p in host_pkts if not p.lost]              # host -> join

# (4) repeated EVENT: copy 3 of the join's EVENT is an RX, copy 4 a DR dupev
dupev_pkts = {REPEAT_EVENT_T + 150}
for p in join_delivered:
    ms = p.rx_t
    if p.typ == 3 and p.send_t in dupev_pkts:
        add(host_lines, ms, 5, "DR %d %d dupev %s" % (ms, frame_of(ms), p.fields()))
        host_dr_ms.append(ms)
        host_evdup_ms.append(ms)
    else:
        add(host_lines, ms, 5, "RX %d %d %s" % (ms, frame_of(ms), p.fields()))
        host_rx_ms.append(ms)
        host_peer.append((ms, p.x, p.z))

for p in host_delivered:
    ms = p.rx_t + OFFSET_MS
    add(join_lines, ms, 5, "RX %d %d %s" % (ms, frame_of(ms), p.fields()))
    join_rx_ms.append(ms)
    join_peer.append((ms, p.x, p.z))

# (5) one extra duplicate: the join STATE whose first arrival is nearest T=10000 comes twice, 3 ms apart
cand = [p for p in join_delivered if p.typ == 2]
dup = min(cand, key=lambda p: (abs(p.rx_t - DUP_NEAR_T), p.send_t))
ms = dup.rx_t + 3
add(host_lines, ms, 5, "DR %d %d old %s" % (ms, frame_of(ms), dup.fields()))
host_dr_ms.append(ms)

# --- JOIN: peer became live at the first packet received from it
first = min(join_delivered, key=lambda p: p.rx_t)
ms = first.rx_t
add(host_lines, ms, 2, "JOIN %d %d player=1 seq=%d" % (ms, frame_of(ms), first.seq))
first = min(host_delivered, key=lambda p: p.rx_t)
ms = first.rx_t + OFFSET_MS
add(join_lines, ms, 2, "JOIN %d %d player=0 seq=%d" % (ms, frame_of(ms), first.seq))

# --- the join console's hitch at the end of the stall, and the SELECT mark
ms = JOIN_STALL[1] + OFFSET_MS
add(join_lines, ms, 3, "H %d %d dt=1000.0" % (ms, frame_of(ms)))
ms = 25000 + OFFSET_MS
add(join_lines, ms, 4, "MARK %d %d n=1" % (ms, frame_of(ms)))


# --- S lines, one per second of each console's own clock
def s_line(own_ms, me_id, real_t, tx_times, rx_ms, dr_ms, evdup_ms, peer_events, stalled=False):
    rxsec = sum(1 for x in rx_ms if own_ms - 1000 < x <= own_ms)
    tx = sum(1 for x in tx_times if x <= own_ms)
    rx = sum(1 for x in rx_ms if x <= own_ms)
    drop = sum(1 for x in dr_ms if x <= own_ms)
    evdup = sum(1 for x in evdup_ms if x <= own_ms)
    prev = [x for x in rx_ms if x <= own_ms]
    quiet = own_ms - max(prev) if prev else 0
    x, z, _, _ = pos(me_id, real_t)
    pe = [(m, px, pz) for (m, px, pz) in peer_events if m <= own_ms]
    px, pz = (pe[-1][1], pe[-1][2]) if pe else (0, 0)
    if stalled:                                    # the second the game froze: one long frame, as logged by the H line
        loops, hmax = 1, 10000
    else:
        loops, hmax = 60, 167 + (own_ms // 1000) % 9
    return ("S %d %d loops=%d hmax=%d wmax=1 rxsec=%d quiet=%d tx=%d rx=%d drop=%d evdup=%d ringdrop=0 "
            "radiocb=0 lastlen=0 state=2 live=1 me=%d,%d scene=0 peer=%d,%d scene=0 pend=0 lost=0 radio=%s" % (
                own_ms, frame_of(own_ms), loops, hmax, rxsec, quiet, tx, rx, drop, evdup,
                x, z, px, pz, RADIO))


host_tx_ms = [p.send_t for p in host_pkts]
join_tx_ms = [p.send_t + OFFSET_MS for p in join_pkts]

for k in range(1, T_END // 1000 + 1):              # host: own ms 1000..60000, 60 lines
    ms = k * 1000
    add(host_lines, ms, 6, s_line(ms, 0, ms, host_tx_ms, host_rx_ms, host_dr_ms, host_evdup_ms, host_peer))

for k in range(1, T_END // 1000 + 1):              # join: own ms 41000..100000, 60 lines
    ms = OFFSET_MS + k * 1000
    stalled = (ms - OFFSET_MS) == JOIN_STALL[1]
    add(join_lines, ms, 6, s_line(ms, 1, ms - OFFSET_MS, join_tx_ms, join_rx_ms, join_dr_ms, join_evdup_ms,
                                  join_peer, stalled=stalled))

# --- final line
add(host_lines, T_END, 99, "# %d %d closed" % (T_END, frame_of(T_END)))
ms = T_END + OFFSET_MS
add(join_lines, ms, 99, "# %d %d closed" % (ms, frame_of(ms)))


# ----------------------------------------------------------------------------- write everything

def render(lines):
    lines.sort(key=lambda e: (e[0], e[1], e[2]))
    return "".join(e[3] + "\n" for e in lines)


TRUTH = {
    "offset_ms": OFFSET_MS,
    "latency_min_ms": LAT_MIN_MS,
    "air_burst": list(AIR_BURST),
    "join_stall": list(JOIN_STALL),
    "lost_event": {"sender": "host", "aux": "0705", "t": LOST_EVENT_T},
    "repeated_event": {"sender": "join", "aux": "0901", "t": REPEAT_EVENT_T, "copies_received": 2},
    "loss_pct_each_way": int(round(LOSS_RATE * 100)),
}


def main(argv):
    if len(argv) != 2:
        sys.stderr.write("usage: python3 make_fake_netlogs.py OUTDIR\n")
        return 2
    outdir = argv[1]
    os.makedirs(outdir, exist_ok=True)
    with open(os.path.join(outdir, "host.txt"), "w", newline="\n") as fh:
        fh.write(render(host_lines))
    with open(os.path.join(outdir, "join.txt"), "w", newline="\n") as fh:
        fh.write(render(join_lines))
    text = json.dumps(TRUTH, indent=2) + "\n"
    with open(os.path.join(outdir, "truth.json"), "w", newline="\n") as fh:
        fh.write(text)
    sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
