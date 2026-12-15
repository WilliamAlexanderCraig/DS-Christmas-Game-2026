#!/usr/bin/env python3
"""compact_atlas.py - spend a small texture atlas on what actually varies.

The model is mostly flat colour (measured: ~56% of triangles, ~65% of the UV area), so a 128x128 atlas wastes most of
its texels repeating four or five colours while the face gets a handful.

  1. every triangle is classified FLAT (its UV area is one colour within --tol) or DETAIL;
  2. each flat colour gets one 8x8 swatch in a palette strip at the top; its triangles map to the swatch centre;
  3. each DETAIL UV island is RASTERISED into its own texel mask (2x supersampled, sampled from the original atlas),
     then packed into the remaining atlas with a skyline packer - masks, not bounding boxes, because the island
     bounding boxes overlap each other by about 2x;
  4. the GLB is rewritten with the new UVs and the new image (geometry, skin and clips untouched).

    compact_atlas.py IN.glb OUT.glb --tex 128 [--tol 14] [--report]

Then run remesh_glb.py on the result: its UV transfer samples this compacted atlas.
"""
import argparse, io, json, os, struct
from collections import Counter
import numpy as np
from PIL import Image
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import remesh_glb as R


def sample_colours(texarr, uvs, n=4):
    h, w = texarr.shape[:2]
    pts = []
    for i in range(n + 1):
        for j in range(n + 1 - i):
            a = i / n; b = j / n
            pts.append(uvs[0] * a + uvs[1] * b + uvs[2] * (1 - a - b))
    pts = np.array(pts)
    x = np.clip((pts[:, 0] % 1.0) * (w - 1), 0, w - 1).astype(int)
    y = np.clip((pts[:, 1] % 1.0) * (h - 1), 0, h - 1).astype(int)
    return texarr[y, x].astype(np.int16)


def island_of_tris(idx, uv):
    parent = list(range(len(idx)))
    def find(a):
        while parent[a] != a:
            parent[a] = parent[parent[a]]; a = parent[a]
        return a
    edge = {}
    for t, (a, b_, c) in enumerate(idx):
        for v0, v1 in ((a, b_), (b_, c), (c, a)):
            key = (min(v0, v1), max(v0, v1))
            flip = 1 if v0 > v1 else 0
            u0, u1 = uv[v0], uv[v1]
            if flip:
                u0, u1 = u1, u0
            cur = edge.get(key)
            if cur is None:
                edge[key] = (t, u0.copy(), u1.copy())
            else:
                t2, w0, w1 = cur
                if np.allclose(u0, w0, atol=1e-5) and np.allclose(u1, w1, atol=1e-5):
                    ra, rb = find(t), find(t2)
                    if ra != rb:
                        parent[rb] = ra
    lab = np.array([find(t) for t in range(len(idx))])
    _, comp = np.unique(lab, return_inverse=True)
    return comp


def bilinear(tex, u, v):
    h, w = tex.shape[:2]
    fx = (u % 1.0) * (w - 1); fy = (v % 1.0) * (h - 1)
    x0 = np.floor(fx).astype(int); y0 = np.floor(fy).astype(int)
    x1 = np.clip(x0 + 1, 0, w - 1); y1 = np.clip(y0 + 1, 0, h - 1)
    tx = (fx - x0)[:, None]; ty = (fy - y0)[:, None]
    a = tex[y0, x0] * (1 - tx) * (1 - ty) + tex[y0, x1] * tx * (1 - ty)
    b = tex[y1, x0] * (1 - tx) * ty + tex[y1, x1] * tx * ty
    return a + b


