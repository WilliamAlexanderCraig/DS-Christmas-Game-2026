#!/usr/bin/env python3
"""glb2ds — bake a rigged glTF character + animation into Nintendo DS blobs.

The DS has no vertex shader and no hardware skinning, and this pack's skin is
too blended for rigid per-bone rendering (a third of the vertices span two or
more joints), so the honest approach is to evaluate the animation at build time
and ship the deformed vertex positions as plain int16 arrays.

Outputs (all little-endian, no headers — the counts live in a .h):

    skeleton_frames.bin  [frames][verts][3] int16   v16 fixed point (1.0 = 4096)
    skeleton_uvs.bin     [verts][2]         int16   t16 fixed point (1.0 = 4096)
    skeleton_tris.bin    [tris][3]          uint16  textured tris, then glow tris
    skeleton_data.h      counts, stride length, model height, draw groups

Usage:
    glb2ds.py --char Skeleton_Rogue.glb --anim Rig_Medium_MovementBasic.glb \
              --clip Walking_A --frames 18 --out ../projects/platformer
"""
import argparse
import json
import math
import os
import struct
import sys


# --------------------------------------------------------------------------- #
# glTF
# --------------------------------------------------------------------------- #
def load_glb(path):
    data = open(path, "rb").read()
    magic, _, length = struct.unpack_from("<III", data, 0)
    if magic != 0x46546C67:
        raise SystemExit(f"{path}: not a GLB")
    off, gltf, buf = 12, None, b""
    while off < length:
        clen, ctype = struct.unpack_from("<II", data, off)
        chunk = data[off + 8: off + 8 + clen]
        off += 8 + clen
        if ctype == 0x4E4F534A:
            gltf = json.loads(chunk.decode("utf-8"))
        elif ctype == 0x004E4942:
            buf = chunk
    return gltf, buf


CT = {5120: ("b", 1), 5121: ("B", 1), 5122: ("h", 2),
      5123: ("H", 2), 5125: ("I", 4), 5126: ("f", 4)}
NC = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


def accessor(g, buf, idx):
    a = g["accessors"][idx]
    bv = g["bufferViews"][a["bufferView"]]
    fmt, size = CT[a["componentType"]]
    n = NC[a["type"]]
    stride = bv.get("byteStride") or size * n
    base = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
    out = []
    for k in range(a["count"]):
        v = struct.unpack_from("<" + fmt * n, buf, base + k * stride)
        out.append(v if n > 1 else v[0])
    return out


# --------------------------------------------------------------------------- #
# 4x4 math, column-major like glTF
# --------------------------------------------------------------------------- #
def m_ident():
    return [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]


def m_mul(a, b):
    """a * b, both column-major."""
    out = [0.0] * 16
    for c in range(4):
        for r in range(4):
            out[c * 4 + r] = sum(a[k * 4 + r] * b[c * 4 + k] for k in range(4))
    return out


def m_from_trs(t, q, s):
    x, y, z, w = q
    xx, yy, zz = x * x, y * y, z * z
    xy, xz, yz = x * y, x * z, y * z
    wx, wy, wz = w * x, w * y, w * z
    m = [
        (1 - 2 * (yy + zz)) * s[0], (2 * (xy + wz)) * s[0], (2 * (xz - wy)) * s[0], 0,
        (2 * (xy - wz)) * s[1], (1 - 2 * (xx + zz)) * s[1], (2 * (yz + wx)) * s[1], 0,
        (2 * (xz + wy)) * s[2], (2 * (yz - wx)) * s[2], (1 - 2 * (xx + yy)) * s[2], 0,
        t[0], t[1], t[2], 1,
    ]
    return m


def xform(m, p):
    x, y, z = p
    return (m[0] * x + m[4] * y + m[8] * z + m[12],
            m[1] * x + m[5] * y + m[9] * z + m[13],
            m[2] * x + m[6] * y + m[10] * z + m[14])


def quat_slerp(a, b, t):
    dot = sum(x * y for x, y in zip(a, b))
    if dot < 0:
        b = tuple(-x for x in b)
        dot = -dot
    if dot > 0.9995:
        out = tuple(x + (y - x) * t for x, y in zip(a, b))
    else:
        th0 = math.acos(max(-1.0, min(1.0, dot)))
        th = th0 * t
        s0 = math.sin(th0 - th) / math.sin(th0)
        s1 = math.sin(th) / math.sin(th0)
        out = tuple(x * s0 + y * s1 for x, y in zip(a, b))
    n = math.sqrt(sum(x * x for x in out)) or 1.0
    return tuple(x / n for x in out)


def vec_lerp(a, b, t):
    return tuple(x + (y - x) * t for x, y in zip(a, b))


# --------------------------------------------------------------------------- #
# node transforms
# --------------------------------------------------------------------------- #
def decimate_mesh(pos, uv, nrm, joints, weights, tris, cell, scale=None):
    """Vertex-clustering decimation.

    The DS renders roughly 2048 polygons per frame, so the 5.3k-triangle rogue
    cannot be submitted whole. Snap vertices to a grid, keep one representative
    per cell (carrying its original uv/normal/bone weights, so skinning stays
    correct), then rebuild the index list and drop collapsed triangles.
    """
    remap = {}
    old_to_new = {}
    new_pos, new_uv, new_nrm, new_j, new_w = [], [], [], [], []

    for i, p in enumerate(pos):
        # per-vertex grid size: thin features (bones) get a finer grid so they
        # are not clustered away; vertices of different sizes never merge
        s = scale[i] if scale else 1.0
        c = cell * s
        key = (s, round(p[0] / c), round(p[1] / c), round(p[2] / c))
        j = remap.get(key)
        if j is None:
            j = len(new_pos)
            remap[key] = j
            new_pos.append(p)
            new_uv.append(uv[i])
            new_nrm.append(nrm[i])
            new_j.append(joints[i])
            new_w.append(weights[i])
        old_to_new[i] = j

    new_tris = []
    seen = set()
    for (a, b, c) in tris:
        na, nb, nc = old_to_new[a], old_to_new[b], old_to_new[c]
        if na == nb or nb == nc or na == nc:
            continue                       # collapsed
        key = tuple(sorted((na, nb, nc)))
        if key in seen:
            continue                       # duplicate after merge
        seen.add(key)
        new_tris.append((na, nb, nc))
    return new_pos, new_uv, new_nrm, new_j, new_w, new_tris


