/* The level editor page: a top-down map you draw on, a 3D preview, an inspector, and the export. The rules and operations are in
   level-lib.mjs and editor-core.mjs (tested under node); this file only turns mouse and keys into calls and paints the result. */
import * as L from "./level-lib.mjs";
import * as E from "./editor-core.mjs";
import { View3D } from "./view3d.js";

const $ = (id) => document.getElementById(id);
const LIB_KEY = "dsedit.lib.v1";
const EXAMPLES = ["stone-yard", "frosty-climb"];

const S = {
  level: null, id: null, sel: null, tool: "select", grid: 0.5,
  defaults: { top: 1, bottom: 0, solid: true, color: [...L.PALETTE[0]] },
  view: { ox: 0, oy: 0, s: 24 }, hist: null, drag: null, mouse: { x: 0, z: 0, inside: false }, space: false,
};
let lib = { current: null, levels: {} };
let storageOk = true;

/* ---- the library kept in this browser -------------------------------------------------------------------------------------- */
function loadLib() {
  try { const o = JSON.parse(localStorage.getItem(LIB_KEY) || "null"); if (o && o.levels) return o; } catch { /* a corrupt library is replaced */ }
  return { current: null, levels: {} };
}
function saveLib() {
  try { localStorage.setItem(LIB_KEY, JSON.stringify(lib)); storageOk = true; } catch { storageOk = false; say("This browser would not save your work (private window?). Download the .json to keep it.", "err"); }
}
const parseStored = (text) => L.normalize(JSON.parse(text));
const nameOf = (text) => { try { return JSON.parse(text).name || "?"; } catch { return "?"; } };

function say(text, kind = "") { const el = $("saveMsg"); el.textContent = text; el.className = `msg ${kind}`.trim(); }

function openLevel(id) {
  const text = lib.levels[id];
  if (!text) return;
  S.id = id; lib.current = id; S.level = parseStored(text); S.sel = null; S.hist = new E.History(L.toJson(S.level));
  saveLib(); fitView(); view.setMode(view.mode); view.fit(); refreshAll();
}

function addToLibrary(level) {
  const names = Object.values(lib.levels).map(nameOf);
  level.name = E.uniqueName(level.name, names);
  const id = E.newId();
  lib.levels[id] = L.toJson(level);
  return id;
}

/* ---- committing an edit --------------------------------------------------------------------------------------------------------- */
function commit() {
  const text = L.toJson(S.level);
  S.hist.push(text);
  lib.levels[S.id] = text;
  saveLib();
  refreshAll();
}

function undoRedo(dir) {
  const text = dir < 0 ? S.hist.undo() : S.hist.redo();
  S.level = parseStored(text); lib.levels[S.id] = text; saveLib();
  if (S.sel && !E.getItem(S.level, S.sel)) S.sel = null;
  refreshAll();
}

/* ---- the 2D map ------------------------------------------------------------------------------------------------------------------- */
const map = $("map"), ctx = map.getContext("2d");
let mapDirty = true;
const css = (c, a = 1) => `rgba(${c[0]},${c[1]},${c[2]},${a})`;
const w2s = (x, z) => [S.view.ox + x * S.view.s, S.view.oy + z * S.view.s];
const s2w = (px, py) => [(px - S.view.ox) / S.view.s, (py - S.view.oy) / S.view.s];

function sizeCanvas(c) {
  const dpr = Math.min(2, window.devicePixelRatio || 1);
  const w = Math.max(2, Math.round(c.clientWidth * dpr)), h = Math.max(2, Math.round(c.clientHeight * dpr));
  if (c.width !== w || c.height !== h) { c.width = w; c.height = h; }
  return dpr;
}

function fitView() {
  const lv = S.level; if (!lv) return;
  const w = map.clientWidth || 600, h = map.clientHeight || 400;
  S.view.s = Math.max(6, Math.min(w / (lv.size.w + 4), h / (lv.size.d + 4)));
  S.view.ox = w / 2; S.view.oy = h / 2;
  mapDirty = true;
}

function draw() { mapDirty = true; }

