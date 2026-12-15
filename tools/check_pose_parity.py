#!/usr/bin/env python3
"""check_pose_parity.py - the pose editor (three.js) and the baker (numpy) must pose Alice identically.

    check_pose_parity.py DUMP.json [DUMP2.json ...]

A dump is what the page prints for a pose: {"pose": poser.getPose(), "skin": poser.skinned()}, i.e. the pose JSON and the
vertices three.js skinned from it (per triangle corner, in part order, metres in the file's frame). This re-poses the same
corners with bake_alice.apply_pose + Hero.skin and reports the worst vertex error. Fails above 1e-4 m (0.1 mm).
"""
import json, os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import unwrap_ds as U
import bake_alice as B

MODEL = "/opt/data/nds-dev/assets/mario/biker_m390.glb"
LAYOUT = "/opt/data/nds-dev/shots/uw.json"


def main():
    pos, _, idx, _ = U.load_mesh(MODEL)
    P, F, first = U.weld(pos, idx)
    H = B.Hero(MODEL, first)
    lay = json.load(open(LAYOUT))
    bad = 0
    for path in sys.argv[1:]:
        d = json.load(open(path))
        D, tn = B.apply_pose(H, d["pose"])
        sk = H.skin(D, tn)
        worst = 0.0
        for g, part in enumerate(lay["parts"]):
            flat = F[np.array(part["tris"], np.int64)].reshape(-1)
            want = sk[first[flat]]
            got = np.array(d["skin"][g], float).reshape(-1, 3)
            assert got.shape == want.shape, (got.shape, want.shape)
            worst = max(worst, float(np.abs(got - want).max()))
        moved = float(np.abs(sk - H.pos).max())
        print(f"{os.path.basename(path)}: {len(d['pose'].get('rot', {}))} bones posed, vertices moved up to {moved*100:.1f} cm, "
              f"three.js vs numpy worst difference {worst*1000:.4f} mm")
        if worst > 1e-4 or moved < 0.01:
            bad += 1
    print("PARITY OK" if not bad else f"{bad} FAILED")
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
