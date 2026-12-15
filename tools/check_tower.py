#!/usr/bin/env python3
"""Independent checker for the jump-tower slab table (tower_data.h).

Standard library only. Parses the C header with regexes, checks slab geometry
and simulates the first-person jump physics between consecutive slabs.
"""
import math
import re
import sys

HEADER = "/opt/data/nds-dev/projects/fieldtest/include/tower_data.h"

# ---- game constants (as specified) ----
GRAVITY = 0.0075
JUMP_V = 0.130
WALK_SPEED = 0.030
SPRINT_SPEED = 0.050
PLAYER_R = 0.22
MAX_FRAMES = 200
COLUMN_HALF = 1.0        # 2.0 x 2.0 central column at (0,0)
ROOM_LIMIT = 7.4         # slab must stay inside |x|,|z| <= 7.4


def parse_header(path):
    with open(path, "r") as fh:
        text = fh.read()
    m = re.search(r"#\s*define\s+TOWER_NSLAB\s+(\d+)", text)
    if not m:
        raise SystemExit("TOWER_NSLAB not found")
    nslab = int(m.group(1))
    m = re.search(r"#\s*define\s+TOWER_THICK\s+([-+0-9.eE]+)f?", text)
    thick = float(m.group(1)) if m else 0.5
    # table body only
    m = re.search(r"towerSlab\s*\[[^\]]*\]\s*\[[^\]]*\]\s*=\s*\{(.*?)\}\s*;", text, re.S)
    body = m.group(1) if m else text
    rows = []
    row_re = re.compile(
        r"\{\s*([-+]?\d+(?:\.\d*)?|[-+]?\.\d+)(?:[fF])?\s*,"
        r"\s*([-+]?\d+(?:\.\d*)?|[-+]?\.\d+)(?:[fF])?\s*,"
        r"\s*([-+]?\d+(?:\.\d*)?|[-+]?\.\d+)(?:[fF])?\s*,"
        r"\s*([-+]?\d+(?:\.\d*)?|[-+]?\.\d+)(?:[fF])?\s*\}"
    )
    for mm in row_re.finditer(body):
        rows.append(tuple(float(mm.group(k)) for k in range(1, 5)))
    m = re.search(r"#\s*define\s+TOWER_SPAWN_X\s+([-+0-9.eE]+)f?", text)
    spawn_x = float(m.group(1)) if m else 0.0
    m = re.search(r"#\s*define\s+TOWER_SPAWN_Z\s+([-+0-9.eE]+)f?", text)
    spawn_z = float(m.group(1)) if m else 0.0
    if len(rows) != nslab:
        raise SystemExit("parsed %d slab rows, TOWER_NSLAB=%d" % (len(rows), nslab))
    return nslab, thick, rows, (spawn_x, spawn_z)


def clamp_into_square(px, pz, cx, cz, size):
    h = size / 2.0
    return (min(max(px, cx - h), cx + h), min(max(pz, cz - h), cz + h))


def gap_between(a, b, thick):
    # a, b = (cx, cz, size, top)
    gx = max(0.0, abs(a[0] - b[0]) - (a[2] + b[2]) / 2.0)
    gz = max(0.0, abs(a[1] - b[1]) - (a[2] + b[2]) / 2.0)
    return math.hypot(gx, gz)


def simulate(start, direction, top_start, top_plat, cx, cz, size, speed):
    """Straight-line flight. Returns (landed, frame, reason).

    The target platform's square is centred at (cx, cz).  Direction is a unit
    vector (may be zero if start == target).
    """
    sx, sz = start
    dx, dz = direction
    px, pz = sx, sz
    y = top_start
    vy = JUMP_V
    max_y = y
    half_grown = size / 2.0 + PLAYER_R
    for frame in range(1, MAX_FRAMES + 1):
        px += dx * speed
        pz += dz * speed
        y += vy
        vy -= GRAVITY
        if y > max_y:
            max_y = y
        if vy < 0.0:
            inside = (abs(px - cx) <= half_grown) and (abs(pz - cz) <= half_grown)
            if y <= top_plat:
                if inside and max_y >= top_plat - 1e-9:
                    return True, frame, "landed"
                if not inside:
                    return False, frame, "fell past platform outside footprint"
                return False, frame, "never reached platform top"
        if y < top_plat - 1.0:
            return False, frame, "fell below top-1.0"
    return False, MAX_FRAMES, "timeout"


def unit(vx, vz):
    L = math.hypot(vx, vz)
    if L < 1e-12:
        return (0.0, 0.0)
    return (vx / L, vz / L)


