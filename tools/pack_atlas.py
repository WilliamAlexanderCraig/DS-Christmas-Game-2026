#!/usr/bin/env python3
"""pack_atlas.py - rebuild a character's atlas out of only what needs texels, then pack it tight.

What it does with a (low-poly, UV-transferred) GLB plus the original it came from:

  1. classify every triangle of the low-poly mesh by its SOURCE triangle in the original: FLAT (one colour inside
     --tol) or DETAIL (eyes, mouth, logos - anything with real variation);
  2. merge the flat colours into a palette (<= --maxpal entries) and give each entry one 8x8 swatch;
  3. rasterise the detail triangles from the ORIGINAL atlas at a high texel density and pack the masks with a
     PIXEL-LEVEL packer (not bounding boxes: the island boxes overlap by ~2.4x, the masks do not);
  4. search downward for the highest detail density that still fits the atlas, rewrite the UVs and the image.

    pack_atlas.py IN.glb OUT.glb --source ORIGINAL.glb --tex 128 [--tol 14] [--maxpal 32] [--report]

The geometry, skin and animation clips are untouched: only TEXCOORD_0 and the base-colour image change.
"""
import argparse, io, json, os, sys
import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import remesh_glb as R
import compact_atlas as C


# ---------------------------------------------------------------- packing ---
def ds_tile16(px):
    """8x8 texel tiles for the DS's 16-bit texture memory, tiles left-to-right then top-to-bottom; writing the result
    row-major into a C array gives the DS byte order."""
    h, w = px.shape[:2]
    blocks = [px[ty:ty + 8, tx:tx + 8].reshape(64, px.shape[2]) for ty in range(0, h, 8) for tx in range(0, w, 8)]
    return np.concatenate(blocks).reshape(h, w, px.shape[2])


def pack_masks_pixel(masks, W, H, y_top=0):
    """Pack masks pixel by pixel. Each mask is a bool array; returns [(x, y)] (top-left of each mask's box) or None.

    A skyline packer wastes the difference between an island's bounding box and its pixels - measured at 25% fill for
    this model, i.e. 4x more atlas than the detail really needs. Here the masks themselves are the obstacle map."""
    occ = np.zeros((H, W), np.int8)
    out = [None] * len(masks)
    order = sorted(range(len(masks)), key=lambda i: -int(masks[i].sum()))
    for i in order:
        m = masks[i]
        ys, xs = np.nonzero(m)
        if len(ys) == 0:
            out[i] = (0, y_top)
            continue
        y0, y1, x0, x1 = int(ys.min()), int(ys.max()) + 1, int(xs.min()), int(xs.max()) + 1
        sub = m[y0:y1, x0:x1]
        h, w = sub.shape
        rows = [(r, np.nonzero(sub[r])[0]) for r in range(h) if sub[r].any()]
        placed = None
        for y in range(y_top, H - h + 1):
            nx = W - w + 1
            if nx <= 0:
                break
            bad = np.zeros(nx, bool)
            for r, cols in rows:
                rowocc = occ[y + r]
                for c in cols:
                    bad |= rowocc[c:c + nx].astype(bool)
                    if bad.all():
                        break
                if bad.all():
                    break
            if not bad.all():
                xs_ok = np.nonzero(~bad)[0]
                placed = (int(xs_ok[0]), y)
                break
        if placed is None:
            return None
        x, y = placed
        occ[y:y + h, x:x + w] |= sub.astype(np.int8)
        out[i] = (x - x0, y - y0)
    return out


def dilate(m, r=1):
    p = np.pad(m, r, constant_values=False)
    h, w = m.shape
    out = np.zeros_like(m)
    for dy in range(2 * r + 1):
        for dx in range(2 * r + 1):
            out |= p[dy:dy + h, dx:dx + w]
    return out


def dilate_colour(buf, msk, r=2):
    """Grow a mask by r texels AND fill the new texels by copying their neighbours.

    Dilating the mask alone would leave black texels around every island; with linear filtering the GPU samples those
    and every decal gets a black halo (measured: the goggles turned into a black smear)."""
    out = buf.copy()
    m = msk.copy()
    for _ in range(r):
        nm = dilate(m, 1)
        new = nm & ~m
        if not new.any():
            break
        filled = np.zeros_like(new)
        for dy, dx in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            ys = slice(max(0, dy), out.shape[0] + min(0, dy))
            xs = slice(max(0, dx), out.shape[1] + min(0, dx))
            ys2 = slice(max(0, -dy), out.shape[0] + min(0, -dy))
            xs2 = slice(max(0, -dx), out.shape[1] + min(0, -dx))
            take = new[ys, xs] & m[ys2, xs2] & ~filled[ys, xs]
            out[ys, xs][take] = out[ys2, xs2][take]
            filled[ys, xs] |= take
        m = nm
        out[new & ~filled] = out[m & ~new].mean(0) if (m & ~new).any() else out[new & ~filled]
    return out, m


