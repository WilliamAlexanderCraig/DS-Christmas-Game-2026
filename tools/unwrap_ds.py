#!/usr/bin/env python3
"""unwrap_ds.py - properly unwrap the low-poly character into per-part atlases and bake the texture into them.

  1. split the triangles into parts (face / jacket / legs), each one its own atlas;
  2. unwrap each part with xatlas: it grows charts from connected, similarly-facing triangles, parameterises each
     chart (no flipped triangles, bounded stretch), and packs the charts into one T x T atlas;
  3. bake: every atlas texel is rasterised from the low-poly surface, mapped to the nearest ORIGINAL surface point
     whose normal agrees, and coloured from the original 4096^2 texture (3x3 supersampled);
  4. write <out>.json (per-triangle corner UVs, in texels) and the atlas PNGs, then check the result:
     UV overlap, flipped triangles, stretch, chart counts, atlas fill, and a render vs the original model.

    unwrap_ds.py LOWPOLY.glb --source ORIGINAL.glb --out shots/uw [--size0 64 --size1 128 --size2 64]
"""
import argparse, io, json, os, sys
import numpy as np
import xatlas
from PIL import Image, ImageDraw
from scipy.spatial import cKDTree

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import remesh_glb as R

NAMES = ["face", "jacket", "legs"]
NAMES_BY_T = {}


# ------------------------------------------------------------------ mesh i/o ---
def load_mesh(path):
    js, b = R.read_glb(path)
    pr = js["meshes"][0]["primitives"][0]
    A = pr["attributes"]
    pos = R.read_accessor(js, b, A["POSITION"]).astype(np.float32)
    uv = R.read_accessor(js, b, A["TEXCOORD_0"]).astype(np.float32)
    idx = R.read_accessor(js, b, pr["indices"]).astype(np.int64).reshape(-1, 3)
    im = js["images"][js["textures"][js["materials"][pr["material"]]["pbrMetallicRoughness"]["baseColorTexture"]["index"]]["source"]]
    bv = js["bufferViews"][im["bufferView"]]
    img = Image.open(io.BytesIO(b[bv.get("byteOffset", 0):bv.get("byteOffset", 0) + bv["byteLength"]])).convert("RGB")
    return pos, uv, idx, img


def weld(pos, idx):
    """Weld coincident vertices. Returns (positions, faces, first) where first[i] is a file-order vertex that welded
    vertex i came from - np.unique SORTS, so welded order is NOT file order; anything per-vertex (skin) must go
    through `first`."""
    key = np.round(pos * 4096).astype(np.int64)
    uniq, first, inv = np.unique(key, axis=0, return_index=True, return_inverse=True)
    wpos = np.zeros((len(uniq), 3)); cnt = np.zeros(len(uniq))
    np.add.at(wpos, inv, pos); np.add.at(cnt, inv, 1)
    return (wpos / cnt[:, None]).astype(np.float32), inv[idx], first


def tri_normals(P, F):
    n = np.cross(P[F[:, 1]] - P[F[:, 0]], P[F[:, 2]] - P[F[:, 0]])
    return n / (np.linalg.norm(n, axis=1, keepdims=True) + 1e-12)



# ------------------------------------------------------------------ repair ---
def edge_stats(F):
    edges = {}
    for t, f in enumerate(F):
        for a, b in ((f[0], f[1]), (f[1], f[2]), (f[2], f[0])):
            edges.setdefault((min(a, b), max(a, b)), []).append((t, a < b))
    cnt = np.array([len(v) for v in edges.values()])
    bad = sum(1 for v in edges.values() if len(v) == 2 and v[0][1] == v[1][1])
    return edges, dict(boundary=int((cnt == 1).sum()), manifold=int((cnt == 2).sum()),
                       nonmanifold=int((cnt > 2).sum()), inconsistent=int(bad))


