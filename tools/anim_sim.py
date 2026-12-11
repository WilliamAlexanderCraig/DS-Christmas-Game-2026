#!/usr/bin/env python3
"""Offline smoothness check for the character's animation blending.

A Python port of animUpdate() (projects/fieldtest/source/main.c) and the pose
build (skeleton.c), run over the REAL baked frames. It reports how far vertices
move between consecutive game frames, so a pop at a clip transition shows up as a
number instead of needing video:

    python3 tools/anim_sim.py

Reference: a plain walk start/stop moves the average vertex ~0.024 model units per
frame (steady) and the fastest single vertex ~0.22. A transition that exceeds ~3x
the steady mean, or moves a vertex faster than the walk does, will read as a jerk.

Keep the constants (STARTF, LANDF, FADEF, the land hold fractions) in step with
main.c: the point of the port is to tune them here, quickly, then copy them over.
"""
import array, math, re, sys

ROOT = "/opt/data/nds-dev/projects/"
hdr = open(ROOT + "fieldtest/include/skeleton_data.h").read()
V = int(re.search(r"SKEL_VERT_COUNT\s+(\d+)", hdr).group(1))
CLIPS = [(int(a), int(b), int(c), float(d))
         for a, b, c, d in re.findall(r"\{(\d+), (\d+), (\d), ([\d.]+)f\},", hdr)]
WALK, IDLE, JSTART, JAIR, JLAND, TREF, THROW = range(7)
NC = V * 3
FR = array.array("h")
FR.frombytes(open(ROOT + "assets/baked/skeleton_frames.bin", "rb").read())
MASK = open(ROOT + "assets/baked/skeleton_mask.bin", "rb").read()
NONE, START, LOOP, LAND = range(4)
STARTF, LANDF, FADEF = 16, 30, 5          # == JUMP_START_FRAMES, JUMP_LAND_FRAMES, FADE_FRAMES
THROWF, THRAMP = 40, 5                    # == THROW_FRAMES, THROW_RAMP


def clip_pose(c, phase, w):
    first, count, loop, _ = CLIPS[c]
    if loop:
        phase -= int(phase)
        phase += 1 if phase < 0 else 0
        f = phase * count; a = min(int(f), count - 1); b = 0 if a + 1 >= count else a + 1
    else:
        phase = max(0.0, min(1.0, phase)); f = phase * (count - 1); a = int(f)
        b = a if a + 1 >= count else a + 1
    return (first + a, first + b, int((f - a) * 4096), w)