def raster_island(ts, uv, idx, tex, s, ss=2):
    """Paint one island's triangles into a texel buffer at `s` texels per UV unit: (buf, mask, lo)."""
    u = uv[idx[ts]].reshape(-1, 2)
    lo = u.min(0); hi = u.max(0)
    w = max(int(np.ceil((hi[0] - lo[0]) * s)) + 1, 2)
    h = max(int(np.ceil((hi[1] - lo[1]) * s)) + 1, 2)
    buf = np.zeros((h * ss, w * ss, 3), np.float32)
    msk = np.zeros((h * ss, w * ss), bool)
    for t in ts:
        P = (uv[idx[t]] - lo) * s * ss + 1.0
        O = uv[idx[t]]
        x0 = max(int(np.floor(P[:, 0].min())), 0); x1 = min(int(np.ceil(P[:, 0].max())) + 1, w * ss - 1)
        y0 = max(int(np.floor(P[:, 1].min())), 0); y1 = min(int(np.ceil(P[:, 1].max())) + 1, h * ss - 1)
        if x1 < x0 or y1 < y0:
            continue
        gx, gy = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
        ax, ay = P[0]; bx, by = P[1]; cx2, cy2 = P[2]
        den = (by - cy2) * (ax - cx2) + (cx2 - bx) * (ay - cy2)
        if abs(den) < 1e-9:
            continue
        l1 = ((by - cy2) * (gx - cx2) + (cx2 - bx) * (gy - cy2)) / den
        l2 = ((cy2 - ay) * (gx - cx2) + (ax - cx2) * (gy - cy2)) / den
        l3 = 1 - l1 - l2
        m = (l1 >= -1e-3) & (l2 >= -1e-3) & (l3 >= -1e-3)
        if not m.any():
            continue
        uu = (l1 * O[0, 0] + l2 * O[1, 0] + l3 * O[2, 0])[m]
        vv = (l1 * O[0, 1] + l2 * O[1, 1] + l3 * O[2, 1])[m]
        buf[y0:y1 + 1, x0:x1 + 1][m] = bilinear(tex, uu, vv)
        msk[y0:y1 + 1, x0:x1 + 1][m] = True
    buf = buf.reshape(h, ss, w, ss, 3).mean((1, 3))
    msk = msk.reshape(h, ss, w, ss).mean((1, 3)) > 0.35
    # no dilation: the packer adds a 1-texel pad and the sampler clamps, and inflating 193 islands cost more atlas
    # space than the padding is worth (measured: it dropped the packing scale from ~1.2x to 0.8x)
    return np.clip(buf, 0, 255).astype(np.uint8), msk, lo


def pack_masks(sizes, W, H, pad=1):
    """Skyline pack: place each box at the lowest free y. Returns [(x, y)] per box, or None if it does not fit."""
    heights = np.zeros(W, np.int32)
    out = [None] * len(sizes)
    order = sorted(range(len(sizes)), key=lambda i: -sizes[i][1])
    for i in order:
        w, h = sizes[i]
        best_x, best_y = None, None
        for x in range(0, W - w + 1):
            y = int(heights[x:x + w].max())
            if y + h > H:
                continue
            if best_y is None or y < best_y:
                best_x, best_y = x, y
                if y == 0:
                    break
        if best_x is None:
            return None
        out[i] = (best_x, best_y)
        heights[best_x:best_x + w] = best_y + h + pad
    return out


