#!/usr/bin/env python3
"""Turn the level files made by the editor (docs/editor/, saved in fieldtest/levels/*.json) into the C tables the DS game is built from.

    python3 scripts/bake_levels.py                    # fieldtest/levels/*.json -> fieldtest/source/levels_data.c
    python3 scripts/bake_levels.py --project DIR      # another copy of the fieldtest project
    python3 scripts/bake_levels.py --check            # fail if levels_data.c is not what the level files would make

The rules here must stay identical to docs/editor/level-lib.mjs: tools/level_fixtures.json holds cases both must agree on
(tools/test_levels.mjs and tools/test_bake_levels.py run them).  A bad level stops the bake and names the file and the problem:
a broken level never reaches a ROM."""
import argparse, glob, json, math, os, re, sys

FORMAT, VERSION = "ds-level", 1
LIMITS = dict(maxLevels=8, nameLen=24, sizeMin=8, sizeMax=40, solids=59, deco=64, trees=24, coins=40,
              blockMin=0.1, blockMax=40, topMax=8, thickMin=0.05, wallMargin=0.3)
GAME = dict(playerR=0.22, playerH=1.5, stepUp=0.18, trunk=0.55)
THEMES = {"meadow": 0, "snow": 1}
NAME_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9 .,'!?&_-]*$")
EPS = 1e-9
NAN = float("nan")

def isnum(v):
    return isinstance(v, (int, float)) and not isinstance(v, bool) and math.isfinite(v)

def snap(v):
    return math.floor(float(v) * 20 + 0.5) / 20

def num(v, d=NAN):
    return snap(v) if isnum(v) else d

def normalize(L):
    if not isinstance(L, dict): L = {}
    size = L.get("size") if isinstance(L.get("size"), dict) else {}
    sp = L.get("spawn") if isinstance(L.get("spawn"), dict) else {}
    ex = L.get("exit")
    yaw = sp.get("yaw")
    out = {
        "format": L.get("format"), "version": L.get("version"),
        "name": L.get("name").strip() if isinstance(L.get("name"), str) else "",
        "theme": L.get("theme"),
        "size": {"w": num(size.get("w")), "d": num(size.get("d"))},
        "spawn": {"x": num(sp.get("x")), "z": num(sp.get("z")),
                  "yaw": (math.floor(yaw + 0.5) % 360) if isnum(yaw) else NAN},
        "exit": {"x": num(ex.get("x")), "z": num(ex.get("z"))} if isinstance(ex, dict) else None,
        "blocks": None, "trees": None, "coins": None,
    }
    if isinstance(L.get("blocks"), list):
        out["blocks"] = []
        for b in L["blocks"]:
            b = b if isinstance(b, dict) else {}
            col = b.get("color")
            out["blocks"].append({
                "x": num(b.get("x")), "z": num(b.get("z")), "w": num(b.get("w")), "d": num(b.get("d")),
                "top": num(b.get("top")), "bottom": num(b.get("bottom"), 0.0),
                "color": [math.floor(c + 0.5) if isnum(c) else NAN for c in col] if isinstance(col, list) else None,
                "solid": b.get("solid") if isinstance(b.get("solid"), bool) else None,
            })
    if isinstance(L.get("trees"), list):
        out["trees"] = [{"x": num(t.get("x")) if isinstance(t, dict) else NAN, "z": num(t.get("z")) if isinstance(t, dict) else NAN} for t in L["trees"]]
    if isinstance(L.get("coins"), list):
        out["coins"] = [{"x": num(c.get("x")), "z": num(c.get("z")), "y": num(c.get("y"), 0.0)} if isinstance(c, dict) else {"x": NAN, "z": NAN, "y": NAN} for c in L["coins"]]
    return out

def in_box(b, x, z, pad):
    return b["x"] - b["w"] / 2 - pad < x < b["x"] + b["w"] / 2 + pad and b["z"] - b["d"] / 2 - pad < z < b["z"] + b["d"] / 2 + pad

def blocked_at(L, x, z):
    pad = GAME["playerR"]
    for b in L["blocks"]:
        if b["solid"] is not True: continue
        if b["top"] <= GAME["stepUp"] or b["bottom"] >= GAME["playerH"]: continue
        if in_box(b, x, z, pad): return True
    for t in L["trees"]:
        if in_box({"x": t["x"], "z": t["z"], "w": GAME["trunk"], "d": GAME["trunk"]}, x, z, pad): return True
    return False