class Anim:
    def __init__(s):
        s.air = NONE; s.t = 0; s.ab = 0; s.fade = 0; s.idle = 0.0; s.al = 0.0
        s.walkph = 0.0; s.wb = 0; s.posbuf = None; s.snap = None

    def freeze(s):
        if s.posbuf is not None: s.snap = list(s.posbuf)

    def update(s, jumped, airnow, moving, dist_cycles, throw_t=0):
        s.throw_t = throw_t
        s.walkph += dist_cycles; s.walkph -= int(s.walkph)
        s.wb += 700 if moving else -420; s.wb = max(0, min(4096, s.wb))
        if jumped:
            s.freeze(); s.fade = 4096; s.air = START; s.t = 0
        elif airnow and s.air in (NONE, LAND):
            if s.air == LAND: s.freeze(); s.fade = 4096
            s.air = LOOP; s.t = 0
        elif (not airnow) and s.air in (START, LOOP):
            s.freeze(); s.fade = 4096; s.air = LAND; s.t = 0
        if s.air == START:
            s.t += 1
            if s.t >= STARTF: s.freeze(); s.fade = 4096; s.air = LOOP; s.t = 0
        elif s.air == LAND:
            s.t += 1
            if s.t >= LANDF: s.air = NONE; s.t = 0
        if s.air == LAND:
            fr = s.t / LANDF; hold = 0.12 if s.wb > 2048 else 0.35
            s.ab = 4096 if fr < hold else int(4096 * (1 - (fr - hold) / (1 - hold))); s.ab = max(0, s.ab)
        elif s.air == NONE: s.ab = max(0, s.ab - 1024)
        else: s.ab = min(4096, s.ab + 1024)
        if s.fade > 0: s.fade = max(0, s.fade - 4096 // FADEF)
        s.idle += 1 / (60 * CLIPS[IDLE][3]); s.idle -= int(s.idle)
        s.al += 1 / (60 * CLIPS[JAIR][3]); s.al -= int(s.al)
        wA = s.ab; wL = 4096 - wA; wW = (s.wb * wL) >> 12; wI = wL - wW
        mix = []
        if wW: mix.append(clip_pose(WALK, s.walkph, wW))
        if wI: mix.append(clip_pose(IDLE, s.idle, wI))
        if wA:
            if s.air == LAND: mix.append(clip_pose(JLAND, s.t / LANDF, wA))
            elif s.air == START: mix.append(clip_pose(JSTART, s.t / STARTF, wA))
            else: mix.append(clip_pose(JAIR, s.al, wA))
        if not mix: mix.append(clip_pose(IDLE, s.idle, 4096))
        s.build(mix)

    def build(s, mix):
        out = array.array("h", bytes(NC * 2)); n = len(mix)
        for i in range(NC):
            acc = 0
            for (a, b, l, w) in mix:
                x = FR[a * NC + i]
                if l: x += ((FR[b * NC + i] - x) * l) >> 12
                acc += x if n == 1 else (x * w) >> 12
            out[i] = acc
        if s.throw_t:                                  # upper-body additive overlay (the throw)
            w = 4096 if s.throw_t >= THRAMP else s.throw_t * 4096 // THRAMP
            a, b, l, _ = clip_pose(THROW, s.throw_t / THROWF, 4096)
            r0 = CLIPS[TREF][0] * NC
            for v in range(V):
                mk = MASK[v]
                if not mk: continue
                for k in range(3):
                    i = v * 3 + k
                    x = FR[a * NC + i]
                    if l: x += ((FR[b * NC + i] - x) * l) >> 12
                    out[i] = out[i] + ((((x - FR[r0 + i]) * w) >> 12) * mk >> 8)
        if s.fade:
            keep = 4096 - s.fade
            for i in range(NC): out[i] = (out[i] * keep + s.snap[i] * s.fade) >> 12
        s.posbuf = out


def step(prev, cur):
    mx = tot = 0.0
    for v in range(V):
        d = math.sqrt(sum((cur[v * 3 + k] - prev[v * 3 + k]) ** 2 for k in range(3))) / 4096
        mx = max(mx, d); tot += d
    return mx, tot / V


def run(script, frames):
    a = Anim(); prev = None; res = []
    for f in range(frames):
        j, air, mv, *rest = script(f)
        a.update(j, air, mv, 0.0478 if mv else 0.0, rest[0] if rest else 0)    # 0.0478 = WALK_SPEED / SKEL_STRIDE_WORLD
        if prev is not None: res.append((f,) + step(prev, a.posbuf))
        prev = list(a.posbuf)
    return res


SCENARIOS = {
    "baseline: walk start/stop":   (lambda f: (False, False, 20 <= f < 100), 130),
    "single jump":                 (lambda f: (f == 40, 40 <= f < 75, False), 120),
    "double jump":                 (lambda f: (f in (40, 58), 40 <= f < 93, False), 140),
    "jump while running":          (lambda f: (f == 60, 60 <= f < 95, 20 <= f < 140), 180),
    "throw standing":              (lambda f: (False, False, False, f - 40 + 1 if 40 <= f < 40 + THROWF else 0), 110),
    "throw while running":         (lambda f: (False, False, 20 <= f < 140, f - 60 + 1 if 60 <= f < 60 + THROWF else 0), 160),
    "throw in mid-air":            (lambda f: (f == 40, 40 <= f < 75, False, f - 48 + 1 if 48 <= f < 48 + THROWF else 0), 130),
}

if __name__ == "__main__":
    base = None
    for name, (sc, n) in SCENARIOS.items():
        res = run(sc, n)
        peak = max(res, key=lambda r: r[2]); mx = max(res, key=lambda r: r[1])
        if base is None: base = (mx[1], 0.024)
        print(f"{name:28} peak mean step {peak[2]:.3f} (f{peak[0]:3d}, {peak[2]/base[1]:.1f}x steady walk)"
              f"  fastest vertex {mx[1]:.3f} ({mx[1]/base[0]:.2f}x walk)")
