/* level-lib.mjs - the rules of a level, with no DOM, shared by the editor page and (through tools/level_fixtures.json) checked
 * against scripts/bake_levels.py, which is what turns a level file into the C tables the DS game is built from.
 *
 * World units are the game's: the player is 0.44 wide and 1.5 tall, a single jump rises about 1.1, a double jump about 2.2.
 * x grows to the east (right on the map), z to the south (down on the map). Yaw is in degrees: 0 faces +x, 90 faces +z.
 */

export const FORMAT = "ds-level";
export const VERSION = 1;

export const LIMITS = {
  maxLevels: 8,
  nameLen: 24,
  sizeMin: 8, sizeMax: 40,
  solids: 59,            /* the game's solid table holds 64: the floor and four walls take 5 */
  deco: 64,              /* decorative boxes: every tree's two crown boxes + every decor block */
  trees: 24,
  coins: 40,
  blockMin: 0.1, blockMax: 40, topMax: 8, thickMin: 0.05,
  wallMargin: 0.3,       /* a spawn / exit must be this far inside the walls */
};

export const GAME = {
  playerR: 0.22, playerH: 1.5, stepUp: 0.18,
  jump1: 1.1, jump2: 2.2,          /* how high a jump / a double jump lifts the feet */
  gapMax: 3.0,                     /* how far apart two surfaces can be and still be crossed with a sprinting double jump */
  wallH: 2.4, floorH: 0.5,
  trunk: 0.55, trunkTop: 2.7,
  coinH: 0.2,
  exitHalfW: 0.7, exitHalfD: 0.45, exitH: 2.4,
};

export const THEMES = {
  meadow: { label: "Meadow", floor: [96, 112, 88], wall: [138, 130, 116], trunk: [104, 72, 46], sky: [20, 24, 40] },
  snow:   { label: "Snow",   floor: [200, 210, 226], wall: [176, 184, 200], trunk: [88, 62, 44],  sky: [44, 58, 90] },
};

export const PALETTE = [
  [138, 130, 116], [112, 104, 94], [176, 184, 200], [140, 92, 62], [150, 190, 224], [96, 112, 88],
  [200, 50, 50], [226, 196, 96], [70, 112, 236], [240, 120, 190], [90, 150, 96], [60, 56, 70],
];

/* ---- numbers ------------------------------------------------------------------------------------------------------ */
export const snap = (v) => Math.floor(Number(v) * 20 + 0.5) / 20;          /* the file stores multiples of 0.05 */
const isNum = (v) => typeof v === "number" && Number.isFinite(v);
const clampInt = (v, a, b) => Math.min(b, Math.max(a, Math.round(Number(v))));

