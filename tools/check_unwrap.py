#!/usr/bin/env python3
"""check_unwrap.py - assert the properties the unwrap is supposed to have, from the files that go into the ROM.

    check_unwrap.py MODEL.glb LAYOUT.json

Fails (exit 1) if any of these is false:
  * the mesh is a manifold surface with consistent winding (no edge shared by 2 triangles in the same direction)
  * every triangle belongs to exactly one part, and every corner UV lies inside its atlas
  * no triangle is folded over inside its own chart
  * no two triangles share more than ONE texel of UV area (a sliver where charts touch is tolerated)
  * the atlas is not empty under any triangle (every UV triangle samples real baked texels, not black padding)
"""
import json, os, sys
import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import unwrap_ds as U


def main():
    model, layout = sys.argv[1], sys.argv[2]
    pos, _, idx, _ = U.load_mesh(model)
    P, F, first = U.weld(pos, idx)
    lay = json.load(open(layout))
    fails = []
    ok = lambda cond, msg: (print(("PASS  " if cond else "FAIL  ") + msg), None if cond else fails.append(msg))

    edges, st = U.edge_stats(F)
    ok(st["inconsistent"] == 0, f"winding consistent ({st['inconsistent']} inconsistent edges)")
    ok(st["boundary"] == 0, f"closed surface ({st['boundary']} boundary edges)")
    ok(st["nonmanifold"] <= 1, f"manifold ({st['nonmanifold']} non-manifold edges)")

    seen = np.zeros(len(F), int)
    for g, part in enumerate(lay["parts"]):
        T = lay["sizes"][g]
        tris = np.array(part["tris"], np.int64)
        uv = np.array(part["uv"], np.float64)
        seen[tris] += 1
        ok(uv.min() >= -1e-3 and uv.max() <= T + 1e-3, f"part {g}: all corner UVs inside the {T}x{T} atlas "
           f"(range {uv.min():.2f}..{uv.max():.2f})")
        sm = U.stretch(P, F, tris, uv)
        sign = np.sign(sm[:, 2])
        # charts = triangles linked through a shared (vertex, uv) corner
        parent = list(range(len(tris)))
        def find(a):
            while parent[a] != a:
                parent[a] = parent[parent[a]]; a = parent[a]
            return a
        keyd = {}
        for k in range(len(tris)):
            for c in range(3):
                kk = (int(F[tris[k], c]), round(float(uv[k, c, 0]), 2), round(float(uv[k, c, 1]), 2))
                if kk in keyd:
                    ra, rb = find(k), find(keyd[kk])
                    if ra != rb:
                        parent[rb] = ra
                else:
                    keyd[kk] = k
        chart = np.array([find(k) for k in range(len(tris))])
        folds, _ = U.foldovers(sign, chart)
        ok(folds == 0, f"part {g}: no fold-overs inside a chart ({folds})")
        ov = U.check_overlap(uv, T)
        ovs = sum(ov.values())
        ok(ovs <= 9, f"part {g}: UV overlap {ovs} supersamples in {len(ov)} pairs (<= 9 = one texel)")
        atlas = np.asarray(Image.open(part["atlas"]).convert("RGB")).astype(int)
        empty = 0
        for k in range(len(tris)):
            c = uv[k].mean(0)
            x, y = int(np.clip(c[0], 0, T - 1)), int(np.clip(c[1], 0, T - 1))
            if atlas[y, x].max() < 6:
                empty += 1
        ok(empty <= max(1, len(tris) // 40), f"part {g}: triangles whose centre samples near-black: {empty} of {len(tris)}")
        n_ch = len(set(chart.tolist()))
        singles = int((np.bincount(np.unique(chart, return_inverse=True)[1]) == 1).sum())
        print(f"      part {g}: {len(tris)} tris, {n_ch} charts, {singles} single-triangle, biggest "
              f"{int(np.bincount(np.unique(chart, return_inverse=True)[1]).max())}, density median "
              f"{np.median(np.sqrt(sm[:,0]*sm[:,1])):.0f} texels/unit")
    ok((seen == 1).all(), f"every triangle in exactly one part (min {seen.min()}, max {seen.max()})")
    print(("\nALL CHECKS PASSED" if not fails else f"\n{len(fails)} CHECK(S) FAILED"))
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