def validate(level):
    """-> a list of error codes (the same codes as level-lib.mjs)"""
    codes = []
    def err(c): codes.append(c)
    if not isinstance(level, dict) or level.get("format") != FORMAT or level.get("version") != VERSION or isinstance(level.get("version"), bool):
        return ["FORMAT"]
    L = normalize(level)
    if not L["name"] or len(L["name"]) > LIMITS["nameLen"] or not NAME_RE.match(L["name"]): err("NAME")
    if L["theme"] not in THEMES: err("THEME")
    w, d = L["size"]["w"], L["size"]["d"]
    size_ok = isnum(w) and isnum(d) and LIMITS["sizeMin"] <= w <= LIMITS["sizeMax"] and LIMITS["sizeMin"] <= d <= LIMITS["sizeMax"]
    if not size_ok: err("SIZE")
    if not (isinstance(level.get("blocks"), list) and isinstance(level.get("trees"), list) and isinstance(level.get("coins"), list)):
        err("FORMAT"); return codes
    hx = w / 2 if size_ok else 0; hz = d / 2 if size_ok else 0
    def inside(x, z, m): return isnum(x) and isnum(z) and abs(x) <= hx - m + EPS and abs(z) <= hz - m + EPS
    def outside(x, z, m): return size_ok and not inside(x, z, m)
    sp = L["spawn"]
    if not isnum(sp["yaw"]): err("YAW")
    if outside(sp["x"], sp["z"], LIMITS["wallMargin"]): err("SPAWN_RANGE")
    solids = decor = 0
    field_bad = False
    for b in L["blocks"]:
        fields_ok = all(isnum(b[k]) for k in ("x", "z", "w", "d", "top", "bottom")) and isinstance(b["solid"], bool) and \
            isinstance(b["color"], list) and len(b["color"]) == 3 and all(isnum(c) and c == int(c) and 0 <= c <= 255 for c in b["color"])
        range_ok = fields_ok and LIMITS["blockMin"] <= b["w"] <= LIMITS["blockMax"] and LIMITS["blockMin"] <= b["d"] <= LIMITS["blockMax"] and \
            LIMITS["thickMin"] <= b["top"] <= LIMITS["topMax"] and 0 <= b["bottom"] <= b["top"] - LIMITS["thickMin"]
        if not range_ok:
            err("BLOCK_FIELD"); field_bad = True; continue
        if size_ok and (abs(b["x"]) > hx + EPS or abs(b["z"]) > hz + EPS): err("BLOCK_RANGE")
        if b["solid"]: solids += 1
        else: decor += 1
    for t in L["trees"]:
        if outside(t["x"], t["z"], 0): err("TREE_RANGE")
    for c in L["coins"]:
        if not isnum(c["x"]) or not isnum(c["z"]) or not isnum(c["y"]) or c["y"] < 0 or c["y"] > LIMITS["topMax"]: err("COIN_FIELD")
        elif outside(c["x"], c["z"], 0): err("COIN_RANGE")
    if solids + len(L["trees"]) > LIMITS["solids"]: err("COUNT_SOLID")
    if decor + 2 * len(L["trees"]) > LIMITS["deco"]: err("COUNT_DECO")
    if len(L["trees"]) > LIMITS["trees"]: err("COUNT_TREES")
    if len(L["coins"]) > LIMITS["coins"]: err("COUNT_COINS")
    if not field_bad:
        if size_ok and "SPAWN_RANGE" not in codes and blocked_at(L, sp["x"], sp["z"]): err("SPAWN_BLOCKED")
        if L["exit"] is not None:
            if outside(L["exit"]["x"], L["exit"]["z"], LIMITS["wallMargin"]): err("EXIT_RANGE")
            elif blocked_at(L, L["exit"]["x"], L["exit"]["z"]): err("EXIT_BLOCKED")
    return sorted(set(codes))

# ---- C output -----------------------------------------------------------------------------------------------------------
def f(v):
    s = repr(float(v))
    if s.endswith(".0"): s = s[:-2] + ".0"
    return s + "f"

