#!/usr/bin/env python3
"""bake_alice.py - bake the KayKit rig's animation clips onto Alice (the Meshy/Mixamo biker), for the DS.

The game plays clips by index (skelClips[]: first frame + count), so Alice is baked with the SAME 95 frames in the
SAME order as the skeleton, from the SAME clip files, and none of the animation code has to change.

How a clip crosses from one rig to the other (both rigs face +Z, stand upright, left = +X):
  * torso, head, legs, feet   target world rotation = donor's world rotation DELTA from its bind pose, applied to the
                              target's bind pose. (Spine1 and Neck, which the donor lacks, take the halfway slerp.)
  * arms (arm, forearm)       the donor stands in a T-pose and Alice in an A-pose, so rotation deltas would fold the
                              arm through the body. Instead each segment is SWUNG from its own bind direction to where the
                              donor's matching segment points, with no twist. The hand follows the forearm.
  * hips                      the donor's hip displacement x (biker leg length / donor leg length), so the feet stay planted.
  * positions                 forward kinematics: child = parent + D(parent) * (bind offset), so bone lengths never change.
Then the usual skinning with Alice's own weights, a per-vertex upper-body mask (for the additive throw overlay) and the
hand attachment matrix (12 x s16, the slot the crate / sword / stone hang from).

    bake_alice.py MODEL.glb LAYOUT.json OUT.c [--scale S] [--tex direct|pal16] [--sheet out.png]
"""
import argparse, json, os, sys
import numpy as np
from PIL import Image, ImageDraw
from scipy.spatial.transform import Rotation as Rot, Slerp

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import remesh_glb as R
import glb2ds as G
import unwrap_ds as U

KAY = "/opt/data/nds-dev/assets/kaykit/KayKit_Skeletons_1.1_FREE"
ANIM = KAY + "/Animations/gltf/Rig_Medium"
# the same list as scripts/bake_character.sh (NAME, file, clip, frames, loop, t0, t1, flags)
CLIPS = [
    ("WALK", "MovementBasic", "Walking_A", 18, True, None, None, ""),
    ("IDLE", "General", "Idle_A", 12, True, None, None, ""),
    ("JUMPSTART", "MovementBasic", "Jump_Start", 6, False, 0.20, 0.50, ""),
    ("JUMPAIR", "MovementBasic", "Jump_Idle", 8, True, None, None, ""),
    ("JUMPLAND", "MovementBasic", "Jump_Land", 8, False, None, None, ""),
    ("THROWREF", "General", "Throw", 1, False, None, None, "mirror+lock"),
    ("THROW", "General", "Throw", 26, False, 0.30, 1.366, "mirror+lock"),
    ("RUN", "MovementBasic", "Running_A", 16, True, None, None, ""),
]

# Alice joint -> how it is driven
UPPER = {"Spine", "Spine1", "Spine2", "Neck", "Head", "HeadTop_End", "headfront", "LeftShoulder", "RightShoulder",
         "LeftArm", "LeftForeArm", "LeftHand", "RightArm", "RightForeArm", "RightHand"}


def mat4(m):                        # glb2ds column-major list -> numpy
    return np.array(m, np.float64).reshape(4, 4).T


def rot_between(a, b):
    """Shortest rotation taking direction a to direction b."""
    a = a / np.linalg.norm(a); b = b / np.linalg.norm(b)
    c = float(np.dot(a, b))
    if c > 0.999999:
        return np.eye(3)
    if c < -0.999999:
        ax = np.cross(a, [1, 0, 0]);
        if np.linalg.norm(ax) < 1e-3: ax = np.cross(a, [0, 1, 0])
        return Rot.from_rotvec(ax / np.linalg.norm(ax) * np.pi).as_matrix()
    ax = np.cross(a, b); ax /= np.linalg.norm(ax)
    return Rot.from_rotvec(ax * np.arccos(c)).as_matrix()