def orient_outward(P, F, src, k=6, passes=8):
    """Make the winding agree with the ORIGINAL surface.

    A consistently wound mesh only needs ONE global decision (all faces out, or all in) - per-triangle votes on thin
    parts are noisy and break a good mesh (measured: they added 35 inconsistent edges to a clean one). Only a mesh
    that is actually inconsistent gets the per-triangle vote + neighbour settling."""
    F = F.copy()
    fn = tri_normals(P, F)
    cen = P[F].mean(1)
    d, j = src.tree.query(cen, k=k)
    score = (src.nrm[j] * fn[:, None, :]).sum(-1).mean(1)          # + : agrees with the original surface
    _, st = edge_stats(F)
    if st["inconsistent"] == 0:
        if score.mean() < 0:
            F = F[:, [0, 2, 1]]
            print(f"orient: mesh is consistently wound but inward (mean agreement {score.mean():+.2f}); flipped all")
        else:
            print(f"orient: mesh is consistently wound and outward (mean agreement {score.mean():+.2f}); untouched")
        return F
    flip = score < 0
    F[flip] = F[flip][:, [0, 2, 1]]
    print(f"orient: inconsistent winding ({st['inconsistent']} edges); flipped {int(flip.sum())} of {len(F)} from source normals")
    for it in range(passes):
        edges, st = edge_stats(F)
        votes = np.zeros(len(F))
        for v in edges.values():
            if len(v) == 2:
                (t1, d1), (t2, d2) = v
                if d1 == d2:
                    votes[t1] += 1; votes[t2] += 1
        cand = np.nonzero((votes >= 2) & (np.abs(score) < 0.35))[0]
        if len(cand) == 0:
            break
        F[cand] = F[cand][:, [0, 2, 1]]
        score[cand] = -score[cand]
    edges, st = edge_stats(F)
    n_in = int((((tri_normals(P, F) * src.nrm[src.tree.query(cen, k=1)[1]]).sum(1)) < 0).sum())
    print(f"after repair: {st}; faces still against the source normal: {n_in}")
    return F


# ------------------------------------------------------------------- parts ---
def load_skin(path):
    """Dominant joint name per vertex of the (unsplit) low-poly mesh."""
    js, b = R.read_glb(path)
    pr = js["meshes"][0]["primitives"][0]; A = pr["attributes"]
    jts = R.read_accessor(js, b, A["JOINTS_0"]).astype(np.int64)
    wts = R.read_accessor(js, b, A["WEIGHTS_0"]).astype(np.float64)
    names = [js["nodes"][j].get("name", f"node{j}").replace("mixamorig:", "") for j in js["skins"][0]["joints"]]
    dom = jts[np.arange(len(jts)), np.argmax(wts, 1)]
    return [names[j] for j in dom]



def smooth_labels(F, kind, min_comp=5, passes=4):
    """Clean the part labelling so no fragment is stranded: (1) a triangle with >=2 edge-neighbours in another part
    and <=1 in its own switches over; (2) any connected patch of one label smaller than `min_comp` triangles is
    absorbed by the neighbouring label it shares the most edges with. Without this, every ragged seam between parts
    leaves single-triangle charts."""
    kind = np.array(kind, np.int64)
    edges, _ = edge_stats(F)
    nbr = [[] for _ in range(len(F))]
    for v in edges.values():
        if len(v) == 2:
            nbr[v[0][0]].append(v[1][0]); nbr[v[1][0]].append(v[0][0])
    changed = 0
    for _ in range(passes):
        new = kind.copy()
        for t in range(len(F)):
            if not nbr[t]:
                continue
            labs = kind[nbr[t]]
            own = int((labs == kind[t]).sum())
            if own <= 1:
                best = max(set(labs.tolist()), key=lambda L: (labs == L).sum())
                if best != kind[t] and (labs == best).sum() >= 2:
                    new[t] = best
        changed += int((new != kind).sum())
        if (new == kind).all():
            break
        kind = new
    # absorb tiny patches
    for _ in range(6):
        seen = -np.ones(len(F), np.int64); comps = []
        for t in range(len(F)):
            if seen[t] >= 0:
                continue
            stack, members = [t], []
            seen[t] = len(comps)
            while stack:
                a = stack.pop(); members.append(a)
                for b in nbr[a]:
                    if seen[b] < 0 and kind[b] == kind[t]:
                        seen[b] = len(comps); stack.append(b)
            comps.append(members)
        small = [m for m in comps if len(m) < min_comp]
        if not small:
            break
        for m in small:
            votes = {}
            for a in m:
                for b in nbr[a]:
                    if kind[b] != kind[m[0]]:
                        votes[kind[b]] = votes.get(kind[b], 0) + 1
            if votes:
                L = max(votes, key=votes.get)
                for a in m:
                    kind[a] = L
                changed += len(m)
    return kind, changed