def orient_tris(positions, normals, tris):
    """Make every triangle wind counter-clockwise as seen from outside, judged against the
    vertex normals (which are outward). Source meshes are not always consistent, and vertex
    clustering can invert a triangle, but back-face culling only works if winding is right.
    Returns (tris, flipped_count)."""
    out, flipped = [], 0
    for (a, b, c) in tris:
        p0, p1, p2 = positions[a], positions[b], positions[c]
        e1 = (p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2])
        e2 = (p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2])
        n = (e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0])
        vn = [sum(normals[v][i] for v in (a, b, c)) for i in range(3)]
        d = n[0] * vn[0] + n[1] * vn[1] + n[2] * vn[2]
        if d < 0:
            out.append((a, c, b)); flipped += 1
        else:
            out.append((a, b, c))
    return out, flipped


def strip_tris(strip):
    """The triangles the hardware draws for a strip, in drawing (front-facing) order:
    it alternates winding, so odd triangles swap their first two vertices."""
    out = []
    for t in range(len(strip) - 2):
        a, b, c = strip[t], strip[t + 1], strip[t + 2]
        out.append((a, b, c) if t % 2 == 0 else (b, a, c))
    return out


def stripify(tris):
    """Greedy triangle strips that PRESERVE winding. The DS has no index buffer and a
    per-frame vertex cap (~6k), so submitting 3 vertices per triangle overruns it; a strip
    emits one vertex per triangle after the first two. Hardware flips the winding of every
    second strip triangle, so a neighbour may only join if it is wound the way that slot
    needs (found through a directed-edge map); otherwise it starts a new strip. The old
    version joined any neighbour sharing an edge, which silently reversed some faces and
    made back-face culling punch holes. Extension is forward-only: prepending a vertex
    would flip the parity of every triangle already in the strip."""
    from collections import defaultdict
    dmap = defaultdict(list)                  # (p, q) -> [(tri, w)] for tris wound p, q, w
    for i, (a, b, c) in enumerate(tris):
        for p, q, w in ((a, b, c), (b, c, a), (c, a, b)):
            dmap[(p, q)].append((i, w))

    used = [False] * len(tris)
    strips = []
    for seed in range(len(tris)):
        if used[seed]:
            continue
        a, b, c = tris[seed]
        used[seed] = True
        strip = [a, b, c]
        while True:
            n = len(strip)
            p, q = (strip[n - 2], strip[n - 1]) if (n - 2) % 2 == 0 else (strip[n - 1], strip[n - 2])
            nxt = next(((ti, w) for ti, w in dmap[(p, q)] if not used[ti]), None)
            if not nxt:
                break
            used[nxt[0]] = True
            strip.append(nxt[1])
        strips.append(strip)
    return strips


def node_local(node):
    if "matrix" in node:
        return list(node["matrix"])
    t = node.get("translation", (0, 0, 0))
    q = node.get("rotation", (0, 0, 0, 1))
    s = node.get("scale", (1, 1, 1))
    return m_from_trs(t, q, s)


def world_matrices(g):
    nodes = g["nodes"]
    parent = {}
    for i, n in enumerate(nodes):
        for c in n.get("children", []):
            parent[c] = i
    cache = {}

    def world(i):
        if i in cache:
            return cache[i]
        local = node_local(nodes[i])
        m = m_mul(world(parent[i]), local) if i in parent else local
        cache[i] = m
        return m

    return world, parent


# --------------------------------------------------------------------------- #
# animation sampling
# --------------------------------------------------------------------------- #
def build_clip(g, buf, name):
    anims = g.get("animations", [])
    clip = None
    for a in anims:
        if a.get("name") == name:
            clip = a
            break
    if clip is None:
        raise SystemExit(f"clip {name!r} not found; have: {[a.get('name') for a in anims]}")

    tracks = {}          # node name -> {path: (times, values, interp)}
    for ch in clip["channels"]:
        smp = clip["samplers"][ch["sampler"]]
        node_name = g["nodes"][ch["target"]["node"]].get("name")
        times = accessor(g, buf, smp["input"])
        vals = accessor(g, buf, smp["output"])
        tracks.setdefault(node_name, {})[ch["target"]["path"]] = (
            times, vals, smp.get("interpolation", "LINEAR"))

    duration = 0.0
    for node in tracks.values():
        for times, _, _ in node.values():
            duration = max(duration, times[-1])
    return tracks, duration


def sample(track, t):
    times, vals, interp = track
    if t <= times[0]:
        return vals[0]
    if t >= times[-1]:
        return vals[-1]
    lo, hi = 0, len(times) - 1
    while hi - lo > 1:
        mid = (lo + hi) // 2
        if times[mid] <= t:
            lo = mid
        else:
            hi = mid
    span = times[hi] - times[lo]
    f = 0.0 if span <= 0 else (t - times[lo]) / span
    if interp == "STEP":
        return vals[lo]
    return quat_slerp(vals[lo], vals[hi], f) if len(vals[lo]) == 4 else vec_lerp(vals[lo], vals[hi], f)


