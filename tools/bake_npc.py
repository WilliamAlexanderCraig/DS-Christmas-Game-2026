#!/usr/bin/env python3
"""Bake a second, textured, skinned character (the NPC) for the DS, driven by a clip that
belongs to ANOTHER rig (the KayKit skeleton's Idle_A).

Why not glb2ds.py: that tool bakes the one player character with per-vertex colours and
many clips. The NPC is a different rig (Mixamo-style bone names, an A-pose, an armature
scaled 0.01) with a painted face that per-vertex colour cannot hold, so it gets a real DS
texture and its own small runtime (source/npc.c).

Retargeting KayKit Idle_A (T-pose rig) onto this rig (A-pose rig), both facing +Z:
  * torso, legs, head: the skeleton's WORLD rotation relative to its own bind pose is
    applied on top of this rig's bind rotation (both stand upright, so the axes agree);
  * arms: the rest poses differ (T vs A), so rotation deltas would fold the arms through
    the body. Instead each arm bone is swung to point where the skeleton's arm points at
    that moment (a swing, no twist);
  * hips: the skeleton's hip displacement, scaled by the height ratio.
Every frame is then skinned to vertex positions (the DS has no skinning).

Outputs (little-endian) into --out/data and --out/include:
  npc_frames.bin  F x V x 3  s16 4.12
  npc_uvs.bin     V x 2      s16 texels*16 (libnds t16: 12.4), 256x256 texture
  npc_cols.bin    V          u16 RGB15 shade (modulates the texture)
  npc_strips.bin  [len, idx...]* winding-correct triangle strips
  npc_tex.bin     256*256    u16 RGB555 + opaque bit
  npc_data.h
"""
import argparse, io, math, os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import glb2ds as G
from PIL import Image, ImageDraw

# ---------------------------------------------------------------- quaternions (x, y, z, w)
def qmul(a, b):
    ax, ay, az, aw = a; bx, by, bz, bw = b
    return (aw*bx + ax*bw + ay*bz - az*by, aw*by - ax*bz + ay*bw + az*bx,
            aw*bz + ax*by - ay*bx + az*bw, aw*bw - ax*bx - ay*by - az*bz)
def qconj(a): return (-a[0], -a[1], -a[2], a[3])
def qnorm(a):
    n = math.sqrt(sum(c*c for c in a)) or 1.0
    return tuple(c/n for c in a)
def qslerp(a, b, t): return qnorm(G.quat_slerp(a, b, t))
def qrot(q, v):
    x, y, z, w = q; vx, vy, vz = v
    tx = 2*(y*vz - z*vy); ty = 2*(z*vx - x*vz); tz = 2*(x*vy - y*vx)
    return (vx + w*tx + (y*tz - z*ty), vy + w*ty + (z*tx - x*tz), vz + w*tz + (x*ty - y*tx))
def q_from_world(m):
    """rotation of a column-major 4x4 whose columns may be scaled"""
    cols = []
    for j in range(3):
        c = (m[j*4], m[j*4+1], m[j*4+2]); n = math.sqrt(sum(x*x for x in c)) or 1.0
        cols.append(tuple(x/n for x in c))
    r = [[cols[j][i] for j in range(3)] for i in range(3)]      # r[row][col]
    tr = r[0][0] + r[1][1] + r[2][2]
    if tr > 0:
        s = math.sqrt(tr + 1.0) * 2
        q = ((r[2][1]-r[1][2])/s, (r[0][2]-r[2][0])/s, (r[1][0]-r[0][1])/s, 0.25*s)
    elif r[0][0] > r[1][1] and r[0][0] > r[2][2]:
        s = math.sqrt(1.0 + r[0][0] - r[1][1] - r[2][2]) * 2
        q = (0.25*s, (r[0][1]+r[1][0])/s, (r[0][2]+r[2][0])/s, (r[2][1]-r[1][2])/s)
    elif r[1][1] > r[2][2]:
        s = math.sqrt(1.0 + r[1][1] - r[0][0] - r[2][2]) * 2
        q = ((r[0][1]+r[1][0])/s, 0.25*s, (r[1][2]+r[2][1])/s, (r[0][2]-r[2][0])/s)
    else:
        s = math.sqrt(1.0 + r[2][2] - r[0][0] - r[1][1]) * 2
        q = ((r[0][2]+r[2][0])/s, (r[1][2]+r[2][1])/s, 0.25*s, (r[1][0]-r[0][1])/s)
    return qnorm(q)
