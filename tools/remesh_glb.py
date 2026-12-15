#!/usr/bin/env python3
"""remesh_glb.py - shrink a rigged, animated character to a low-poly target (DS class): fewer triangles, a small
base-colour texture, the same skeleton and clips, and UVs that still point at the right texels.

    remesh_glb.py IN.glb OUT.glb --tris 390 --tex 128 [--head 1.28] [--preview DIR]

Pipeline (a Meshy-style export has a UV corner per triangle, so a plain quadric simplify either stops far short of
the target or tears the surface):
  1. VERTEX CLUSTERING on a 3D grid welds that seam-split soup into one connected surface. The grid is smaller above
     --head (the head), so the triangles go where the player looks; --head 0 turns that off.
  2. QUADRIC SIMPLIFY of the welded surface to the triangle target (fast-simplification).
  3. UV + SKIN TRANSFER per triangle: each new triangle picks ONE original triangle near its centroid and each corner
     is projected onto that triangle (clamped barycentrics). One source triangle per new triangle means the corners
     can never land on different sides of a UV seam - the bug that scrambled earlier attempts - while the mapping
     stays smooth inside the patch.
  4. Weld corners at the same vertex with nearly the same UV, so a seam still splits the vertex where it must.
Normal and metallic-roughness maps are dropped: a DS has no normal mapping here, so they would only cost memory.
Every animation channel is kept.
"""
import argparse, json, io, os, struct
import numpy as np
from PIL import Image

COMP = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}
NCOMP = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
GLB_MAGIC = 0x46546C67


# ------------------------------------------------------------------ glTF ---
def read_glb(path):
    d = open(path, "rb").read()
    magic, ver, total = struct.unpack_from("<III", d, 0)
    assert magic == GLB_MAGIC, "not a GLB"
    off, js, bins = 12, None, b""
    while off < len(d):
        ln, ty = struct.unpack_from("<II", d, off)
        chunk = d[off + 8: off + 8 + ln]
        if ty == 0x4E4F534A:
            js = json.loads(chunk)
        elif ty == 0x004E4942:
            bins = chunk
        off += 8 + ln
        while off % 4:
            off += 1
    return js, bins


def read_accessor(js, b, i):
    a = js["accessors"][i]
    bv = js["bufferViews"][a["bufferView"]]
    base = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
    n, nc = a["count"], NCOMP[a["type"]]
    dt = np.dtype(COMP[a["componentType"]])
    stride = bv.get("byteStride") or nc * dt.itemsize
    if stride == nc * dt.itemsize:
        arr = np.frombuffer(b, dtype=dt, count=n * nc, offset=base).reshape(n, nc).copy()
    else:
        raw = np.frombuffer(b, dtype=np.uint8, count=stride * n, offset=base).reshape(n, stride)
        arr = np.zeros((n, nc), dtype=dt)
        for k in range(nc):
            arr[:, k] = raw[:, k * dt.itemsize:(k + 1) * dt.itemsize].copy().view(dt).ravel()
    if a.get("normalized") and dt.kind in "iu":
        div = {5120: 127.0, 5121: 255.0, 5122: 32767.0, 5123: 65535.0}[a["componentType"]]
        return np.maximum(arr.astype(np.float32) / div, -1.0)
    return arr


class Builder:
    def __init__(self):
        self.buf = bytearray()
        self.views, self.accessors = [], []

    def view(self, data, target=None):
        while len(self.buf) % 4:
            self.buf.append(0)
        off = len(self.buf)
        self.buf.extend(data)
        v = {"buffer": 0, "byteOffset": off, "byteLength": len(data)}
        if target is not None:
            v["target"] = target
        self.views.append(v)
        return len(self.views) - 1

    def acc(self, arr, typ, comp, target=None, minmax=False, copy_meta=None):
        arr = np.ascontiguousarray(arr)
        a = {"bufferView": self.view(arr.tobytes(), target), "componentType": comp,
             "count": int(arr.shape[0]), "type": typ}
        if copy_meta:
            for k in ("normalized", "min", "max", "name"):
                if k in copy_meta:
                    a[k] = copy_meta[k]
        if minmax:
            a["min"] = [float(x) for x in np.min(arr, axis=0)]
            a["max"] = [float(x) for x in np.max(arr, axis=0)]
        self.accessors.append(a)
        return len(self.accessors) - 1


