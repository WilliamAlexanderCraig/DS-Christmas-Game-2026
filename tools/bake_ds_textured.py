#!/usr/bin/env python3
"""bake_ds_character.py - turn a remeshed GLB into the DS's kind of character data.

The DS has no vertex shader, no hardware skinning and no normal mapping. This bakes everything:

  * POSITIONS PER FRAME: the clip is evaluated at N evenly spaced times and each frame's skinned vertex positions
    are stored as int16 (v16, 1.0 = 4096), so the console only reads an array offset per frame.
  * VERTEX COLOURS: each welded vertex samples the base-colour texture once (RGB15), so the flat parts of the model
    cost no texture at all.
  * A SMALL DETAIL TEXTURE: only the triangles whose texture area actually varies (eyes, mouth, logos) are textured;
    their UV islands are repacked into a TEXxTEX atlas and everything else is drawn with vertex colours alone.

    bake_ds_character.py IN.glb OUT.c --clip Walking --frames 16 --tex 64 [--tol 14]

Outputs `OUT.c` (arrays + counts, to include from a DS project) and `OUT.h`.
"""
import argparse, io, json, os, struct
import numpy as np
from PIL import Image
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import remesh_glb as R
import compact_atlas as C


# ------------------------------------------------------------------ skinning ---
def quat_mat(q):
    x, y, z, w = q
    return np.array([
        [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def trs(t, r, s):
    m = np.eye(4)
    m[:3, :3] = quat_mat(r) * np.array(s)[None, :]
    m[:3, 3] = t
    return m



def ds_tile16(px):
    """8x8 texel tiles, each stored as four 4x4 blocks. Order is the open question - this variant is
    top-left, bottom-left, top-right, bottom-right."""
    h, w = px.shape[:2]
    blocks = []
    for ty in range(0, h, 8):
        for tx in range(0, w, 8):
            for dy, dx in ((0, 0), (4, 0), (0, 4), (4, 4)):
                blocks.append(px[ty + dy:ty + dy + 4, tx + dx:tx + dx + 4].reshape(-1, px.shape[2]))
    return np.concatenate(blocks).reshape(h, w, px.shape[2])


def pose_at(js, b, anim, t):
    """Joint matrices (world * inverse bind) at time t of `anim`."""
    base = {}
    for i, n in enumerate(js["nodes"]):
        if "matrix" in n:
            base[i] = np.array(n["matrix"], np.float64).reshape(4, 4).T
        else:
            base[i] = trs(n.get("translation", [0, 0, 0]), n.get("rotation", [0, 0, 0, 1]), n.get("scale", [1, 1, 1]))
    parent = {}
    for i, n in enumerate(js["nodes"]):
        for c in n.get("children", []):
            parent[c] = i
    local = {k: v.copy() for k, v in base.items()}
    for ch in anim["channels"]:
        sm = anim["samplers"][ch["sampler"]]
        ts = R.read_accessor(js, b, sm["input"]).astype(np.float64).ravel()
        vals = R.read_accessor(js, b, sm["output"]).astype(np.float64)
        k = int(np.clip(np.searchsorted(ts, t), 0, len(ts) - 1))
        node, path = ch["target"]["node"], ch["target"]["path"]
        if path == "translation":
            local[node][:3, 3] = vals[k]
        elif path == "rotation":
            local[node][:3, :3] = quat_mat(vals[k])
        elif path == "scale":
            local[node][:3, :3] = local[node][:3, :3] / np.linalg.norm(local[node][:3, :3], axis=0, keepdims=True) * vals[k]
    def world(i):
        m = local[i].copy()
        while i in parent:
            i = parent[i]
            m = local[i] @ m
        return m
    skin = js["skins"][0]
    ibm = R.read_accessor(js, b, skin["inverseBindMatrices"]).astype(np.float64).reshape(-1, 4, 4).transpose(0, 2, 1)
    return np.stack([world(j) @ ibm[k] for k, j in enumerate(skin["joints"])])


def skin_frames(js, b, times):
    """Return (n_frames, n_verts, 3) skinned positions for the mesh's own vertex set."""
    prim = js["meshes"][0]["primitives"][0]
    A = prim["attributes"]
    pos = R.read_accessor(js, b, A["POSITION"]).astype(np.float64)
    jts = R.read_accessor(js, b, A["JOINTS_0"]).astype(np.int64)
    wts = R.read_accessor(js, b, A["WEIGHTS_0"]).astype(np.float64)
    skin = js["skins"][0]
    joints = skin["joints"]
    ibm = R.read_accessor(js, b, skin["inverseBindMatrices"]).astype(np.float64).reshape(-1, 4, 4).transpose(0, 2, 1)
    parent = {}
    for i, n in enumerate(js["nodes"]):
        for c in n.get("children", []):
            parent[c] = i
    base = {}
    for i, n in enumerate(js["nodes"]):
        if "matrix" in n:
            base[i] = np.array(n["matrix"], np.float64).reshape(4, 4).T
        else:
            base[i] = trs(n.get("translation", [0, 0, 0]), n.get("rotation", [0, 0, 0, 1]), n.get("scale", [1, 1, 1]))
    anim = js["animations"][0]
    out = np.zeros((len(times), len(pos), 3), np.float32)
    for fi, t in enumerate(times):
        local = {k: v.copy() for k, v in base.items()}
        for ch in anim["channels"]:
            sm = anim["samplers"][ch["sampler"]]
            ts = R.read_accessor(js, b, sm["input"]).astype(np.float64).ravel()
            vals = R.read_accessor(js, b, sm["output"]).astype(np.float64)
            k = int(np.clip(np.searchsorted(ts, t), 0, len(ts) - 1))
            node = ch["target"]["node"]
            path = ch["target"]["path"]
            if path == "translation":
                local[node][:3, 3] = vals[k]
            elif path == "rotation":
                local[node][:3, :3] = quat_mat(vals[k])
            elif path == "scale":
                # a scale channel replaces only the scale part: rebuild TRS from the translation/rotation we have
                local[node][:3, :3] = local[node][:3, :3] / np.linalg.norm(local[node][:3, :3], axis=0, keepdims=True) * vals[k]
        def world(i):
            m = local[i].copy()
            while i in parent:
                i = parent[i]
                m = local[i] @ m
            return m
        jm = np.stack([world(j) @ ibm[k] for k, j in enumerate(joints)])
        acc = np.zeros_like(pos)
        for c in range(4):
            m = jm[jts[:, c]]
            p = np.einsum("nij,nj->ni", m[:, :3, :3], pos) + m[:, :3, 3]
            acc += p * wts[:, c:c + 1]
        out[fi] = acc
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("inp"); ap.add_argument("out")
    ap.add_argument("--clip", default="Walking")
    ap.add_argument("--frames", type=int, default=16)
    ap.add_argument("--tex", type=int, default=64)
    ap.add_argument("--tol", type=int, default=14)
    ap.add_argument("--head-y", type=float, default=1.30, help="triangles entirely above this keep the texture (the face); everything else is vertex colour")
    ap.add_argument("--name", default="mario")
    ap.add_argument("--atlas", default="", help="write the detail atlas here (PNG) for inspection")
    ap.add_argument("--source", default="", help="unused in all-textured mode")
    args = ap.parse_args()

    js, b = R.read_glb(args.inp)
    prim = js["meshes"][0]["primitives"][0]; A = prim["attributes"]
    pos = R.read_accessor(js, b, A["POSITION"]).astype(np.float32)
    uv = R.read_accessor(js, b, A["TEXCOORD_0"]).astype(np.float32)
    idx = R.read_accessor(js, b, prim["indices"]).astype(np.int64).reshape(-1, 3)
    mat = js["materials"][prim["material"]]
    ti = mat["pbrMetallicRoughness"]["baseColorTexture"]
    im = js["images"][js["textures"][ti["index"]]["source"]]
    bv = js["bufferViews"][im["bufferView"]]
    tex_img = Image.open(io.BytesIO(b[bv.get("byteOffset", 0):bv.get("byteOffset", 0) + bv["byteLength"]])).convert("RGB")
    tex = np.asarray(tex_img).astype(np.float32)

    # --- weld positions (vertex colours do not need UV splits)
    key = np.round(pos * 4096).astype(np.int64)
    uniq, inv = np.unique(key, axis=0, return_inverse=True)
    nv = len(uniq)
    wpos = np.zeros((nv, 3), np.float64); cnt = np.zeros(nv)
    np.add.at(wpos, inv, pos); np.add.at(cnt, inv, 1)
    wpos = (wpos / cnt[:, None]).astype(np.float32)
    faces = inv[idx]
    print(f"welded: {len(pos)} -> {nv} vertices, {len(faces)} triangles")

    # --- per-vertex colour from the texture
    h, wid = tex.shape[:2]
    px = np.clip((uv[:, 0] % 1.0) * (wid - 1), 0, wid - 1).astype(int)
    py = np.clip((uv[:, 1] % 1.0) * (h - 1), 0, h - 1).astype(int)
    vcol_orig = tex[py, px].astype(np.float32)
    vcol = np.zeros((nv, 3), np.float32); vc = np.zeros(nv)
    np.add.at(vcol, inv, vcol_orig); np.add.at(vc, inv, 1)
    vcol = (vcol / np.maximum(vc, 1)[:, None])

    # --- which triangles need the texture at all
    # Which triangles keep the texture? NOT by colour spread: on a 390-triangle model every triangle is large enough
    # to span a gradient (median spread 60/255), so that test marks 2/3 of the body. The texture is only needed where
    # the eyes and mouth live - the head - and the rest is per-vertex colour.
    textured = np.ones(len(faces), bool)      # all-textured mode: the packed atlas is the model's own texture
    print(f"all {len(faces)} triangles textured from the model's own atlas")

    T = args.tex
    atlas = np.asarray(Image.fromarray(np.clip(tex, 0, 255).astype(np.uint8)).resize((T, T), Image.LANCZOS)).astype(np.float32)
    # Bleed: the unused parts of an atlas are black, and the DS's texture filter samples them at minification, which
    # drags every colour toward black. Grow the real texels outward so any sample lands on a sensible colour.
    valid = atlas.max(2) > 8
    for _ in range(8):
        grown = valid.copy()
        shade = atlas.copy()
        for dy, dx in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            ys = slice(max(0, dy), atlas.shape[0] + min(0, dy))
            xs = slice(max(0, dx), atlas.shape[1] + min(0, dx))
            ys2 = slice(max(0, -dy), atlas.shape[0] + min(0, -dy))
            xs2 = slice(max(0, -dx), atlas.shape[1] + min(0, -dx))
            take = ~valid[ys, xs] & valid[ys2, xs2]
            shade[ys, xs][take] = atlas[ys2, xs2][take]
            grown[ys, xs] |= valid[ys2, xs2]
        atlas = shade
        valid = grown
    print("atlas bled:", int((~valid).sum()), "texels still empty")

    uv_new = uv.copy()
    eye_quads = []
    eye_frames = np.zeros((args.frames, 0, 3), np.float32)
    anim = next((a for a in js["animations"] if a["name"] == args.clip), js["animations"][0])
    smp = anim["samplers"][0]
    ts = R.read_accessor(js, b, smp["input"]).astype(np.float64).ravel()
    t0, t1 = float(ts[0]), float(ts[-1])
    times = [t0 + (t1 - t0) * i / args.frames for i in range(args.frames)]

    # --- bake the clip
    frames = skin_frames({**js, "animations": [anim]}, b, times)
    # welded positions per frame (skip the clip's horizontal root motion so the character walks on the spot)
    wf = np.zeros((args.frames, nv, 3), np.float32)
    wc = np.zeros(nv); np.add.at(wc, inv, 1)
    for f in range(args.frames):
        np.add.at(wf[f], inv, frames[f]); wf[f] /= wc[:, None]
    sx = wf[:, :, 0].mean(1); sz = wf[:, :, 2].mean(1)
    wf[:, :, 0] -= sx[:, None]                                      # centre each frame (walking on the spot)
    wf[:, :, 2] -= sz[:, None]
    for fi in range(args.frames):
        eye_frames[fi, :, 0] -= sx[fi]
        eye_frames[fi, :, 2] -= sz[fi]
    print(f"baked {args.frames} frames of '{anim['name']}' ({t1 - t0:.2f} s)")

    # --- write C
    def rgb15(c):
        r = int(np.clip(c[0], 0, 255)) >> 3; g = int(np.clip(c[1], 0, 255)) >> 3; b2 = int(np.clip(c[2], 0, 255)) >> 3
        return r | (g << 5) | (b2 << 10)

    name = args.name
    with open(args.out, "w") as f:
        f.write(f"#include <nds.h>\n/* baked from {os.path.basename(args.inp)} - clip '{anim['name']}', {args.frames} frames */\n")
        f.write(f"const int {name}_NVERT = {nv};\n")
        f.write(f"const int {name}_NFRAME = {args.frames};\n")
        f.write(f"const int {name}_NTEX = {int(textured.sum())};\n")
        f.write(f"const int {name}_NTRI = {int((~textured).sum())};\n")
        f.write(f"const s16 {name}_frames[{args.frames}][{nv}][3] = {{\n")
        for fr in range(args.frames):
            f.write(" {" + ",".join("{" + ",".join(str(int(round(v * 4096))) for v in wf[fr][i]) + "}" for i in range(nv)) + "},\n")
        f.write("};\n")
        f.write(f"const u16 {name}_vcol[{nv}] = {{\n ")
        f.write(",".join(str(rgb15(vcol[i])) for i in range(nv)))
        f.write("\n};\n")
        # flat triangles (vertex colour only) and textured ones (with their UVs)
        ft = [t for t in range(len(faces)) if not textured[t]]
        f.write(f"const u16 {name}_tri[{len(ft)}][3] = {{\n ")
        f.write(",".join("{" + ",".join(str(int(v)) for v in faces[t]) + "}" for t in ft))
        f.write("\n};\n")
        tt = [t for t in range(len(faces)) if textured[t]]
        f.write(f"const u16 {name}_ttri[{len(tt)}][3] = {{\n ")
        f.write(",".join("{" + ",".join(str(int(v)) for v in faces[t]) + "}" for t in tt))
        f.write("\n};\n")
        f.write(f"const s16 {name}_tuv[{len(tt)}][6] = {{\n ")
        f.write(",".join("{" + ",".join(str(int(round(c * 4096))) for v in idx[t] for c in uv_new[v]) + "}" for t in tt))
        f.write("\n};\n")
        # atlas as RGB15
        f.write(f"const u16 {name}_tex[{T}][{T}] = {{\n")
        atlas_t = atlas
        for y in range(T):
            f.write(" {" + ",".join(str(rgb15(atlas_t[y, x]) | 0x8000) for x in range(T)) + "},\n")
        f.write("};\n")
        f.write(f"const int {name}_texsize = {T};\n")
        nq = len(eye_quads)
        f.write(f"const int {name}_NEYEQ = {nq};\n")
        f.write(f"const s16 {name}_eyes[{args.frames}][{max(nq,1)*4}][3] = {{\n")
        for fr in range(args.frames):
            f.write(" {" + ",".join("{" + ",".join(str(int(round(v * 4096))) for v in eye_frames[fr][i]) + "}"
                                    for i in range(nq * 4)) + "},\n")
        f.write("};\n")
        f.write(f"const s16 {name}_eyequad[2][4][2] = {{\n")
        for qi, (corners, jj, u0, u1) in enumerate(eye_quads):
            f.write(" {" + ",".join(f"{{{int(round(u * 4096))},{int(round(v * 4096))}}}" for u, v in
                                    ((u0, 0.02), (u1, 0.02), (u1, 0.98), (u0, 0.98))) + "},\n")
        f.write("};\n")
        f.write(f"const u16 {name}_eyetex[16][64] = {{\n")
        for y in range(16):
            f.write(" {" + ",".join("0" for x in range(64)) + "},\n")
        f.write("};\n")
    # header
    base = args.out.rsplit(".", 1)[0]
    with open(base + ".h", "w") as f:
        f.write(f"#ifndef {name.upper()}_DS_H\n#define {name.upper()}_DS_H\n")
        f.write(f"extern const int {name}_NVERT, {name}_NFRAME, {name}_NTEX, {name}_NTRI;\n")
        f.write(f"extern const int {name}_texsize;\n")
        f.write(f"extern const s16 {name}_frames[][{nv}][3];\n")
        f.write(f"extern const u16 {name}_vcol[];\n")
        f.write(f"extern const u16 {name}_tri[][3];\n")
        f.write(f"extern const u16 {name}_ttri[][3];\n")
        f.write(f"extern const s16 {name}_tuv[][6];\n")
        f.write(f"extern const u16 {name}_tex[][{T}];\n")
        f.write(f"extern const int {name}_NEYEQ;\n")
        f.write(f"extern const s16 {name}_eyes[][8][3];\n")
        f.write(f"extern const s16 {name}_eyequad[2][4][2];\n")
        f.write(f"extern const u16 {name}_eyetex[16][64];\n")
        f.write("#endif\n")
    print(f"wrote {args.out} ({os.path.getsize(args.out)/1024:.0f} KB) and {base}.h")


if __name__ == "__main__":
    main()
