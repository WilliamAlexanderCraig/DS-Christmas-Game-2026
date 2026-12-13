/* editor-core.mjs - the editing operations of the level editor, with no DOM (so node can test them): hit-testing, snapping,
   moving, resizing, adding, deleting, duplicating, and the undo history. The page (editor.js) only turns mouse and keys into calls. */
import * as L from "./level-lib.mjs";

/* ---- snapping ------------------------------------------------------------------------------------------------------- */
export const GRIDS = [0.25, 0.5, 1];
export const snapTo = (v, grid) => L.snap(Math.floor(v / grid + 0.5) * grid);

export function clampToFloor(level, x, z, margin = 0) {
  const hx = level.size.w / 2 - margin, hz = level.size.d / 2 - margin;
  return { x: Math.min(hx, Math.max(-hx, x)), z: Math.min(hz, Math.max(-hz, z)) };
}

/* ---- selection ------------------------------------------------------------------------------------------------------- */
export const same = (a, b) => !!a && !!b && a.kind === b.kind && (a.index ?? 0) === (b.index ?? 0);

export function getItem(level, sel) {
  if (!sel) return null;
  if (sel.kind === "spawn") return level.spawn;
  if (sel.kind === "exit") return level.exit;
  const list = { block: level.blocks, tree: level.trees, coin: level.coins }[sel.kind];
  return list ? list[sel.index] || null : null;
}

const inRect = (b, x, z) => Math.abs(x - b.x) <= b.w / 2 && Math.abs(z - b.z) <= b.d / 2;

/* what is under the pointer? Small things win over blocks they sit on; among blocks the highest top, then the smallest. */
export function hitTest(level, x, z, pxPerUnit = 30) {
  const r = (px) => px / pxPerUnit;
  if (Math.hypot(x - level.spawn.x, z - level.spawn.z) <= Math.max(0.5, r(10))) return { kind: "spawn" };
  if (level.exit && Math.abs(x - level.exit.x) <= Math.max(L.GAME.exitHalfW, r(8)) && Math.abs(z - level.exit.z) <= Math.max(L.GAME.exitHalfD + 0.15, r(8))) return { kind: "exit" };
  for (let i = level.coins.length - 1; i >= 0; i--) if (Math.hypot(x - level.coins[i].x, z - level.coins[i].z) <= Math.max(0.3, r(7))) return { kind: "coin", index: i };
  for (let i = level.trees.length - 1; i >= 0; i--) if (Math.hypot(x - level.trees[i].x, z - level.trees[i].z) <= Math.max(0.45, r(9))) return { kind: "tree", index: i };
  let best = -1;
  level.blocks.forEach((b, i) => {
    if (!inRect(b, x, z)) return;
    if (best < 0) { best = i; return; }
    const o = level.blocks[best];
    if (b.top > o.top || (b.top === o.top && b.w * b.d < o.w * o.d)) best = i;
  });
  return best >= 0 ? { kind: "block", index: best } : null;
}

/* ---- resize handles on a block ---------------------------------------------------------------------------------------- */
export const HANDLES = ["nw", "n", "ne", "e", "se", "s", "sw", "w"];
export function handlePos(b, h) {
  const x = h.includes("w") ? b.x - b.w / 2 : h.includes("e") ? b.x + b.w / 2 : b.x;
  const z = h.includes("n") ? b.z - b.d / 2 : h.includes("s") ? b.z + b.d / 2 : b.z;
  return { x, z };
}
export function handleAt(b, x, z, pxPerUnit) {
  const rad = 9 / pxPerUnit;
  for (const h of HANDLES) { const p = handlePos(b, h); if (Math.hypot(p.x - x, p.z - z) <= rad) return h; }
  return null;
}

/* drag one handle to (x, z): the opposite edges stay where they are */
export function resizeBlock(b, h, x, z, grid, minSize = grid) {
  let x0 = b.x - b.w / 2, x1 = b.x + b.w / 2, z0 = b.z - b.d / 2, z1 = b.z + b.d / 2;
  const sx = snapTo(x, grid), sz = snapTo(z, grid);
  if (h.includes("w")) x0 = Math.min(sx, x1 - minSize);
  if (h.includes("e")) x1 = Math.max(sx, x0 + minSize);
  if (h.includes("n")) z0 = Math.min(sz, z1 - minSize);
  if (h.includes("s")) z1 = Math.max(sz, z0 + minSize);
  b.x = L.snap((x0 + x1) / 2); b.z = L.snap((z0 + z1) / 2); b.w = L.snap(x1 - x0); b.d = L.snap(z1 - z0);
  return b;
}

/* ---- editing ----------------------------------------------------------------------------------------------------------- */
export const DEFAULT_BLOCK = { top: 1, bottom: 0, color: [138, 130, 116], solid: true };

export function addBlock(level, rect, d = DEFAULT_BLOCK) {
  const b = { x: L.snap(rect.x), z: L.snap(rect.z), w: L.snap(Math.max(rect.w, 0.1)), d: L.snap(Math.max(rect.d, 0.1)), top: d.top, bottom: Math.min(d.bottom, d.top - 0.05), color: [...d.color], solid: d.solid };
  level.blocks.push(b);
  return { kind: "block", index: level.blocks.length - 1 };
}

export function addTree(level, x, z) { level.trees.push({ x: L.snap(x), z: L.snap(z) }); return { kind: "tree", index: level.trees.length - 1 }; }