function paintMap() {
  const lv = S.level; if (!lv) return;
  const dpr = sizeCanvas(map);
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  const W = map.clientWidth, H = map.clientHeight, s = S.view.s;
  const th = L.THEMES[lv.theme] || L.THEMES.meadow;
  ctx.clearRect(0, 0, W, H);
  ctx.fillStyle = "#0d1117"; ctx.fillRect(0, 0, W, H);
  const [fx, fz] = w2s(-lv.size.w / 2, -lv.size.d / 2);
  const wall = 0.6 * s;
  ctx.fillStyle = css(th.wall); ctx.fillRect(fx - wall, fz - wall, lv.size.w * s + 2 * wall, lv.size.d * s + 2 * wall);
  ctx.fillStyle = css(th.floor); ctx.fillRect(fx, fz, lv.size.w * s, lv.size.d * s);

  /* grid: every unit, every fifth stronger; the snap grid is shown when it is finer than a unit */
  ctx.lineWidth = 1;
  const x0 = Math.ceil(-lv.size.w / 2), z0 = Math.ceil(-lv.size.d / 2);
  for (let x = x0; x <= lv.size.w / 2; x++) { const [px] = w2s(x, 0); ctx.strokeStyle = `rgba(0,0,0,${x % 5 === 0 ? 0.28 : 0.12})`; ctx.beginPath(); ctx.moveTo(px + 0.5, fz); ctx.lineTo(px + 0.5, fz + lv.size.d * s); ctx.stroke(); }
  for (let z = z0; z <= lv.size.d / 2; z++) { const [, py] = w2s(0, z); ctx.strokeStyle = `rgba(0,0,0,${z % 5 === 0 ? 0.28 : 0.12})`; ctx.beginPath(); ctx.moveTo(fx, py + 0.5); ctx.lineTo(fx + lv.size.w * s, py + 0.5); ctx.stroke(); }
  if (S.grid < 1 && s * S.grid >= 9) {
    ctx.strokeStyle = "rgba(0,0,0,0.06)";
    for (let x = Math.ceil(-lv.size.w / 2 / S.grid) * S.grid; x <= lv.size.w / 2; x += S.grid) { const [px] = w2s(x, 0); ctx.beginPath(); ctx.moveTo(px + 0.5, fz); ctx.lineTo(px + 0.5, fz + lv.size.d * s); ctx.stroke(); }
    for (let z = Math.ceil(-lv.size.d / 2 / S.grid) * S.grid; z <= lv.size.d / 2; z += S.grid) { const [, py] = w2s(0, z); ctx.beginPath(); ctx.moveTo(fx, py + 0.5); ctx.lineTo(fx + lv.size.w * s, py + 0.5); ctx.stroke(); }
  }

  /* blocks, low to high so a tall block hides the ones under it */
  const order = lv.blocks.map((b, i) => i).sort((a, b) => lv.blocks[a].top - lv.blocks[b].top);
  for (const i of order) {
    const b = lv.blocks[i], [px, pz] = w2s(b.x - b.w / 2, b.z - b.d / 2), pw = b.w * s, pd = b.d * s;
    const top = L.shade(b.color, 0);
    ctx.fillStyle = css(top, b.solid ? 1 : 0.5); ctx.fillRect(px, pz, pw, pd);
    ctx.strokeStyle = css(L.shade(b.color, 4)); ctx.lineWidth = 2; if (!b.solid) ctx.setLineDash([4, 3]); ctx.strokeRect(px + 1, pz + 1, pw - 2, pd - 2); ctx.setLineDash([]);
    if (pw > 26 && pd > 14) {
      ctx.fillStyle = (top[0] + top[1] + top[2]) / 3 > 140 ? "#000c" : "#fffd"; ctx.font = "11px system-ui"; ctx.textAlign = "center"; ctx.textBaseline = "middle";
      ctx.fillText(b.bottom > 0 ? `${b.bottom}\u2013${b.top}` : `${b.top}`, px + pw / 2, pz + pd / 2);
    }
  }
  for (const t of lv.trees) {
    const [px, pz] = w2s(t.x, t.z);
    ctx.fillStyle = lv.theme === "snow" ? "rgba(40,100,80,0.55)" : "rgba(60,140,70,0.55)"; ctx.beginPath(); ctx.arc(px, pz, 1.15 * s, 0, 7); ctx.fill();
    ctx.fillStyle = css(th.trunk); ctx.fillRect(px - 0.275 * s, pz - 0.275 * s, 0.55 * s, 0.55 * s);
  }
  for (const c of lv.coins) {
    const [px, pz] = w2s(c.x, c.z);
    ctx.fillStyle = "#fac828"; ctx.strokeStyle = "#7a5a00"; ctx.lineWidth = 1.5; ctx.beginPath(); ctx.arc(px, pz, Math.max(3.5, 0.18 * s), 0, 7); ctx.fill(); ctx.stroke();
  }
  if (lv.exit) {
    const [px, pz] = w2s(lv.exit.x, lv.exit.z), hw = L.GAME.exitHalfW * s, hd = (L.GAME.exitHalfD + 0.15) * s;
    ctx.fillStyle = "rgba(240,190,90,0.35)"; ctx.fillRect(px - hw, pz - hd, 2 * hw, 2 * hd);
    ctx.strokeStyle = "#f0be5a"; ctx.lineWidth = 2; ctx.strokeRect(px - hw, pz - hd, 2 * hw, 2 * hd);
    ctx.fillStyle = "#f0be5a"; ctx.font = "bold 10px system-ui"; ctx.textAlign = "center"; ctx.textBaseline = "middle"; ctx.fillText("EXIT", px, pz);
  }
  { /* the spawn: the player, with an arrow for the way they face */
    const sp = lv.spawn, [px, pz] = w2s(sp.x, sp.z), a = (sp.yaw * Math.PI) / 180, r = Math.max(7, 0.3 * s);
    ctx.strokeStyle = "#ffdc5a"; ctx.lineWidth = 3; ctx.beginPath(); ctx.moveTo(px, pz); ctx.lineTo(px + Math.cos(a) * 1.1 * s, pz + Math.sin(a) * 1.1 * s); ctx.stroke();
    ctx.fillStyle = "#ffdc5a"; ctx.beginPath(); ctx.arc(px + Math.cos(a) * 1.1 * s, pz + Math.sin(a) * 1.1 * s, 4, 0, 7); ctx.fill();
    ctx.fillStyle = "#58388c"; ctx.strokeStyle = "#fff"; ctx.lineWidth = 2; ctx.beginPath(); ctx.arc(px, pz, r, 0, 7); ctx.fill(); ctx.stroke();
    ctx.fillStyle = "#fff"; ctx.font = "bold 10px system-ui"; ctx.textAlign = "center"; ctx.textBaseline = "middle"; ctx.fillText("S", px, pz);
  }

  /* the selection */
  const it = E.getItem(lv, S.sel);
  if (it && S.sel) {
    ctx.strokeStyle = "#fff"; ctx.lineWidth = 2; ctx.setLineDash([5, 3]);
    if (S.sel.kind === "block") {
      const [px, pz] = w2s(it.x - it.w / 2, it.z - it.d / 2); ctx.strokeRect(px - 2, pz - 2, it.w * s + 4, it.d * s + 4); ctx.setLineDash([]);
      ctx.fillStyle = "#fff"; ctx.strokeStyle = "#1f6feb";
      for (const h of E.HANDLES) { const p = E.handlePos(it, h), [hx, hz] = w2s(p.x, p.z); ctx.fillRect(hx - 4, hz - 4, 8, 8); ctx.strokeRect(hx - 4, hz - 4, 8, 8); }
    } else {
      const [px, pz] = w2s(it.x, it.z); ctx.beginPath(); ctx.arc(px, pz, Math.max(12, 0.7 * s), 0, 7); ctx.stroke(); ctx.setLineDash([]);
    }
  }
  if (S.drag && S.drag.type === "create") {
    const r = S.drag.rect, [px, pz] = w2s(r.x - r.w / 2, r.z - r.d / 2);
    ctx.setLineDash([5, 3]); ctx.strokeStyle = "#fff"; ctx.lineWidth = 2; ctx.strokeRect(px, pz, r.w * s, r.d * s); ctx.setLineDash([]);
  }
  ctx.fillStyle = "#fffa"; ctx.font = "11px system-ui"; ctx.textAlign = "left"; ctx.textBaseline = "top";
  ctx.fillText("\u2191 N", 8, 8);
  { const u = 5 * s; ctx.fillRect(8, H - 14, u, 2); ctx.fillText("5 units", 8 + u + 6, H - 20); }
}