def slerp_mat(A, B, t):
    r = Rot.from_matrix(np.stack([A, B]))
    return Slerp([0, 1], r)([t]).as_matrix()[0]


class Donor:
    """KayKit rig: bind pose from the character file, per-time world transforms from a clip's tracks."""
    def __init__(self):
        self.g, _ = G.load_glb(KAY + "/characters/gltf/Skeleton_Rogue.glb")
        _w, self.parent = G.world_matrices(self.g)
        self.idx = {n.get("name"): i for i, n in enumerate(self.g["nodes"])}
        self.bind = {nm: self.world(nm, {}, 0.0) for nm in self.idx}

    def world(self, name, tracks, t):
        nodes, parent = self.g["nodes"], self.parent
        cache = {}
        def w(i):
            if i in cache: return cache[i]
            n = nodes[i]; tr = tracks.get(n.get("name"), {})
            T = G.sample(tr["translation"], t) if "translation" in tr else n.get("translation", (0, 0, 0))
            Q = G.sample(tr["rotation"], t) if "rotation" in tr else n.get("rotation", (0, 0, 0, 1))
            S = G.sample(tr["scale"], t) if "scale" in tr else n.get("scale", (1, 1, 1))
            L = mat4(G.m_from_trs(T, Q, S))
            cache[i] = w(parent[i]) @ L if i in parent else L
            return cache[i]
        return w(self.idx[name])

    def pose(self, tracks, t):
        return {nm: self.world(nm, tracks, t) for nm in self.idx}


class Hero:
    """Alice's skeleton: bind world matrices, inverse binds, hierarchy, per-vertex skin."""
    def __init__(self, path, first):
        js, b = R.read_glb(path)
        self.js = js
        sk = js["skins"][0]
        self.joints = sk["joints"]
        self.names = [js["nodes"][j].get("name", "").replace("mixamorig:", "") for j in self.joints]
        self.ibm = R.read_accessor(js, b, sk["inverseBindMatrices"]).astype(np.float64).reshape(-1, 4, 4).transpose(0, 2, 1)
        nodes = js["nodes"]
        self.parent = {}
        for i, n in enumerate(nodes):
            for c in n.get("children", []):
                self.parent[c] = i
        cache = {}
        def w(i):
            if i in cache: return cache[i]
            n = nodes[i]
            L = np.array(n["matrix"], np.float64).reshape(4, 4).T if "matrix" in n else \
                mat4(G.m_from_trs(n.get("translation", (0, 0, 0)), n.get("rotation", (0, 0, 0, 1)), n.get("scale", (1, 1, 1))))
            cache[i] = w(self.parent[i]) @ L if i in self.parent else L
            return cache[i]
        self.W = np.stack([w(j) for j in self.joints])
        self.jparent = [self.joints.index(self.parent[j]) if self.parent.get(j) in self.joints else -1 for j in self.joints]
        pr = js["meshes"][0]["primitives"][0]; A = pr["attributes"]
        self.pos = R.read_accessor(js, b, A["POSITION"]).astype(np.float64)
        self.jts = R.read_accessor(js, b, A["JOINTS_0"]).astype(np.int64)
        self.wts = R.read_accessor(js, b, A["WEIGHTS_0"]).astype(np.float64)
        self.first = first
        self.n = {nm: k for k, nm in enumerate(self.names)}

    def t(self, nm): return self.W[self.n[nm], :3, 3]

    def skin(self, Dm, tnow):
        """Skinned positions of the file's vertices for per-joint world rotation deltas Dm and joint positions tnow."""
        J = np.zeros((len(self.joints), 4, 4)); J[:, 3, 3] = 1
        for k in range(len(self.joints)):
            J[k, :3, :3] = Dm[k] @ self.W[k, :3, :3]
            J[k, :3, 3] = tnow[k]
        M = J @ self.ibm
        acc = np.zeros_like(self.pos)
        for c in range(4):
            m = M[self.jts[:, c]]
            acc += (np.einsum("nij,nj->ni", m[:, :3, :3], self.pos) + m[:, :3, 3]) * self.wts[:, c:c + 1]
        return acc


