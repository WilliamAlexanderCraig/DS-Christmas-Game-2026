#!/usr/bin/env python3
"""bake_ds_split.py - bake a character into the DS's idea of a character, split over three textures.

The face, the jacket and the rest of the body each get their own atlas, so the face can hold the eyes at a useful
density instead of competing with the jacket for one 128x128 sheet. Everything the DS cannot do at run time is baked:
the clip is evaluated at build time and the skinned positions are stored as int16 per frame, and the UVs are per
triangle corner (the console has no per-pixel lookup).

    bake_ds_split.py IN.glb OUT.c --source ORIGINAL.glb --clip Walking --frames 16
                     [--face-y 1.30] [--jacket-y 0.85] [--tex0 64] [--tex1 128] [--tex2 64]

Writes OUT.c + OUT.h: frames, three textures (RGB15, DS 8x8 tiles), and per-group triangle lists with corner UVs.
"""
import argparse, io, os, sys
import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import remesh_glb as R
import compact_atlas as C
import pack_atlas as P

# ------------------------------------------------------------------ skinning ---
from bake_ds_textured import quat_mat, trs, pose_at


def skin_frames(js, b, anim, times):
    prim = js["meshes"][0]["primitives"][0]
    A = prim["attributes"]
    pos = R.read_accessor(js, b, A["POSITION"]).astype(np.float64)
    jts = R.read_accessor(js, b, A["JOINTS_0"]).astype(np.int64)
    wts = R.read_accessor(js, b, A["WEIGHTS_0"]).astype(np.float64)
    out = np.zeros((len(times), len(pos), 3), np.float32)
    for fi, t in enumerate(times):
        jm = pose_at(js, b, anim, t)
        acc = np.zeros_like(pos)
        for c in range(4):
            m = jm[jts[:, c]]
            acc += (np.einsum("nij,nj->ni", m[:, :3, :3], pos) + m[:, :3, 3]) * wts[:, c:c + 1]
        out[fi] = acc
    return out