def split_parts(P, F, joint_of, src, face_y=1.22):
    """face = front of the head; jacket = torso and arms; rest = hair, hands, jeans, shoes.

    Height alone put the hair (which hangs down the back) into the jacket atlas, so use what each triangle IS:
    the dominant joint of its vertices plus, for the hair, the colour of the original surface under it."""
    HEAD = {"Head", "headfront", "HeadTop_End", "Neck"}
    TORSO = {"Spine", "Spine1", "Spine2", "LeftShoulder", "RightShoulder", "LeftArm", "RightArm", "LeftForeArm", "RightForeArm"}
    n = len(F)
    cen = P[F].mean(1)
    fnrm = tri_normals(P, F)
    d, j = src.tree.query(cen, k=1)
    # colour of the original under each triangle's centre -> is it hair brown?
    col, _, _ = src.lookup(cen, fnrm)
    hair = (col[:, 0] - col[:, 2] > 55) & (col[:, 0] < 205) & (col[:, 1] < 160)
    kind = np.empty(n, object)
    for t in range(n):
        js_ = [joint_of[v] for v in F[t]]
        head_votes = sum(x in HEAD for x in js_)
        torso_votes = sum(x in TORSO for x in js_)
        if head_votes >= 2 and not hair[t] and cen[t, 2] > -0.03 and cen[t, 1] > face_y:
            kind[t] = 0
        elif torso_votes >= 2 and not hair[t]:
            kind[t] = 1
        else:
            kind[t] = 2
    kind, moved = smooth_labels(F, kind.astype(np.int64))
    print(f"parts: smoothing moved {moved} triangle labels")
    return [np.nonzero(kind == i)[0] for i in range(3)], hair


# ------------------------------------------------------------------ unwrap ---
def unwrap_part(P, F, tris, T, cfg, padding=1):
    """xatlas one part with chart options `cfg`. Returns (uv_px [n,3,2] in texels of a T x T atlas, chart id per
    triangle, texels-per-unit achieved). Triangle order is preserved and proven."""
    used = np.unique(F[tris])
    remap = -np.ones(len(P), np.int64); remap[used] = np.arange(len(used))
    lp = P[used].astype(np.float32)
    lf = remap[F[tris]].astype(np.uint32)

    co = xatlas.ChartOptions()
    co.fix_winding = False
    co.max_cost = cfg["max_cost"]
    co.normal_seam_weight = cfg["normal_seam"]
    co.normal_deviation_weight = cfg["normal_dev"]
    co.roundness_weight = cfg.get("roundness", 0.01)
    co.straightness_weight = cfg.get("straightness", 6.0)
    co.texture_seam_weight = 0.0

    def generate(tpu):
        po = xatlas.PackOptions()
        po.resolution = 0
        po.texels_per_unit = float(tpu)
        po.padding = padding
        po.bilinear = True
        po.rotate_charts = True
        po.bruteForce = True
        po.blockAlign = False
        a = xatlas.Atlas()
        a.add_mesh(lp, lf)
        a.generate(co, po, False)
        return a

    # xatlas treats `resolution` as a hint only (asked for 64, got 78x79). Search for the largest uniform texel
    # density whose packed atlas still fits T x T, so every triangle keeps the same density and nothing is cropped.
    lo, hi = 8.0, 4000.0
    best = None
    for _ in range(18):
        mid = (lo * hi) ** 0.5
        a = generate(mid)
        if a.width <= T and a.height <= T:
            best, lo = (a, mid), mid
        else:
            hi = mid
        if hi / lo < 1.005:
            break
    if best is None:
        raise SystemExit(f"nothing fits in {T}x{T} even at 8 texels/unit")
    atlas, tpu = best
    vmap, ind, uvn = atlas.get_mesh(0)
    pw, ph = atlas.width, atlas.height
    # xatlas keeps the input triangle order; prove it instead of assuming it
    assert np.allclose(lp[vmap[ind]], lp[lf]), "xatlas reordered triangles"
    uv_px = uvn[ind] * np.array([pw, ph], np.float32)               # [n,3,2] texels
    parent = list(range(len(ind)))
    def find(a):
        while parent[a] != a:
            parent[a] = parent[parent[a]]; a = parent[a]
        return a
    by = {}
    for t in range(len(ind)):
        for v in ind[t]:
            by.setdefault(int(v), []).append(t)
    for ts in by.values():
        for t2 in ts[1:]:
            ra, rb = find(ts[0]), find(t2)
            if ra != rb:
                parent[rb] = ra
    roots = np.array([find(t) for t in range(len(ind))])
    _, chart = np.unique(roots, return_inverse=True)
    return uv_px, chart, tpu