# ------------------------------------------------------- geometry helpers ---
def closest_bary(p, a, b, c):
    """Closest point on each triangle (a,b,c of shape (M,3)); clamped barycentrics and distances ALIGNED with the
    whole triangle list (mixing a filtered subset with the full list picked wrong triangles and scrambled the UVs)."""
    ab, ac, ap = b - a, c - a, p - a
    d1 = np.einsum("ij,ij->i", ab, ap); d2 = np.einsum("ij,ij->i", ac, ap)
    d3 = np.einsum("ij,ij->i", ab, p - b); d4 = np.einsum("ij,ij->i", ac, p - b)
    d5 = np.einsum("ij,ij->i", ab, p - c); d6 = np.einsum("ij,ij->i", ac, p - c)
    va = d3 * d6 - d5 * d4; vb = d5 * d2 - d1 * d6; vc = d1 * d4 - d3 * d2
    den = va + vb + vc
    den[den == 0] = 1e-12
    u, v, w = va / den, vb / den, vc / den
    q = a * u[:, None] + b * v[:, None] + c * w[:, None]
    dist = np.einsum("ij,ij->i", q - p, q - p)
    out = np.nonzero((u < 0) | (v < 0) | (w < 0))[0]
    if len(out):
        A, B, C = a[out], b[out], c[out]
        AB, AC, BC = B - A, C - A, C - B
        t1 = np.clip(np.einsum("ij,ij->i", p - A, AB) / np.maximum(np.einsum("ij,ij->i", AB, AB), 1e-12), 0, 1)
        t2 = np.clip(np.einsum("ij,ij->i", p - A, AC) / np.maximum(np.einsum("ij,ij->i", AC, AC), 1e-12), 0, 1)
        t3 = np.clip(np.einsum("ij,ij->i", p - B, BC) / np.maximum(np.einsum("ij,ij->i", BC, BC), 1e-12), 0, 1)
        P1, P2, P3 = A + AB * t1[:, None], A + AC * t2[:, None], B + BC * t3[:, None]
        cand = np.stack([P1, P2, P3], 1)
        pick = np.argmin(np.linalg.norm(cand - p, axis=2), 1)
        uu = np.zeros(len(out)); vv = np.zeros(len(out)); ww = np.zeros(len(out))
        s0 = pick == 0; uu[s0] = 1 - t1[s0]; vv[s0] = t1[s0]
        s1 = pick == 1; uu[s1] = 1 - t2[s1]; ww[s1] = t2[s1]
        s2 = pick == 2; vv[s2] = 1 - t3[s2]; ww[s2] = t3[s2]
        u[out], v[out], w[out] = uu, vv, ww
        qq = A * uu[:, None] + B * vv[:, None] + C * ww[:, None]
        dist[out] = np.einsum("ij,ij->i", qq - p, qq - p)
    return u, v, w, dist


def uv_islands(idx, uv):
    """UV islands: union-find over triangles that share an edge whose UVs match at both ends. Two surfaces that touch in
    3D but live on different islands (hair over a leg) are never merged, which is what stops hair texels landing on the
    trousers when a cluster cell happens to contain both."""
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
    uniq, comp = np.unique(lab, return_inverse=True)
    return comp


