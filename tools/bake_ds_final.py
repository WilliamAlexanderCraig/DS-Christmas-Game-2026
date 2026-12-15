#!/usr/bin/env python3
"""bake_ds_final.py - turn the unwrapped character into the data the DS draws.

Inputs : the manifold low-poly GLB (skinned, with clips), unwrap_ds.py's <layout>.json (per-triangle corner UVs in
         texels + one atlas PNG per part), and which clip to bake.
Outputs: <out>.c / <out>.h with
           frames   [F][V][3] s16   skinned vertex positions, 1.0 = 4096 (the DS has no skinning; this is the clip)
           tri_N    [n][3]    s16   vertex indices of part N's triangles
           tuv_N    [n][6]    s16   corner texture coordinates in the DS's format: TEXELS * 16 (t16 = 12.4 fixed)
           tex_N    [T*T]     u16   RGB15 | 0x8000, plain row-major (verified on the emulator: tiled data scrambles)

    bake_ds_final.py MODEL.glb LAYOUT.json OUT.c --clip Walking --frames 16
"""
import argparse, json, os, sys
import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import remesh_glb as R
import unwrap_ds as U
from bake_ds_split import skin_frames


def rgb15(c):
    return ((int(np.clip(c[0], 0, 255)) >> 3) | ((int(np.clip(c[1], 0, 255)) >> 3) << 5) |
            ((int(np.clip(c[2], 0, 255)) >> 3) << 10) | 0x8000)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("model"); ap.add_argument("layout"); ap.add_argument("out")
    ap.add_argument("--clip", default="Walking")
    ap.add_argument("--frames", type=int, default=16)
    ap.add_argument("--name", default="mario")
    args = ap.parse_args()
    name = args.name

    js, b = R.read_glb(args.model)
    pos, _, idx, _ = U.load_mesh(args.model)
    P, F, first = U.weld(pos, idx)
    lay = json.load(open(args.layout))
    nv = len(P)

    anim = next((a for a in js["animations"] if a["name"] == args.clip), js["animations"][0])
    ts = R.read_accessor(js, b, anim["samplers"][0]["input"]).astype(np.float64).ravel()
    t0, t1 = float(ts[0]), float(ts[-1])
    times = [t0 + (t1 - t0) * i / args.frames for i in range(args.frames)]
    skinned = skin_frames(js, b, anim, times)                    # [frames, file vertices, 3]
    wf = skinned[:, first, :]                                    # welded order (np.unique sorts - go through `first`)
    wf = wf - np.stack([wf[:, :, 0].mean(1), np.zeros(args.frames), wf[:, :, 2].mean(1)], 1)[:, None, :]
    assert np.abs(wf).max() * 4096 < 32767, "positions overflow s16"
    print(f"baked {args.frames} frames of '{anim['name']}' ({t1 - t0:.2f} s), "
          f"y range {wf[:, :, 1].min():.2f}..{wf[:, :, 1].max():.2f}")

    with open(args.out, "w") as f:
        f.write(f"#include <nds.h>\n/* {os.path.basename(args.model)}: {len(F)} triangles, {nv} vertices, "
                f"{len(lay['parts'])} textures; clip '{anim['name']}' x{args.frames} */\n")
        f.write(f"const int {name}_NVERT = {nv};\nconst int {name}_NFRAME = {args.frames};\n")
        f.write(f"const s16 {name}_frames[{args.frames}][{nv}][3] = {{\n")
        for fr in range(args.frames):
            f.write(" {" + ",".join("{" + ",".join(str(int(round(v * 4096))) for v in wf[fr][i]) + "}" for i in range(nv)) + "},\n")
        f.write("};\n")
        total_tris = 0
        for g, part in enumerate(lay["parts"]):
            T = lay["sizes"][g]
            tris = np.array(part["tris"], np.int64)
            uvp = np.array(part["uv"], np.float64)                  # [n,3,2] texels
            assert uvp.min() >= -1e-3 and uvp.max() <= T + 1e-3, f"part {g} UV outside its {T}x{T} atlas"
            t16 = np.clip(np.round(uvp * 16), 0, T * 16)            # TEXELS * 16, not uv * 4096
            total_tris += len(tris)
            f.write(f"const int {name}_N{g} = {len(tris)};\nconst int {name}_TEX{g} = {T};\n")
            f.write(f"const s16 {name}_tri{g}[{len(tris)}][3] = {{\n ")
            f.write(",".join("{" + ",".join(str(int(v)) for v in F[t]) + "}" for t in tris))
            f.write("\n};\n")
            f.write(f"const s16 {name}_tuv{g}[{len(tris)}][6] = {{\n ")
            f.write(",".join("{" + ",".join(str(int(v)) for v in t16[k].reshape(-1)) + "}" for k in range(len(tris))))
            f.write("\n};\n")
            img = np.asarray(Image.open(part["atlas"]).convert("RGB"))
            assert img.shape[0] == T and img.shape[1] == T, f"atlas {part['atlas']} is {img.shape}, wanted {T}x{T}"
            f.write(f"const u16 {name}_tex{g}[{T * T}] = {{\n")
            for y in range(T):
                f.write(" " + ",".join(str(rgb15(img[y, x])) for x in range(T)) + ",\n")
            f.write("};\n")
        assert total_tris == len(F), f"{total_tris} textured triangles vs {len(F)} in the mesh"
    base = args.out.rsplit(".", 1)[0]
    with open(base + ".h", "w") as f:
        f.write(f"#ifndef {name.upper()}_DS_H\n#define {name.upper()}_DS_H\n#include <nds.h>\n")
        f.write(f"extern const int {name}_NVERT, {name}_NFRAME;\nextern const s16 {name}_frames[][{nv}][3];\n")
        for g in range(len(lay["parts"])):
            f.write(f"extern const int {name}_N{g}, {name}_TEX{g};\n")
            f.write(f"extern const s16 {name}_tri{g}[][3];\nextern const s16 {name}_tuv{g}[][6];\n")
            f.write(f"extern const u16 {name}_tex{g}[];\n")
        f.write("#endif\n")
    print(f"wrote {args.out} ({os.path.getsize(args.out)/1024:.0f} KB) + {base}.h; "
          f"texture memory {sum(s * s * 2 for s in lay['sizes'])/1024:.0f} KB")


if __name__ == "__main__":
    main()