/* ---- map input ---------------------------------------------------------------------------------------------------------------------- */
const TOOL_HELP = {
  select: "click to select · drag to move · drag a white square to resize · drag the yellow dot to turn the spawn",
  block: "drag out a rectangle (or click for a 2×2 block)", tree: "click to plant a tree", coin: "click to drop a coin (it lands on the surface under it)",
  spawn: "click where the player starts", exit: "click where the exit gate stands", delete: "click anything to delete it",
};

function setTool(t) {
  S.tool = t;
  for (const b of document.querySelectorAll("#toolList .tool")) b.setAttribute("aria-checked", String(b.dataset.tool === t));
  map.style.cursor = t === "select" ? "default" : t === "delete" ? "not-allowed" : "crosshair";
  $("mapHelp").textContent = TOOL_HELP[t];
}

function pointer(e) {
  const r = map.getBoundingClientRect();
  const px = e.clientX - r.left, py = e.clientY - r.top, [x, z] = s2w(px, py);
  return { px, py, x, z };
}

function spawnTip() { const a = (S.level.spawn.yaw * Math.PI) / 180; return { x: S.level.spawn.x + Math.cos(a) * 1.1, z: S.level.spawn.z + Math.sin(a) * 1.1 }; }

map.addEventListener("contextmenu", (e) => e.preventDefault());
map.addEventListener("pointerdown", (e) => {
  map.focus(); try { map.setPointerCapture(e.pointerId); } catch { /* a synthetic event has no pointer to capture */ }
  const p = pointer(e), lv = S.level, s = S.view.s;
  if (e.button === 1 || e.button === 2 || S.space) { S.drag = { type: "pan", px: e.clientX, py: e.clientY }; map.style.cursor = "grabbing"; return; }
  if (e.button !== 0) return;
  const g = S.grid;
  if (S.tool === "select") {
    const it = E.getItem(lv, S.sel);
    if (S.sel?.kind === "block" && it) { const h = E.handleAt(it, p.x, p.z, s); if (h) { S.drag = { type: "resize", handle: h }; return; } }
    if (S.sel?.kind === "spawn") { const tip = spawnTip(); if (Math.hypot(tip.x - p.x, tip.z - p.z) < 10 / s + 0.1) { S.drag = { type: "rotate" }; return; } }
    const hit = E.hitTest(lv, p.x, p.z, s);
    S.sel = hit; refreshInspector(); draw(); view.setLevel(lv, S.sel);
    if (hit) { const it2 = E.getItem(lv, hit); S.drag = { type: "move", dx: it2.x - p.x, dz: it2.z - p.z, moved: false }; }
    return;
  }
  if (S.tool === "block") { S.drag = { type: "create", x0: E.snapTo(p.x, g), z0: E.snapTo(p.z, g), rect: { x: 0, z: 0, w: 0, d: 0 } }; return; }
  if (S.tool === "tree") { S.sel = E.addTree(lv, E.snapTo(p.x, g), E.snapTo(p.z, g)); commit(); return; }
  if (S.tool === "coin") { S.sel = E.addCoin(lv, E.snapTo(p.x, g), E.snapTo(p.z, g)); commit(); return; }
  if (S.tool === "spawn") { S.sel = { kind: "spawn" }; E.setPosition(lv, S.sel, p.x, p.z, g); commit(); setTool("select"); return; }
  if (S.tool === "exit") { S.sel = E.setExit(lv, p.x, p.z, g); commit(); setTool("select"); return; }
  if (S.tool === "delete") { const hit = E.hitTest(lv, p.x, p.z, s); if (hit) { S.sel = E.removeItem(lv, hit); commit(); } }
});