def write_glb(js, b, out, pos, nrm, uv, jts, wts, idx, img_path):
    """Write the model with new vertex arrays (and a new base-colour image); clips, skin and node tree are copied."""
    import json, struct, io
    from PIL import Image
    prim = js["meshes"][0]["primitives"][0]
    mat = js["materials"][prim["material"]]
    tex_index = mat["pbrMetallicRoughness"]["baseColorTexture"]["index"]
    img_index = js["textures"][tex_index]["source"]

    png = io.BytesIO()
    Image.open(img_path).save(png, format="PNG", optimize=True)

    B = R.Builder()
    used = {}

    def copy_acc(old):
        if old in used:
            return used[old]
        a = js["accessors"][old]
        arr = R.read_accessor(js, b, old)
        if len(arr.shape) == 1:
            arr = arr.reshape(-1, 1)
        used[old] = B.acc(arr, a["type"], a["componentType"], copy_meta=a)
        return used[old]

    a_pos = B.acc(pos.astype(np.float32), "VEC3", 5126, target=34962, minmax=True)
    a_nrm = B.acc(nrm.astype(np.float32), "VEC3", 5126, target=34962)
    a_uv = B.acc(uv.astype(np.float32), "VEC2", 5126, target=34962)
    a_j = B.acc(jts.astype(np.uint16), "VEC4", 5123, target=34962)
    a_w = B.acc(wts.astype(np.float32), "VEC4", 5126, target=34962)
    a_i = B.acc(idx.astype(np.uint16).reshape(-1), "SCALAR", 5123, target=34963)
    img_view = B.view(png.getvalue())

    js2 = json.loads(json.dumps(js))
    for an in js2.get("animations", []):
        for sm in an["samplers"]:
            sm["input"] = copy_acc(sm["input"]); sm["output"] = copy_acc(sm["output"])
    for sk in js2.get("skins", []):
        if "inverseBindMatrices" in sk:
            sk["inverseBindMatrices"] = copy_acc(sk["inverseBindMatrices"])
            sk["joints"] = list(sk["joints"])
    js2["accessors"] = B.accessors
    js2["bufferViews"] = B.views
    js2["buffers"] = [{"byteLength": len(B.buf)}]
    js2["meshes"][0]["primitives"][0] = {
        "attributes": {"POSITION": a_pos, "NORMAL": a_nrm, "TEXCOORD_0": a_uv, "JOINTS_0": a_j, "WEIGHTS_0": a_w},
        "indices": a_i, "material": prim["material"]}
    js2["images"][img_index] = {"mimeType": "image/png", "name": "baseColor", "bufferView": img_view}

    jb = json.dumps(js2, separators=(",", ":")).encode()
    while len(jb) % 4:
        jb += b" "
    bb = bytes(B.buf)
    while len(bb) % 4:
        bb += b"\0"
    with open(out, "wb") as f:
        f.write(struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(jb) + 8 + len(bb)))
        f.write(struct.pack("<II", len(jb), 0x4E4F534A)); f.write(jb)
        f.write(struct.pack("<II", len(bb), 0x004E4942)); f.write(bb)