def compact_placement(place, masks, sizes, W, H, rounds=3):
    """Slide each placed mask up and left while it stays clear - this is what recovers the space the island
    bounding boxes waste (measured 42% fill with boxes alone)."""
    occ = np.zeros((H, W), bool)
    for i, (x, y) in enumerate(place):
        w, h = sizes[i]
        occ[y:y + h, x:x + w] |= masks[i]
    for _ in range(rounds):
        moved = 0
        for i, (x, y) in enumerate(place):
            w, h = sizes[i]
            m = masks[i]
            occ[y:y + h, x:x + w] ^= m                     # take it out
            best = (x, y)
            for ny in range(0, y + 1):
                if ny + h > H:
                    break
                row_ok = False
                for nx in range(0, x + 1):
                    sub = occ[ny:ny + h, nx:nx + w]
                    if not (sub & m).any():
                        best = (nx, ny); row_ok = True
                        break
                if row_ok:
                    break
            place[i] = best
            x, y = best
            occ[y:y + h, x:x + w] |= m
            if best != (x, y):
                moved += 1
        if moved == 0:
            break
    return place


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("inp"); ap.add_argument("out")
    ap.add_argument("--tex", type=int, default=128)
    ap.add_argument("--tol", type=int, default=14)
    ap.add_argument("--swatch", type=int, default=8)
    ap.add_argument("--report", action="store_true")
    args = ap.parse_args()

    js, bin0 = R.read_glb(args.inp)
    prim = js["meshes"][0]["primitives"][0]; A = prim["attributes"]
    pos = R.read_accessor(js, bin0, A["POSITION"]).astype(np.float32)
    uv = R.read_accessor(js, bin0, A["TEXCOORD_0"]).astype(np.float32)
    jts = R.read_accessor(js, bin0, A["JOINTS_0"]).astype(np.uint16)
    wts = R.read_accessor(js, bin0, A["WEIGHTS_0"]).astype(np.float32)
    idx = R.read_accessor(js, bin0, prim["indices"]).astype(np.int64).reshape(-1, 3)
    mat = js["materials"][prim.get("material", 0)]
    ti = mat["pbrMetallicRoughness"]["baseColorTexture"]
    im = js["images"][js["textures"][ti["index"]]["source"]]
    bv = js["bufferViews"][im["bufferView"]]
    tex_img = Image.open(io.BytesIO(bin0[bv.get("byteOffset", 0):bv.get("byteOffset", 0) + bv["byteLength"]])).convert("RGB")
    tex = np.asarray(tex_img).astype(np.float32)

    flat = np.zeros(len(idx), bool)
    mean = np.zeros((len(idx), 3), np.float32)
    for t in range(len(idx)):
        c = sample_colours(tex, uv[idx[t]])
        flat[t] = (c.max(0) - c.min(0)).max() <= args.tol
        mean[t] = c.mean(0)
    print(f"triangles {len(idx)}: flat {flat.sum()} ({100*flat.mean():.0f}%), detail {(~flat).sum()}")

    q = np.clip(mean, 0, 255).astype(np.int32) >> 3
    cnt = Counter(tuple(int(v) for v in q[t]) for t in range(len(idx)) if flat[t])
    palette = [k for k, _ in cnt.most_common(32)]
    pal_index = {k: i for i, k in enumerate(palette)}

    T = args.tex
    sw = args.swatch
    per_row = T // sw
    rows = (len(palette) + per_row - 1) // per_row
    strip_h = rows * sw

    def swatch_uv(i):
        return np.array([((i % per_row) * sw + sw * 0.5) / T, ((i // per_row) * sw + sw * 0.5) / T], np.float32)

    atlas = np.zeros((T, T, 3), np.float32)
    for i, k in enumerate(palette):
        cx = int(swatch_uv(i)[0] * T); cy = int(swatch_uv(i)[1] * T)
        atlas[cy - sw // 2:cy + sw // 2, cx - sw // 2:cx + sw // 2] = np.array(k, np.float32) * 8 + 4
    print(f"palette {len(palette)} colours in a {strip_h}px strip; detail region {T}x{T - strip_h}")

    comp = island_of_tris(idx, uv)
    isl_ids = sorted({comp[t] for t in range(len(idx)) if not flat[t]})
    band = T - strip_h

    best, scale = None, T * 1.5
    for _ in range(40):
        masks, sizes, los, bufs = [], [], [], []
        for isl in isl_ids:
            ts = np.nonzero((comp == isl) & (~flat))[0]
            buf, msk, lo = raster_island(ts, uv, idx, tex, scale)
            ys, xs = np.nonzero(msk)
            if len(ys) == 0:
                masks.append(np.zeros((1, 1), bool)); bufs.append(np.zeros((1, 1, 3), np.uint8))
                sizes.append((1, 1)); los.append(lo)
                continue
            y0, y1, x0, x1 = ys.min(), ys.max() + 1, xs.min(), xs.max() + 1
            masks.append(msk[y0:y1, x0:x1]); bufs.append(buf[y0:y1, x0:x1])
            sizes.append((int(x1 - x0), int(y1 - y0)))
            los.append(lo + np.array([x0, y0]) / scale)
        place = pack_masks(sizes, T, band)
        if place is not None:
            place = compact_placement(place, masks, sizes, T, band)
            best = (scale, masks, sizes, los, bufs, place)
            break
        scale *= 0.9
    if best is None:
        raise SystemExit("packing failed; raise --tex or lower --tol")
    scale, masks, sizes, los, bufs, place = best
    print(f"packed {len(isl_ids)} detail islands at {scale:.2f} texels per UV unit")

    for i in range(len(isl_ids)):
        x, y = place[i]
        w, h = sizes[i]
        sub = atlas[strip_h + y:strip_h + y + h, x:x + w]
        sub[masks[i]] = bufs[i][masks[i]]

    def tri_new_uv(t):
        if flat[t]:
            k = tuple(int(v) for v in q[t])
            c = swatch_uv(pal_index.get(k, 0))
            return np.array([c, c, c])
        i = isl_ids.index(comp[t])
        x, y = place[i]
        lo = los[i]
        return ((uv[idx[t]] - lo) * scale + np.array([x, strip_h + y])) / T

    out_p, out_uv, out_j, out_w = [], [], [], []
    faces = np.zeros_like(idx)
    remap = {}
    for t in range(len(idx)):
        n = tri_new_uv(t)
        for k in range(3):
            vi = int(idx[t, k])
            key = (vi, int(round(n[k, 0] * 2048)), int(round(n[k, 1] * 2048)))
            r = remap.get(key)
            if r is None:
                r = len(out_p); remap[key] = r
                out_p.append(pos[vi]); out_uv.append(n[k]); out_j.append(jts[vi]); out_w.append(wts[vi])
            faces[t, k] = r
    out_pos = np.array(out_p, np.float32); out_uv = np.array(out_uv, np.float32)
    out_j = np.array(out_j, np.uint16); out_w = np.array(out_w, np.float32)
    fn = np.cross(out_pos[faces[:, 1]] - out_pos[faces[:, 0]], out_pos[faces[:, 2]] - out_pos[faces[:, 0]])
    vn = np.zeros_like(out_pos)
    for k in range(3):
        np.add.at(vn, faces[:, k], fn)
    ln = np.linalg.norm(vn, axis=1, keepdims=True); ln[ln == 0] = 1
    vn = (vn / ln).astype(np.float32)

    img = Image.fromarray(np.clip(atlas, 0, 255).astype(np.uint8))
    png = io.BytesIO(); img.save(png, format="PNG", optimize=True)

    B = R.Builder()
    a_pos = B.acc(out_pos, "VEC3", 5126, target=34962, minmax=True)
    a_nrm = B.acc(vn, "VEC3", 5126, target=34962)
    a_uv = B.acc(out_uv, "VEC2", 5126, target=34962)
    a_j = B.acc(out_j, "VEC4", 5123, target=34962)
    a_w = B.acc(out_w, "VEC4", 5126, target=34962)
    a_i = B.acc(faces.astype(np.uint16).reshape(-1), "SCALAR", 5123, target=34963)
    img_view = B.view(png.getvalue())
    js2 = json.loads(json.dumps(js))
    used = {}
    def copy_acc(old):
        if old in used:
            return used[old]
        a = js["accessors"][old]
        arr_ = R.read_accessor(js, bin0, old)
        if len(arr_.shape) == 1:
            arr_ = arr_.reshape(-1, 1)
        used[old] = B.acc(arr_, a["type"], a["componentType"], copy_meta=a)
        return used[old]
    for an in js2.get("animations", []):
        for sm in an["samplers"]:
            sm["input"] = copy_acc(sm["input"]); sm["output"] = copy_acc(sm["output"])
    for sk in js2.get("skins", []):
        if "inverseBindMatrices" in sk:
            sk["inverseBindMatrices"] = copy_acc(sk["inverseBindMatrices"])
    js2["accessors"] = B.accessors
    js2["bufferViews"] = B.views
    js2["buffers"] = [{"byteLength": len(B.buf)}]
    js2["meshes"] = [{"name": js["meshes"][0].get("name", "Mesh_0"),
                      "primitives": [{"attributes": {"POSITION": a_pos, "NORMAL": a_nrm, "TEXCOORD_0": a_uv,
                                                     "JOINTS_0": a_j, "WEIGHTS_0": a_w},
                                      "indices": a_i, "material": 0}]}]
    js2["materials"] = [{"name": mat.get("name", "Material_0"), "doubleSided": True,
                         "pbrMetallicRoughness": {"baseColorTexture": {"index": 0},
                                                  "metallicFactor": 0.0, "roughnessFactor": 1.0}}]
    js2["textures"] = [{"sampler": 0, "source": 0}]
    js2["samplers"] = [{"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497}]
    js2["images"] = [{"mimeType": "image/png", "name": "baseColor", "bufferView": img_view}]
    jb = json.dumps(js2, separators=(",", ":")).encode()
    while len(jb) % 4:
        jb += b" "
    bb = bytes(B.buf)
    while len(bb) % 4:
        bb += b"\0"
    with open(args.out, "wb") as f:
        f.write(struct.pack("<III", R.GLB_MAGIC, 2, 12 + 8 + len(jb) + 8 + len(bb)))
        f.write(struct.pack("<II", len(jb), 0x4E4F534A)); f.write(jb)
        f.write(struct.pack("<II", len(bb), 0x004E4942)); f.write(bb)
    print(f"wrote {args.out}: {len(out_pos)} verts, {len(faces)} tris, {img.size} atlas, {os.path.getsize(args.out)/1024:.0f} KB")
    if args.report:
        img.resize((T * 3, T * 3), Image.NEAREST).save(args.out.replace(".glb", "_atlas.png"))
        print("atlas ->", args.out.replace(".glb", "_atlas.png"))


if __name__ == "__main__":
    main()