map.addEventListener("pointermove", (e) => {
  const p = pointer(e), lv = S.level, g = S.grid;
  S.mouse = { x: p.x, z: p.z, inside: true };
  $("coords").textContent = `x ${E.snapTo(p.x, 0.05).toFixed(2)}  z ${E.snapTo(p.z, 0.05).toFixed(2)}`;
  const d = S.drag;
  if (!d) {
    if (S.tool === "select") {
      const it = E.getItem(lv, S.sel);
      const h = S.sel?.kind === "block" && it ? E.handleAt(it, p.x, p.z, S.view.s) : null;
      map.style.cursor = h ? ({ n: "ns-resize", s: "ns-resize", e: "ew-resize", w: "ew-resize", ne: "nesw-resize", sw: "nesw-resize", nw: "nwse-resize", se: "nwse-resize" })[h] : E.hitTest(lv, p.x, p.z, S.view.s) ? "move" : "default";
    }
    return;
  }
  if (d.type === "pan") { S.view.ox += e.clientX - d.px; S.view.oy += e.clientY - d.py; d.px = e.clientX; d.py = e.clientY; draw(); return; }
  if (d.type === "move") {
    d.moved = true; E.setPosition(lv, S.sel, p.x + d.dx, p.z + d.dz, g);
    const it = E.getItem(lv, S.sel);
    if (S.sel.kind === "block") { /* a block: the snap is on its corner so that a 1-wide block sits on the grid lines, not between them */
      it.x = L.snap(Math.min(lv.size.w / 2, Math.max(-lv.size.w / 2, E.snapTo(p.x + d.dx - it.w / 2, g) + it.w / 2)));
      it.z = L.snap(Math.min(lv.size.d / 2, Math.max(-lv.size.d / 2, E.snapTo(p.z + d.dz - it.d / 2, g) + it.d / 2)));
    }
    draw(); view.setLevel(lv, S.sel); refreshInspectorValues(); return;
  }
  if (d.type === "resize") { E.resizeBlock(E.getItem(lv, S.sel), d.handle, p.x, p.z, g, Math.min(g, 0.25)); draw(); view.setLevel(lv, S.sel); refreshInspectorValues(); return; }
  if (d.type === "rotate") { const sp = lv.spawn; let deg = (Math.atan2(p.z - sp.z, p.x - sp.x) * 180) / Math.PI; if (e.shiftKey === false) deg = Math.round(deg / 15) * 15; sp.yaw = ((Math.round(deg) % 360) + 360) % 360; draw(); view.setLevel(lv, S.sel); refreshInspectorValues(); return; }
  if (d.type === "create") {
    const x1 = E.snapTo(p.x, g), z1 = E.snapTo(p.z, g);
    d.rect = { x: (d.x0 + x1) / 2, z: (d.z0 + z1) / 2, w: Math.abs(x1 - d.x0), d: Math.abs(z1 - d.z0) };
    draw();
  }
});

function endDrag(e) {
  const d = S.drag; if (!d) return;
  S.drag = null; map.style.cursor = "";
  setTool(S.tool);
  const lv = S.level, g = S.grid;
  if (d.type === "create") {
    let r = d.rect;
    if (r.w < g * 0.9 || r.d < g * 0.9) { const p = pointer(e); r = { x: E.snapTo(p.x, g), z: E.snapTo(p.z, g), w: 2, d: 2 }; }
    S.sel = E.addBlock(lv, r, S.defaults); commit(); return;
  }
  if (d.type === "move" && !d.moved) return;
  if (d.type === "move" || d.type === "resize" || d.type === "rotate") { if (S.sel?.kind === "block" || d.type === "resize") E.reseatCoins(lv); commit(); }
}
map.addEventListener("pointerup", endDrag);
map.addEventListener("pointercancel", endDrag);
map.addEventListener("pointerleave", () => { S.mouse.inside = false; });