def sweep_part(P, F, tris, T, name, padding=1, verbose=True):
    """Try a grid of xatlas chart settings; keep the one with the FEWEST charts among those with no overlaps, no
    fold-overs, low stretch and near-best texel density."""
    rows = []
    for mc in (1.0, 2.0, 4.0, 8.0, 16.0, 32.0):
        for ns in (1.0, 4.0):
            for nd in (1.0, 2.0, 4.0):
                cfg = dict(max_cost=mc, normal_seam=ns, normal_dev=nd)
                try:
                    uv_px, chart, tpu = unwrap_part(P, F, tris, T, cfg, padding)
                except SystemExit:
                    continue
                q = chart_quality(P, F, tris, uv_px, chart)
                ov = check_overlap(uv_px, T)
                # overlap tolerance: less than one texel's worth of supersamples (ss*ss = 9) is a rasterisation
                # sliver where two charts touch, not two surfaces sharing texels
                rows.append((cfg, uv_px, chart, tpu, q, 0 if sum(ov.values()) <= 9 else len(ov)))
    valid = [r for r in rows if r[5] == 0 and r[4]["folds"] == 0 and r[4]["aniso95"] <= 1.6]
    pool = valid or sorted(rows, key=lambda r: (r[5], r[4]["folds"], r[4]["aniso95"]))[:1]
    if valid:
        top = max(r[3] for r in valid)
        near = [r for r in valid if r[3] >= 0.92 * top]
        pool = sorted(near, key=lambda r: (r[4]["charts"], -r[3]))[:1]
    best = pool[0]
    if verbose:
        print(f"  sweep {name}: {len(rows)} configs, {len(valid)} valid (no overlap/fold-over, anisotropy p95<=1.6)")
        for r in sorted(rows, key=lambda r: (r[5] > 0, r[4]["charts"]))[:5]:
            c, q = r[0], r[4]
            mark = "  <== chosen" if r is best else ""
            print(f"     cost {c['max_cost']:>4g} seam {c['normal_seam']:g} dev {c['normal_dev']:g}: charts {q['charts']:2d} "
                  f"(singles {q['singles']}, biggest {q['biggest']:2d}) density {r[3]:5.1f} aniso95 {q['aniso95']:.2f} "
                  f"overlap pairs {r[5]}{mark}")
        if not valid:
            print("     !! no configuration was overlap-free; using the least bad")
    return best[0], best[1], best[2], best[3], best[5]


def check_overlap(uv_px, T, ss=3):
    """Pairs of UV triangles whose interiors overlap, with the number of ss-supersamples they share."""
    N = T * ss
    owner = -np.ones((N, N), np.int32)
    pairs = {}
    for k in range(len(uv_px)):
        q = uv_px[k] * ss
        x0 = max(int(np.floor(q[:, 0].min())) - 1, 0); x1 = min(int(np.ceil(q[:, 0].max())) + 1, N - 1)
        y0 = max(int(np.floor(q[:, 1].min())) - 1, 0); y1 = min(int(np.ceil(q[:, 1].max())) + 1, N - 1)
        gx, gy = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
        (ax, ay), (bx, by), (cx, cy) = q
        den = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
        if abs(den) < 1e-9:
            continue
        l1 = ((by - cy) * (gx - cx) + (cx - bx) * (gy - cy)) / den
        l2 = ((cy - ay) * (gx - cx) + (ax - cx) * (gy - cy)) / den
        l3 = 1 - l1 - l2
        strict = (l1 > 1e-6) & (l2 > 1e-6) & (l3 > 1e-6)
        sub = owner[y0:y1 + 1, x0:x1 + 1]
        for o in sub[strict & (sub >= 0)]:
            key = (int(min(o, k)), int(max(o, k)))
            pairs[key] = pairs.get(key, 0) + 1
        sub[strict & (sub < 0)] = k
    return pairs


def chart_quality(P, F, tris, uv_px, chart):
    sm = stretch(P, F, tris, uv_px)
    aniso = sm[:, 0] / np.maximum(sm[:, 1], 1e-9)
    sizes = np.bincount(chart)
    sign = np.sign(sm[:, 2])
    folds = 0
    for c in np.unique(chart):
        sg = sign[chart == c]
        folds += int(min((sg > 0).sum(), (sg < 0).sum()))
    return dict(charts=len(sizes), singles=int((sizes == 1).sum()), biggest=int(sizes.max()),
                aniso95=float(np.percentile(aniso, 95)), folds=folds, density=float(np.median(np.sqrt(sm[:, 0] * sm[:, 1]))))

