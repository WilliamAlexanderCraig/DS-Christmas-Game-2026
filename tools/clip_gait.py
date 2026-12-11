#!/usr/bin/env python3
"""Gait numbers for a looping locomotion clip, used to keep feet planted and to cross-fade
between gaits without the legs smearing.

  stride   model units the body travels per cycle. Measured from the PLANTED foot: while a foot is
           on the ground it moves backwards (relative to the body) at exactly the body's speed.
           (glb2ds's `2 x foot excursion` is exact for a walk but undercounts a run, which has a
           flight phase with no foot down.) Contact = the lowest `thr` fraction of the foot's height
           range, sampled densely; the result moves a few percent with `thr`, so a spread is printed.
  contact  cycle phase (0..1) at which the RIGHT foot is furthest forward, i.e. touching down. Two
           clips are in step when  phaseB = phaseA + (contactB - contactA).

usage: clip_gait.py <char.glb> <anims.glb> <clip> [<clip> ...]
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import glb2ds as G

def evaluator(char_glb, anim_glb, clip):
    g, _ = G.load_glb(char_glb)
    ag, ab = G.load_glb(anim_glb)
    tracks, dur = G.build_clip(ag, ab, clip)
    nodes = g["nodes"]; _w, parent = G.world_matrices(g)
    names = {i: n.get("name") for i, n in enumerate(nodes)}
    feet = {n: i for i, n in names.items() if n in ("foot.r", "foot.l")}
    def foot_positions(t):
        cache = {}
        def world(i):
            if i in cache: return cache[i]
            n = nodes[i]; tr = tracks.get(names[i], {})
            m = G.m_from_trs(G.sample(tr["translation"], t) if "translation" in tr else n.get("translation", (0, 0, 0)),
                             G.sample(tr["rotation"], t) if "rotation" in tr else n.get("rotation", (0, 0, 0, 1)),
                             G.sample(tr["scale"], t) if "scale" in tr else n.get("scale", (1, 1, 1)))
            cache[i] = G.m_mul(world(parent[i]), m) if i in parent else m
            return cache[i]
        return {nm: (world(i)[12], world(i)[13], world(i)[14]) for nm, i in feet.items()}
    return dur, foot_positions

def gait(char_glb, anim_glb, clip, samples=240):
    dur, fp = evaluator(char_glb, anim_glb, clip)
    pos = [fp(dur * f / samples) for f in range(samples)]
    zr = [p["foot.r"][2] for p in pos]
    contact = max(range(samples), key=lambda k: zr[k]) / samples
    strides = []
    for thr in (0.05, 0.10, 0.20):
        per_foot = []
        for foot in ("foot.r", "foot.l"):
            ys = [p[foot][1] for p in pos]; zs = [p[foot][2] for p in pos]
            lo, hi = min(ys), max(ys)
            c = set(i for i, y in enumerate(ys) if y <= lo + thr * (hi - lo))
            vs = [(zs[(i + 1) % samples] - zs[i]) / (dur / samples) for i in c if (i + 1) % samples in c]
            per_foot.append(-sum(vs) / len(vs) * dur)
        strides.append(sum(per_foot) / 2)
    return dur, contact, strides

if __name__ == "__main__":
    if len(sys.argv) < 4: sys.exit(__doc__)
    for clip in sys.argv[3:]:
        dur, contact, strides = gait(sys.argv[1], sys.argv[2], clip)
        print(f"{clip:12s} {dur:.3f}s  right-foot contact phase {contact:.3f}  "
              f"stride/cycle {[round(s, 3) for s in strides]} (thr 5/10/20%)  -> speed at natural rate "
              f"{strides[1] / dur:.2f} units/s")