# --------------------------------------------------------------------------- #
# mesh gathering
# --------------------------------------------------------------------------- #
def m_inv(m):
    """Inverse of an affine 4x4 (column-major); enough for TRS-only nodes."""
    a, b, c = m[0], m[4], m[8]
    d, e, f = m[1], m[5], m[9]
    g, h, i = m[2], m[6], m[10]
    det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g)
    if abs(det) < 1e-12:
        return m_ident()
    idet = 1.0 / det
    r = [
        (e * i - f * h) * idet, (c * h - b * i) * idet, (b * f - c * e) * idet, 0,
        (f * g - d * i) * idet, (a * i - c * g) * idet, (c * d - a * f) * idet, 0,
        (d * h - e * g) * idet, (b * g - a * h) * idet, (a * e - b * d) * idet, 0,
        0, 0, 0, 1,
    ]
    t = (m[12], m[13], m[14])
    r[12] = -(r[0] * t[0] + r[4] * t[1] + r[8] * t[2])
    r[13] = -(r[1] * t[0] + r[5] * t[1] + r[9] * t[2])
    r[14] = -(r[2] * t[0] + r[6] * t[1] + r[10] * t[2])
    return r


STATIC_BONE = {          # rigid extras: which bone carries each non-skinned mesh
    "Skeleton_Rogue_Hood": "head",
    "Skeleton_Rogue_Cape": "chest",
}


def add_leg_bones(g, positions, uvs, normals, joints, weights, mesh_tris, inv_bind, name_to_joint, leg_sides=8):
    """The rogue's legs are only trousers and boots: delete the trousers and no
    thigh or shin geometry is left. Generate simple tapered bone shafts instead,
    each rigidly weighted to the joint it hangs from, so the skeleton stays whole.
    Added AFTER decimation so the shafts are not clustered away."""
    import math

    def head(j):                          # joint head in bind-world space
        m = m_inv(inv_bind[j])
        return (m[12], m[13], m[14])

    def norm(v):
        n = math.sqrt(sum(c * c for c in v)) or 1.0
        return tuple(c / n for c in v)

    def cross(a, b):
        return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])

    u_bone, v_bone = 1.5 / 8.0, 1.0 - 2.5 / 4.0          # centre of swatch 17 (bone)
    tris = []
    shafts = []
    for side in ("r", "l"):
        hip = head(name_to_joint[f"upperleg.{side}"])
        knee = head(name_to_joint[f"lowerleg.{side}"])
        foot = head(name_to_joint[f"foot.{side}"])
        shafts.append((f"upperleg.{side}", hip, knee, 0.070, 0.056))
        shafts.append((f"lowerleg.{side}", knee, foot, 0.056, 0.046))
    # spine (hips -> spine -> chest) and a hip bar between the two thigh joints,
    # so the legs attach to something; the body mesh has no bones below the ribs
    hips_h, spine_h, chest_h = (head(name_to_joint[n]) for n in ("hips", "spine", "chest"))
    hip_r, hip_l = (head(name_to_joint[f"upperleg.{s}"]) for s in ("r", "l"))
    shafts.append(("hips", hips_h, spine_h, 0.060, 0.050))
    shafts.append(("spine", spine_h, chest_h, 0.050, 0.045))
    shafts.append(("hips", hip_r, hip_l, 0.050, 0.050))
    for jn, A, B, rA, rB in shafts:
        ji = name_to_joint[jn]
        d = norm(tuple(b - a for a, b in zip(A, B)))
        ref = (1.0, 0.0, 0.0) if abs(d[0]) < 0.9 else (0.0, 0.0, 1.0)
        p1 = norm(cross(d, ref)); p2 = cross(d, p1)
        sides = leg_sides if jn.startswith("upperleg") or jn.startswith("lowerleg") else max(3, leg_sides - 2)
        base = len(positions)
        for end, (P, r) in enumerate(((A, rA), (B, rB))):
            for k in range(sides):
                a = 2 * math.pi * k / sides
                radial = tuple(math.cos(a) * p1[i] + math.sin(a) * p2[i] for i in range(3))
                positions.append(tuple(P[i] + radial[i] * r for i in range(3)))
                uvs.append((u_bone, v_bone)); normals.append(radial)
                joints.append((ji, 0, 0, 0)); weights.append((1.0, 0.0, 0.0, 0.0))
        for k in range(sides):
            k2 = (k + 1) % sides
            a0, a1, b0, b1 = base + k, base + k2, base + sides + k, base + sides + k2
            tris.append((a0, b0, a1)); tris.append((a1, b0, b1))
    mesh_tris.append(("Skeleton_Rogue_LegBones", tris, 0, 0))
    print(f"  added leg bone shafts: {len(tris)} triangles")