# ------------------------------------------------------------ source sampler ---
class Source:
    """Dense point cloud over the ORIGINAL surface (positions, normals, UVs) + its texture for bilinear lookup."""

    def __init__(self, pos, uv, idx, img, n=4):
        self.tex = np.asarray(img).astype(np.float32)
        tri = pos[idx]
        tn = tri_normals(pos, idx)
        pts, nrm, tuv = [], [], []
        for i in range(n + 1):
            for j in range(n + 1 - i):
                a, b = i / n, j / n
                c = 1 - a - b
                pts.append(tri[:, 0] * a + tri[:, 1] * b + tri[:, 2] * c)
                tuv.append(uv[idx][:, 0] * a + uv[idx][:, 1] * b + uv[idx][:, 2] * c)
                nrm.append(tn)
        self.pts = np.concatenate(pts); self.nrm = np.concatenate(nrm); self.uv = np.concatenate(tuv)
        self.tree = cKDTree(self.pts)
        print(f"source cloud: {len(self.pts)} points over {len(idx)} triangles")

    def lookup(self, p, nrm):
        """Colour at the nearest source surface point that faces the same way as the low-poly surface."""
        d, k = self.tree.query(p, k=16)
        agree = (self.nrm[k] * nrm[:, None, :]).sum(-1) > 0.3
        pick = np.where(agree.any(1), np.argmax(agree, 1), 0)
        j = k[np.arange(len(p)), pick]
        u, v = self.uv[j, 0] % 1.0, self.uv[j, 1] % 1.0
        h, w = self.tex.shape[:2]
        fx, fy = u * (w - 1), v * (h - 1)
        x0, y0 = np.floor(fx).astype(int), np.floor(fy).astype(int)
        x1, y1 = np.minimum(x0 + 1, w - 1), np.minimum(y0 + 1, h - 1)
        tx, ty = (fx - x0)[:, None], (fy - y0)[:, None]
        t = self.tex
        c = (t[y0, x0] * (1 - tx) * (1 - ty) + t[y0, x1] * tx * (1 - ty) +
             t[y1, x0] * (1 - tx) * ty + t[y1, x1] * tx * ty)
        return c, d[np.arange(len(p)), pick], agree.any(1)


# -------------------------------------------------------------------- bake ---
def bake_part(P, F, tris, uv_px, T, src, ss=3):
    """Rasterise the part's UV triangles at ss x ss samples per texel; colour each from the original surface."""
    N = T * ss
    cover = np.zeros((N, N), np.int32)               # strictly-inside count (overlap detection)
    owner = -np.ones((N, N), np.int32)               # first triangle strictly inside each sample
    pairs = {}                                       # (tri_a, tri_b) -> overlapping samples
    fill = np.zeros((N, N), bool)                    # inside or on the edge
    P3 = np.zeros((N, N, 3), np.float32)
    N3 = np.zeros((N, N, 3), np.float32)
    fn = tri_normals(P, F[tris])
    for k in range(len(tris)):
        q = uv_px[k] * ss
        x0 = max(int(np.floor(q[:, 0].min())) - 1, 0); x1 = min(int(np.ceil(q[:, 0].max())) + 1, N - 1)
        y0 = max(int(np.floor(q[:, 1].min())) - 1, 0); y1 = min(int(np.ceil(q[:, 1].max())) + 1, N - 1)
        gx, gy = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
        (ax, ay), (bx, by), (cx, cy) = q
        den = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
        if abs(den) < 1e-9:
            continue
        l1 = ((by - cy) * (gx - cx) + (cx - bx) * (gy - cy)) / den
        l2 = ((cy - ay) * (gx - cx) + (ax - cx) * (gy - cy)) / den
        l3 = 1 - l1 - l2
        inside = (l1 >= -1e-6) & (l2 >= -1e-6) & (l3 >= -1e-6)
        strict = (l1 > 1e-6) & (l2 > 1e-6) & (l3 > 1e-6)
        if not inside.any():
            continue
        pw = (l1[..., None] * P[F[tris[k], 0]] + l2[..., None] * P[F[tris[k], 1]] + l3[..., None] * P[F[tris[k], 2]])
        sl = (slice(y0, y1 + 1), slice(x0, x1 + 1))
        sub_owner = owner[sl]
        clash = strict & (sub_owner >= 0)
        if clash.any():
            for o in sub_owner[clash]:
                key = (int(min(o, k)), int(max(o, k)))
                pairs[key] = pairs.get(key, 0) + 1
        sub_owner[strict & (sub_owner < 0)] = k
        cover[sl] += strict
        P3[sl][inside] = pw[inside]
        N3[sl][inside] = fn[k]
        fill[sl] |= inside
    ys, xs = np.nonzero(fill)
    col, dist, ok = src.lookup(P3[ys, xs], N3[ys, xs])
    sub = np.zeros((N, N, 3), np.float32)
    sub[ys, xs] = col
    sub = sub.reshape(T, ss, T, ss, 3)
    f4 = fill.reshape(T, ss, T, ss)
    cnt = f4.sum((1, 3))
    atlas = np.where(cnt[..., None] > 0, (sub * f4[..., None]).sum((1, 3)) / np.maximum(cnt, 1)[..., None], 0)
    texel_fill = cnt > 0
    # bleed outward so sampling at chart borders never reads black
    a, v = atlas.copy(), texel_fill.copy()
    for _ in range(4):
        n = a.copy(); nv = v.copy()
        for dy, dx in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            ys1 = slice(max(0, dy), T + min(0, dy)); xs1 = slice(max(0, dx), T + min(0, dx))
            ys2 = slice(max(0, -dy), T + min(0, -dy)); xs2 = slice(max(0, -dx), T + min(0, -dx))
            take = ~v[ys1, xs1] & v[ys2, xs2] & ~nv[ys1, xs1]
            n[ys1, xs1][take] = a[ys2, xs2][take]
            nv[ys1, xs1] |= take
        a, v = n, nv
    stats = dict(overlap_samples=int((cover > 1).sum()), overlap_pairs=pairs, covered_samples=int(fill.sum()),
                 fill_pct=100.0 * texel_fill.mean(), far_samples=int((dist > 0.05).sum()),
                 no_normal_match=int((~ok).sum()))
    return a, texel_fill, stats