# ------------------------------------------------------------------ colour ---
def merge_palette(cols, tol, maxn):
    """Greedy agglomerative merge: colours closer than `tol` become one entry; then raise tol until <= maxn."""
    cols = np.asarray(cols, np.float32)
    while True:
        reps, counts = [], []
        for c in cols:
            for i, r in enumerate(reps):
                if np.abs(c - r).max() <= tol:
                    reps[i] = (r * counts[i] + c) / (counts[i] + 1)
                    counts[i] += 1
                    break
            else:
                reps.append(c.copy()); counts.append(1)
        if len(reps) <= maxn or tol > 64:
            return np.array(reps, np.float32)
        tol += 4


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("inp"); ap.add_argument("out")
    ap.add_argument("--source", required=True)
    ap.add_argument("--tex", type=int, default=128)
    ap.add_argument("--tol", type=int, default=28, help="a triangle is DETAIL when 90%% of its area strays this far from its median colour")
    ap.add_argument("--maxpal", type=int, default=32)
    ap.add_argument("--detail-min", type=int, default=0, help="highest detail density to try, texels per UV unit (0 = 16x the atlas width)")
    ap.add_argument("--report", action="store_true")
    ap.add_argument("--debug-tri", type=int, default=-1)
    ap.add_argument("--render", default="", help="write a before/after render here (PNG)")
    ap.add_argument("--keep", default="", help="JSON list of [u0,v0,u1,v1] atlas rectangles to keep as texture; everything else becomes one palette colour")
    args = ap.parse_args()

    js, b = R.read_glb(args.inp)
    prim = js["meshes"][0]["primitives"][0]; A = prim["attributes"]
    pos = R.read_accessor(js, b, A["POSITION"]).astype(np.float32)
    uv = R.read_accessor(js, b, A["TEXCOORD_0"]).astype(np.float32)
    nrm = R.read_accessor(js, b, A["NORMAL"]).astype(np.float32)
    jts = R.read_accessor(js, b, A["JOINTS_0"]).astype(np.uint16)
    wts = R.read_accessor(js, b, A["WEIGHTS_0"]).astype(np.float32)
    idx = R.read_accessor(js, b, prim["indices"]).astype(np.int64).reshape(-1, 3)
    mat = js["materials"][prim["material"]]
    ti = mat["pbrMetallicRoughness"]["baseColorTexture"]
    im = js["images"][js["textures"][ti["index"]]["source"]]
    bv = js["bufferViews"][im["bufferView"]]
    tex_old_img = Image.open(io.BytesIO(b[bv.get("byteOffset", 0):bv.get("byteOffset", 0) + bv["byteLength"]])).convert("RGB")
    tex_old = np.asarray(tex_old_img).astype(np.float32)
    tex_old = np.asarray(tex_old_img.resize((1024, 1024), Image.LANCZOS)).astype(np.float32)  # enough for sampling

    # --- source mesh: which normalised region of the atlas is "detail"?
    sjs, sb = R.read_glb(args.source)
    spr = sjs["meshes"][0]["primitives"][0]; SA = spr["attributes"]
    spos = R.read_accessor(sjs, sb, SA["POSITION"]).astype(np.float32)
    suv = R.read_accessor(sjs, sb, SA["TEXCOORD_0"]).astype(np.float32)
    sidx = R.read_accessor(sjs, sb, spr["indices"]).astype(np.int64).reshape(-1, 3)
    sim = sjs["images"][sjs["textures"][sjs["materials"][spr["material"]]["pbrMetallicRoughness"]["baseColorTexture"]["index"]]["source"]]
    sbv = sjs["bufferViews"][sim["bufferView"]]
    src_img = Image.open(io.BytesIO(sb[sbv.get("byteOffset", 0):sbv.get("byteOffset", 0) + sbv["byteLength"]])).convert("RGB")
    src = np.asarray(src_img).astype(np.float32)
    sflat = np.zeros(len(sidx), bool)
    for t in range(len(sidx)):
        c = C.sample_colours(src, suv[sidx[t]], n=5)
        sflat[t] = (c.max(0) - c.min(0)).max() <= args.tol
    print(f"source: {sflat.sum()} flat, {(~sflat).sum()} detail of {len(sidx)} triangles")

    # --- classify each low-poly triangle by its OWN UV area: on a 390-triangle mesh every triangle is large, so the
    # only honest test is how much of its area is one colour. Median colour + spread, so gradients do not all become
    # "detail" and the palette does not drift.
    detail = np.zeros(len(idx), bool)
    flat_col = np.zeros((len(idx), 3), np.float32)
    keep = None
    if args.keep:
        keep = np.array(json.load(open(args.keep)), np.float32).reshape(-1, 4)
        print(f"keep regions: {len(keep)}")

    # ---------- keep mode: the marked rectangles ARE the texture. Each one is cropped out of the source atlas and the
    # crops are packed as rectangles, so the pixels inside a region stay exactly as authored - no islands, no seams.
    if keep is not None:
        T = args.tex
        SW = 8
        pal = merge_palette([C.sample_colours(src, uv[idx[t]], n=7).astype(np.float32).mean(0)
                             for t in range(len(idx))], 10, args.maxpal)
        per_row = T // SW
        pal_rows = (len(pal) + per_row - 1) // per_row
        pal_h = pal_rows * SW
        band_h = T - pal_h
        bary = np.array([[i / 4, j / 4, 1 - i / 4 - j / 4] for i in range(5) for j in range(5 - i)], np.float32)
        rect_of = -np.ones(len(idx), np.int32)
        for t in range(len(idx)):
            q = bary @ uv[idx[t]]
            inside = ((q[:, None, 0] >= keep[None, :, 0]) & (q[:, None, 0] <= keep[None, :, 2]) &
                      (q[:, None, 1] >= keep[None, :, 1]) & (q[:, None, 1] <= keep[None, :, 3]))
            frac = inside.mean(0)
            j = int(np.argmax(frac))
            if frac[j] > 0.3:
                rect_of[t] = j
        detail = rect_of >= 0
        print(f"keep mode: {int(detail.sum())} triangles textured, {int((~detail).sum())} flat")
        areas = (keep[:, 2] - keep[:, 0]) * (keep[:, 3] - keep[:, 1])
        f = float(np.sqrt(0.92 * T * band_h / areas.sum())) * 1.45   # start above the area estimate and walk down
        placed, sizes = None, None
        while f > 8:
            sizes = [(max(2, int(round((keep[i, 2] - keep[i, 0]) * f))), max(2, int(round((keep[i, 3] - keep[i, 1]) * f))))
                     for i in range(len(keep))]
            placed = C.pack_masks(sizes, T, band_h, pad=1)
            if placed is not None:
                break
            f *= 0.9
        if placed is None:
            raise SystemExit("keep regions do not fit - raise --tex")
        print(f"keep mode: {len(keep)} crops packed at {f:.0f} texels/UV "
              f"({100.0*areas.sum()*f*f/(T*band_h):.0f}% of the detail band)")
        atlas = np.zeros((T, T, 3), np.float32)
        for y in range(pal_h):
            for x in range(T):
                pi = (y // SW) * per_row + (x // SW)
                if pi < len(pal):
                    atlas[T - pal_h + y, x] = pal[pi]
        sh, sw = src.shape[:2]
        for i in range(len(keep)):
            x, y = placed[i]; w, h = sizes[i]
            x0 = int(round(keep[i, 0] * (sw - 1))); x1 = max(x0 + 1, int(round(keep[i, 2] * (sw - 1))))
            y0 = int(round(keep[i, 1] * (sh - 1))); y1 = max(y0 + 1, int(round(keep[i, 3] * (sh - 1))))
            crop = Image.fromarray(np.clip(src[y0:y1, x0:x1], 0, 255).astype(np.uint8)).resize((w, h), Image.LANCZOS)
            atlas[y:y + h, x:x + w] = np.asarray(crop).astype(np.float32)
        tri_pal = np.zeros(len(idx), np.int32)
        for t in np.nonzero(~detail)[0]:
            c = C.sample_colours(src, uv[idx[t]], n=5).astype(np.float32).mean(0)
            tri_pal[t] = int(np.argmin(np.abs(pal - c).sum(1)))
        key_map, src_v, kind = {}, [], []
        new_idx = np.zeros_like(idx)
        for t in range(len(idx)):
            k = int(rect_of[t]) if detail[t] else -1 - int(tri_pal[t])
            for c in range(3):
                v = int(idx[t, c])
                key = (v, k)
                ni = key_map.get(key)
                if ni is None:
                    ni = len(src_v); key_map[key] = ni; src_v.append(v); kind.append(k)
                new_idx[t, c] = ni
        src_v = np.array(src_v, np.int64)
        pos2, nrm2, jts2, wts2 = pos[src_v], nrm[src_v], jts[src_v], wts[src_v]
        uv2 = np.zeros((len(src_v), 2), np.float32)
        for n, k in enumerate(kind):
            if k < 0:
                pi = -1 - k
                uv2[n] = (((pi % per_row) * SW + SW / 2) / T,
                          (T - pal_h + (pi // per_row) * SW + SW / 2) / T)
            else:
                x, y = placed[k]
                lo = keep[k, :2]; hi = keep[k, 2:]
                uvv = np.clip(uv[src_v[n]], lo, hi)
                uv2[n] = ((uvv - lo) * f + np.array([x, y]) + 0.5) / T
        print(f"vertices: {len(pos)} -> {len(src_v)} (UV splits)")
        atlas_img = Image.fromarray(np.clip(atlas, 0, 255).astype(np.uint8))
        img_path = "/tmp/pack_atlas_tex.png"
        atlas_img.save(img_path)
        write_glb(js, b, args.out, pos2, nrm2, uv2, jts2, wts2, new_idx, img_path)
        print(f"wrote {args.out} ({os.path.getsize(args.out)/1024:.0f} KB)")
        atlas_img.resize((T * 3, T * 3), Image.NEAREST).save(args.out.replace(".glb", "_atlas.png"))
        if args.render:
            yaws = (3.30, 3.95, 0.40, 2.60)
            W = 300 * len(yaws)
            sheet = Image.new("RGB", (W, 620), (24, 27, 34))
            for k2, y in enumerate(yaws):
                sheet.paste(R.render(pos, uv, idx, Image.fromarray(np.clip(tex_old, 0, 255).astype(np.uint8)), size=300, yaw=y, pitch=0.10), (300 * k2, 0))
                sheet.paste(R.render(pos2, uv2, new_idx, atlas_img, size=300, yaw=y, pitch=0.10), (300 * k2, 310))
            sheet.save(args.render)
            print("render ->", args.render)
        return

    # --- one vertex per (vertex, destination): a vertex shared by two islands (or by a flat triangle with another
    # palette entry) cannot carry two UVs, and letting the last write win is what tore the seam triangles apart.
    tri_isl = np.full(len(idx), -1, np.int32)
    for i, isl in enumerate(islands):
        for t in isl:
            tri_isl[t] = i
    key_map = {}
    src_v, kind = [], []
    new_idx = np.zeros_like(idx)
    for t in range(len(idx)):
        k = int(tri_isl[t]) if detail[t] else -1 - int(tri_pal[t])       # flats: key by palette entry
        for c in range(3):
            v = int(idx[t, c])
            key = (v, k)
            ni = key_map.get(key)
            if ni is None:
                ni = len(src_v); key_map[key] = ni; src_v.append(v); kind.append(k)
            new_idx[t, c] = ni
    src_v = np.array(src_v, np.int64)
    pos2, nrm2, jts2, wts2 = pos[src_v], nrm[src_v], jts[src_v], wts[src_v]
    uv2 = np.zeros((len(src_v), 2), np.float32)
    for n, k in enumerate(kind):
        if k < 0:
            pi = -1 - k
            uv2[n] = (((pi % per_row) * SW + SW / 2) / T,
                      (T - pal_h + (pi // per_row) * SW + SW / 2) / T)
        else:
            x, y = place[k]; lo = los[k]
            uv2[n] = ((uv[src_v[n]] - lo) * s + np.array([x, y])) / T + 0.5 / T
    print(f"vertices: {len(pos)} -> {len(src_v)} (UV splits)")

    if args.debug_tri >= 0:
        t = args.debug_tri
        k = int(tri_isl[t])
        print(f"debug tri {t}: detail={bool(detail[t])} island={k}")
        if k >= 0:
            print(f"  place={place[k]} los={np.round(los[k], 5)} s={s} mask shape={masks[k].shape} px={int(masks[k].sum())}")
            x, y = place[k]; hh, ww = masks[k].shape
            box = atlas[y:y + hh, x:x + ww]
            print("  atlas box mean:", np.round(box[masks[k]].mean(0), 0).tolist())
            print("  source at old uvs:", C.sample_colours(src, uv[idx[t]], n=3).mean(0).round(0).tolist())
            print("  new uv texels:", np.round(uv2[new_idx[t]] * T, 1).tolist())

    atlas_img = Image.fromarray(np.clip(atlas, 0, 255).astype(np.uint8))
    img_path = "/tmp/pack_atlas_tex.png"
    atlas_img.save(img_path)
    write_glb(js, b, args.out, pos2, nrm2, uv2, jts2, wts2, new_idx, img_path)
    print(f"wrote {args.out} ({os.path.getsize(args.out)/1024:.0f} KB)")

    if args.render:
        yaws = (3.30, 3.95, 0.40, 2.60)
        W = 300 * len(yaws)
        sheet = Image.new("RGB", (W, 620), (24, 27, 34))
        for k, y in enumerate(yaws):
            sheet.paste(R.render(pos, uv, idx, Image.fromarray(np.clip(tex_old, 0, 255).astype(np.uint8)), size=300, yaw=y, pitch=0.10), (300 * k, 0))
            sheet.paste(R.render(pos2, uv2, new_idx, Image.fromarray(np.clip(atlas, 0, 255).astype(np.uint8)), size=300, yaw=y, pitch=0.10), (300 * k, 310))
        sheet.save(args.render)
        print("render ->", args.render)
    atlas_img = Image.fromarray(np.clip(atlas, 0, 255).astype(np.uint8))
    atlas_img.resize((T * 3, T * 3), Image.NEAREST).save(args.out.replace(".glb", "_atlas.png"))

    if args.report:
        print(f"palette rows {pal_rows}, detail islands {len(islands)}, band {T}x{band_top}")


if __name__ == "__main__":
    main()