def cstr(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"').replace("?", "\\?") + '"'

def surface_under(L, x, z):
    """not used by the game: coins carry the surface height the editor measured (coin.y)"""
    return 0.0

def emit(levels):
    out = ["/* GENERATED by scripts/bake_levels.py from the files in fieldtest/levels/: do not edit. */",
           '#include "levels.h"', ""]
    for i, (fname, L) in enumerate(levels):
        out.append(f"/* {fname}: {L['name']} */")
        out.append(f"static const LvlBlock blocks{i}[] = {{")
        for b in L["blocks"] or [None]:
            if b is None: out.append("    { 0 }"); continue
            out.append(f"    {{ {f(b['x'])}, {f(b['z'])}, {f(b['w'])}, {f(b['d'])}, {f(b['top'])}, {f(b['bottom'])}, {b['color'][0]}, {b['color'][1]}, {b['color'][2]}, {1 if b['solid'] else 0} }},")
        out.append("};")
        out.append(f"static const LvlPoint trees{i}[] = {{")
        for t in L["trees"] or [None]:
            out.append("    { 0 }," if t is None else f"    {{ {f(t['x'])}, {f(t['z'])} }},")
        out.append("};")
        out.append(f"static const LvlCoin coins{i}[] = {{")
        for c in L["coins"] or [None]:
            out.append("    { 0 }," if c is None else f"    {{ {f(c['x'])}, {f(c['z'])}, {f(c['y'])} }},")
        out.append("};")
        out.append("")
    out.append(f"const int levelCount = {len(levels)};")
    out.append(f"const LevelDef levelDefs[{max(1, len(levels))}] = {{")
    for i, (fname, L) in enumerate(levels):
        yaw = int(math.floor(L["spawn"]["yaw"] * 32768 / 360 + 0.5)) % 32768
        ex = L["exit"]
        out.append("    { %s, %d, %s, %s, %s, %s, %d, %d, %s, %s, %d, %d, %d, blocks%d, trees%d, coins%d }," % (
            cstr(L["name"]), THEMES[L["theme"]], f(L["size"]["w"]), f(L["size"]["d"]), f(L["spawn"]["x"]), f(L["spawn"]["z"]), yaw,
            1 if ex else 0, f(ex["x"]) if ex else "0.0f", f(ex["z"]) if ex else "0.0f",
            len(L["blocks"]), len(L["trees"]), len(L["coins"]), i, i, i))
    if not levels: out.append("    { 0 }")
    out.append("};")
    return "\n".join(out) + "\n"

def load_levels(levels_dir):
    files = sorted(glob.glob(os.path.join(levels_dir, "*.json")))
    if len(files) > LIMITS["maxLevels"]:
        sys.exit(f"bake_levels: {len(files)} level files, the game's menu holds {LIMITS['maxLevels']}")
    levels, bad = [], False
    names = {}
    for p in files:
        try:
            raw = json.load(open(p))
        except Exception as e:
            print(f"bake_levels: {p}: not valid JSON ({e})", file=sys.stderr); bad = True; continue
        codes = validate(raw)
        if codes:
            print(f"bake_levels: {p}: {', '.join(codes)}", file=sys.stderr); bad = True; continue
        L = normalize(raw)
        if L["name"].lower() in names:
            print(f"bake_levels: {p}: the name '{L['name']}' is also used by {names[L['name'].lower()]}", file=sys.stderr); bad = True; continue
        names[L["name"].lower()] = os.path.basename(p)
        levels.append((os.path.basename(p), L))
    if bad: sys.exit(1)
    return levels

def main():
    ap = argparse.ArgumentParser()
    here = os.path.dirname(os.path.abspath(__file__))
    ap.add_argument("--project", default=os.path.join(here, "..", "fieldtest"))
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    proj = os.path.abspath(a.project)
    levels = load_levels(os.path.join(proj, "levels"))
    text = emit(levels)
    target = os.path.join(proj, "source", "levels_data.c")
    if a.check:
        cur = open(target).read() if os.path.exists(target) else ""
        if cur != text:
            sys.exit(f"bake_levels: {target} is out of date: run scripts/bake_levels.py")
        print(f"bake_levels: {len(levels)} level(s), levels_data.c is up to date")
        return
    if not (os.path.exists(target) and open(target).read() == text):          # untouched when unchanged, so make does not rebuild
        open(target, "w").write(text)
    for fname, L in levels:
        print(f"  {fname}: {L['name']!r} {L['theme']} {L['size']['w']}x{L['size']['d']}, {len(L['blocks'])} blocks, {len(L['trees'])} trees, {len(L['coins'])} coins")
    print(f"bake_levels: {len(levels)} level(s) -> {os.path.relpath(target)}")

if __name__ == "__main__":
    main()