/* a coin lies on the highest block surface under it (or the floor) */
export function addCoin(level, x, z) {
  level.coins.push({ x: L.snap(x), z: L.snap(z), y: L.surfaceAt(level, x, z) });
  return { kind: "coin", index: level.coins.length - 1 };
}

export function reseatCoins(level) {
  let moved = 0;
  for (const c of level.coins) { const y = L.surfaceAt(level, c.x, c.z); if (y !== c.y) { c.y = y; moved++; } }
  return moved;
}

export function setPosition(level, sel, x, z, grid) {
  const it = getItem(level, sel);
  if (!it) return;
  const m = sel.kind === "spawn" || sel.kind === "exit" ? L.LIMITS.wallMargin : 0;
  const p = clampToFloor(level, snapTo(x, grid), snapTo(z, grid), m);
  it.x = L.snap(p.x); it.z = L.snap(p.z);
  if (sel.kind === "coin") it.y = L.surfaceAt(level, it.x, it.z);
}

export function nudge(level, sel, dx, dz) {
  const it = getItem(level, sel);
  if (it) setPosition(level, sel, it.x + dx, it.z + dz, 0.05);
}

export function removeItem(level, sel) {
  if (!sel) return null;
  if (sel.kind === "exit") { level.exit = null; return null; }
  if (sel.kind === "spawn") return sel;                          /* a level always has a spawn */
  const list = { block: level.blocks, tree: level.trees, coin: level.coins }[sel.kind];
  if (!list || !list[sel.index]) return null;
  list.splice(sel.index, 1);
  return null;
}

export function duplicateItem(level, sel, grid) {
  const it = getItem(level, sel);
  if (!it || sel.kind === "spawn" || sel.kind === "exit") return sel;
  const copy = JSON.parse(JSON.stringify(it));
  const p = clampToFloor(level, copy.x + grid, copy.z + grid);
  copy.x = L.snap(p.x); copy.z = L.snap(p.z);
  if (sel.kind === "coin") copy.y = L.surfaceAt(level, copy.x, copy.z);
  const list = { block: level.blocks, tree: level.trees, coin: level.coins }[sel.kind];
  list.push(copy);
  return { kind: sel.kind, index: list.length - 1 };
}

export function setExit(level, x, z, grid) {
  const p = clampToFloor(level, snapTo(x, grid), snapTo(z, grid), L.LIMITS.wallMargin);
  level.exit = { x: L.snap(p.x), z: L.snap(p.z) };
  return { kind: "exit" };
}

/* the floor changed size: nothing may be left outside it */
export function fitToFloor(level) {
  const inside = (o, m = 0) => Math.abs(o.x) <= level.size.w / 2 - m + 1e-9 && Math.abs(o.z) <= level.size.d / 2 - m + 1e-9;
  const before = level.blocks.length + level.trees.length + level.coins.length;
  level.blocks = level.blocks.filter((b) => inside(b));
  level.trees = level.trees.filter((t) => inside(t));
  level.coins = level.coins.filter((c) => inside(c));
  const sp = clampToFloor(level, level.spawn.x, level.spawn.z, L.LIMITS.wallMargin);
  level.spawn.x = L.snap(sp.x); level.spawn.z = L.snap(sp.z);
  if (level.exit && !inside(level.exit, L.LIMITS.wallMargin)) { const p = clampToFloor(level, level.exit.x, level.exit.z, L.LIMITS.wallMargin); level.exit = { x: L.snap(p.x), z: L.snap(p.z) }; }
  return before - (level.blocks.length + level.trees.length + level.coins.length);        /* how many things were dropped */
}

/* ---- undo -------------------------------------------------------------------------------------------------------------------- */
export class History {
  constructor(first, limit = 100) { this.stack = [first]; this.at = 0; this.limit = limit; }
  get current() { return this.stack[this.at]; }
  push(text) {
    if (text === this.stack[this.at]) return false;
    this.stack.length = this.at + 1;
    this.stack.push(text);
    if (this.stack.length > this.limit) this.stack.shift();
    this.at = this.stack.length - 1;
    return true;
  }
  get canUndo() { return this.at > 0; }
  get canRedo() { return this.at < this.stack.length - 1; }
  undo() { if (this.canUndo) this.at--; return this.current; }
  redo() { if (this.canRedo) this.at++; return this.current; }
}

/* ---- the library of levels kept in this browser --------------------------------------------------------------------------------- */
export function newId() { return "l" + Date.now().toString(36) + Math.random().toString(36).slice(2, 6); }

export function uniqueName(base, names) {
  const taken = new Set(names.map((n) => n.toLowerCase()));
  if (!taken.has(base.toLowerCase())) return base;
  for (let i = 2; i < 1000; i++) {
    const suffix = ` ${i}`, name = base.slice(0, L.LIMITS.nameLen - suffix.length) + suffix;
    if (!taken.has(name.toLowerCase())) return name;
  }
  return base;
}

/* the GitHub "create a new file" page, with the file name and content already filled in: one click to commit */
export function githubNewFileUrl(level, repo = "WilliamAlexanderCraig/DS-Christmas-Game-2026", dir = "fieldtest/levels", maxLen = 7500) {
  const text = JSON.stringify(JSON.parse(L.toJson(level))) + "\n";
  const url = `https://github.com/${repo}/new/main/${dir}?filename=${encodeURIComponent(L.slug(level.name) + ".json")}&value=${encodeURIComponent(text)}`;
  return url.length <= maxLen ? url : `https://github.com/${repo}/upload/main/${dir}`;     /* too long for a link: the upload page */
}