export const NAME_RE = /^[A-Za-z0-9][A-Za-z0-9 .,'!?&_-]*$/;               /* what the DS's text font can show */

export function emptyLevel(name = "New level") {
  return {
    format: FORMAT, version: VERSION, name, theme: "meadow", size: { w: 24, d: 20 },
    spawn: { x: 0, z: 0, yaw: 90 }, exit: null, blocks: [], trees: [], coins: [],
  };
}

/* A clean copy: only known fields, right types, numbers on the 0.05 grid. Anything unusable is left for validate() to report. */
export function normalize(level) {
  const L = level && typeof level === "object" ? level : {};
  const num = (v, d = NaN) => (isNum(v) ? snap(v) : d);
  const out = {
    format: L.format, version: L.version,
    name: typeof L.name === "string" ? L.name.trim() : "",
    theme: L.theme,
    size: { w: num(L.size?.w), d: num(L.size?.d) },
    spawn: { x: num(L.spawn?.x), z: num(L.spawn?.z), yaw: isNum(L.spawn?.yaw) ? ((Math.round(L.spawn.yaw) % 360) + 360) % 360 : NaN },
    exit: L.exit && typeof L.exit === "object" ? { x: num(L.exit.x), z: num(L.exit.z) } : null,
    blocks: Array.isArray(L.blocks) ? L.blocks.map((b) => ({
      x: num(b?.x), z: num(b?.z), w: num(b?.w), d: num(b?.d), top: num(b?.top), bottom: num(b?.bottom, 0),
      color: Array.isArray(b?.color) ? b.color.map((c) => (isNum(c) ? Math.round(c) : NaN)) : null,
      solid: b?.solid === false ? false : (b?.solid === true ? true : null),
    })) : null,
    trees: Array.isArray(L.trees) ? L.trees.map((t) => ({ x: num(t?.x), z: num(t?.z) })) : null,
    coins: Array.isArray(L.coins) ? L.coins.map((c) => ({ x: num(c?.x), z: num(c?.z), y: num(c?.y, 0) })) : null,
  };
  return out;
}

/* ---- validation: the codes are shared with scripts/bake_levels.py (tools/level_fixtures.json holds the expected ones) ------ */
const inBox = (b, x, z, pad) => x > b.x - b.w / 2 - pad && x < b.x + b.w / 2 + pad && z > b.z - b.d / 2 - pad && z < b.z + b.d / 2 + pad;

/* would a player standing on the floor at (x, z) be inside something? */
export function blockedAt(L, x, z) {
  const pad = GAME.playerR;
  for (const b of L.blocks || []) {
    if (b.solid !== true) continue;
    if (b.top <= GAME.stepUp || b.bottom >= GAME.playerH) continue;     /* a low lip is walked over, an overhead block walked under */
    if (inBox(b, x, z, pad)) return true;
  }
  for (const t of L.trees || []) if (inBox({ x: t.x, z: t.z, w: GAME.trunk, d: GAME.trunk }, x, z, pad)) return true;
  return false;
}

export function validate(level) {
  const errors = [], warnings = [];
  const err = (code, msg) => errors.push({ code, msg });
  const warn = (code, msg) => warnings.push({ code, msg });
  if (!level || typeof level !== "object" || level.format !== FORMAT || level.version !== VERSION) {
    err("FORMAT", `Not a level file (expected format "${FORMAT}" version ${VERSION}).`);
    return { errors, warnings };
  }
  const L = normalize(level);
  if (!L.name || L.name.length > LIMITS.nameLen || !NAME_RE.test(L.name)) err("NAME", `The name must be 1-${LIMITS.nameLen} characters: letters, digits, spaces and . , ' ! ? & _ -`);
  if (!THEMES[L.theme]) err("THEME", "Theme must be meadow or snow.");
  const { w, d } = L.size;
  const sizeOk = isNum(w) && isNum(d) && w >= LIMITS.sizeMin && w <= LIMITS.sizeMax && d >= LIMITS.sizeMin && d <= LIMITS.sizeMax;
  if (!sizeOk) err("SIZE", `The floor must be ${LIMITS.sizeMin} to ${LIMITS.sizeMax} units each way.`);
  if (!Array.isArray(level.blocks) || !Array.isArray(level.trees) || !Array.isArray(level.coins)) { err("FORMAT", "blocks, trees and coins must be lists."); return { errors, warnings }; }
  const hx = sizeOk ? w / 2 : 0, hz = sizeOk ? d / 2 : 0;
  const EPS = 1e-9;
  const inside = (x, z, m) => isNum(x) && isNum(z) && Math.abs(x) <= hx - m + EPS && Math.abs(z) <= hz - m + EPS;
  const outside = (x, z, m) => sizeOk && !inside(x, z, m);          /* (with a bad floor size the positions are not judged at all) */

  const sp = L.spawn;
  if (!isNum(sp.yaw)) err("YAW", "The spawn needs a facing direction.");
  if (outside(sp.x, sp.z, LIMITS.wallMargin)) err("SPAWN_RANGE", "The spawn point must be on the floor, a little way in from the walls.");

  let solids = 0, decor = 0;
  L.blocks.forEach((b, i) => {
    const n = i + 1;
    const fieldsOk = [b.x, b.z, b.w, b.d, b.top, b.bottom].every(isNum) && typeof b.solid === "boolean" &&
      Array.isArray(b.color) && b.color.length === 3 && b.color.every((c) => Number.isInteger(c) && c >= 0 && c <= 255);
    const rangeOk = fieldsOk && b.w >= LIMITS.blockMin && b.w <= LIMITS.blockMax && b.d >= LIMITS.blockMin && b.d <= LIMITS.blockMax &&
      b.top >= LIMITS.thickMin && b.top <= LIMITS.topMax && b.bottom >= 0 && b.bottom <= b.top - LIMITS.thickMin;
    if (!rangeOk) { err("BLOCK_FIELD", `Block ${n} has a size, height or colour that is out of range.`); return; }
    if (sizeOk && (Math.abs(b.x) > hx + EPS || Math.abs(b.z) > hz + EPS)) err("BLOCK_RANGE", `Block ${n} is outside the floor.`);
    if (b.solid) solids++; else decor++;
  });
  L.trees.forEach((t, i) => { if (outside(t.x, t.z, 0)) err("TREE_RANGE", `Tree ${i + 1} is outside the floor.`); });
  L.coins.forEach((c, i) => {
    if (!isNum(c.x) || !isNum(c.z) || !isNum(c.y) || c.y < 0 || c.y > LIMITS.topMax) err("COIN_FIELD", `Coin ${i + 1} has a bad height.`);
    else if (outside(c.x, c.z, 0)) err("COIN_RANGE", `Coin ${i + 1} is outside the floor.`);
  });
  if (solids + L.trees.length > LIMITS.solids) err("COUNT_SOLID", `Too many solid things: ${solids + L.trees.length} of ${LIMITS.solids} (solid blocks + trees).`);
  if (decor + 2 * L.trees.length > LIMITS.deco) err("COUNT_DECO", `Too many decorations: ${decor + 2 * L.trees.length} of ${LIMITS.deco} (decor blocks + 2 per tree).`);
  if (L.trees.length > LIMITS.trees) err("COUNT_TREES", `At most ${LIMITS.trees} trees.`);
  if (L.coins.length > LIMITS.coins) err("COUNT_COINS", `At most ${LIMITS.coins} coins.`);

  if (!errors.some((e) => e.code === "BLOCK_FIELD")) {
    if (sizeOk && !errors.some((e) => e.code === "SPAWN_RANGE") && blockedAt(L, sp.x, sp.z)) err("SPAWN_BLOCKED", "The spawn point is inside a solid block or a tree.");
    if (L.exit) {
      if (outside(L.exit.x, L.exit.z, LIMITS.wallMargin)) err("EXIT_RANGE", "The exit must be on the floor, a little way in from the walls.");
      else if (blockedAt(L, L.exit.x, L.exit.z)) err("EXIT_BLOCKED", "The exit is inside a solid block or a tree.");
    }
  }
  if (errors.length) return { errors, warnings };

  /* ---- warnings: legal, but probably not what you meant ---- */
  if (!L.exit) warn("NO_EXIT", "There is no exit, so the level never ends (you can still add one).");
  for (const [i, c] of L.coins.entries()) {
    for (const b of L.blocks) if (b.solid && inBox(b, c.x, c.z, 0) && c.y < b.top - 0.05 && c.y >= b.bottom - 0.3) { warn("COIN_BURIED", `Coin ${i + 1} is inside a block.`); break; }
  }
  for (const [i, t] of L.trees.entries()) {
    for (const b of L.blocks) if (b.solid && inBox(b, t.x, t.z, 0) && b.top > GAME.stepUp) { warn("TREE_IN_BLOCK", `Tree ${i + 1} is standing inside a block.`); break; }
  }
  for (const i of unreachableBlocks(L)) warn("UNREACHABLE", `Block ${i + 1} (top ${L.blocks[i].top}) looks out of reach: nothing is within a double jump below it.`);
  return { errors, warnings };
}

/* ---- can a player get onto each solid block? A rough graph search, not a physics simulation ------------------------------ */
function gap(a, b) {
  const dx = Math.max(0, Math.abs(a.x - b.x) - (a.w + b.w) / 2);
  const dz = Math.max(0, Math.abs(a.z - b.z) - (a.d + b.d) / 2);
  return Math.hypot(dx, dz);
}

export function unreachableBlocks(L) {
  const solids = L.blocks.map((b, i) => ({ ...b, i })).filter((b) => b.solid && b.top > GAME.stepUp);
  const reach = new Set();
  const queue = [];
  /* the floor is a surface at height 0 that spans everything: any block whose top is within a double jump of 0 is reachable from it */
  for (const b of solids) if (b.top <= GAME.jump2 + GAME.stepUp) { reach.add(b.i); queue.push(b); }
  while (queue.length) {
    const a = queue.shift();
    for (const b of solids) {
      if (reach.has(b.i)) continue;
      if (b.top - a.top <= GAME.jump2 && gap(a, b) <= GAME.gapMax) { reach.add(b.i); queue.push(b); }
    }
  }
  return solids.filter((b) => !reach.has(b.i)).map((b) => b.i);
}

/* the height of the highest solid surface at (x, z) that you could stand on, or 0 */
export function surfaceAt(L, x, z) {
  let best = 0;
  for (const b of L.blocks) if (b.solid && inBox(b, x, z, 0) && b.top > best) best = b.top;
  return best;
}

/* ---- the boxes the game will build from a level (the editor draws exactly these; scripts/bake_levels.py and main.c agree) --- */
export function worldBoxes(level) {
  const L = normalize(level);
  const th = THEMES[L.theme] || THEMES.meadow;
  const out = [];
  const { w, d } = L.size;
  const add = (kind, cx, cz, bw, bd, top, bottom, color, extra = {}) => out.push({ kind, cx, cz, w: bw, d: bd, top, bottom, color, ...extra });
  add("floor", 0, 0, w, d, 0, -GAME.floorH, th.floor);
  const t = 0.6;
  add("wall", 0, -d / 2 - t / 2 + 0.0, w + 2 * t, t, GAME.wallH, 0, th.wall);
  add("wall", 0, d / 2 + t / 2, w + 2 * t, t, GAME.wallH, 0, th.wall);
  add("wall", -w / 2 - t / 2, 0, t, d, GAME.wallH, 0, th.wall);
  add("wall", w / 2 + t / 2, 0, t, d, GAME.wallH, 0, th.wall);
  L.blocks.forEach((b, i) => add(b.solid ? "solid" : "decor", b.x, b.z, b.w, b.d, b.top, b.bottom, b.color, { index: i }));
  L.trees.forEach((tr, i) => {
    const k = ((i * 7) % 5) * 0.05;
    add("trunk", tr.x, tr.z, GAME.trunk, GAME.trunk, GAME.trunkTop, 0, th.trunk, { index: i });
    const snow = L.theme === "snow";
    const crown = snow ? [30 + k * 40, 80 + k * 40, 62] : [52 + k * 80, 118 + k * 60, 62];
    const top = snow ? [206, 224, 232] : [66 + k * 80, 138 + k * 60, 74];
    add("crown", tr.x, tr.z, 2.3, 2.3, 4.0, 4.0 - 1.3, crown.map(Math.round), { index: i });
    add("crown", tr.x, tr.z, 1.4, 1.4, 4.9, 4.9 - 0.9, top.map(Math.round), { index: i });
  });
  if (L.exit) add("exit", L.exit.x, L.exit.z, GAME.exitHalfW * 2, 0.08, GAME.exitH, 0, [240, 190, 90]);
  return out;
}

/* the game shades each face of a box by its direction: top, +z, +x, -z, -x, bottom */
export const FACE_SHADE = [255, 215, 180, 145, 115, 95];
export const shade = (c, i) => c.map((v) => (v * FACE_SHADE[i]) >> 8);

/* how full each table is: what the budget meter shows */
export function budget(level) {
  const L = normalize(level);
  const blocks = Array.isArray(L.blocks) ? L.blocks : [], trees = Array.isArray(L.trees) ? L.trees : [], coins = Array.isArray(L.coins) ? L.coins : [];
  const solid = blocks.filter((b) => b.solid).length + trees.length;
  const decor = blocks.filter((b) => !b.solid).length + 2 * trees.length;
  return {
    solid: { used: solid, max: LIMITS.solids }, deco: { used: decor, max: LIMITS.deco },
    trees: { used: trees.length, max: LIMITS.trees }, coins: { used: coins.length, max: LIMITS.coins },
  };
}

/* a file name for a level: letters and digits only, so it is safe in a path and in the repo */
export function slug(name) {
  return String(name).toLowerCase().replace(/[^a-z0-9]+/g, "-").replace(/^-+|-+$/g, "").slice(0, 32) || "level";
}

export function toJson(level) {
  const L = normalize(level);
  const clean = {
    format: FORMAT, version: VERSION, name: L.name, theme: L.theme, size: L.size,
    spawn: L.spawn, exit: L.exit,
    blocks: L.blocks, trees: L.trees, coins: L.coins,
  };
  return JSON.stringify(clean, null, 1) + "\n";
}

export function fromJson(text) {
  let o;
  try { o = JSON.parse(text); } catch { throw new Error("That file is not valid JSON."); }
  const { errors } = validate(o);
  if (errors.length) throw new Error(errors.map((e) => e.msg).join(" "));
  return normalize(o);
}