def retarget(H, D, dpose, dbind):
    """World rotation deltas + joint positions of Alice for one donor pose."""
    dw = lambda nm: dpose[nm]
    delta = lambda nm: dw(nm)[:3, :3] @ np.linalg.inv(dbind[nm][:3, :3])
    pos = lambda nm: dw(nm)[:3, 3]
    n = len(H.names)
    Dm = [np.eye(3)] * n
    T = {}
    def setD(nm, M): Dm[H.n[nm]] = M
    getD = lambda nm: Dm[H.n[nm]]
    setD("Hips", delta("hips"))
    setD("Spine", delta("spine"))
    setD("Spine2", delta("chest"))
    setD("Spine1", slerp_mat(delta("spine"), delta("chest"), 0.5))
    setD("Head", delta("head"))
    setD("Neck", slerp_mat(delta("chest"), delta("head"), 0.5))
    for nm in ("HeadTop_End", "headfront"):
        setD(nm, getD("Head"))
    for side, ds in (("Left", "l"), ("Right", "r")):
        setD(side + "Shoulder", getD("Spine2"))
        # arms: swing each segment from its bind direction to where the donor's segment points (no twist)
        for seg, nxt, d0, d1 in (("Arm", "ForeArm", "upperarm", "lowerarm"), ("ForeArm", "Hand", "lowerarm", "hand")):
            par = getD(side + "Shoulder") if seg == "Arm" else getD(side + "Arm")
            bind_dir = H.t(side + nxt) - H.t(side + seg)
            want = pos(f"{d1}.{ds}") - pos(f"{d0}.{ds}")
            S = rot_between(par @ bind_dir, want)
            setD(side + seg, S @ par)
        setD(side + "Hand", getD(side + "ForeArm"))
        setD(side + "UpLeg", delta(f"upperleg.{ds}"))      # placeholders: the legs are solved by IK below
        setD(side + "Leg", delta(f"lowerleg.{ds}"))
        setD(side + "Foot", delta(f"foot.{ds}"))
        setD(side + "ToeBase", delta(f"toes.{ds}"))
    # positions by forward kinematics; the legs by two-bone IK (see below)
    Uv = lambda M, v: M @ v
    r = ((H.t("LeftFoot") - H.t("LeftUpLeg")) @ np.array([0, 1, 0])) / ((dbind["foot.l"][:3, 3] - dbind["upperleg.l"][:3, 3]) @ np.array([0, 1, 0]))
    hips_now = H.t("Hips") + r * (pos("hips") - dbind["hips"][:3, 3])
    tnow = np.zeros((n, 3))
    ik = {}
    for k in range(n):                                         # parents precede children in the joint list
        p = H.jparent[k]
        nm = H.names[k]
        if nm == "Hips":
            tnow[k] = hips_now
        elif p < 0:
            tnow[k] = H.W[k, :3, 3]
        else:
            tnow[k] = tnow[p] + Dm[p] @ (H.W[k, :3, 3] - H.W[p, :3, 3])
        if nm in ("LeftUpLeg", "RightUpLeg"):                   # solve this leg now: its hip position is final
            side, ds = nm[:-5], ("l" if nm.startswith("Left") else "r")
            hip = tnow[k]
            Hb, Kb, Fb = H.t(side + "UpLeg"), H.t(side + "Leg"), H.t(side + "Foot")
            L1, L2 = np.linalg.norm(Kb - Hb), np.linalg.norm(Fb - Kb)
            vd = pos(f"foot.{ds}") - pos(f"upperleg.{ds}"); vb = dbind[f"foot.{ds}"][:3, 3] - dbind[f"upperleg.{ds}"][:3, 3]
            A = hip + (Fb - Hb) + r * (vd - vb)                 # where the ankle goes: the donor's foot motion, scaled to this leg
            d = np.linalg.norm(A - hip)
            if d > (L1 + L2) * 0.999:
                A = hip + (A - hip) / d * (L1 + L2) * 0.999; d = (L1 + L2) * 0.999
            u = (A - hip) / d
            pole = delta(f"upperleg.{ds}") @ np.array([0.0, 0.0, 1.0])     # the way the donor's knee faces
            pp = pole - u * (u @ pole); pp /= np.linalg.norm(pp)
            a = (L1 * L1 - L2 * L2 + d * d) / (2 * d); h = np.sqrt(max(L1 * L1 - a * a, 0.0))
            knee = hip + a * u + h * pp
            def frame(e1, z):
                e1 = e1 / np.linalg.norm(e1); e2 = z - e1 * (e1 @ z); e2 /= np.linalg.norm(e2)
                return np.stack([e1, e2, np.cross(e1, e2)], 1)
            zb = np.array([0.0, 0.0, 1.0])
            Dm[k] = frame(knee - hip, pole) @ frame(Kb - Hb, zb).T
            Dm[H.n[side + "Leg"]] = frame(A - knee, pole) @ frame(Fb - Kb, zb).T
            ik[side] = (knee, A)
    for side, (knee, A) in ik.items():                          # the IK joints are exact; everything below them follows by FK
        tnow[H.n[side + "Leg"]] = knee
        tnow[H.n[side + "Foot"]] = A
        tnow[H.n[side + "ToeBase"]] = A + Dm[H.n[side + "Foot"]] @ (H.W[H.n[side + "ToeBase"], :3, 3] - H.W[H.n[side + "Foot"], :3, 3])
    return Dm, tnow