map.addEventListener("wheel", (e) => {
  e.preventDefault();
  const p = pointer(e), k = e.deltaY > 0 ? 1 / 1.12 : 1.12, ns = Math.min(80, Math.max(6, S.view.s * k));
  S.view.ox = p.px - (p.px - S.view.ox) * (ns / S.view.s); S.view.oy = p.py - (p.py - S.view.oy) * (ns / S.view.s); S.view.s = ns; draw();
}, { passive: false });

/* ---- keys ------------------------------------------------------------------------------------------------------------------------------- */
window.addEventListener("keydown", (e) => {
  const tag = (e.target.tagName || "").toLowerCase();
  const typing = tag === "input" || tag === "textarea" || tag === "select";
  if (e.key === " " && !typing) { S.space = true; if (e.target === map) e.preventDefault(); return; }
  const mod = e.ctrlKey || e.metaKey;
  if (mod && e.key.toLowerCase() === "z") { e.preventDefault(); undoRedo(e.shiftKey ? 1 : -1); return; }
  if (mod && e.key.toLowerCase() === "y") { e.preventDefault(); undoRedo(1); return; }
  if (typing) return;
  if (mod && e.key.toLowerCase() === "d") { e.preventDefault(); if (S.sel) { S.sel = E.duplicateItem(S.level, S.sel, S.grid); commit(); } return; }
  if (mod) return;
  const tools = { v: "select", b: "block", t: "tree", c: "coin", s: "spawn", e: "exit", x: "delete" };
  if (tools[e.key.toLowerCase()]) { setTool(tools[e.key.toLowerCase()]); return; }
  if (e.key === "Escape") { S.sel = null; setTool("select"); refreshAll(); return; }
  if ((e.key === "Delete" || e.key === "Backspace") && S.sel) { e.preventDefault(); S.sel = E.removeItem(S.level, S.sel); commit(); return; }
  const step = e.shiftKey ? 1 : S.grid, arrows = { ArrowLeft: [-step, 0], ArrowRight: [step, 0], ArrowUp: [0, -step], ArrowDown: [0, step] };
  if (arrows[e.key] && S.sel) { e.preventDefault(); E.nudge(S.level, S.sel, ...arrows[e.key]); if (S.sel.kind === "block") E.reseatCoins(S.level); commit(); }
});
window.addEventListener("keyup", (e) => { if (e.key === " ") S.space = false; });

/* ---- the inspector (the selected thing) ----------------------------------------------------------------------------------------------------------- */
const insp = $("inspector");
function numField(label, key, value, { min, max, step = 0.25 } = {}) {
  const l = document.createElement("label"); l.className = "field"; l.textContent = label;
  const i = document.createElement("input"); i.type = "number"; i.dataset.key = key; i.value = String(value); if (min !== undefined) i.min = min; if (max !== undefined) i.max = max; i.step = step;
  l.append(i); return l;
}
function paletteRow(current, onPick) {
  const d = document.createElement("div"); d.className = "palette"; d.setAttribute("role", "radiogroup");
  for (const c of L.PALETTE) {
    const b = document.createElement("button"); b.type = "button"; b.title = `rgb(${c})`; b.style.background = css(c); b.setAttribute("role", "radio");
    b.setAttribute("aria-checked", String(current && c.every((v, i) => v === current[i]))); b.addEventListener("click", () => onPick([...c])); d.append(b);
  }
  return d;
}
function actionButton(text, fn, cls = "") { const b = document.createElement("button"); b.type = "button"; b.textContent = text; if (cls) b.className = cls; b.addEventListener("click", fn); return b; }