def build_group_atlas(tris, uv, idx, pos, src, T, name):
    """Pack this group's UV islands into its own T x T atlas; returns (atlas, uv_remap, scale)."""
    # islands over this group, grouped by (position, uv) so UV-split vertices still join up
    parent = {int(t): int(t) for t in tris}
    def find(a):
        while parent[a] != a:
            parent[a] = parent[parent[a]]; a = parent[a]
        return a
    def union(a, b):
        ra, rb = find(a), find(b)
        if ra != rb:
            parent[rb] = ra
    def vkey(v):
        q = lambda x: int(round(x * 10000))
        return (q(pos[v, 0]), q(pos[v, 1]), q(pos[v, 2]), q(uv[v, 0] % 1.0), q(uv[v, 1] % 1.0))
    by = {}
    for t in tris:
        for v in idx[t]:
            by.setdefault(vkey(int(v)), []).append(int(t))
    for _, ts in by.items():
        for t2 in ts[1:]:
            union(ts[0], t2)
    groups = {}
    for t in tris:
        groups.setdefault(find(int(t)), []).append(int(t))
    islands = list(groups.values())

    s = T * 8
    best = None
    while s >= 16:
        masks, bufs, los, placed = [], [], [], None
        masks, bufs, los = [], [], []
        for isl in islands:
            buf, msk, lo = C.raster_island(isl, uv, idx, src, s)
            if not msk.any():
                masks.append(np.zeros((1, 1), bool)); bufs.append(np.zeros((1, 1, 3), np.uint8)); los.append(lo)
                continue
            ys, xs = np.nonzero(msk)
            y0, y1, x0, x1 = ys.min(), ys.max() + 1, xs.min(), xs.max() + 1
            b2, m2 = P.dilate_colour(buf[y0:y1, x0:x1], msk[y0:y1, x0:x1], 2)
            masks.append(m2); bufs.append(b2); los.append(lo + np.array([x0, y0]) / s)
        placed = P.pack_masks_pixel(masks, T, T)
        if placed is not None:
            best = (s, masks, bufs, los, placed)
            break
        s = int(s * 0.9)
    if best is None:
        raise SystemExit(f"{name}: does not fit in {T}x{T}")
    s, masks, bufs, los, placed = best
    atlas = np.zeros((T, T, 3), np.float32)
    for i, (x, y) in enumerate(placed):
        hh, ww = masks[i].shape
        sub = atlas[y:y + hh, x:x + ww]
        sub[masks[i]] = bufs[i][masks[i]]
    # bleed the empty texels so filtering does not drag colours toward black
    valid = atlas.max(2) > 8
    for _ in range(6):
        grown, shade = valid.copy(), atlas.copy()
        for dy, dx in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            ys = slice(max(0, dy), T + min(0, dy)); xs = slice(max(0, dx), T + min(0, dx))
            ys2 = slice(max(0, -dy), T + min(0, -dy)); xs2 = slice(max(0, -dx), T + min(0, -dx))
            take = ~valid[ys, xs] & valid[ys2, xs2]
            shade[ys, xs][take] = atlas[ys2, xs2][take]
            grown[ys, xs] |= valid[ys2, xs2]
        atlas, valid = shade, grown
    remap = {}
    for i, isl in enumerate(islands):
        x, y = placed[i]; lo = los[i]
        for t in isl:
            remap[t] = ((uv[idx[t]] - lo) * s + np.array([x, y])) / T + 0.5 / T
    used = sum(int(m.sum()) for m in masks)
    print(f"  {name}: {len(islands)} islands, {len(tris)} tris, {s} texels/UV, {used}/{T*T} texels ({100.0*used/(T*T):.0f}%)")
    return atlas, remap, s


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("inp"); ap.add_argument("out")
    ap.add_argument("--source", required=True)
    ap.add_argument("--clip", default="Walking")
    ap.add_argument("--frames", type=int, default=16)
    ap.add_argument("--face-y", type=float, default=1.30)
    ap.add_argument("--jacket-y", type=float, default=0.85)
    ap.add_argument("--tex0", type=int, default=64)     # face
    ap.add_argument("--tex1", type=int, default=128)    # jacket
    ap.add_argument("--tex2", type=int, default=64)     # rest
    args = ap.parse_args()

    js, b = R.read_glb(args.inp)
    prim = js["meshes"][0]["primitives"][0]; A = prim["attributes"]
    pos = R.read_accessor(js, b, A["POSITION"]).astype(np.float32)
    uv = R.read_accessor(js, b, A["TEXCOORD_0"]).astype(np.float32)
    idx = R.read_accessor(js, b, prim["indices"]).astype(np.int64).reshape(-1, 3)
    nrm = R.read_accessor(js, b, A["NORMAL"]).astype(np.float32)
    jts = R.read_accessor(js, b, A["JOINTS_0"]).astype(np.uint16)
    wts = R.read_accessor(js, b, A["WEIGHTS_0"]).astype(np.float32)

    sjs, sb = R.read_glb(args.source)
    sim = sjs["images"][sjs["textures"][sjs["materials"][sjs["meshes"][0]["primitives"][0]["material"]]
                                                ["pbrMetallicRoughness"]["baseColorTexture"]["index"]]["source"]]
    sbv = sjs["bufferViews"][sim["bufferView"]]
    src_img = Image.open(io.BytesIO(sb[sbv.get("byteOffset", 0):sbv.get("byteOffset", 0) + sbv["byteLength"]])).convert("RGB")
    src = np.asarray(src_img).astype(np.float32)

    # weld by position so the DS reads one vertex array
    key = np.round(pos * 4096).astype(np.int64)
    uniq, inv = np.unique(key, axis=0, return_inverse=True)
    nv = len(uniq)
    wpos = np.zeros((nv, 3)); cnt = np.zeros(nv)
    np.add.at(wpos, inv, pos); np.add.at(cnt, inv, 1)
    wpos = (wpos / cnt[:, None]).astype(np.float32)
    faces = inv[idx]
    print(f"welded {len(pos)} -> {nv} vertices, {len(faces)} triangles")

    vy = wpos[faces][:, :, 1]
    face_t = np.nonzero((vy > args.face_y).all(1))[0]
    rest_mask = (vy <= args.jacket_y).all(1)
    jacket_t = np.array([t for t in range(len(faces)) if t not in set(face_t) and not rest_mask[t]])
    rest_t = np.nonzero(rest_mask)[0]
    print(f"face {len(face_t)} tris, jacket {len(jacket_t)} tris, rest {len(rest_t)} tris")

    groups = [(face_t, args.tex0, "face"), (jacket_t, args.tex1, "jacket"), (rest_t, args.tex2, "rest")]
    atlases, remaps = [], []
    for tris, T, name in groups:
        atlas, remap, s = build_group_atlas(list(tris), uv, idx, pos, src, T, name)
        atlases.append(atlas); remaps.append(remap)

    # frames
    anim = next((a for a in js["animations"] if a["name"] == args.clip), js["animations"][0])
    smp = anim["samplers"][0]
    ts = R.read_accessor(js, b, smp["input"]).astype(np.float64).ravel()
    t0, t1 = float(ts[0]), float(ts[-1])
    times = [t0 + (t1 - t0) * i / args.frames for i in range(args.frames)]
    skinned = skin_frames(js, b, anim, times)
    wf = np.zeros((args.frames, nv, 3), np.float32)
    wc = np.zeros(nv); np.add.at(wc, inv, 1)
    for f in range(args.frames):
        np.add.at(wf[f], inv, skinned[f]); wf[f] /= wc[:, None]
    sx = wf[:, :, 0].mean(1); sz = wf[:, :, 2].mean(1)
    wf[:, :, 0] -= sx[:, None]; wf[:, :, 2] -= sz[:, None]
    print(f"baked {args.frames} frames of '{anim['name']}'")

    def rgb15(c):
        return (int(np.clip(c[0], 0, 255)) >> 3) | ((int(np.clip(c[1], 0, 255)) >> 3) << 5) | \
               ((int(np.clip(c[2], 0, 255)) >> 3) << 10) | 0x8000

    name = "mario"
    with open(args.out, "w") as f:
        f.write(f"#include <nds.h>\n/* baked from {os.path.basename(args.inp)}: three textures (face / jacket / rest) */\n")
        f.write(f"const int {name}_NVERT = {nv};\nconst int {name}_NFRAME = {args.frames};\n")
        f.write(f"const s16 {name}_frames[{args.frames}][{nv}][3] = {{\n")
        for fr in range(args.frames):
            f.write(" {" + ",".join("{" + ",".join(str(int(round(v * 4096))) for v in wf[fr][i]) + "}" for i in range(nv)) + "},\n")
        f.write("};\n")
        for gi, (tris, T, gname) in enumerate(groups):
            f.write(f"const int {name}_N{gi} = {len(tris)};\n")
            f.write(f"const s16 {name}_tri{gi}[{max(len(tris),1)}][3] = {{\n ")
            f.write(",".join("{" + ",".join(str(int(v)) for v in faces[t]) + "}" for t in tris))
            f.write("\n};\n")
            f.write(f"const s16 {name}_tuv{gi}[{max(len(tris),1)}][6] = {{\n ")
            f.write(",".join("{" + ",".join(str(int(round(c * 4096))) for c in remaps[gi][t].reshape(-1)) + "}" for t in tris))
            f.write("\n};\n")
            at = P.ds_tile16(atlases[gi])
            f.write(f"const u16 {name}_tex{gi}[{T}][{T}] = {{\n")
            for y in range(T):
                f.write(" {" + ",".join(str(rgb15(at[y, x])) for x in range(T)) + "},\n")
            f.write("};\n")
            f.write(f"const int {name}_TEX{gi} = {T};\n")
            Image.fromarray(np.clip(atlases[gi], 0, 255).astype(np.uint8)).resize((T * 3, T * 3), Image.NEAREST).save(
                args.out.replace(".c", f"_{gname}.png"))
    base = args.out.rsplit(".", 1)[0]
    with open(base + ".h", "w") as f:
        f.write(f"#ifndef {name.upper()}_DS_H\n#define {name.upper()}_DS_H\n")
        f.write(f"extern const int {name}_NVERT, {name}_NFRAME;\n")
        f.write(f"extern const s16 {name}_frames[][{nv}][3];\n")
        for gi in range(3):
            f.write(f"extern const int {name}_N{gi}, {name}_TEX{gi};\n")
            f.write(f"extern const s16 {name}_tri{gi}[][3];\n")
            f.write(f"extern const s16 {name}_tuv{gi}[][6];\n")
            f.write(f"extern const u16 {name}_tex{gi}[][{groups[gi][1]}];\n")
        f.write("#endif\n")
    print(f"wrote {args.out} ({os.path.getsize(args.out)/1024:.0f} KB) and {base}.h")


if __name__ == "__main__":
    main()