def vsub(a, b): return tuple(x-y for x, y in zip(a, b))
def vnorm(a):
    n = math.sqrt(sum(c*c for c in a)) or 1.0
    return tuple(c/n for c in a)
def vcross(a, b): return (a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0])
def vdot(a, b): return sum(x*y for x, y in zip(a, b))
def swing(a, b):
    """shortest rotation taking unit vector a to unit vector b"""
    c = vcross(a, b); s = math.sqrt(vdot(c, c)); d = vdot(a, b)
    if s < 1e-9:
        if d > 0: return (0, 0, 0, 1)
        ax = vnorm(vcross(a, (1, 0, 0) if abs(a[0]) < 0.9 else (0, 1, 0)))
        return (ax[0], ax[1], ax[2], 0.0)
    ang = math.atan2(s, d); ax = tuple(x/s for x in c)
    return (ax[0]*math.sin(ang/2), ax[1]*math.sin(ang/2), ax[2]*math.sin(ang/2), math.cos(ang/2))

# ---------------------------------------------------------------- the donor rig (KayKit)
class Donor:
    def __init__(self, char_glb, anim_glb, clip):
        self.g, _ = G.load_glb(char_glb)
        ag, ab = G.load_glb(anim_glb)
        self.tracks, self.duration = G.build_clip(ag, ab, clip)
        self.world_fn, self.parent = G.world_matrices(self.g)
        self.names = {i: n.get("name") for i, n in enumerate(self.g["nodes"])}
        self.by_name = {v: k for k, v in self.names.items()}
        self.rest = self._state({})

    def _state(self, tracks_at):
        nodes = self.g["nodes"]; cache = {}
        def world(i):
            if i in cache: return cache[i]
            n = nodes[i]; nm = n.get("name"); tr = tracks_at.get(nm, {})
            t = tr.get("translation", n.get("translation", (0, 0, 0)))
            q = tr.get("rotation", n.get("rotation", (0, 0, 0, 1)))
            s = tr.get("scale", n.get("scale", (1, 1, 1)))
            m = G.m_from_trs(t, q, s)
            w = G.m_mul(world(self.parent[i]), m) if i in self.parent else m
            cache[i] = w; return w
        return {self.names[i]: (q_from_world(world(i)), (world(i)[12], world(i)[13], world(i)[14]))
                for i in range(len(nodes)) if self.names[i]}

    def at(self, t):
        sampled = {nm: {p: G.sample(trk, t) for p, trk in d.items()} for nm, d in self.tracks.items()}
        return self._state(sampled)