def apply_pose(H, pose):
    """The pose editor's JSON (docs/poser, 'alice-pose') -> (D, tnow) in the form Hero.skin() takes: per-joint WORLD rotation deltas
    from the bind pose, and joint positions. The editor stores per-bone LOCAL delta quaternions (x y z w) applied on the bind local
    rotation, plus a hips offset in metres; bones are rigid (translations never change except the hips), so this is plain FK on
    the scale-free bind rotations. docs/poser/poser.js does the same arithmetic in three.js; tools/check_pose_parity.py checks
    that the two give the same vertices."""
    n = len(H.names)
    Rb = np.zeros((n, 3, 3)); tb = H.W[:, :3, 3].copy()
    for k in range(n):
        M = H.W[k, :3, :3]
        Rb[k] = M / np.linalg.norm(M, axis=0, keepdims=True)
    Rn = np.zeros((n, 3, 3)); tn = np.zeros((n, 3)); D = []
    for k in range(n):
        p = H.jparent[k]
        Rl = Rb[k] if p < 0 else Rb[p].T @ Rb[k]
        tl = tb[k] if p < 0 else Rb[p].T @ (tb[k] - tb[p])
        q = pose.get("rot", {}).get(H.names[k])
        dq = Rot.from_quat(q).as_matrix() if q else np.eye(3)
        if p < 0:
            Rn[k] = Rl @ dq
            tn[k] = tl + np.array(pose.get("hips", [0, 0, 0]), float)
        else:
            Rn[k] = Rn[p] @ Rl @ dq
            tn[k] = tn[p] + Rn[p] @ tl
        D.append(Rn[k] @ Rb[k].T)
    return D, tn


def gait(H, donor, tracks, dur, scale, samples=240):
    """stride (model units per cycle, from the PLANTED foot) and the right-foot contact phase, as clip_gait.py measures them."""
    zr, ys, zs = [], {"L": [], "R": []}, {"L": [], "R": []}
    for s in range(samples):
        t = dur * s / samples
        dp = donor.pose(tracks, t)
        Dm, tn = retarget(H, None, dp, donor.bind)
        for sd, nm in (("L", "LeftFoot"), ("R", "RightFoot")):
            p = tn[H.n[nm]] * scale
            ys[sd].append(p[1]); zs[sd].append(p[2])
    contact = int(np.argmax(zs["R"])) / samples
    out = []
    for thr in (0.05, 0.10, 0.20):
        per = []
        for sd in "LR":
            lo, hi = min(ys[sd]), max(ys[sd])
            c = {i for i, y in enumerate(ys[sd]) if y <= lo + thr * (hi - lo)}
            vs = [(zs[sd][(i + 1) % samples] - zs[sd][i]) / (dur / samples) for i in c if (i + 1) % samples in c]
            per.append(-sum(vs) / len(vs) * dur)
        out.append(sum(per) / 2)
    return out, contact


