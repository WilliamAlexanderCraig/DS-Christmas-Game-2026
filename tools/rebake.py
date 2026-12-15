#!/usr/bin/env python3
"""rebake.py - give the low-poly mesh the UV layout it should have had: contiguous charts per body part.

The remesh copied each triangle's UVs from wherever its nearest source triangle happened to sit, so the jacket is
213 islands of 2-6 texels. This tool throws that away and re-unwraps properly:

  face atlas:   face-front chart (eyes), head-back chart
  jacket atlas: jacket front, jacket back, jacket sides, left arm, right arm
  rest atlas:   everything below the jacket (trousers, hands, boots)

Each chart is a planar projection (u = x, v = y for upright parts), laid out as a rectangle, and the atlas texels are
baked by finding each texel's 3D position and sampling the ORIGINAL texture at the original vertex nearest to it.

    rebake.py MODEL.glb --source ORIGINAL.glb --out shots/rebake [--size0 64 --size1 128 --size2 64]

Writes:  3 atlas PNGs, UV overlay PNGs, and rebake.json {vuv: [[u,v]...], tid: [atlas id per tri], sizes: [..]}
"""
import argparse, io, json, os, sys
import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import remesh_glb as R
import compact_atlas as C
import pack_atlas as P


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("model")
    ap.add_argument("--source", required=True)
    ap.add_argument("--out", default="/opt/data/nds-dev/shots/rebake")
    ap.add_argument("--size0", type=int, default=64)
    ap.add_argument("--size1", type=int, default=128)
    ap.add_argument("--size2", type=int, default=64)
    ap.add_argument("--face-y", type=float, default=1.30)
    ap.add_argument("--jacket-y", type=float, default=0.85)
    ap.add_argument("--arm-x", type=float, default=0.26)
    args = ap.parse_args()

    js, b = R.read_glb(args.model)
    prim = js["meshes"][0]["primitives"][0]; A = prim["attributes"]
    pos = R.read_accessor(js, b, A["POSITION"]).astype(np.float32)
    idx = R.read_accessor(js, b, prim["indices"]).astype(np.int64).reshape(-1, 3)

    sjs, sb = R.read_glb(args.source)
    spr = sjs["meshes"][0]["primitives"][0]; SA = spr["attributes"]
    spos = R.read_accessor(sjs, sb, SA["POSITION"]).astype(np.float32)
    suv = R.read_accessor(sjs, sb, SA["TEXCOORD_0"]).astype(np.float32)
    sim = sjs["images"][sjs["textures"][sjs["materials"][spr["material"]]["pbrMetallicRoughness"]["baseColorTexture"]["index"]]["source"]]
    sbv = sjs["bufferViews"][sim["bufferView"]]
    src = np.asarray(Image.open(io.BytesIO(sb[sbv.get("byteOffset", 0):sbv.get("byteOffset", 0) + sbv["byteLength"]])).convert("RGB")).astype(np.float32)

    # weld
    key = np.round(pos * 4096).astype(np.int64)
    uniq, inv = np.unique(key, axis=0, return_inverse=True)
    nv = len(uniq)
    wpos = np.zeros((nv, 3)); cnt = np.zeros(nv)
    np.add.at(wpos, inv, pos); np.add.at(cnt, inv, 1)
    wpos = (wpos / cnt[:, None]).astype(np.float32)
    faces = inv[idx]
    fnrm = np.cross(wpos[faces][:, 1] - wpos[faces][:, 0], wpos[faces][:, 2] - wpos[faces][:, 0])
    fnrm /= (np.linalg.norm(fnrm, axis=1, keepdims=True) + 1e-9)

    triy = wpos[faces][:, :, 1]
    trix = wpos[faces][:, :, 0]
    head = (triy > args.face_y).all(1)
    legs = (triy <= args.jacket_y).all(1)
    mid = ~head & ~legs
    arms = mid & (np.abs(trix) > args.arm_x).any(1)
    armL = arms & (trix < -args.arm_x).any(1)
    armR = arms & ~armL
    torso = mid & ~arms
    jf = torso & (fnrm[:, 2] > 0.15)
    jb = torso & (fnrm[:, 2] < -0.15)
    js = torso & ~jf & ~jb
    face_f = head & (fnrm[:, 2] > 0.2)
    head_b = head & ~face_f

    SIZES = [args.size0, args.size1, args.size2]
    charts = [(face_f, "face_front", 0), (head_b, "head_back", 0),
              (jf, "jacket_front", 1), (jb, "jacket_back", 1), (js, "jacket_side", 1),
              (armL, "arm_left", 1), (armR, "arm_right", 1),
              (legs, "legs", 2)]
    for m, nm, at in charts:
        print(f"{nm:13s} {int(m.sum()):3d} tris -> atlas {at}")
    missing = ~(face_f | head_b | jf | jb | js | armL | armR | legs)
    print("orphan triangles (fall into legs):", int(missing.sum()))

    # rectangle layout per atlas: aspect from each chart's x/y span, area-weighted
    per_atlas = {0: [], 1: [], 2: []}
    for i, (m, nm, at) in enumerate(charts):
        if not m.any():
            continue
        vt = np.unique(faces[m])
        lo, hi = wpos[vt][:, 0].min(), wpos[vt][:, 0].max()
        ylo, yhi = wpos[vt][:, 1].min(), wpos[vt][:, 1].max()
        per_atlas[at].append((i, lo, hi, ylo, yhi))

    placements = {}
    for at in (0, 1, 2):
        T = SIZES[at]
        rects = []
        for i, lo, hi, ylo, yhi in per_atlas[at]:
            sx, sy = max(hi - lo, 1e-4), max(yhi - ylo, 1e-4)
            rects.append((i, sx, sy, lo, hi, ylo, yhi))
        area = sum(sx * sy for _, sx, sy, *_ in rects)
        for f in [np.sqrt(0.9 * T * T / max(area, 1e-6)) * k for k in (1.0, 0.9, 0.8, 0.7, 0.6, 0.5, 0.4, 0.3, 0.25, 0.2, 0.15, 0.1)]:
            sizes = [(max(4, int(np.ceil(sx * f))), max(4, int(np.ceil(sy * f)))) for _, sx, sy, *_ in rects]
            place = C.pack_masks(sizes, T, T, pad=0)
            if place is not None:
                for r, (w, h), (x, y) in zip(rects, sizes, place):
                    placements[r[0]] = (x, y, w, h)
                break
        else:
            raise SystemExit(f"atlas {at}: charts do not fit")
    print("rects:", {i: p for i, p in sorted(placements.items())})

    # bake each chart's rect: texel -> 3D point -> nearest ORIGINAL vertex -> sample source
    atlases = [np.zeros((T, T, 3), np.float32) for T in SIZES]
    vuv = np.zeros((nv, 2), np.float32)
    tid = np.zeros(len(faces), np.int32)
    for ci, (m, nm, at) in enumerate(charts):
        if not m.any():
            continue
        i = ci
        x, y, w, h = placements[i]
        T = SIZES[at]
        vt = np.unique(faces[m])
        lo = wpos[vt][:, 0].min(); hi = wpos[vt][:, 0].max()
        ylo = wpos[vt][:, 1].min(); yhi = wpos[vt][:, 1].max()
        sx = (hi - lo) / w; sy = (yhi - ylo) / h
        for v in vt:
            vuv[v] = [((wpos[v, 0] - lo) / max(hi - lo, 1e-5) * w + x + 0.5) / T,
                      ((wpos[v, 1] - ylo) / max(yhi - ylo, 1e-5) * h + y + 0.5) / T]
        tid[m] = at
        gx, gy = np.meshgrid(np.arange(w) + 0.5, np.arange(h) + 0.5)
        wx = lo + gx * sx; wy = ylo + gy * sy
        hit = np.full((h, w), -1, np.int64)
        L = np.zeros((h, w, 3), np.float32); L[:, :, 2] = 1.0
        for t in np.nonzero(m)[0]:
            T2 = wpos[faces[t]][:, :2]
            p0, p1, p2 = T2[0], T2[1], T2[2]
            den = (p1[1] - p2[1]) * (p0[0] - p2[0]) + (p2[0] - p1[0]) * (p0[1] - p2[1])
            if abs(den) < 1e-9:
                continue
            l1 = ((p1[1] - p2[1]) * (wx - p2[0]) + (p2[0] - p1[0]) * (wy - p2[1])) / den
            l2 = ((p2[1] - p0[1]) * (wx - p2[0]) + (p0[0] - p2[0]) * (wy - p2[1])) / den
            l3 = 1 - l1 - l2
            ins = (l1 >= 0) & (l2 >= 0) & (l3 >= 0) & (hit < 0)
            hit[ins] = t
            L[ins, 0] = l1[ins]; L[ins, 1] = l2[ins]; L[ins, 2] = l3[ins]
        valid = hit >= 0
        P3 = np.zeros((h, w, 3), np.float32)
        for k in range(3):
            fv = faces[np.clip(hit[valid], 0, len(faces) - 1), k]
            P3[valid, :] += L[valid, k:k + 1] * wpos[fv]
        ys_v, xs_v = np.nonzero(valid)
        for b0 in range(0, len(xs_v), 512):
            sl = slice(b0, b0 + 512)
            d2 = ((spos[None, :, :] - P3[ys_v[sl], xs_v[sl]][:, None, :]) ** 2).sum(-1)
            jj = np.argmin(d2, 1)
            sh, sw = src.shape[:2]
            ux = np.clip((suv[jj, 0] % 1.0) * (sw - 1), 0, sw - 1).astype(int)
            uy = np.clip((suv[jj, 1] % 1.0) * (sh - 1), 0, sh - 1).astype(int)
            atlases[at][y + ys_v[sl], x + xs_v[sl]] = src[uy, ux]

    # bleed
    for at_l in atlases:
        valid = at_l.max(2) > 8
        for _ in range(5):
            grown, shade = valid.copy(), at_l.copy()
            for dy in (-1, 1):
                ys1 = slice(max(0, dy), at_l.shape[0] + min(0, dy))
                ys2 = slice(max(0, -dy), at_l.shape[0] + min(0, -dy))
                take = ~valid[ys1] & valid[ys2]
                shade[ys1][take] = at_l[ys2][take]
                grown[ys1] |= valid[ys2]
            for dx in (-1, 1):
                xs1 = slice(max(0, dx), at_l.shape[1] + min(0, dx))
                xs2 = slice(max(0, -dx), at_l.shape[1] + min(0, -dx))
                take = ~valid[:, xs1] & valid[:, xs2]
                shade[:, xs1][take] = at_l[:, xs2][take]
                grown[:, xs1] |= valid[:, xs2]
            at_l, valid = shade, grown

    names = ["face", "jacket", "rest"]
    for at in (0, 1, 2):
        T = SIZES[at]
        Z = 4
        img = Image.fromarray(np.clip(atlases[at], 0, 255).astype(np.uint8))
        img.resize((T * Z, T * Z), Image.NEAREST).save(f"{args.out}_{names[at]}_atlas.png")
        big = img.resize((T * Z, T * Z), Image.NEAREST).convert("RGB")
        d = ImageDraw.Draw(big)
        for m, nm, a2 in charts:
            if a2 != at or not m.any():
                continue
            for t in np.nonzero(m)[0]:
                pts = [(float(vuv[faces[t, k], 0]) * (T * Z - 1), float(vuv[faces[t, k], 1]) * (T * Z - 1)) for k in range(3)]
                d.polygon(pts, outline=(255, 255, 255))
        big.save(f"{args.out}_{names[at]}_uv.png")

    print("atlases ->", args.out)

    # model view of the new UVs on the old texture? save json
    json.dump({"vuv": np.round(vuv, 4).tolist(), "tid": tid.tolist(), "sizes": SIZES},
              open(f"{args.out}.json", "w"))
    print("json ->", f"{args.out}.json")


if __name__ == "__main__":
    main()