def cluster(pos, faces, hfun, vis=None):
    """Grid clustering: one new vertex per occupied cell (mean of its members), faces re-indexed and cleaned."""
    h = hfun(pos)
    cell = np.floor(pos / h[:, None]).astype(np.int64)
    if vis is None:
        key = cell
    else:
        key = np.concatenate([cell, vis[:, None]], 1)
    uniq, inv = np.unique(key, axis=0, return_inverse=True)
    n = len(uniq)
    newp = np.zeros((n, 3)); cnt = np.zeros(n)
    np.add.at(newp, inv, pos); np.add.at(cnt, inv, 1)
    newp = (newp / cnt[:, None]).astype(np.float32)
    isl = uniq[:, 3] if vis is not None else np.zeros(n, np.int64)
    f = inv[faces]
    keep = (f[:, 0] != f[:, 1]) & (f[:, 1] != f[:, 2]) & (f[:, 0] != f[:, 2])
    f = np.sort(f[keep], 1)
    return newp, np.unique(f, axis=0), isl


# ------------------------------------------------------------------ render ---
def render(pos, uv, tris, tex, size=300, yaw=0.6, pitch=0.25, bg=(28, 32, 40)):
    c, s = np.cos(yaw), np.sin(yaw)
    R0 = np.array([[c, 0, -s], [0, 1, 0], [s, 0, c]])
    c2, s2 = np.cos(pitch), np.sin(pitch)
    R1 = np.array([[1, 0, 0], [0, c2, s2], [0, -s2, c2]])
    p = (pos - pos.mean(0)) @ R0.T @ R1.T
    scale = size * 0.42 / max(np.abs(p[:, :2]).max(), 1e-6) * 1.25
    xy = np.stack([p[:, 0] * scale + size / 2, size / 2 - p[:, 1] * scale], 1)
    img = np.zeros((size, size, 3), np.float32); img[:] = np.array(bg, np.float32) / 255.0
    zb = np.full((size, size), 1e9, np.float32)
    tw, th = tex.size
    tarr = np.asarray(tex, np.float32) / 255.0
    P, Z, T = xy[tris], p[tris][:, :, 2], uv[tris]
    for i in range(len(tris)):
        x0 = max(int(P[i, :, 0].min()), 0); x1 = min(int(P[i, :, 0].max()) + 1, size - 1)
        y0 = max(int(P[i, :, 1].min()), 0); y1 = min(int(P[i, :, 1].max()) + 1, size - 1)
        if x1 < x0 or y1 < y0:
            continue
        gx, gy = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
        ax, ay = P[i, 0]; bx, by = P[i, 1]; cx2, cy2 = P[i, 2]
        den = (by - cy2) * (ax - cx2) + (cx2 - bx) * (ay - cy2)
        if abs(den) < 1e-9:
            continue
        l1 = ((by - cy2) * (gx - cx2) + (cx2 - bx) * (gy - cy2)) / den
        l2 = ((cy2 - ay) * (gx - cx2) + (ax - cx2) * (gy - cy2)) / den
        l3 = 1 - l1 - l2
        m = (l1 >= 0) & (l2 >= 0) & (l3 >= 0)
        if not m.any():
            continue
        zz = l1 * Z[i, 0] + l2 * Z[i, 1] + l3 * Z[i, 2]
        sub = zb[y0:y1 + 1, x0:x1 + 1]
        upd = m & (zz < sub)
        if not upd.any():
            continue
        u = (l1 * T[i, 0, 0] + l2 * T[i, 1, 0] + l3 * T[i, 2, 0])[upd]
        v = (l1 * T[i, 0, 1] + l2 * T[i, 1, 1] + l3 * T[i, 2, 1])[upd]
        tx = np.clip((u % 1.0) * (tw - 1), 0, tw - 1).astype(int)
        ty = np.clip((v % 1.0) * (th - 1), 0, th - 1).astype(int)
        sub[upd] = zz[upd]
        img[y0:y1 + 1, x0:x1 + 1][upd] = tarr[ty, tx]
    return Image.fromarray((np.clip(img, 0, 1) * 255).astype(np.uint8))


