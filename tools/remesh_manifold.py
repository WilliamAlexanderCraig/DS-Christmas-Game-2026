#!/usr/bin/env python3
"""remesh_manifold.py - decimate a clean character mesh WITHOUT damaging its topology.

remesh_glb.py welds on a 3D grid before simplifying. On this model that glued neighbouring shells together (jacket
over body, arms against torso), leaving a 'mesh' with half its faces wound the wrong way and 67 non-manifold edges.
No unwrapper can build contiguous charts from that. Here the source is welded EXACTLY (it is a clean closed manifold)
and decimated by quadric edge collapse, which preserves that topology; the result is checked, not assumed.

    remesh_manifold.py IN.glb OUT.glb --tris 390

Skin weights come from the nearest original vertices (inverse-distance, top 4 joints); clips and skeleton are copied
unchanged. UVs are written as zeros: unwrap_ds.py builds the real ones.
"""
import argparse, os, sys, io
import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import remesh_glb as R
import pack_atlas as P
import unwrap_ds as U


def collapse_stats(F):
    edges, st = U.edge_stats(F)
    parent = list(range(len(F)))
    def find(a):
        while parent[a] != a:
            parent[a] = parent[parent[a]]; a = parent[a]
        return a
    for v in edges.values():
        if len(v) >= 2:
            ra, rb = find(v[0][0]), find(v[1][0])
            if ra != rb:
                parent[rb] = ra
    st["components"] = len({find(t) for t in range(len(F))})
    V = len(np.unique(F))
    st["euler"] = V - len(edges) + len(F)
    return st


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("inp"); ap.add_argument("out")
    ap.add_argument("--tris", type=int, default=390)
    ap.add_argument("--agg", type=int, default=7, help="fast_simplification aggressiveness")
    args = ap.parse_args()

    js, b = R.read_glb(args.inp)
    prim = js["meshes"][0]["primitives"][0]; A = prim["attributes"]
    pos = R.read_accessor(js, b, A["POSITION"]).astype(np.float32)
    jts = R.read_accessor(js, b, A["JOINTS_0"]).astype(np.int64)
    wts = R.read_accessor(js, b, A["WEIGHTS_0"]).astype(np.float64)
    idx = R.read_accessor(js, b, prim["indices"]).astype(np.int64).reshape(-1, 3)

    # exact weld: the source is a closed manifold once its UV seams are stitched back together
    key = np.round(pos * 4096).astype(np.int64)
    uniq, first, inv = np.unique(key, axis=0, return_index=True, return_inverse=True)
    wpos = pos[first].astype(np.float32)
    F0 = inv[idx]
    F0 = F0[(F0[:, 0] != F0[:, 1]) & (F0[:, 1] != F0[:, 2]) & (F0[:, 0] != F0[:, 2])]
    print(f"source weld: {len(pos)} -> {len(wpos)} verts, {len(F0)} tris, {collapse_stats(F0)}")

    # per-welded-vertex skin: UV-split copies of one position share a skin; average to be safe
    skin = {}
    for i in range(len(pos)):
        d = skin.setdefault(int(inv[i]), {})
        for c in range(4):
            if wts[i, c] > 0:
                d[int(jts[i, c])] = d.get(int(jts[i, c]), 0.0) + float(wts[i, c])

    import fast_simplification
    v2, f2 = fast_simplification.simplify(wpos, F0.astype(np.int32), target_count=args.tris, agg=args.agg)
    v2 = np.asarray(v2, np.float32); f2 = np.asarray(f2, np.int64)
    print(f"decimated: {len(v2)} verts, {len(f2)} tris, {collapse_stats(f2)}")

    # skin transfer: inverse-distance blend of the 4 nearest original vertices, keep the 4 strongest joints
    from scipy.spatial import cKDTree
    tree = cKDTree(wpos)
    d, k = tree.query(v2, k=4)
    w_new = np.zeros((len(v2), 4), np.float32)
    j_new = np.zeros((len(v2), 4), np.uint16)
    for i in range(len(v2)):
        acc = {}
        ww = 1.0 / (d[i] + 1e-4)
        ww /= ww.sum()
        for kk, wk in zip(k[i], ww):
            for j, w in skin.get(int(kk), {}).items():
                acc[j] = acc.get(j, 0.0) + w * wk
        top = sorted(acc.items(), key=lambda kv: -kv[1])[:4]
        s = sum(w for _, w in top) or 1.0
        for c, (j, w) in enumerate(top):
            j_new[i, c] = j; w_new[i, c] = w / s
    print("skin transferred: mean joints/vertex", float((w_new > 0).sum(1).mean()).__round__(2))

    fn = U.tri_normals(v2, f2)
    vn = np.zeros_like(v2)
    for c in range(3):
        np.add.at(vn, f2[:, c], fn)
    vn /= np.linalg.norm(vn, axis=1, keepdims=True) + 1e-9

    Image.new("RGB", (8, 8), (128, 128, 128)).save("/tmp/rm_blank.png")
    P.write_glb(js, b, args.out, v2, vn, np.zeros((len(v2), 2), np.float32), j_new, w_new, f2, "/tmp/rm_blank.png")
    print(f"wrote {args.out} ({os.path.getsize(args.out)/1024:.0f} KB)")


if __name__ == "__main__":
    main()