function refreshInspector() {
  const lv = S.level, it = E.getItem(lv, S.sel);
  const focusKey = document.activeElement?.dataset?.key;
  insp.replaceChildren();
  if (!it || !S.sel) {
    $("inspTitle").textContent = "Selected";
    const p = document.createElement("p"); p.className = "hint"; p.textContent = "Nothing selected. Pick the Select tool and click something on the map, or choose a tool and click to place one."; insp.append(p);
    return;
  }
  const k = S.sel.kind;
  $("inspTitle").textContent = { block: `Block ${S.sel.index + 1}${it.solid ? "" : " (decor)"}`, tree: `Tree ${S.sel.index + 1}`, coin: `Coin ${S.sel.index + 1}`, spawn: "Spawn point", exit: "Exit" }[k];
  const row = document.createElement("div"); row.className = "insp-row";
  row.append(numField("x (east)", "x", it.x, { step: 0.25 }), numField("z (south)", "z", it.z, { step: 0.25 }));
  insp.append(row);
  if (k === "block") {
    const r2 = document.createElement("div"); r2.className = "insp-row"; r2.append(numField("width", "w", it.w, { min: 0.1, max: 40 }), numField("depth", "d", it.d, { min: 0.1, max: 40 })); insp.append(r2);
    const r3 = document.createElement("div"); r3.className = "insp-row"; r3.append(numField("top height", "top", it.top, { min: 0.05, max: 8 }), numField("floats above", "bottom", it.bottom, { min: 0, max: 7.95 })); insp.append(r3);
    const ck = document.createElement("label"); ck.className = "check"; const cb = document.createElement("input"); cb.type = "checkbox"; cb.checked = it.solid; cb.dataset.key = "solid"; ck.append(cb, document.createTextNode(" Solid (you bump into it)")); insp.append(ck);
    insp.append(paletteRow(it.color, (c) => { it.color = c; E.getItem(lv, S.sel).color = c; commit(); }));
  }
  if (k === "coin") { const c = numField("lies on (height)", "y", it.y, { min: 0, max: 8 }); insp.append(c); }
  if (k === "spawn") {
    const sel = document.createElement("label"); sel.className = "field"; sel.textContent = "faces";
    const s = document.createElement("select"); s.dataset.key = "yawPreset";
    for (const [lab, v] of [["north (up the map)", 270], ["east", 0], ["south", 90], ["west", 180], ["other angle", -1]]) { const o = document.createElement("option"); o.value = v; o.textContent = lab; if (v === it.yaw || (v === -1 && ![270, 0, 90, 180].includes(it.yaw))) o.selected = true; s.append(o); }
    sel.append(s); insp.append(sel);
    insp.append(numField("angle in degrees (0 = east, 90 = south)", "yaw", it.yaw, { min: 0, max: 359, step: 15 }));
  }
  const acts = document.createElement("div"); acts.className = "insp-actions";
  if (k === "block" || k === "tree" || k === "coin") acts.append(actionButton("Duplicate", () => { S.sel = E.duplicateItem(lv, S.sel, S.grid); commit(); }));
  if (k !== "spawn") acts.append(actionButton("Delete", () => { S.sel = E.removeItem(lv, S.sel); commit(); }));
  if (k === "block") acts.append(actionButton("Sit on floor", () => { it.bottom = 0; E.reseatCoins(lv); commit(); }));
  insp.append(acts);
  if (focusKey) { const el = insp.querySelector(`[data-key="${focusKey}"]`); if (el) { el.focus(); if (el.select) el.select(); } }
}

function refreshInspectorValues() {          /* while dragging: update the numbers without rebuilding (and so without stealing focus) */
  const it = E.getItem(S.level, S.sel); if (!it) return;
  for (const inp of insp.querySelectorAll("input[data-key]")) { const key = inp.dataset.key; if (inp.type === "number" && key in it) inp.value = String(it[key]); }
}

insp.addEventListener("change", (e) => {
  const el = e.target, key = el.dataset?.key, lv = S.level, it = E.getItem(lv, S.sel);
  if (!key || !it) return;
  if (key === "solid") it.solid = el.checked;
  else if (key === "yawPreset") { const v = Number(el.value); if (v >= 0) it.yaw = v; }
  else {
    const v = parseFloat(el.value);
    if (!Number.isFinite(v)) { el.classList.add("bad"); return; }
    el.classList.remove("bad");
    const clamp = (a, b) => Math.min(b, Math.max(a, L.snap(v)));
    if (key === "x" || key === "z") { const lim = key === "x" ? lv.size.w / 2 : lv.size.d / 2, m = S.sel.kind === "spawn" || S.sel.kind === "exit" ? L.LIMITS.wallMargin : 0; it[key] = clamp(-lim + m, lim - m); }
    else if (key === "w" || key === "d") it[key] = clamp(0.1, 40);
    else if (key === "top") { it.top = clamp(0.05, 8); if (it.bottom > it.top - 0.05) it.bottom = L.snap(it.top - 0.05); }
    else if (key === "bottom") it.bottom = clamp(0, it.top - 0.05);
    else if (key === "y") it.y = clamp(0, 8);
    else if (key === "yaw") it.yaw = ((Math.round(v) % 360) + 360) % 360;
  }
  if (S.sel.kind === "coin") { /* x/z edits re-seat unless the height was typed */ if (key !== "y") it.y = L.surfaceAt(lv, it.x, it.z); }
  if (S.sel.kind === "block") E.reseatCoins(lv);
  commit();
});

/* ---- level settings ------------------------------------------------------------------------------------------------------------------------------- */
$("name").addEventListener("change", () => {
  const v = $("name").value.trim().slice(0, L.LIMITS.nameLen);
  S.level.name = v || S.level.name; commit();
});
$("theme").addEventListener("change", () => { S.level.theme = $("theme").value; commit(); });
for (const id of ["sizeW", "sizeD"]) $(id).addEventListener("change", () => {
  const w = Math.round(Math.min(L.LIMITS.sizeMax, Math.max(L.LIMITS.sizeMin, Number($("sizeW").value) || S.level.size.w)));
  const d = Math.round(Math.min(L.LIMITS.sizeMax, Math.max(L.LIMITS.sizeMin, Number($("sizeD").value) || S.level.size.d)));
  S.level.size = { w, d };
  const dropped = E.fitToFloor(S.level);
  if (S.sel && !E.getItem(S.level, S.sel)) S.sel = null;
  commit();
  say(dropped ? `${dropped} thing${dropped > 1 ? "s were" : " was"} outside the smaller floor and removed (Undo brings ${dropped > 1 ? "them" : "it"} back).` : "", dropped ? "err" : "");
});

