#!/usr/bin/env python3
"""export_poser.py - the data the web pose editor (docs/poser/) shows: Alice's skeleton, skin and textures, and the bike,
exactly as the game draws them.

    export_poser.py OUTDIR

Alice: the manifold 390-triangle mesh with its three atlases (shots/uw.json), the 24-joint Mixamo skeleton in METRES with clean
(scale-free) bind rotations, per-corner UVs (the DS needs one UV per triangle corner), top-4 skin weights.
Bike: parsed back out of fieldtest/source/bike_data.c so the viewer shows the very numbers the ROM contains.
Both are put where the game puts them: Alice in model units x SKEL_SCALE, the bike's nose along +Z.
"""
import json, os, re, shutil, sys
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import unwrap_ds as U
import bake_alice as B

ROOT = "/opt/data/nds-dev"
MODEL = ROOT + "/assets/mario/biker_m390.glb"
LAYOUT = ROOT + "/shots/uw.json"
BIKE_C = ROOT + "/projects/fieldtest/source/bike_data.c"
SKEL_HEIGHT, SKEL_SCALE = 2.1767, 0.80


def quat_from_mat(R):
    from scipy.spatial.transform import Rotation as Rot
    q = Rot.from_matrix(R).as_quat()          # x y z w
    return q / np.linalg.norm(q)


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    pos, _, idx, _ = U.load_mesh(MODEL)
    P, F, first = U.weld(pos, idx)
    H = B.Hero(MODEL, first)
    lay = json.load(open(LAYOUT))

    # --- skeleton, metres, scale-free
    n = len(H.names)
    Rw = np.zeros((n, 3, 3)); tw = np.zeros((n, 3))
    for k in range(n):
        M = H.W[k, :3, :3]
        Rw[k] = M / np.linalg.norm(M, axis=0, keepdims=True)
        tw[k] = H.W[k, :3, 3]
        assert np.allclose(Rw[k] @ Rw[k].T, np.eye(3), atol=1e-6), "bind rotation is not orthonormal"
    bones = []
    for k in range(n):
        p = H.jparent[k]
        if p < 0:
            lq = quat_from_mat(Rw[k]); lt = tw[k]
        else:
            lq = quat_from_mat(Rw[p].T @ Rw[k]); lt = Rw[p].T @ (tw[k] - tw[p])
        bones.append(dict(n=H.names[k], p=int(p), t=[float(v) for v in lt], q=[float(v) for v in lq],
                          wt=[float(v) for v in tw[k]], wq=[float(v) for v in quat_from_mat(Rw[k])]))

    hgt = H.pos[:, 1].max() - H.pos[:, 1].min()
    scale = SKEL_HEIGHT / hgt
    cx = [0.0, 0.0, float(H.t("Hips")[2])]

    # --- parts: per triangle corner (non-indexed), skin from the welded vertex
    parts = []
    for g, part in enumerate(lay["parts"]):
        T = lay["sizes"][g]
        tris = np.array(part["tris"], np.int64)
        uvp = np.array(part["uv"], np.float64)                      # [n,3,2] texels
        corner = F[tris]                                            # [n,3] welded vertex ids
        flat = corner.reshape(-1)
        fv = first[flat]
        jts = H.jts[fv]; wts = H.wts[fv]
        wts = wts / wts.sum(1, keepdims=True)
        name = f"alice_tex{g}.png"
        shutil.copy(part["atlas"], os.path.join(out, name))
        parts.append(dict(tex=name, size=int(T), tris=int(len(tris)),
                          pos=[round(float(v), 6) for v in P[flat].reshape(-1)],
                          uv=[round(float(v), 6) for v in (uvp.reshape(-1, 2) / T).reshape(-1)],
                          joints=[int(v) for v in jts.reshape(-1)], weights=[round(float(v), 6) for v in wts.reshape(-1)]))
    alice = dict(bones=bones, parts=parts, scale=float(scale * SKEL_SCALE), modelScale=float(scale), cx=cx,
                 height=float(hgt))
    json.dump(alice, open(os.path.join(out, "alice.json"), "w"), separators=(",", ":"))

    # --- the bike, read back from the generated C
    src = open(BIKE_C).read()
    def arr(name):
        m = re.search(r"const (?:s16|u16) %s\[[^\n]*\n(.*?)\n\};" % name, src, re.S)
        return np.array(re.findall(r"-?\d+", m.group(1)), np.float64)
    bpos = arr("bike_pos").reshape(-1, 3) / 4096.0
    T = int(re.search(r"bike_TEX = (\d+)", src).group(1))
    buv = arr("bike_uv").reshape(-1, 2) / 16.0 / T
    btri = arr("bike_tri").reshape(-1, 3).astype(int)
    shutil.copy(ROOT + "/assets/motorbike/palette/t16/motorbike_600tri_128_palette_atlas.png", os.path.join(out, "bike_tex.png"))
    json.dump(dict(pos=[round(float(v), 5) for v in bpos.reshape(-1)], uv=[round(float(v), 6) for v in buv.reshape(-1)],
                   tri=[int(v) for v in btri.reshape(-1)], tex="bike_tex.png", size=T), open(os.path.join(out, "bike.json"), "w"),
              separators=(",", ":"))
    print(f"alice: {n} bones, {sum(p['tris'] for p in parts)} triangles, world scale {alice['scale']:.4f}; bike: {len(btri)} tris")
    for f in sorted(os.listdir(out)):
        if os.path.isfile(os.path.join(out, f)):
            print(f"  {f} {os.path.getsize(os.path.join(out, f))/1024:.0f} KB")


if __name__ == "__main__":
    main()