def gather(g, buf, target_tris=None, drop_meshes=(), drop_cells=None, fine_cells=(), fine=0.5, coarse=1.0, bone_legs=False, leg_sides=8, swatch_scale=None, mesh_scale=None):
    """Flatten every primitive into one vertex/index soup."""
    positions, uvs, joints, weights, normals = [], [], [], [], []
    mesh_tris = []        # (name, [triangle...], external?, glow?)
    tris_main, tris_eyes, tri_bones = [], [], []
    ranges = []           # (name, first vertex, last vertex + 1)
    joint_names = [g["nodes"][j].get("name") for j in g["skins"][0]["joints"]]
    name_to_joint = {n: i for i, n in enumerate(joint_names)}

    skin = g["skins"][0]
    inv_bind = accessor(g, buf, skin["inverseBindMatrices"])

    # which node instantiates each mesh (needed to place the rigid pieces)
    mesh_node = {}
    for ni, node in enumerate(g["nodes"]):
        if "mesh" in node:
            mesh_node[node["mesh"]] = ni
    world, _ = world_matrices(g)

    drop_cells = drop_cells or {}
    for mesh in g["meshes"]:
        short = mesh.get("name", "?").replace("Skeleton_Rogue_", "")
        if short in drop_meshes or mesh.get("name") in drop_meshes:
            continue                     # e.g. the hood and cape: not baked at all
        base = len(positions)
        ranges.append((mesh.get("name", "?"), base, None))
        prim = mesh["primitives"][0]
        attrs = prim["attributes"]
        pos = accessor(g, buf, attrs["POSITION"])
        uv = accessor(g, buf, attrs["TEXCOORD_0"])
        nrm = accessor(g, buf, attrs["NORMAL"]) if "NORMAL" in attrs else [(0, 1, 0)] * len(pos)

        if "JOINTS_0" in attrs:
            j = accessor(g, buf, attrs["JOINTS_0"])
            w = accessor(g, buf, attrs["WEIGHTS_0"])
        else:                                   # static piece: pin to one bone
            # Bring the piece into bind-world space first: the bake applies
            # bone_now * inv(bone_bind), so feeding it mesh_bind * v lands the
            # piece exactly where the artist put it and then follows the bone.
            bone = STATIC_BONE.get(mesh.get("name"), "root")
            bi = name_to_joint[bone]
            mw = world(mesh_node[g["meshes"].index(mesh)])
            pos = [xform(mw, p) for p in pos]
            j = [(bi, 0, 0, 0)] * len(pos)
            w = [(1.0, 0.0, 0.0, 0.0)] * len(pos)
        positions.extend(pos)
        uvs.extend(uv)
        normals.extend(nrm)
        joints.extend(j)
        weights.extend(w)

        ranges[-1] = (ranges[-1][0], base, len(positions))
        idx = accessor(g, buf, prim["indices"])
        glow = g["materials"][prim["material"]].get("name", "") == "Glow"
        tris = [(idx[k] + base, idx[k + 1] + base, idx[k + 2] + base)
                for k in range(0, len(idx), 3)]
        cells = drop_cells.get(short)
        if cells:
            # drop triangles painted with these atlas swatches (the atlas is an 8x4
            # grid of flat colours, so a swatch = a material: tunic, trousers...)
            def cell_of(t):
                u = sum(uv[i - base][0] for i in t) / 3.0
                v = sum(uv[i - base][1] for i in t) / 3.0
                return min(3, int((1.0 - v) * 4)) * 8 + min(7, int(u * 8))
            before = len(tris)
            tris = [t for t in tris if cell_of(t) not in cells]
            print(f"  {short}: dropped {before - len(tris)} of {before} triangles (swatches {sorted(cells)})")
        mesh_tris.append((mesh.get("name", "?"), tris,
                          1 if mesh.get("name") in STATIC_BONE else 0,
                          1 if glow else 0))

    # per-vertex decimation scale from the atlas swatch the vertex is painted with
    def swatch(i):
        return min(3, int((1.0 - uvs[i][1]) * 4)) * 8 + min(7, int(uvs[i][0] * 8))
    vscale = [fine if swatch(i) in fine_cells else coarse for i in range(len(positions))]
    if swatch_scale:                  # explicit per-swatch grid scale (overrides fine/coarse for those swatches)
        vscale = [swatch_scale.get(swatch(i), vscale[i]) for i in range(len(positions))]
    if mesh_scale:                    # ...and a per-mesh multiplier on top, e.g. Head:0.8 keeps more skull
        for (nm, a, b) in ranges:
            m = mesh_scale.get(nm.replace("Skeleton_Rogue_", ""))
            if m and b:
                for i in range(a, b): vscale[i] *= m

    if target_tris:
        total = sum(len(t) for (_n, t, _e, _g) in mesh_tris)
        lo, hi = 0.005, 1.5          # (was 0.30: that capped the result at ~440 triangles)
        for _ in range(22):
            cell = (lo + hi) / 2
            n = sum(len(decimate_mesh(positions, uvs, normals, joints, weights, t, cell, vscale)[5])
                    for (_nm, t, _e, _g) in mesh_tris)
            if n > target_tris:
                lo = cell
            else:
                hi = cell
        cell = hi
        new_mesh, base = [], 0
        out_pos, out_uv, out_nrm, out_j, out_w = [], [], [], [], []
        for name, tris, external, glow in mesh_tris:
            # slice this mesh's vertices out of the global soup
            idxs = sorted({i for t in tris for i in t})
            loc = {old: k for k, old in enumerate(idxs)}
            p = [positions[i] for i in idxs]
            u = [uvs[i] for i in idxs]
            nr = [normals[i] for i in idxs]
            jj = [joints[i] for i in idxs]
            ww = [weights[i] for i in idxs]
            lt = [(loc[a], loc[b], loc[c]) for (a, b, c) in tris]
            sc = [vscale[i] for i in idxs]
            p2, u2, n2, j2, w2, t2 = decimate_mesh(p, u, nr, jj, ww, lt, cell, sc)
            off = len(out_pos)
            out_pos.extend(p2); out_uv.extend(u2); out_nrm.extend(n2)
            out_j.extend(j2); out_w.extend(w2)
            new_mesh.append((name, [(a + off, b + off, c + off) for (a, b, c) in t2],
                             external, glow))
        mesh_tris = new_mesh
        positions, uvs, normals, joints, weights = out_pos, out_uv, out_nrm, out_j, out_w
        print(f"decimated to {sum(len(t) for (_n, t, _e, _g) in mesh_tris)} tris "
              f"(cell {cell:.3f}), {len(positions)} verts")

    if bone_legs:
        add_leg_bones(g, positions, uvs, normals, joints, weights, mesh_tris, inv_bind, name_to_joint, leg_sides)

    return dict(ranges=ranges, mesh_tris=mesh_tris,
                positions=positions, uvs=uvs, normals=normals,
                joints=joints, weights=weights,

                joint_names=joint_names, inv_bind=inv_bind)