def quant16(img, k=16, power=0.5, iters=30):
    """Weighted k-means palette. Median cut gives every colour a share proportional to its area, so the 12 blue eye texels
    vanish into the skin; weighting by count**power keeps the small, important colours. Returns (palette [k,3], indices [T,T])."""
    a = np.asarray(img.convert("RGB")).astype(np.float64)
    flat = a.reshape(-1, 3)
    u, inv, cnt = np.unique(flat, axis=0, return_inverse=True, return_counts=True)
    w = cnt.astype(np.float64) ** power
    cen = [u[np.argmax(w)]]
    for _ in range(1, min(k, len(u))):                      # farthest-point seeding, weighted
        d = np.min([((u - c) ** 2).sum(1) for c in cen], axis=0)
        cen.append(u[np.argmax(d * w)])
    cen = np.array(cen)
    for _ in range(iters):
        d = ((u[:, None, :] - cen[None]) ** 2).sum(2)
        lab = d.argmin(1)
        for j in range(len(cen)):
            m = lab == j
            if m.any(): cen[j] = (u[m] * w[m, None]).sum(0) / w[m].sum()
    d = ((u[:, None, :] - cen[None]) ** 2).sum(2)
    lab = d.argmin(1)
    pal = np.clip(np.round(cen), 0, 255).astype(int)
    if len(pal) < k: pal = np.vstack([pal, np.zeros((k - len(pal), 3), int)])
    return pal, lab[inv.reshape(-1)].reshape(a.shape[:2]).astype(np.uint8)


def rgb15(c):
    return ((int(c[0]) >> 3) | ((int(c[1]) >> 3) << 5) | ((int(c[2]) >> 3) << 10) | 0x8000)