def main():
    nslab, thick, slabs, spawn = parse_header(HEADER)
    problems = []

    # ---------------- CHECK 1: geometry ----------------
    print("=== CHECK 1: geometry ===")
    for i, (cx, cz, size, top) in enumerate(slabs):
        if abs(cx) + size / 2.0 > ROOM_LIMIT + 1e-9 or abs(cz) + size / 2.0 > ROOM_LIMIT + 1e-9:
            problems.append("slab %d outside room limit %.2f" % (i, ROOM_LIMIT))
            print("GEOM FAIL: slab %d extents |x|max=%.3f |z|max=%.3f > %.2f"
                  % (i, abs(cx) + size / 2.0, abs(cz) + size / 2.0, ROOM_LIMIT))
        # footprint overlap with central column [-1,1]^2 (column height 0..8.0)
        if abs(cx) < COLUMN_HALF + size / 2.0 - 1e-9 and abs(cz) < COLUMN_HALF + size / 2.0 - 1e-9 \
                and top > 0.0 and top - thick < 8.0:
            problems.append("slab %d overlaps central column footprint" % i)
            print("GEOM FAIL: slab %d overlaps central column footprint" % i)
    for a in range(nslab):
        for b in range(a + 1, nslab):
            ca, cza, sa, ta = slabs[a]
            cb, czb, sb, tb = slabs[b]
            if abs(ca - cb) < (sa + sb) / 2.0 and abs(cza - czb) < (sa + sb) / 2.0:
                hi, lo = (ta, tb) if ta >= tb else (tb, ta)
                clear = (hi - thick) - lo
                if clear < 2.0 - 1e-9:
                    problems.append("slabs %d,%d vertical clearance %.3f < 2.0" % (a, b, clear))
                    print("GEOM FAIL: slabs %d,%d vertical clearance %.3f < 2.0" % (a, b, clear))
    print("geometry asserts: inside |x|,|z|<=%.2f, no column overlap, vertical clearance>=2.0 for overlapping pairs"
          % ROOM_LIMIT)

    # ---------------- CHECK 2: jump simulation ----------------
    print()
    print("=== CHECK 2: jump simulation ===")
    hdr = "%-9s %8s %8s %10s %12s %12s %10s" % (
        "pair", "rise", "gap", "walk_lands", "sprint_lands", "walk_margin", "sprint_margin")
    print(hdr)
    print("-" * len(hdr))
    results = []
    for i in range(nslab):
        cx, cz, size, top = slabs[i]
        top_prev = 0.0 if i == 0 else slabs[i - 1][3]
        rise = top - top_prev
        if i == 0:
            # floor -> slab 0: stand on the floor at the point nearest slab 0.
            # (Any point of slab 0's boundary is at distance 0 from the floor,
            # so use the slab centre; the direction used for the margin sweep
            # points from the spawn position through the slab centre.)
            start = (cx, cz)
            target = (cx, cz)
            d = unit(cx - spawn[0], cz - spawn[1])
            gap_str = "n/a"
            gap_val = None
        else:
            p = slabs[i - 1]
            start = clamp_into_square(cx, cz, p[0], p[1], p[2])  # on slab i-1, nearest to i
            target = clamp_into_square(start[0], start[1], cx, cz, size)  # on slab i, nearest to start
            d = unit(target[0] - start[0], target[1] - start[1])
            gap_val = gap_between(p, slabs[i], thick)
            gap_str = "%.3f" % gap_val

        def run(delta, speed):
            scx = cx + d[0] * delta
            scz = cz + d[1] * delta
            ok, frame, reason = simulate(start, d, top_prev, top, scx, scz, size, speed)
            return ok, frame, reason

        ok_walk, fr_w, re_w = run(0.0, WALK_SPEED)
        ok_sprint, fr_s, re_s = run(0.0, SPRINT_SPEED)

        # margin sweep at walking speed: move target/platform farther along the line
        margin = 0.0
        k = 1
        while True:
            delta = k * 0.01
            if delta > 20.0:
                break
            ok, _, _ = run(delta, WALK_SPEED)
            if not ok:
                break
            margin = delta
            k += 1
        # same sweep at sprint speed (extra info, not a pass criterion)
        margin_s = 0.0
        k = 1
        while True:
            delta = k * 0.01
            if delta > 20.0:
                break
            ok, _, _ = run(delta, SPRINT_SPEED)
            if not ok:
                break
            margin_s = delta
            k += 1

        pair = "floor->0" if i == 0 else "%d->%d" % (i - 1, i)
        print("%-9s %8.3f %8s %10s %12s %12.3f %12.3f" % (
            pair, rise, gap_str,
            "YES" if ok_walk else "NO",
            "YES" if ok_sprint else "NO",
            margin, margin_s))
        results.append((pair, ok_walk, margin))

    # ---------------- PASS CRITERIA ----------------
    print()
    bad = []
    for pair, ok_walk, margin in results:
        if not ok_walk:
            bad.append("%s does not land at walking speed" % pair)
        elif margin < 0.05 - 1e-9:
            bad.append("%s walking margin %.3f < 0.05" % (pair, margin))
    if bad:
        for b in bad:
            print("FAIL:", b)
        print("JUMP PROBLEMS")
        pass_line = "JUMP PROBLEMS"
    else:
        print("ALL JUMPS OK AT WALKING SPEED")
        pass_line = "ALL JUMPS OK AT WALKING SPEED"
    return 0 if not bad and not problems else 1, pass_line


if __name__ == "__main__":
    code, _ = main()
    sys.exit(code)