# ------------------------------------------------------------------ metrics ---
def stretch(P, F, tris, uv_px):
    """Per-triangle singular values of the 3D -> UV map (texels per world unit), orientation sign, 3D area."""
    out = []
    for k, t in enumerate(tris):
        a, b, c = P[F[t]]
        e1, e2 = b - a, c - a
        l1 = np.linalg.norm(e1)
        if l1 < 1e-9:
            continue
        x = e1 / l1
        n = np.cross(e1, e2); nn = np.linalg.norm(n)
        if nn < 1e-12:
            continue
        n /= nn
        y = np.cross(n, x)
        M3 = np.array([[l1, e2 @ x], [0, e2 @ y]])
        Mu = np.array([uv_px[k, 1] - uv_px[k, 0], uv_px[k, 2] - uv_px[k, 0]]).T
        J = Mu @ np.linalg.inv(M3)
        s = np.linalg.svd(J, compute_uv=False)
        out.append((s[0], s[1], np.sign(np.linalg.det(J)), 0.5 * nn))
    return np.array(out)


def foldovers(sign, chart):
    """Triangles whose UV orientation disagrees with the rest of their own chart (real fold-overs).
    A whole chart being mirrored is harmless; a triangle flipped inside a chart is not."""
    bad = 0
    per = {}
    for c in np.unique(chart):
        sg = sign[chart == c]
        m = int(min((sg > 0).sum(), (sg < 0).sum()))
        bad += m
        if m:
            per[int(c)] = m
    return bad, per