def render(P, F, Cn, size=220, yaw=0.0, bg=(30, 34, 44), span=2.4):
    """Painter's-algorithm flat render of positions P [V,3] with faces F; for contact sheets only."""
    c, s = np.cos(yaw), np.sin(yaw)
    Rm = np.array([[c, 0, s], [0, 1, 0], [-s, 0, c]])
    Q = P @ Rm.T
    img = Image.new("RGB", (size, size), bg); d = ImageDraw.Draw(img)
    sc = size / span
    X = size / 2 + Q[:, 0] * sc; Y = size * 0.93 - Q[:, 1] * sc
    tri = Q[F]
    nrm = np.cross(tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0]); nrm /= np.linalg.norm(nrm, axis=1, keepdims=True) + 1e-9
    order = np.argsort(-tri[:, :, 2].mean(1))
    for k in order:
        if nrm[k, 2] < -0.02: continue
        sh = 0.45 + 0.55 * max(0.0, nrm[k, 2] * 0.8 + nrm[k, 1] * 0.4)
        col = tuple(int(v * sh) for v in Cn[k])
        d.polygon([(X[i], Y[i]) for i in F[k]], fill=col)
    return img


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("model"); ap.add_argument("layout"); ap.add_argument("out")
    ap.add_argument("--scale", type=float, default=0.0, help="model units per biker metre (0 = match the skeleton's height)")
    ap.add_argument("--name", default="alice")
    ap.add_argument("--tex", default="direct", choices=["direct", "pal16"])
    ap.add_argument("--sheet", default="")
    ap.add_argument("--skel-height", type=float, default=2.1767)
    ap.add_argument("--ride", default="", help="pose.json from docs/poser: baked as ONE extra frame after the clips (index = the number of clip frames)")
    args = ap.parse_args()
    name = args.name

    pos, _, idx, _ = U.load_mesh(args.model)
    P, F, first = U.weld(pos, idx)
    lay = json.load(open(args.layout))
    H = Hero(args.model, first)
    nv = len(P)
    donor = Donor()

    # --- sanity: with no deformation the skin must reproduce the file's own vertices exactly
    I3 = [np.eye(3)] * len(H.names)
    bind = H.skin(I3, H.W[:, :3, 3])
    err = np.abs(bind - H.pos).max()
    print(f"bind pose reproduces the mesh to {err:.2e}")
    assert err < 1e-4, "skinning with identity deltas does not give back the mesh"

    hgt = H.pos[:, 1].max() - H.pos[:, 1].min()
    scale = args.scale or args.skel_height / hgt
    cx = np.array([0.0, 0.0, H.t("Hips")[2]])                  # centre on the hips (the skeleton's origin is its hips)
    print(f"Alice height {hgt:.3f} m -> model scale {scale:.3f} (model height {hgt * scale:.3f}, skeleton {args.skel_height})")
    reach = ((H.t("LeftFoot") - H.t("LeftUpLeg"))[1]) / ((donor.bind["foot.l"][1, 3] - donor.bind["upperleg.l"][1, 3]))
    print(f"leg reach ratio (biker / donor, thigh joint to ankle) {reach:.3f}; stride factor k = {reach * scale:.3f}")

    # --- every clip, in the order the game indexes them
    frames, hands, gaitinfo = [], [], {}
    clip_table = []
    for (cname, fname, clip, nfr, loop, t0, t1, flags) in CLIPS:
        ag, ab = G.load_glb(f"{ANIM}/Rig_Medium_{fname}.glb")
        tracks, dur = G.build_clip(ag, ab, clip)
        if "mirror" in flags: tracks = G.mirror_tracks(tracks)
        if "lock" in flags: tracks = G.lock_lower(tracks, 0.0)
        a = 0.0 if t0 is None else t0; b_ = dur if t1 is None else t1
        clip_table.append((cname, sum(c[2] for c in clip_table), nfr, loop, b_ - a))
        for f in range(nfr):
            t = a + (b_ - a) * f / nfr if loop else a + (b_ - a) * f / max(1, nfr - 1)
            dp = donor.pose(tracks, t)
            Dm, tn = retarget(H, None, dp, donor.bind)
            sk = H.skin(Dm, tn)[first]
            frames.append((sk - cx) * scale)
            # the hand slot: the donor's slot axes, at Alice's hand + the donor's own palm offset
            sl = dp["handslot.l"]; hd = dp["hand.l"]
            axes = sl[:3, :3] / np.linalg.norm(sl[:3, :3], axis=0, keepdims=True)
            hp = (tn[H.n["LeftHand"]] - cx) * scale + (sl[:3, 3] - hd[:3, 3])
            hands.append(np.concatenate([axes.T.reshape(-1), hp]))
        if cname in ("WALK", "RUN"):
            gaitinfo[cname] = gait(H, donor, tracks, dur, scale)
    ride_frame = -1
    if args.ride:                                               # the rider's pose, from the web pose editor
        rp = json.load(open(args.ride))
        D, tn = apply_pose(H, rp)
        ride_frame = len(frames)
        frames.append((H.skin(D, tn)[first] - cx) * scale)
        hands.append(hands[clip_table[1][1]])                    # no hand matrix is needed for it (the rider holds nothing): idle's
        print(f"ride pose '{rp.get('name')}' baked as frame {ride_frame}; rider offset {rp.get('rider')}")
    frames = np.array(frames)                                   # [95 (+1), nv, 3]
    hands = np.array(hands)
    print(f"{len(frames)} frames; clip table {[(c[0], c[1], c[2]) for c in clip_table]}")
    for k, (strides, contact) in gaitinfo.items():
        print(f"{k}: planted-foot stride {strides[0]:.3f} / {strides[1]:.3f} / {strides[2]:.3f} model units per cycle, contact phase {contact:.3f}")
    assert np.abs(frames).max() * 4096 < 32767, "frame positions overflow s16"
    print(f"bounds x {frames[:, :, 0].min():.2f}..{frames[:, :, 0].max():.2f}  y {frames[:, :, 1].min():.2f}..{frames[:, :, 1].max():.2f}"
          f"  z {frames[:, :, 2].min():.2f}..{frames[:, :, 2].max():.2f}")

    # --- upper-body mask per welded vertex (0..255)
    up = {k for k, nm in enumerate(H.names) if nm in UPPER}
    mask = np.zeros(nv, np.int64)
    for i in range(nv):
        v = first[i]
        mask[i] = int(np.clip(round(sum(H.wts[v, c] for c in range(4) if H.jts[v, c] in up) * 255), 0, 255))

    # --- textures (per part), triangles, per-corner UVs
    parts = []
    for g, part in enumerate(lay["parts"]):
        T = lay["sizes"][g]
        tris = np.array(part["tris"], np.int64)
        uvp = np.array(part["uv"], np.float64)
        assert uvp.min() >= -1e-3 and uvp.max() <= T + 1e-3
        t16 = np.clip(np.round(uvp * 16), 0, T * 16).astype(int)
        img = Image.open(part["atlas"]).convert("RGB")
        assert img.size == (T, T)
        parts.append((T, F[tris], t16, img))

    with open(args.out, "w") as f:
        f.write(f"#include <nds.h>\n/* generated by tools/bake_alice.py: {os.path.basename(args.model)} driven by the KayKit clips */\n")
        f.write(f"const int {name}_NVERT = {nv};\nconst int {name}_NFRAME = {len(frames)};\n")
        f.write(f"const s16 {name}_frames[{len(frames)}][{nv}][3] = {{\n")
        for fr in frames:
            f.write(" {" + ",".join("{" + ",".join(str(int(round(v * 4096))) for v in p) + "}" for p in fr) + "},\n")
        f.write("};\n")
        f.write(f"const s16 {name}_hand[{len(frames)}][12] = {{\n")
        for h in hands:
            f.write(" {" + ",".join(str(int(round(v * 4096))) for v in h) + "},\n")
        f.write("};\n")
        f.write(f"const u8 {name}_mask[{nv}] = {{" + ",".join(str(int(v)) for v in mask) + "};\n")
        for g, (T, tri, t16, img) in enumerate(parts):
            f.write(f"const int {name}_N{g} = {len(tri)};\nconst int {name}_TEX{g} = {T};\n")
            f.write(f"const s16 {name}_tri{g}[{len(tri)}][3] = {{\n " + ",".join("{" + ",".join(str(int(v)) for v in t) + "}" for t in tri) + "\n};\n")
            f.write(f"const s16 {name}_tuv{g}[{len(tri)}][6] = {{\n " + ",".join("{" + ",".join(str(int(v)) for v in t.reshape(-1)) + "}" for t in t16) + "\n};\n")
            if args.tex == "direct":
                a = np.asarray(img)
                f.write(f"const u16 {name}_tex{g}[{T * T}] = {{\n")
                for y in range(T):
                    f.write(" " + ",".join(str(rgb15(a[y, x])) for x in range(T)) + ",\n")
                f.write("};\n")
            else:
                pal, ix = quant16(img)
                packed = (ix[:, 0::2] | (ix[:, 1::2] << 4)).astype(np.uint8)   # two texels per byte, the left one in the low nibble
                words = packed.reshape(-1, 2)
                f.write(f"const u16 {name}_pal{g}[16] = {{" + ",".join(str(rgb15(c) & 0x7FFF) for c in pal) + "};\n")
                f.write(f"const u16 {name}_tex{g}[{T * T // 4}] = {{\n " + ",".join(str(int(w[0]) | (int(w[1]) << 8)) for w in words) + "\n};\n")
    base = args.out.rsplit(".", 1)[0]
    meta = dict(k=reach * scale, scale=scale, nv=nv)
    with open(base + ".h", "w") as f:
        f.write(f"#ifndef {name.upper()}_DS_H\n#define {name.upper()}_DS_H\n#include <nds.h>\n")
        f.write(f"#define {name.upper()}_PAL16 {1 if args.tex == 'pal16' else 0}\n")
        f.write(f"#define {name.upper()}_PARTS {len(parts)}\n")
        if ride_frame >= 0:
            r = rp.get("rider", [0, 0.3, -0.12])
            f.write(f"#define {name.upper()}_RIDE_FRAME {ride_frame}   /* the riding pose: one frame after the clips, from {os.path.basename(args.ride)} */\n")
            f.write(f"#define {name.upper()}_RIDE_X {r[0]:.4f}f\n#define {name.upper()}_RIDE_Y {r[1]:.4f}f\n#define {name.upper()}_RIDE_Z {r[2]:.4f}f   /* where she sits, bike frame, game units */\n")
        f.write(f"#define {name.upper()}_STRIDE_K {meta['k']:.5f}f   /* walk/run stride vs the skeleton's: foot travel scales with leg reach x model scale */\n")
        f.write(f"extern const int {name}_NVERT, {name}_NFRAME;\nextern const s16 {name}_frames[][{nv}][3];\n")
        f.write(f"extern const s16 {name}_hand[][12];\nextern const u8 {name}_mask[];\n")
        for g in range(len(parts)):
            f.write(f"extern const int {name}_N{g}, {name}_TEX{g};\nextern const s16 {name}_tri{g}[][3];\nextern const s16 {name}_tuv{g}[][6];\n")
            f.write(f"extern const u16 {name}_tex{g}[];\n")
            if args.tex == "pal16": f.write(f"extern const u16 {name}_pal{g}[];\n")
        f.write("#endif\n")
    texb = sum(T * T * (2 if args.tex == "direct" else 0.5) for T, *_ in parts) / 1024
    print(f"wrote {args.out} ({os.path.getsize(args.out)/1024:.0f} KB), texture VRAM {texb:.0f} KB ({args.tex})")

    if args.sheet:                                              # contact sheet: front + side of a few frames
        Fw = F
        colv = np.zeros((len(F), 3))
        for g, (T, tri, t16, img) in enumerate(parts):
            a = np.asarray(img)
            for kk, t in enumerate(lay["parts"][g]["tris"]):
                u = np.array(lay["parts"][g]["uv"][kk]).mean(0)
                colv[t] = a[int(np.clip(u[1], 0, T - 1)), int(np.clip(u[0], 0, T - 1))]
        picks = [("walk0", 0), ("walk4", 4), ("walk9", 9), ("walk13", 13), ("idle", 18), ("jump start", 34), ("air", 38),
                 ("land", 50), ("throw 0", 53), ("throw 12", 65), ("throw 22", 75), ("run 4", 83)]
        if os.environ.get("SHEET_PICKS"): picks = [p for p in picks if p[0] in os.environ["SHEET_PICKS"].split(",")]
        cell = int(os.environ.get("SHEET_CELL", 190))
        sheet = Image.new("RGB", (cell * len(picks), cell * 2), (20, 22, 30))
        for k, (lab, fi) in enumerate(picks):
            for r, yaw in enumerate((0.0, np.pi / 2)):
                im = render(frames[fi], Fw, colv, size=cell, yaw=yaw, span=2.6)
                ImageDraw.Draw(im).text((4, 4), f"{lab} (f{fi})", fill=(255, 255, 255))
                sheet.paste(im, (k * cell, r * cell))
        sheet.save(args.sheet)
        print("sheet", args.sheet)


if __name__ == "__main__":
    main()