# -------------------------------------------------------------------- main ---
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("inp"); ap.add_argument("out")
    ap.add_argument("--tris", type=int, default=390)
    ap.add_argument("--tex", type=int, default=128)
    ap.add_argument("--grid", type=float, default=0.05)
    ap.add_argument("--head", type=float, default=1.28, help="y above which the cells shrink; 0 = uniform")
    ap.add_argument("--head-scale", type=float, default=0.5)
    ap.add_argument("--uvq", type=int, default=1024)
    ap.add_argument("--islands", action="store_true", help="keep UV islands apart while clustering (safer colours, more triangles)")
    ap.add_argument("--preview", default="")
    args = ap.parse_args()

    js, bin0 = read_glb(args.inp)
    prim = js["meshes"][0]["primitives"][0]; A = prim["attributes"]
    pos = read_accessor(js, bin0, A["POSITION"]).astype(np.float32)
    uv = read_accessor(js, bin0, A["TEXCOORD_0"]).astype(np.float32)
    jts = read_accessor(js, bin0, A["JOINTS_0"]).astype(np.uint16)
    wts = read_accessor(js, bin0, A["WEIGHTS_0"]).astype(np.float32)
    idx = read_accessor(js, bin0, prim["indices"]).astype(np.int64).reshape(-1, 3)
    print(f"source: {len(pos)} verts, {len(idx)} tris, {len(js['skins'][0]['joints'])} joints, {len(js.get('animations', []))} clips")

    mat = js["materials"][prim.get("material", 0)]
    ti = mat.get("pbrMetallicRoughness", {}).get("baseColorTexture")
    if not ti:
        raise SystemExit("material 0 has no baseColorTexture")
    im = js["images"][js["textures"][ti["index"]]["source"]]
    bv = js["bufferViews"][im["bufferView"]]
    raw = bin0[bv.get("byteOffset", 0):bv.get("byteOffset", 0) + bv["byteLength"]]
    src = Image.open(io.BytesIO(raw)).convert("RGB")
    small = src.resize((args.tex, args.tex), Image.LANCZOS)
    png = io.BytesIO(); small.save(png, format="PNG", optimize=True)
    print(f"base colour {src.size[0]}x{src.size[1]} -> {args.tex}x{args.tex} ({len(png.getvalue())/1024:.1f} KB PNG)")

    import fast_simplification
    if args.islands:
        comp = uv_islands(idx, uv)
        vis = np.full(len(pos), -1, np.int64)
        for t in range(len(idx)):
            for v in idx[t]:
                if vis[v] < 0:
                    vis[v] = comp[t]
    else:
        comp = np.zeros(len(idx), np.int64)
        vis = None
    hf = (lambda p: np.where(p[:, 1] > args.head, args.grid * args.head_scale, args.grid).astype(np.float32)) \
        if args.head > 0 else (lambda p: np.full(len(p), args.grid, np.float32))
    vp, ff, isl = cluster(pos, idx, hf, vis)
    v2, f2 = fast_simplification.simplify(vp, ff.astype(np.int32), target_count=max(4, args.tris))
    v2 = np.asarray(v2, np.float32); f2 = np.asarray(f2, np.int64)
    # island of each new vertex: that of the nearest welded cluster centre (clusters are island-pure)
    d2 = ((v2[:, None, :] - vp[None, :, :]) ** 2).sum(-1)
    nvis = isl[np.argmin(d2, 1)]
    print(f"welded: {len(vp)} verts / {len(ff)} tris ({comp.max()+1} UV islands) -> simplified: {len(v2)} verts / {len(f2)} tris")

    tri, uvc, tri_w, tri_j = pos[idx], uv[idx], wts[idx], jts[idx]
    out_p, out_uv, out_j, out_w = [], [], [], []
    faces = np.zeros_like(f2)
    remap = {}
    same_isl = [np.nonzero(comp == i)[0] for i in range(int(comp.max()) + 1)]
    for t in range(len(f2)):
        cen = v2[f2[t]].mean(0)
        isl_t = nvis[f2[t, 0]]
        cand = same_isl[isl_t] if len(same_isl[isl_t]) else np.arange(len(tri))
        if len(cand) < 4:
            cand = np.arange(len(tri))
        T_c = tri[cand]
        gu, gv, gw, gd = closest_bary(cen, T_c[:, 0], T_c[:, 1], T_c[:, 2])
        li = int(np.argmin(gd))
        j = int(cand[li])
        T, TUV, TW, TJ = tri[j], uvc[j], tri_w[j], tri_j[j]
        wv = np.array([gu[li], gv[li], gw[li]], np.float32)
        wsum = wv @ TW
        s = wsum.sum()
        wc = (wsum / s if s > 1e-8 else np.array([1, 0, 0, 0], np.float32))
        order = np.argsort(-wc)
        wc = wc[order]
        jc = (wv @ TJ.astype(np.float32))[order].astype(np.uint16)
        for k in range(3):
            q = v2[f2[t, k]]
            uu, vv, ww, _ = closest_bary(q, T[0:1], T[1:2], T[2:3])
            bb = np.array([uu[0], vv[0], ww[0]], np.float32)
            cuv = bb @ TUV
            key = (int(f2[t, k]), int(round(cuv[0] * args.uvq)), int(round(cuv[1] * args.uvq)))
            r = remap.get(key)
            if r is None:
                r = len(out_p); remap[key] = r
                out_p.append(v2[f2[t, k]]); out_uv.append(cuv)
                out_j.append(jc); out_w.append(wc)
            faces[t, k] = r
    out_pos = np.array(out_p, np.float32); out_uv = np.array(out_uv, np.float32)
    out_j = np.array(out_j, np.uint16); out_w = np.array(out_w, np.float32)

    fn = np.cross(out_pos[faces[:, 1]] - out_pos[faces[:, 0]], out_pos[faces[:, 2]] - out_pos[faces[:, 0]])
    vn = np.zeros_like(out_pos)
    for k in range(3):
        np.add.at(vn, faces[:, k], fn)
    ln = np.linalg.norm(vn, axis=1, keepdims=True); ln[ln == 0] = 1
    vn = (vn / ln).astype(np.float32)
    print(f"mesh written: {len(out_pos)} verts, {len(faces)} tris")

    B = Builder()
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
        arr = read_accessor(js, bin0, old)
        if len(arr.shape) == 1:
            arr = arr.reshape(-1, 1)
        used[old] = B.acc(arr, a["type"], a["componentType"], copy_meta=a)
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
        f.write(struct.pack("<III", GLB_MAGIC, 2, 12 + 8 + len(jb) + 8 + len(bb)))
        f.write(struct.pack("<II", len(jb), 0x4E4F534A)); f.write(jb)
        f.write(struct.pack("<II", len(bb), 0x004E4942)); f.write(bb)
    print(f"wrote {args.out}: {os.path.getsize(args.out)/1024:.0f} KB (from {os.path.getsize(args.inp)/1024/1024:.1f} MB)")

    if args.preview:
        os.makedirs(args.preview, exist_ok=True)
        for tag, P, U, F in (("before", pos, uv, idx), ("after", out_pos, out_uv, faces)):
            shots = [render(P, U, F, small if tag == "after" else src, size=260, yaw=y, pitch=0.12)
                     for y in (0.35, 2.6, 3.3, 4.4)]
            sheet = Image.new("RGB", (260 * len(shots), 260))
            for k, s in enumerate(shots):
                sheet.paste(s, (260 * k, 0))
            sheet.save(os.path.join(args.preview, f"{tag}.png"))
        print("previews ->", args.preview)


if __name__ == "__main__":
    main()