/* ---- tool panel ------------------------------------------------------------------------------------------------------------------------------------------ */
for (const b of document.querySelectorAll("#toolList .tool")) b.addEventListener("click", () => setTool(b.dataset.tool));
for (const b of document.querySelectorAll("#gridList [data-grid]")) b.addEventListener("click", () => {
  S.grid = Number(b.dataset.grid); for (const o of document.querySelectorAll("#gridList [data-grid]")) o.setAttribute("aria-checked", String(o === b)); draw();
});
$("newSolid").addEventListener("change", () => { S.defaults.solid = $("newSolid").checked; });
$("newTop").addEventListener("change", () => { S.defaults.top = Math.min(8, Math.max(0.05, L.snap(parseFloat($("newTop").value) || 1))); $("newTop").value = S.defaults.top; if (S.defaults.bottom > S.defaults.top - 0.05) { S.defaults.bottom = L.snap(S.defaults.top - 0.05); $("newBottom").value = S.defaults.bottom; } });
$("newBottom").addEventListener("change", () => { S.defaults.bottom = Math.min(S.defaults.top - 0.05, Math.max(0, L.snap(parseFloat($("newBottom").value) || 0))); $("newBottom").value = S.defaults.bottom; });
{
  const pal = $("palette");
  for (const c of L.PALETTE) {
    const b = document.createElement("button"); b.type = "button"; b.title = `rgb(${c})`; b.style.background = css(c); b.setAttribute("role", "radio");
    b.setAttribute("aria-checked", String(c.every((v, i) => v === S.defaults.color[i])));
    b.addEventListener("click", () => { S.defaults.color = [...c]; for (const o of pal.children) o.setAttribute("aria-checked", String(o === b)); });
    pal.append(b);
  }
}
$("fitBtn").addEventListener("click", () => { fitView(); });
$("undoBtn").addEventListener("click", () => undoRedo(-1));
$("redoBtn").addEventListener("click", () => undoRedo(1));

/* ---- budget and problems ------------------------------------------------------------------------------------------------------------------------------------- */
function refreshBudget() {
  const b = L.budget(S.level), box = $("budget");
  box.replaceChildren();
  for (const [key, label] of [["solid", "Solid"], ["deco", "Decor"], ["trees", "Trees"], ["coins", "Coins"]]) {
    const { used, max } = b[key], row = document.createElement("div");
    row.className = `bar${used > max ? " full" : used > max * 0.85 ? " warn" : ""}`;
    row.title = { solid: "solid blocks + trees: what you can bump into", deco: "decor blocks + 2 crown pieces per tree", trees: "trees", coins: "coins" }[key];
    const t = document.createElement("div"); t.className = "track"; const f = document.createElement("div"); f.className = "fill"; f.style.width = `${Math.min(100, (used / max) * 100)}%`; t.append(f);
    const a = document.createElement("span"); a.textContent = label; const c = document.createElement("span"); c.textContent = `${used}/${max}`;
    row.append(a, t, c); box.append(row);
  }
}

function refreshProblems() {
  const { errors, warnings } = L.validate(S.level), ul = $("problems");
  ul.replaceChildren();
  const li = (cls, text) => { const e = document.createElement("li"); e.className = cls; e.textContent = text; ul.append(e); };
  for (const e of errors) li("err", e.msg);
  for (const w of warnings) li("warn", w.msg);
  if (!errors.length && !warnings.length) li("ok", "Nothing wrong.");
  else if (!errors.length) li("ok", "No errors: it can go in the game.");
  S.errors = errors;
}

function refreshRepoLink() {
  const a = $("repoLink"), bad = (S.errors || []).length > 0;
  a.href = bad ? "#" : E.githubNewFileUrl(S.level);
  a.classList.toggle("disabled", bad); a.setAttribute("aria-disabled", String(bad));
  a.style.opacity = bad ? "0.5" : "";
}
$("repoLink").addEventListener("click", (e) => { if ((S.errors || []).length) { e.preventDefault(); say(`Fix the ${S.errors.length} red problem${S.errors.length > 1 ? "s" : ""} first.`, "err"); } else say("GitHub opened with the file ready: press Commit changes there.", "ok"); });