# --------------------------------------------------------------------------- #
# clip transforms
# --------------------------------------------------------------------------- #
def _pair(name):
    if name.endswith(".l"): return name[:-2] + ".r"
    if name.endswith(".r"): return name[:-2] + ".l"
    return name                                    # centred bone: its own mirror


def mirror_tracks(tracks):
    """Left/right-mirror an animation (reflect through the YZ plane).

    With S = diag(-1,1,1), a mirrored pose needs every node's local transform to be
    S*L*S taken from the opposite-side bone, which is exact when the rest pose is
    mirror symmetric (it is: checked to 0.03 deg for this rig). S*L*S on a TRS is
    translation (-x,y,z) and rotation quaternion (x,-y,-z,w); scale is unchanged."""
    out = {}
    for name, tr in tracks.items():
        dst = {}
        for path, (times, vals, interp) in tr.items():
            if path == "rotation":
                nv = [(q[0], -q[1], -q[2], q[3]) for q in vals]
            elif path == "translation":
                nv = [(-t[0], t[1], t[2]) for t in vals]
            else:
                nv = list(vals)
            dst[path] = (times, nv, interp)
        out[_pair(name)] = dst
    return out


LOWER_BODY = ("root", "hips", "upperleg", "lowerleg", "foot", "toes")


def lock_lower(tracks, t=0.0):
    """Freeze hips, root and legs at their pose at time t. The throw is applied to
    the upper body as an offset from its own start pose, so anything below the waist
    must not move (otherwise the spine and hip shafts would part at the waist)."""
    out = {}
    for name, tr in tracks.items():
        base = name.rsplit(".", 1)[0]
        if base in LOWER_BODY:
            out[name] = {p: (times, [sample((times, vals, interp), t)] * len(vals), interp)
                         for p, (times, vals, interp) in tr.items()}
        else:
            out[name] = tr
    return out


UPPER_JOINTS = {"spine", "chest", "head", "upperarm", "lowerarm", "wrist", "hand", "handslot"}


def upper_mask(mesh):
    """0..255 per vertex: how much of its skin weight sits on upper-body bones.
    Smooth by construction, since skin weights already blend across a joint."""
    names = mesh["joint_names"]
    up = {i for i, n in enumerate(names) if n.rsplit(".", 1)[0] in UPPER_JOINTS}
    out = []
    for v in range(len(mesh["positions"])):
        a = 0.0
        for k in range(4):
            if mesh["joints"][v][k] in up:
                a += mesh["weights"][v][k]
        out.append(max(0, min(255, int(round(a * 255)))))
    return out


