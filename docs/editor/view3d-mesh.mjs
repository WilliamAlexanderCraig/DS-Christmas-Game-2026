/* view3d-mesh.mjs - the level as triangles (no GL here, so node can test it). Colours are flat per face, shaded like the DS game does. */
import * as L from "./level-lib.mjs";

/* the four corners of each face, for a box x0..x1, y0..y1, z0..z1, in the game's order: top, +z, +x, -z, -x, bottom */
const FACES = [
  (x0, x1, y0, y1, z0, z1) => [[x0, y1, z0], [x1, y1, z0], [x1, y1, z1], [x0, y1, z1]],
  (x0, x1, y0, y1, z0, z1) => [[x0, y0, z1], [x1, y0, z1], [x1, y1, z1], [x0, y1, z1]],
  (x0, x1, y0, y1, z0, z1) => [[x1, y0, z0], [x1, y0, z1], [x1, y1, z1], [x1, y1, z0]],
  (x0, x1, y0, y1, z0, z1) => [[x0, y0, z0], [x0, y1, z0], [x1, y1, z0], [x1, y0, z0]],
  (x0, x1, y0, y1, z0, z1) => [[x0, y0, z0], [x0, y0, z1], [x0, y1, z1], [x0, y1, z0]],
  (x0, x1, y0, y1, z0, z1) => [[x0, y0, z0], [x1, y0, z0], [x1, y0, z1], [x0, y0, z1]],
];

export const tint = (c, amount = 0.38) => c.map((v) => Math.round(v + (255 - v) * amount));

export class Mesh {
  constructor() { this.pos = []; this.col = []; this.idx = []; this.n = 0; }
  box(cx, cz, w, d, top, bottom, color, opts = {}) {
    const x0 = cx - w / 2, x1 = cx + w / 2, z0 = cz - d / 2, z1 = cz + d / 2;
    for (let f = 0; f < 6; f++) {
      if (f === 5 && opts.skipBottom) continue;
      const c = L.shade(color, f).map((v) => Math.min(255, v) / 255);
      for (const p of FACES[f](x0, x1, bottom, top, z0, z1)) { this.pos.push(p[0], p[1], p[2]); this.col.push(c[0], c[1], c[2]); }
      this.idx.push(this.n, this.n + 1, this.n + 2, this.n, this.n + 2, this.n + 3);
      this.n += 4;
    }
  }
}

/* sel: { kind, index } or null: that item is drawn lighter */
export function buildMesh(level, sel = null) {
  const lv = L.normalize(level);
  const m = new Mesh();
  const marked = (b) => {
    if (!sel) return false;
    if (sel.kind === "block") return b.kind !== undefined && (b.kind === "solid" || b.kind === "decor") && b.index === sel.index;
    if (sel.kind === "tree") return (b.kind === "trunk" || b.kind === "crown") && b.index === sel.index;
    if (sel.kind === "exit") return b.kind === "exit";
    return false;
  };
  for (const b of L.worldBoxes(lv)) {
    m.box(b.cx, b.cz, b.w, b.d, b.top, b.bottom, marked(b) ? tint(b.color) : b.color, { skipBottom: true });
  }
  lv.coins.forEach((c, i) => {
    const col = sel && sel.kind === "coin" && sel.index === i ? [255, 250, 160] : [250, 200, 40];
    m.box(c.x, c.z, 0.3, 0.3, c.y + L.GAME.coinH + 0.04, c.y + L.GAME.coinH - 0.04, col);
  });
  /* the player at the spawn: 0.44 wide, 1.5 tall, a yellow nose on the side it faces */
  const sel_ = sel && sel.kind === "spawn";
  const body = sel_ ? tint([88, 60, 140]) : [88, 60, 140];
  m.box(lv.spawn.x, lv.spawn.z, 0.44, 0.44, L.GAME.playerH, 0, body);
  const a = (lv.spawn.yaw * Math.PI) / 180;
  m.box(lv.spawn.x + Math.cos(a) * 0.34, lv.spawn.z + Math.sin(a) * 0.34, 0.22, 0.22, 1.2, 0.9, [255, 220, 90]);
  return m;
}

export const triangleCount = (m) => m.idx.length / 3;

/* The camera the DS game uses from the spawn: CAM_HEIGHT above and CAM_DIST behind, but the boom is shortened (never below 1.2) when a solid is
   in the way: the same 14-step walk as applyCamera() in main.c, padded by a quarter unit. The wall behind a spawn near an edge matters. */
export const CAM = { dist: 3.6, height: 4.6, lookY: 0.95, steps: 14, pad: 0.25, minDist: 1.2 };
export function gameCamera(level) {
  const lv = L.normalize(level), a = (lv.spawn.yaw * Math.PI) / 180, fx = Math.cos(a), fz = Math.sin(a);
  const solids = L.worldBoxes(lv).filter((b) => b.kind === "solid" || b.kind === "wall" || b.kind === "trunk");
  const y0 = CAM.lookY, y1 = CAM.height;
  let dist = CAM.dist;
  for (let k = 1; k <= CAM.steps; k++) {
    const len = (CAM.dist * k) / CAM.steps, sx = lv.spawn.x - fx * len, sz = lv.spawn.z - fz * len, sy = y0 + ((y1 - y0) * k) / CAM.steps;
    const hit = solids.some((b) => sx > b.cx - b.w / 2 - CAM.pad && sx < b.cx + b.w / 2 + CAM.pad && sz > b.cz - b.d / 2 - CAM.pad && sz < b.cz + b.d / 2 + CAM.pad && sy > b.bottom - CAM.pad && sy < b.top + CAM.pad);
    if (hit) { dist = (CAM.dist * (k - 1)) / CAM.steps; break; }
  }
  dist = Math.max(CAM.minDist, dist);
  return { eye: [lv.spawn.x - fx * dist, y1, lv.spawn.z - fz * dist], at: [lv.spawn.x, y0, lv.spawn.z], dist };
}