/* ---- header: levels, undo ---------------------------------------------------------------------------------------------------------------------------------------- */
function refreshHeader() {
  const sel = $("levelSel"); sel.replaceChildren();
  for (const [id, text] of Object.entries(lib.levels)) { const o = document.createElement("option"); o.value = id; o.textContent = nameOf(text); if (id === S.id) o.selected = true; sel.append(o); }
  if (document.activeElement !== $("name")) $("name").value = S.level.name;
  $("theme").value = S.level.theme; $("sizeW").value = S.level.size.w; $("sizeD").value = S.level.size.d;
  $("undoBtn").disabled = !S.hist.canUndo; $("redoBtn").disabled = !S.hist.canRedo;
  $("delBtn").disabled = Object.keys(lib.levels).length < 2;
  document.title = `${S.level.name} — Level editor`;
}

function refreshAll() { refreshHeader(); refreshInspector(); refreshBudget(); refreshProblems(); refreshRepoLink(); draw(); view.setLevel(S.level, S.sel); }

$("levelSel").addEventListener("change", () => openLevel($("levelSel").value));
$("newBtn").addEventListener("click", () => { const id = addToLibrary(L.normalize(L.emptyLevel("New level"))); openLevel(id); say(""); });
$("dupBtn").addEventListener("click", () => { const c = JSON.parse(JSON.stringify(S.level)); c.name = (c.name + " copy").slice(0, 24); const id = addToLibrary(c); openLevel(id); });
$("delBtn").addEventListener("click", () => {
  if (Object.keys(lib.levels).length < 2) return;
  if (!confirm(`Delete "${S.level.name}" from this browser? (Download it first if you want to keep it.)`)) return;
  delete lib.levels[S.id]; openLevel(Object.keys(lib.levels)[0]);
});

/* ---- examples, import, export ------------------------------------------------------------------------------------------------------------------------------------------ */
{
  const sel = $("exampleSel");
  for (const n of EXAMPLES) { const o = document.createElement("option"); o.value = n; o.textContent = n.replace(/-/g, " "); sel.append(o); }
  sel.addEventListener("change", async () => {
    const n = sel.value; sel.value = "";
    if (!n) return;
    try { const text = await (await fetch(`./examples/${n}.json`)).text(); importText(text); } catch (e) { say(`Could not load the example: ${e.message}`, "err"); }
  });
}

function importText(text) {
  try {
    const level = L.fromJson(text);
    const id = addToLibrary(level); openLevel(id); say(`Opened "${level.name}".`, "ok");
  } catch (e) { say(e.message, "err"); }
}

$("openFile").addEventListener("change", async () => { const f = $("openFile").files[0]; $("openFile").value = ""; if (f) importText(await f.text()); });
window.addEventListener("dragover", (e) => e.preventDefault());
window.addEventListener("drop", async (e) => { e.preventDefault(); const f = e.dataTransfer?.files?.[0]; if (f) importText(await f.text()); });

function exportable() {
  if ((S.errors || []).length) { say(`Fix the ${S.errors.length} red problem${S.errors.length > 1 ? "s" : ""} first: ${S.errors[0].msg}`, "err"); return null; }
  return L.toJson(S.level);
}
$("dlBtn").addEventListener("click", () => {
  const text = exportable(); if (!text) return;
  const a = document.createElement("a"); a.href = URL.createObjectURL(new Blob([text], { type: "application/json" })); a.download = `${L.slug(S.level.name)}.json`;
  document.body.append(a); a.click(); a.remove(); setTimeout(() => URL.revokeObjectURL(a.href), 4000);
  say(`Saved ${a.download}. Put it in fieldtest/levels/ in the repo (or use the GitHub button).`, "ok");
});
$("copyBtn").addEventListener("click", async () => {
  const text = exportable(); if (!text) return;
  try { await navigator.clipboard.writeText(text); say("Copied. Paste it into a file called " + L.slug(S.level.name) + ".json (or into a message).", "ok"); }
  catch { say("This browser would not let the page copy: use Download instead.", "err"); }
});

/* ---- 3D preview ----------------------------------------------------------------------------------------------------------------------------------------------------------------- */
const view = new View3D($("view"));
$("noGL").hidden = view.ok;
for (const b of document.querySelectorAll("#viewMode button")) b.addEventListener("click", () => {
  view.setMode(b.dataset.mode); for (const o of document.querySelectorAll("#viewMode button")) o.setAttribute("aria-checked", String(o === b));
});
$("refit3d").addEventListener("click", () => view.fit());

/* ---- start ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------- */
new ResizeObserver(() => { mapDirty = true; view.resize(); }).observe(map);
new ResizeObserver(() => view.resize()).observe($("view"));
(function loop() { if (mapDirty) { mapDirty = false; paintMap(); } requestAnimationFrame(loop); })();

lib = loadLib();
if (!Object.keys(lib.levels).length || !lib.levels[lib.current]) {
  if (!Object.keys(lib.levels).length) { const first = L.normalize(L.emptyLevel("My first level")); lib.levels[E.newId()] = L.toJson(first); }
  lib.current = Object.keys(lib.levels)[0];
}
setTool("select");
openLevel(lib.current);
requestAnimationFrame(() => { fitView(); view.fit(); });
window.__editor = { S, lib: () => lib, view };           /* read-only handles for tests */