# --------------------------------------------------------------------------- #
# main
# --------------------------------------------------------------------------- #
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--char", required=True)
    ap.add_argument("--anim", default=None)
    ap.add_argument("--clip", default="Walking_A")
    ap.add_argument("--frames", type=int, default=18)
    ap.add_argument("--out", required=True)
    ap.add_argument("--scale", type=float, default=1.0, help="units per model unit")
    ap.add_argument("--verbose", action="store_true")
    ap.add_argument("--texture", help="atlas PNG to bake vertex colours from")
    ap.add_argument("--drop-meshes", default="", help="comma list, e.g. Hood,Cape")
    ap.add_argument("--drop-cells", default="",
                    help="Mesh:cell,cell;Mesh:cell  -- drop triangles by atlas swatch (row*8+col)")
    ap.add_argument("--clip-spec", action="append", default=[],
                    help="NAME:FILE:CLIP:FRAMES:loop|once[:T0:T1]  (repeatable). Baked back to back "
                         "into one frame array; the first spec drives stride measurement. "
                         "Without any, the legacy --anim/--clip/--frames is baked as clip WALK.")
    ap.add_argument("--bone-legs", action="store_true", help="generate thigh/shin bone shafts")
    ap.add_argument("--fine-cells", default="", help="atlas swatches to keep detailed, e.g. 17")
    ap.add_argument("--fine", type=float, default=0.5, help="grid scale for fine swatches")
    ap.add_argument("--coarse", type=float, default=1.0, help="grid scale for everything else")
    ap.add_argument("--swatch-scale", default="", help="17:0.6,27:0.8  grid scale per atlas swatch")
    ap.add_argument("--mesh-scale", default="", help="Head:0.8,Eyes:2  grid multiplier per mesh")
    ap.add_argument("--leg-sides", type=int, default=8, help="sides of the thigh/shin bone shafts (spine and hip bar use 2 fewer, min 3)")
    ap.add_argument("--target-tris", type=int, default=0,
                    help="decimate towards this triangle budget (DS caps ~2048/frame)")
    args = ap.parse_args()

    cg, cbuf = load_glb(args.char)
    clip_specs = []
    if args.clip_spec:
        base_dir = os.path.dirname(os.path.abspath(args.char))
        for s in args.clip_spec:
            p = s.split(":")
            name, fname, cname, nfr, mode = p[0], p[1], p[2], int(p[3]), p[4]
            flags = mode.split("+")[1:]; mode = mode.split("+")[0]
            t0 = float(p[5]) if len(p) > 5 else None
            t1 = float(p[6]) if len(p) > 6 else None
            clip_specs.append(dict(name=name, file=fname, clip=cname, frames=nfr,
                                   loop=(mode == "loop"), t0=t0, t1=t1,
                                   mirror="mirror" in flags, lock="lock" in flags))
    else:
        clip_specs.append(dict(name="WALK", file=args.anim, clip=args.clip, frames=args.frames,
                               loop=True, t0=None, t1=None))
    anim_cache = {}
    def anim_for(path):
        if path not in anim_cache:
            anim_cache[path] = load_glb(path)
        return anim_cache[path]

    drop_cells = {}
    for part in filter(None, args.drop_cells.split(";")):
        name, _, cs = part.partition(":")
        drop_cells[name.strip()] = {int(c) for c in cs.split(",") if c.strip()}
    mesh = gather(cg, cbuf, target_tris=args.target_tris,
                  drop_meshes={m.strip() for m in args.drop_meshes.split(",") if m.strip()},
                  drop_cells=drop_cells,
                  fine_cells={int(c) for c in args.fine_cells.split(",") if c.strip()},
                  fine=args.fine, coarse=args.coarse, bone_legs=args.bone_legs, leg_sides=args.leg_sides,
                  swatch_scale={int(k): float(v) for k, v in (p.split(":") for p in args.swatch_scale.split(",") if p)},
                  mesh_scale={k: float(v) for k, v in (p.split(":") for p in args.mesh_scale.split(",") if p)})
    vcount = len(mesh["positions"])
    tri_total = sum(len(t) for (_n, t, _e, _g) in mesh["mesh_tris"])
    print(f"vertices {vcount}, triangles {tri_total}")

    world, parent = world_matrices(cg)
    skin = cg["skins"][0]
    joints = skin["joints"]
    # --- bake ---------------------------------------------------------------
    frames = []
    foot_worlds = []
    hand_worlds = []
    clip_table = []                 # (name, first frame, frame count, loop, seconds)
    walk_duration = 0.0
    work = []
    for ci, spec in enumerate(clip_specs):
        ag, abuf = anim_for(spec["file"] if os.path.isabs(spec["file"]) or os.path.exists(spec["file"])
                            else os.path.join(os.path.dirname(os.path.abspath(args.char)), spec["file"]))
        tracks, duration = build_clip(ag, abuf, spec["clip"])
        if spec.get("mirror"): tracks = mirror_tracks(tracks)
        if spec.get("lock"): tracks = lock_lower(tracks, 0.0)
        t0 = spec["t0"] if spec["t0"] is not None else 0.0
        t1 = spec["t1"] if spec["t1"] is not None else duration
        span = t1 - t0
        print(f"clip {spec['name']} <- {spec['clip']!r}: {duration:.3f}s, baking {spec['frames']} frames "
              f"({'loop' if spec['loop'] else 'once'}, t {t0:.2f}..{t1:.2f})"
              f"{' mirrored' if spec.get('mirror') else ''}{' lower-body-locked' if spec.get('lock') else ''}")
        # first frame = frames baked by the clips before this one (frames[] is still empty here)
        clip_table.append((spec["name"], sum(c[2] for c in clip_table), spec["frames"], spec["loop"], span))
        if ci == 0:
            walk_duration = duration
        for f in range(spec["frames"]):
            if spec["loop"]:
                t = t0 + span * f / spec["frames"]
            else:
                t = t0 + span * f / max(1, spec["frames"] - 1)
            work.append((ci, f, t, tracks))
    duration = walk_duration
    args.frames = len(work)
    for (ci, f, t, tracks) in work:
        # animated local transforms for every node that the clip drives
        locals_ = {}
        for ni, node in enumerate(cg["nodes"]):
            name = node.get("name")
            tr = tracks.get(name, {})
            trs = {
                "translation": node.get("translation", (0, 0, 0)),
                "rotation": node.get("rotation", (0, 0, 0, 1)),
                "scale": node.get("scale", (1, 1, 1)),
            }
            for path in ("translation", "rotation", "scale"):
                if path in tr:
                    trs[path] = sample(tr[path], t)
            locals_[ni] = m_from_trs(trs["translation"], trs["rotation"], trs["scale"])

        cache = {}

        def wm(i):
            if i in cache:
                return cache[i]
            m = m_mul(wm(parent[i]), locals_[i]) if i in parent else locals_[i]
            cache[i] = m
            return m

        skin_mats = [m_mul(wm(joints[j]), mesh["inv_bind"][j]) for j in range(len(joints))]

        out = []
        for v in range(vcount):
            px = py = pz = 0.0
            for k in range(4):
                w = mesh["weights"][v][k]
                if w <= 0.0:
                    continue
                ji = mesh["joints"][v][k]
                x, y, z = xform(skin_mats[ji], mesh["positions"][v])
                px += w * x
                py += w * y
                pz += w * z
            out.append((px * args.scale, py * args.scale, pz * args.scale))
        frames.append(out)

        # foot travel, for stride length (feet are the planted points)
        name_to_node = {n.get("name"): i for i, n in enumerate(cg["nodes"])}
        for foot in ("foot.r", "foot.l"):
            ni = name_to_node.get(foot)
            if ni is not None and ci == 0:
                foot_worlds.append((f, foot, xform(wm(ni), (0, 0, 0))))

        # the hand attachment point, so carried objects can follow the hand
        # instead of hovering at a fixed offset. handslot.* is the rig's own
        # attachment node; hand.* is the fallback.
        for hand in ("handslot.l", "hand.l", "handslot.r", "hand.r"):
            ni = name_to_node.get(hand)
            if ni is not None:
                # full attachment transform = the "empty parented to a bone":
                # 3 unit-length axis columns (scale stripped) + position
                W = wm(ni)
                cols = []
                for c in range(3):
                    v = (W[c * 4], W[c * 4 + 1], W[c * 4 + 2])
                    n = (v[0] ** 2 + v[1] ** 2 + v[2] ** 2) ** 0.5 or 1.0
                    cols.append((v[0] / n, v[1] / n, v[2] / n))
                pos = (W[12] * args.scale, W[13] * args.scale, W[14] * args.scale)
                hand_worlds.append((cols, pos))
                if len(hand_worlds) == 1:
                    print(f"hand attachment baked from '{hand}'")
                break

    # --- stripify per mesh ---------------------------------------------------
    strip_buf, mesh_table = [], []
    flipped_total = 0
    oriented = []
    for name, tris, external, glow in mesh["mesh_tris"]:
        tris, nf = orient_tris(mesh["positions"], mesh["normals"], tris)
        flipped_total += nf
        oriented.append((name, tris, external, glow))
        # self-check: the strips must reproduce exactly the oriented triangles, same winding
        canon = lambda t: min(t, t[1:] + t[:1], t[2:] + t[:2])      # a triangle, whichever vertex it starts at
        want = sorted(canon(t) for t in tris)
        got = sorted(canon(t) for st in stripify(tris) for t in strip_tris(st))
        assert want == got, f"stripify changed the winding or lost triangles in mesh {name}"
    mesh["mesh_tris"] = oriented
    print(f"oriented triangles to outward winding: {flipped_total} flipped")
    for name, tris, external, glow in mesh["mesh_tris"]:
        strips = stripify(tris)
        first = len(mesh_table)
        for s in strips:
            strip_buf.append(len(s))
            strip_buf.extend(s)
        mesh_table.append((name, first, len(strips), external, glow))
    strip_verts = sum(mesh_table[i][2] and 0 for i in range(len(mesh_table)))  # placeholder
    submitted = sum(len(s) for _n, t, _e, _g in mesh["mesh_tris"] for s in stripify(t))
    if tri_total > 2000:
        sys.exit(f"ERROR: {tri_total} triangles exceeds the DS budget (~2048 polygons per frame; "
                 f"the engine silently drops the rest, so parts of the model vanish). "
                 f"Re-run with --target-tris 1900.")
    print(f"strips: {len(mesh_table)} meshes -> {sum(m[2] for m in mesh_table)} strips, "
          f"{submitted} vertex submissions (was {tri_total * 3})")

    # --- measurements -------------------------------------------------------
    if args.verbose:
        for name, a, b in mesh["ranges"]:
            xs = [p[0] for p in frames[0][a:b]]
            ys = [p[1] for p in frames[0][a:b]]
            zs = [p[2] for p in frames[0][a:b]]
            print(f"  {name:32} y {min(ys):6.2f}..{max(ys):<6.2f} "
                  f"x {min(xs):6.2f}..{max(xs):<6.2f} z {min(zs):6.2f}..{max(zs):<6.2f}")
    ys = [p[1] for p in frames[0]]
    height = max(ys) - min(ys)
    excursion = {}
    for foot in ("foot.r", "foot.l"):
        zs = [p[2] for (f, name, p) in foot_worlds if name == foot]
        xs = [p[0] for (f, name, p) in foot_worlds if name == foot]
        excursion[foot] = (max(xs) - min(xs), max(zs) - min(zs))
    print(f"model height {height:.3f} (scaled), foot excursion x/z "
          f"{excursion['foot.r'][0]:.3f}/{excursion['foot.r'][1]:.3f}")

    stride_axis = max(range(2), key=lambda a: excursion["foot.r"][a])
    stride = 2.0 * excursion["foot.r"][stride_axis]
    print(f"stride per cycle ~{stride:.3f} units (axis {'xz'[stride_axis]})")

    # --- write --------------------------------------------------------------
    os.makedirs(f"{args.out}/data", exist_ok=True)
    os.makedirs(f"{args.out}/include", exist_ok=True)

    def clamp16(v):
        return max(-32768, min(32767, int(round(v))))

    def w_v16(path, pts):
        with open(path, "wb") as fh:
            for p in pts:
                fh.write(struct.pack("<3h", *(clamp16(c * 4096) for c in p)))

    def w_uv(path, uv):
        with open(path, "wb") as fh:
            for u, v in uv:
                fh.write(struct.pack("<2h", clamp16(u * 4096), clamp16(v * 4096)))

    def w_idx(path, idx):
        with open(path, "wb") as fh:
            fh.write(struct.pack(f"<{len(idx)}H", *idx))

    base = f"{args.out}/data"
    with open(f"{base}/skeleton_frames.bin", "wb") as fh:
        for f in frames:
            for p in f:
                fh.write(struct.pack("<3h", *(clamp16(c * 4096) for c in p)))

    # idle = the cycle's first frame. Averaging poses looks tempting but is
    # wrong: skinning rotations make a mean of limb positions collapse towards
    # the body, so the character renders as a blob when standing still.
    idle = frames[0]
    w_v16(f"{base}/skeleton_idle.bin", idle)
    if args.texture:
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        from png_downscale import read_png
        tex_w, tex_h, tch, tpx = read_png(args.texture)
        # box-downscale to 256 so the sampling below matches what a DS texture
        # would have looked like
        size = 256
        sx, sy = tex_w // size, tex_h // size
        small = bytearray(size * size * tch)
        for y in range(size):
            for x in range(size):
                acc = [0] * tch
                for j in range(sy):
                    row = ((y * sy + j) * tex_w + x * sx) * tch
                    for i in range(sx):
                        for c in range(tch):
                            acc[c] += tpx[row + i * tch + c]
                n = sx * sy
                for c in range(tch):
                    small[(y * size + x) * tch + c] = acc[c] // n

        light = (0.32, 0.86, 0.40)
        ln = sum(c * c for c in light) ** 0.5
        light = tuple(c / ln for c in light)
        colours = []
        for v in range(vcount):
            u, vv = mesh["uvs"][v]
            tx = min(size - 1, max(0, int(u * size)))
            ty = min(size - 1, max(0, int((1.0 - vv) * size)))
            o = (ty * size + tx) * tch
            r, gg, b = small[o], small[o + 1], small[o + 2]
            nx, ny, nz = mesh["normals"][v]
            nn = (nx * nx + ny * ny + nz * nz) ** 0.5 or 1.0
            ndl = (nx * light[0] + ny * light[1] + nz * light[2]) / nn
            shade = 0.52 + 0.48 * max(0.0, ndl)
            r = min(255, int(r * shade)); gg = min(255, int(gg * shade)); b = min(255, int(b * shade))
            colours.append(((r >> 3) | ((gg >> 3) << 5) | ((b >> 3) << 10), r, gg, b))
        with open(f"{base}/skeleton_colors.bin", "wb") as fh:
            for c15, _, _, _ in colours:
                fh.write(struct.pack("<H", c15))
        print(f"baked {len(colours)} vertex colours from {args.texture}")

    # 12 x s16 per frame, 4.12: x-axis, y-axis, z-axis (3 each), then position
    with open(f"{base}/skeleton_hand.bin", "wb") as fh:
        for cols, pos in hand_worlds:
            vals = [c for col in cols for c in col] + list(pos)
            fh.write(struct.pack("<12h", *(clamp16(c * 4096) for c in vals)))
    c0, p0 = hand_worlds[0]
    print(f"hand transform: {len(hand_worlds)} frames; frame-0 axes "
          f"x={tuple(round(v,2) for v in c0[0])} y={tuple(round(v,2) for v in c0[1])} "
          f"z={tuple(round(v,2) for v in c0[2])}")

    mk = upper_mask(mesh)
    open(f"{base}/skeleton_mask.bin", "wb").write(bytes(mk))
    print(f"upper-body mask: {sum(1 for m in mk if m == 255)} full, "
          f"{sum(1 for m in mk if 0 < m < 255)} partial, {sum(1 for m in mk if m == 0)} lower / of {len(mk)}")

    w_uv(f"{base}/skeleton_uvs.bin", mesh["uvs"])
    with open(f"{base}/skeleton_strips.bin", "wb") as fh:
        fh.write(struct.pack(f"<{len(strip_buf)}H", *strip_buf))

    hdr = f"""/* generated by tools/glb2ds.py — do not edit */
#ifndef SKELETON_DATA_H
#define SKELETON_DATA_H

#define SKEL_VERT_COUNT   {vcount}
#define SKEL_FRAME_COUNT  {args.frames}
#define SKEL_TRIS         {tri_total}
#define SKEL_MESH_COUNT   {len(mesh['mesh_tris'])}
#define SKEL_HEIGHT       {height:.4f}f
#define SKEL_STRIDE       {stride:.4f}f     /* world units travelled per cycle */
#define SKEL_CLIP_SECONDS {duration:.4f}f

/* clips are baked back to back into one frame array */
{chr(10).join(f'#define SKEL_CLIP_{n.upper()} {i}' for i, (n, _f, _c, _l, _s) in enumerate(clip_table))}
#define SKEL_CLIP_COUNT {len(clip_table)}
typedef struct {{
    unsigned short first;      /* first frame in the global array */
    unsigned short count;
    unsigned char  loop;       /* 1: wraps last->first, 0: holds the last frame */
    float          seconds;    /* real duration of the baked span */
}} SkelClip;
static const SkelClip skelClips[SKEL_CLIP_COUNT] = {{
{chr(10).join(f'    {{{f}, {c}, {1 if l else 0}, {s:.4f}f}},  /* {n} */' for (n, f, c, l, s) in clip_table)}
}};

/* one drawable piece of the character; external = hood/cape (rigid extras) */
typedef struct {{
    const char *name;
    unsigned short firstStrip;
    unsigned short stripCount;
    unsigned char external;
    unsigned char glow;
}} SkelMeshInfo;

static const SkelMeshInfo skelMeshes[SKEL_MESH_COUNT] = {{
{chr(10).join(f'    {{"{n}", {f}, {c}, {e}, {gg}}},' for (n, f, c, e, gg) in mesh_table)}
}};

/* v16 fixed point: 1.0 == 4096 */
extern const signed char skeleton_frames_bin[];
extern const signed char skeleton_idle_bin[];
extern const signed char skeleton_hand_bin[];   /* 12 x s16 per frame: 3 axes + position (4.12) */
extern const unsigned char skeleton_mask_bin[]; /* per vertex: upper-body weight 0..255 */
extern const signed char skeleton_uvs_bin[];
extern const unsigned short skeleton_colors_bin[];
extern const unsigned short skeleton_strips_bin[];

#endif
"""
    open(f"{args.out}/include/skeleton_data.h", "w").write(hdr)

    total = os.path.getsize(f"{base}/skeleton_frames.bin")
    print(f"wrote {total / 1024:.0f} KB of baked frames + "
          f"{os.path.getsize(f'{base}/skeleton_strips.bin') / 1024:.0f} KB strips")


if __name__ == "__main__":
    main()