# ---------------------------------------------------------------- rendering ---
def render_parts(P, F, parts, uvs, atlases, size=300, yaw=0.5, pitch=0.12, bg=(28, 32, 40)):
    """Nearest-sample renderer with one atlas per part, as the DS will draw it (no filtering, clamp)."""
    c, s = np.cos(yaw), np.sin(yaw)
    R0 = np.array([[c, 0, -s], [0, 1, 0], [s, 0, c]])
    c2, s2 = np.cos(pitch), np.sin(pitch)
    R1 = np.array([[1, 0, 0], [0, c2, s2], [0, -s2, c2]])
    p = (P - P.mean(0)) @ R0.T @ R1.T
    scale = size * 0.42 / max(np.abs(p[:, :2]).max(), 1e-6) * 1.25
    xy = np.stack([p[:, 0] * scale + size / 2, size / 2 - p[:, 1] * scale], 1)
    img = np.zeros((size, size, 3), np.float32); img[:] = np.array(bg, np.float32)
    zb = np.full((size, size), 1e9, np.float32)
    for pi, tris in enumerate(parts):
        tex = atlases[pi]
        T = tex.shape[0]
        for k, t in enumerate(tris):
            Pp = xy[F[t]]; Z = p[F[t]][:, 2]; Q = uvs[pi][k]
            x0, x1 = max(int(Pp[:, 0].min()), 0), min(int(Pp[:, 0].max()) + 1, size - 1)
            y0, y1 = max(int(Pp[:, 1].min()), 0), min(int(Pp[:, 1].max()) + 1, size - 1)
            if x1 < x0 or y1 < y0:
                continue
            gx, gy = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
            (ax, ay), (bx, by), (cx, cy) = Pp
            den = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
            if abs(den) < 1e-9:
                continue
            l1 = ((by - cy) * (gx - cx) + (cx - bx) * (gy - cy)) / den
            l2 = ((cy - ay) * (gx - cx) + (ax - cx) * (gy - cy)) / den
            l3 = 1 - l1 - l2
            m = (l1 >= 0) & (l2 >= 0) & (l3 >= 0)
            if not m.any():
                continue
            zz = l1 * Z[0] + l2 * Z[1] + l3 * Z[2]
            sub = zb[y0:y1 + 1, x0:x1 + 1]
            upd = m & (zz < sub)
            if not upd.any():
                continue
            u = (l1 * Q[0, 0] + l2 * Q[1, 0] + l3 * Q[2, 0])[upd]
            v = (l1 * Q[0, 1] + l2 * Q[1, 1] + l3 * Q[2, 1])[upd]
            tx = np.clip(np.floor(u), 0, T - 1).astype(int)
            ty = np.clip(np.floor(v), 0, T - 1).astype(int)
            sub[upd] = zz[upd]
            img[y0:y1 + 1, x0:x1 + 1][upd] = tex[ty, tx]
    return Image.fromarray(np.clip(img, 0, 255).astype(np.uint8))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("model")
    ap.add_argument("--source", required=True)
    ap.add_argument("--out", default="/opt/data/nds-dev/shots/uw")
    ap.add_argument("--size0", type=int, default=64)
    ap.add_argument("--size1", type=int, default=128)
    ap.add_argument("--size2", type=int, default=64)
    ap.add_argument("--max-cost", type=float, default=4.0)
    ap.add_argument("--normal-seam", type=float, default=4.0)
    ap.add_argument("--normal-dev", type=float, default=2.0)
    ap.add_argument("--roundness", type=float, default=0.01)
    ap.add_argument("--straightness", type=float, default=6.0)
    ap.add_argument("--padding", type=int, default=1)
    ap.add_argument("--ss", type=int, default=3)
    args = ap.parse_args()
    sizes = [args.size0, args.size1, args.size2]

    pos, uv, idx, _ = load_mesh(args.model)
    P, F, first = weld(pos, idx)
    joint_file = load_skin(args.model)
    joint_of = [joint_file[f] for f in first]
    print(f"low-poly: {len(pos)} verts -> {len(P)} welded, {len(F)} triangles")
    spos, suv, sidx, simg = load_mesh(args.source)
    src = Source(spos, suv, sidx, simg)

    print("before repair:", edge_stats(F)[1])
    F = orient_outward(P, F, src)
    parts, _hair = split_parts(P, F, joint_of, src)
    assert sum(len(p) for p in parts) == len(F)
    print("parts:", {NAMES[i]: len(p) for i, p in enumerate(parts)})
    uvs, charts, atlases = [], [], []
    for pi, tris in enumerate(parts):
        T = sizes[pi]
        cfg, uv_px, chart, tpu, _ov = sweep_part(P, F, tris, T, NAMES[pi], args.padding)
        print(f"  {NAMES[pi]}: chosen cost {cfg['max_cost']:g} seam {cfg['normal_seam']:g} dev {cfg['normal_dev']:g} -> {tpu:.0f} texels/unit")
        atlas, fill, st = bake_part(P, F, tris, uv_px, T, src, args.ss)
        sm = stretch(P, F, tris, uv_px)
        sign = np.sign(sm[:, 2])
        minority, fold_per = foldovers(sign, chart)
        mirrored = len({int(np.sign(sm[chart == c, 2]).mean() > 0) for c in np.unique(chart)}) > 1
        pair_same = sum(1 for (a, b2) in st["overlap_pairs"] if chart[a] == chart[b2])
        aniso = sm[:, 0] / np.maximum(sm[:, 1], 1e-9)
        dens = np.sqrt(sm[:, 0] * sm[:, 1])
        sizes_ch = np.bincount(chart)
        print(f"{NAMES[pi]:6s} {len(tris):3d} tris -> {len(sizes_ch):2d} charts "
              f"(biggest {sizes_ch.max()}, median {int(np.median(sizes_ch))}, singles {(sizes_ch == 1).sum()}) "
              f"| fill {st['fill_pct']:.0f}% | overlap samples {st['overlap_samples']} in {len(st['overlap_pairs'])} tri pairs "
              f"({pair_same} within a chart) | fold-overs in a chart {minority}{' (charts mirrored)' if mirrored else ''} "
              f"| texels/unit median {np.median(dens):.0f} (p5 {np.percentile(dens, 5):.0f}, p95 {np.percentile(dens, 95):.0f}) "
              f"| anisotropy median {np.median(aniso):.2f} p95 {np.percentile(aniso, 95):.2f} max {aniso.max():.1f}")
        print(f"       samples >5cm from source: {st['far_samples']}, no normal match: {st['no_normal_match']}")
        uvs.append(uv_px); charts.append(chart); atlases.append(atlas)

    # --- outputs
    os.makedirs(os.path.dirname(args.out) or ".", exist_ok=True)
    COL = [(255, 99, 99), (99, 190, 255), (120, 230, 130), (255, 200, 90), (220, 130, 255), (255, 140, 200),
           (140, 255, 230), (255, 255, 120)]
    for pi, tris in enumerate(parts):
        T = sizes[pi]; Z = 8 if T <= 64 else 5
        im = Image.fromarray(np.clip(atlases[pi], 0, 255).astype(np.uint8)).resize((T * Z, T * Z), Image.NEAREST)
        im.save(f"{args.out}_{NAMES[pi]}_atlas.png")
        ov = Image.new("RGB", (T * Z, T * Z), (20, 22, 28))
        d = ImageDraw.Draw(ov, "RGBA")
        for k in range(len(tris)):
            pts = [(float(u) * Z, float(v) * Z) for u, v in uvs[pi][k]]
            c = COL[int(charts[pi][k]) % len(COL)]
            d.polygon(pts, fill=c + (110,), outline=c + (255,))
        ov.save(f"{args.out}_{NAMES[pi]}_uv.png")
        both = im.convert("RGB")
        d2 = ImageDraw.Draw(both)
        for k in range(len(tris)):
            pts = [(float(u) * Z, float(v) * Z) for u, v in uvs[pi][k]]
            d2.polygon(pts, outline=(255, 255, 255))
        both.save(f"{args.out}_{NAMES[pi]}_both.png")
        Image.fromarray(np.clip(atlases[pi], 0, 255).astype(np.uint8)).save(f"{args.out}_{NAMES[pi]}_atlas1x.png")

    layout = {"sizes": sizes, "names": NAMES,
              "parts": [{"tris": parts[i].tolist(), "uv": np.round(uvs[i], 3).tolist(),
                         "atlas": f"{args.out}_{NAMES[i]}_atlas1x.png"} for i in range(3)]}
    json.dump(layout, open(f"{args.out}.json", "w"))
    np.save(f"{args.out}_welded_pos.npy", P); np.save(f"{args.out}_welded_faces.npy", F)
    print("layout ->", f"{args.out}.json")

    # --- compare against the original model from four angles
    yaws = (0.0, 1.57, 3.14, 4.71)
    rows = []
    orig_tex = simg.resize((1024, 1024), Image.LANCZOS)
    for y in yaws:
        a = R.render(spos, suv, sidx, orig_tex, size=300, yaw=y, pitch=0.12)
        b = render_parts(P, F, parts, uvs, atlases, size=300, yaw=y, pitch=0.12)
        rows.append((a, b))
    sheet = Image.new("RGB", (300 * len(yaws), 610), (20, 22, 28))
    for k, (a, b) in enumerate(rows):
        sheet.paste(a, (300 * k, 0)); sheet.paste(b, (300 * k, 310))
    sheet.save(f"{args.out}_compare.png")
    err = np.mean([np.abs(np.asarray(a, np.float32) - np.asarray(b, np.float32)).mean() for a, b in rows])
    print(f"compare -> {args.out}_compare.png  (top original, bottom DS atlases) mean abs diff {err:.1f}/255")


if __name__ == "__main__":
    main()