# ---------------------------------------------------------------- texture
def make_texture(g, buf, size=256):
    """Base-colour atlas -> size x size RGB555, averaged ONLY over texels the mesh actually
    uses (a plain box filter drags the black background into every island edge), then the
    unused texels are filled from their neighbours so nearest sampling never finds black."""
    mat = g["materials"][g["meshes"][0]["primitives"][0].get("material", 0)]
    ti = mat["pbrMetallicRoughness"]["baseColorTexture"]["index"]
    im = g["images"][g["textures"][ti]["source"]]
    bv = g["bufferViews"][im["bufferView"]]
    src = Image.open(io.BytesIO(buf[bv.get("byteOffset", 0):bv.get("byteOffset", 0) + bv["byteLength"]])).convert("RGB")
    W, H = src.size
    prim = g["meshes"][0]["primitives"][0]
    uv = G.accessor(g, buf, prim["attributes"]["TEXCOORD_0"]); idx = G.accessor(g, buf, prim["indices"])
    mask = Image.new("L", (W, H), 0); d = ImageDraw.Draw(mask)
    for k in range(0, len(idx), 3):
        d.polygon([(uv[idx[k+j]][0]*W, uv[idx[k+j]][1]*H) for j in range(3)], fill=255)
    from PIL import ImageFilter, ImageChops
    mask = mask.filter(ImageFilter.MaxFilter(5))               # cover the pixel ring on island borders
    masked = ImageChops.multiply(src, Image.merge("RGB", (mask, mask, mask)))
    C = masked.resize((size, size), Image.BOX); M = mask.resize((size, size), Image.BOX)
    cp, mp = C.load(), M.load()
    out = [[None]*size for _ in range(size)]
    for y in range(size):
        for x in range(size):
            m = mp[x, y]
            if m > 6:
                r, gg, b = cp[x, y]; out[y][x] = (min(255, r*255//m), min(255, gg*255//m), min(255, b*255//m))
    for _ in range(12):                                         # grow into unused texels
        nxt = [row[:] for row in out]; changed = False
        for y in range(size):
            for x in range(size):
                if out[y][x] is None:
                    ns = [out[yy][xx] for yy in (y-1, y, y+1) for xx in (x-1, x, x+1)
                          if 0 <= yy < size and 0 <= xx < size and out[yy][xx] is not None]
                    if ns:
                        nxt[y][x] = tuple(sum(c[i] for c in ns)//len(ns) for i in range(3)); changed = True
        out = nxt
        if not changed: break
    for y in range(size):
        for x in range(size):
            if out[y][x] is None: out[y][x] = (0, 0, 0)
    return out

# ---------------------------------------------------------------- main
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--char", required=True)
    ap.add_argument("--donor-char", required=True)
    ap.add_argument("--donor-anim", required=True)
    ap.add_argument("--donor-clip", default="Idle_A")
    ap.add_argument("--frames", type=int, default=12)
    ap.add_argument("--out", required=True)
    ap.add_argument("--arms", choices=("point", "additive"), default="point")
    ap.add_argument("--preview", help="write a PNG contact sheet of the baked frames")
    a = ap.parse_args()

    g, buf = G.load_glb(a.char)
    nodes = g["nodes"]; skin = g["skins"][0]
    prim = g["meshes"][0]["primitives"][0]; at = prim["attributes"]
    pos = G.accessor(g, buf, at["POSITION"]); nrm = G.accessor(g, buf, at["NORMAL"])
    uvs = G.accessor(g, buf, at["TEXCOORD_0"]); J = G.accessor(g, buf, at["JOINTS_0"]); W = G.accessor(g, buf, at["WEIGHTS_0"])
    idx = G.accessor(g, buf, prim["indices"]); ibm = G.accessor(g, buf, skin["inverseBindMatrices"])
    tris = [(idx[k], idx[k+1], idx[k+2]) for k in range(0, len(idx), 3)]
    V = len(pos)
    jn = skin["joints"]; jslot = {n: k for k, n in enumerate(jn)}
    name = {i: n.get("name") for i, n in enumerate(nodes)}
    parent = {c: i for i, n in enumerate(nodes) for c in n.get("children", [])}
    world_fn, _ = G.world_matrices(g)

    donor = Donor(a.donor_char, a.donor_anim, a.donor_clip)
    krest = donor.rest
    kh = krest["hips"][1][1]

    # this rig's bind pose
    hrest_q = {i: q_from_world(world_fn(i)) for i in range(len(nodes))}
    hrest_p = {i: (world_fn(i)[12], world_fn(i)[13], world_fn(i)[14]) for i in range(len(nodes))}
    hrest_local = {i: (nodes[i].get("translation", (0, 0, 0)), nodes[i].get("rotation", (0, 0, 0, 1)),
                       nodes[i].get("scale", (1, 1, 1))) for i in range(len(nodes))}
    hid = {name[i]: i for i in range(len(nodes))}
    arm_w = G.m_from_trs((0, 0, 0), (0, 0, 0, 1), nodes[parent[hid["Hips"]]].get("scale", (1, 1, 1)))
    arm_scale = nodes[parent[hid["Hips"]]].get("scale", (1, 1, 1))[0]

    top = max(p[1] for p in pos); bottom = min(p[1] for p in pos)
    height_ratio = (top - bottom) / 2.222          # the player model is 2.222 tall (SKEL_HEIGHT)

    DELTA = {"Hips": "hips", "Spine02": "spine", "Spine": "chest", "Head": "head",
             "LeftUpLeg": "upperleg.l", "LeftLeg": "lowerleg.l", "LeftFoot": "foot.l", "LeftToeBase": "toes.l",
             "RightUpLeg": "upperleg.r", "RightLeg": "lowerleg.r", "RightFoot": "foot.r", "RightToeBase": "toes.r"}
    MIX = {"Spine01": ("spine", "chest"), "neck": ("chest", "head")}
    # arm bone -> (donor bone, donor child bone, this rig's child bone)
    POINT = {"LeftArm": ("upperarm.l", "lowerarm.l", "LeftForeArm"), "LeftForeArm": ("lowerarm.l", "wrist.l", "LeftHand"),
             "RightArm": ("upperarm.r", "lowerarm.r", "RightForeArm"), "RightForeArm": ("lowerarm.r", "wrist.r", "RightHand")}
    HANDFOLLOW = {"LeftHand": "LeftForeArm", "RightHand": "RightForeArm"}

    def build_frame(t):
        ks = donor.at(t)
        def delta(kn):
            return qmul(ks[kn][0], qconj(krest[kn][0]))
        qworld, Wm, swings = {}, {}, {}
        def visit(i, pq, pW):
            nm = name[i]
            T, Q, S = hrest_local[i]
            if nm == "Hips":
                dp = vsub(ks["hips"][1], krest["hips"][1])
                T = tuple(T[k] + dp[k] * height_ratio / arm_scale for k in range(3))
            target = None
            if nm in DELTA:
                target = qmul(delta(DELTA[nm]), hrest_q[i])
            elif nm in MIX:
                target = qmul(qslerp(delta(MIX[nm][0]), delta(MIX[nm][1]), 0.5), hrest_q[i])
            elif nm in POINT and a.arms == "point":
                kb, kc, hc = POINT[nm]
                dk = vnorm(vsub(ks[kc][1], ks[kb][1]))
                dh = vnorm(vsub(hrest_p[hid[hc]], hrest_p[i]))
                sw = swing(dh, dk); swings[nm] = sw
                target = qmul(sw, hrest_q[i])
            elif nm in HANDFOLLOW and a.arms == "point":
                target = qmul(swings[HANDFOLLOW[nm]], hrest_q[i])
            elif nm in POINT or nm in HANDFOLLOW:                      # additive arms: the donor's motion, this rig's pose
                kn = {"LeftArm": "upperarm.l", "LeftForeArm": "lowerarm.l", "LeftHand": "wrist.l",
                      "RightArm": "upperarm.r", "RightForeArm": "lowerarm.r", "RightHand": "wrist.r"}[nm]
                k0 = donor.at(0.0)
                target = qmul(qmul(ks[kn][0], qconj(k0[kn][0])), hrest_q[i])
            qw = target if target is not None else qmul(pq, Q)
            ql = qmul(qconj(pq), qw)
            Wm[i] = G.m_mul(pW, G.m_from_trs(T, ql, S)); qworld[i] = qw
            for c in nodes[i].get("children", []): visit(c, qw, Wm[i])
        root = parent[hid["Hips"]]
        visit(hid["Hips"], (0, 0, 0, 1), arm_w)
        out = []
        jm = [G.m_mul(Wm[n], list(ibm[k])) for k, n in enumerate(jn)]
        for v in range(V):
            acc = [0.0, 0.0, 0.0]; p = pos[v]
            for j, w in zip(J[v], W[v]):
                if w > 0:
                    m = jm[j]
                    acc[0] += w*(m[0]*p[0]+m[4]*p[1]+m[8]*p[2]+m[12]); acc[1] += w*(m[1]*p[0]+m[5]*p[1]+m[9]*p[2]+m[13])
                    acc[2] += w*(m[2]*p[0]+m[6]*p[1]+m[10]*p[2]+m[14])
            out.append(tuple(acc))
        return out

    frames = [build_frame(donor.duration * f / a.frames) for f in range(a.frames)]
    bind_err = max(math.dist(frames[0][v], pos[v]) for v in range(V))
    ys = [p[1] for fr in frames for p in fr]
    print(f"baked {a.frames} frames x {V} verts; height {top-bottom:.3f}; "
          f"frame range y {min(ys):.3f}..{max(ys):.3f}; frame0 vs her bind pose max {bind_err:.3f}")

    # winding: orient against vertex normals, then winding-correct strips (same tools as the player)
    tris, flipped = G.orient_tris(pos, nrm, tris)
    strips = G.stripify(tris)
    canon = lambda t: min(t, t[1:] + t[:1], t[2:] + t[:2])
    assert sorted(canon(t) for t in tris) == sorted(canon(t) for st in strips for t in G.strip_tris(st))
    print(f"{len(tris)} tris ({flipped} re-oriented) -> {len(strips)} strips, {sum(len(s) for s in strips)} vertex submissions")

    # shade (same light as the player's bake) modulates the texture
    light = vnorm((0.32, 0.86, 0.40))
    cols = []
    for v in range(V):
        n = vnorm(nrm[v]); shade = 0.52 + 0.48 * max(0.0, vdot(n, light))
        c = min(31, int(round(shade * 31)))
        cols.append(c | (c << 5) | (c << 10))

    tex = make_texture(g, buf, 256)

    base = a.out
    os.makedirs(f"{base}/data", exist_ok=True); os.makedirs(f"{base}/include", exist_ok=True)
    def s16(x): return max(-32768, min(32767, int(round(x * 4096))))
    with open(f"{base}/data/npc_frames.bin", "wb") as fh:
        for fr in frames:
            for p in fr: fh.write(struct.pack("<3h", *(s16(c) for c in p)))
    with open(f"{base}/data/npc_uvs.bin", "wb") as fh:
        for u, vv in uvs: fh.write(struct.pack("<2h", max(0, min(4095, int(u*256*16))), max(0, min(4095, int(vv*256*16)))))
    with open(f"{base}/data/npc_cols.bin", "wb") as fh:
        for c in cols: fh.write(struct.pack("<H", c))
    buf_s = []
    for s in strips: buf_s.append(len(s)); buf_s.extend(s)
    with open(f"{base}/data/npc_strips.bin", "wb") as fh: fh.write(struct.pack(f"<{len(buf_s)}H", *buf_s))
    with open(f"{base}/data/npc_tex.bin", "wb") as fh:
        for y in range(256):
            for x in range(256):
                r, gg, b = tex[y][x]
                fh.write(struct.pack("<H", (r >> 3) | ((gg >> 3) << 5) | ((b >> 3) << 10) | 0x8000))
    with open(f"{base}/include/npc_data.h", "w") as fh:
        fh.write(f"""/* generated by tools/bake_npc.py: do not edit */
#ifndef NPC_DATA_H
#define NPC_DATA_H
#define NPC_VERT_COUNT   {V}
#define NPC_FRAME_COUNT  {a.frames}
#define NPC_STRIP_COUNT  {len(strips)}
#define NPC_HEIGHT       {top - bottom:.4f}f     /* model units, feet at y = 0 */
#define NPC_CLIP_SECONDS {donor.duration:.4f}f
extern const signed char npc_frames_bin[];
extern const signed char npc_uvs_bin[];
extern const unsigned short npc_cols_bin[];
extern const unsigned short npc_strips_bin[];
extern const unsigned short npc_tex_bin[];
#endif
""")
    print("wrote", base)

    if a.preview:                                                  # front and side contact sheet
        sheet_frames = [0, a.frames // 4, a.frames // 2, 3 * a.frames // 4]
        S = 220; im = Image.new("RGB", (S * len(sheet_frames), S * 2), (200, 215, 235)); dr = ImageDraw.Draw(im)
        def tex_at(u, v):
            return tex[min(255, int(v*256))][min(255, int(u*256))]
        for ci, f in enumerate(sheet_frames):
            fr = frames[f]
            for ri, view in enumerate(("front", "side")):
                items = []
                for (i0, i1, i2) in tris:
                    P = [fr[i0], fr[i1], fr[i2]]
                    cu = sum(uvs[k][0] for k in (i0, i1, i2))/3; cv = sum(uvs[k][1] for k in (i0, i1, i2))/3
                    col = tex_at(cu, cv)
                    items.append((P, col))
                scale = S * 0.85 / 1.9
                def proj(p):
                    x = p[0] if view == "front" else -p[2]
                    return (ci*S + S/2 + x*scale, ri*S + S*0.95 - p[1]*scale)
                def depth(P): return sum((p[2] if view == "front" else p[0]) for p in P)/3
                for P, col in sorted(items, key=lambda it: depth(it[0])):
                    dr.polygon([proj(p) for p in P], fill=col)
        im.save(a.preview); print("preview", a.preview)

if __name__ == "__main__":
    main()
