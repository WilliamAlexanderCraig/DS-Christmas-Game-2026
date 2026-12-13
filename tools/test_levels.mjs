// node tools/test_levels.mjs : the editor library (docs/editor/level-lib.mjs) agrees with every shared fixture, and does what it says
import assert from "node:assert/strict";
import fs from "node:fs";
import * as L from "../docs/editor/level-lib.mjs";

const FIX = JSON.parse(fs.readFileSync(new URL("./level_fixtures.json", import.meta.url)));
let n = 0;
const t = (name, fn) => { try { fn(); n++; } catch (e) { console.error("FAIL", name, "\n ", e.message); process.exitCode = 1; } };

for (const f of FIX) t(`fixture ${f.name}`, () => {
  const codes = [...new Set(L.validate(f.level).errors.map((e) => e.code))].sort();
  assert.deepEqual(codes, f.codes);
});

const base = () => JSON.parse(JSON.stringify(FIX.find((f) => f.name === "ok_default").level));
const blk = (x, z, w, d, top, bottom = 0, solid = true) => ({ x, z, w, d, top, bottom, color: [138, 130, 116], solid });

t("snap puts numbers on the 0.05 grid, rounding half up", () => {
  assert.equal(L.snap(0.024), 0); assert.equal(L.snap(0.025), 0.05); assert.equal(L.snap(-0.025), 0); assert.equal(L.snap(1.234), 1.25); assert.equal(L.snap(3), 3);
  assert.equal(String(L.snap(0.15)), "0.15"); assert.equal(String(L.snap(2.35)), "2.35");
});

t("the empty level is valid and warns about the missing exit", () => {
  const r = L.validate(L.emptyLevel("Hello"));
  assert.deepEqual(r.errors, []);
  assert.deepEqual(r.warnings.map((w) => w.code), ["NO_EXIT"]);
});

t("normalize is idempotent and drops unknown fields", () => {
  const a = { ...base(), junk: 1, spawn: { x: 0.123, z: 1.999, yaw: 450.4, extra: 1 } };
  const n1 = L.normalize(a), n2 = L.normalize(n1);
  assert.deepEqual(n1, n2);
  assert.equal(n1.spawn.yaw, 90); assert.equal(n1.spawn.x, 0.1); assert.equal(n1.spawn.z, 2); assert.ok(!("junk" in n1) && !("extra" in n1.spawn));
});

t("budget counts solid things and decorations the way the game's tables fill", () => {
  const a = base(); a.blocks = [blk(5, 5, 2, 2, 1), blk(6, 6, 2, 2, 1, 0, false)]; a.trees = [{ x: -5, z: -5 }, { x: -6, z: -5 }]; a.coins = [{ x: 1, z: 1, y: 0 }];
  const b = L.budget(a);
  assert.deepEqual(b, { solid: { used: 3, max: 59 }, deco: { used: 5, max: 64 }, trees: { used: 2, max: 24 }, coins: { used: 1, max: 40 } });
});

t("worldBoxes: floor, four walls, blocks, trunks + two crowns per tree, the exit", () => {
  const a = base(); a.theme = "snow"; a.exit = { x: 3, z: 3 }; a.blocks = [blk(5, 5, 2, 2, 1), blk(6, 6, 2, 2, 1, 0, false)]; a.trees = [{ x: -5, z: -5 }];
  const bx = L.worldBoxes(a);
  const kinds = bx.reduce((m, b) => (m[b.kind] = (m[b.kind] || 0) + 1, m), {});
  assert.deepEqual(kinds, { floor: 1, wall: 4, solid: 1, decor: 1, trunk: 1, crown: 2, exit: 1 });
  const floor = bx.find((b) => b.kind === "floor");
  assert.deepEqual([floor.w, floor.d, floor.top], [24, 20, 0]);
  const walls = bx.filter((b) => b.kind === "wall");
  for (const w of walls) { assert.equal(w.top, 2.4); }
  const north = walls.find((w) => w.cz < 0 && w.w > w.d);
  assert.ok(Math.abs(north.cz + 10.3) < 1e-9, "the north wall stands just outside the floor edge (z = -10 - 0.3)");
  const crowns = bx.filter((b) => b.kind === "crown");
  assert.deepEqual(crowns.map((c) => [c.w, c.top]), [[2.3, 4], [1.4, 4.9]]);
  assert.deepEqual(crowns[1].color, [206, 224, 232], "a snow tree has a snow cap");
});

t("blocked / reachable", () => {
  const a = base();
  a.blocks = [blk(10, 5, 2, 2, 2.0)];                         // a 2.0 block: a double jump from the floor
  assert.deepEqual(L.unreachableBlocks(L.normalize(a)), []);
  a.blocks = [blk(10, 5, 2, 2, 3.5)];                         // too high from the floor
  assert.deepEqual(L.unreachableBlocks(L.normalize(a)), [0]);
  a.blocks = [blk(10, 5, 2, 2, 3.5), blk(7.5, 5, 2, 2, 1.8)]; // ...but a 1.8 step below it gets you there
  assert.deepEqual(L.unreachableBlocks(L.normalize(a)), []);
  a.blocks = [blk(10, 5, 2, 2, 3.5), blk(2, 5, 2, 2, 1.8)];   // the step is too far away (gap 6)
  assert.deepEqual(L.unreachableBlocks(L.normalize(a)), [0]);
  a.blocks = [blk(10, 5, 2, 2, 3.5, 0, false)];               // decor needs no way up
  assert.deepEqual(L.unreachableBlocks(L.normalize(a)), []);
  const w = L.validate({ ...a, blocks: [blk(10, 5, 2, 2, 3.5)] }).warnings.map((x) => x.code);
  assert.ok(w.includes("UNREACHABLE"));
});

t("warnings: buried coin, tree in a block", () => {
  const a = base(); a.exit = { x: 5, z: 8 };
  a.blocks = [blk(4, 4, 3, 3, 2)]; a.coins = [{ x: 4, z: 4, y: 0 }, { x: 4, z: 4, y: 2 }, { x: -4, z: 4, y: 0 }]; a.trees = [{ x: 4, z: 4.5 }];
  const codes = L.validate(a).warnings.map((x) => x.code);
  assert.deepEqual(codes, ["COIN_BURIED", "TREE_IN_BLOCK"]);
});

t("surfaceAt finds the highest block under a point", () => {
  const a = L.normalize({ ...base(), blocks: [blk(4, 4, 4, 4, 1), blk(4, 4, 1, 1, 2.5)] });
  assert.equal(L.surfaceAt(a, 4, 4), 2.5); assert.equal(L.surfaceAt(a, 5.5, 4), 1); assert.equal(L.surfaceAt(a, 9, 9), 0);
});

t("toJson / fromJson round trip, and fromJson refuses a bad file with the reasons", () => {
  const a = JSON.parse(JSON.stringify(FIX.find((f) => f.name === "ok_full").level));
  const text = L.toJson(a);
  assert.ok(text.endsWith("\n") && text.startsWith("{"));
  assert.deepEqual(L.fromJson(text), L.normalize(a));
  assert.throws(() => L.fromJson("{oops"), /not valid JSON/);
  assert.throws(() => L.fromJson(JSON.stringify({ ...a, spawn: { x: 99, z: 0, yaw: 0 } })), /spawn point/);
  assert.throws(() => L.fromJson(JSON.stringify({ hello: 1 })), /Not a level file/);
});

t("slug is safe for a file name", () => {
  assert.equal(L.slug("My Level #1!"), "my-level-1"); assert.equal(L.slug("../../etc"), "etc"); assert.equal(L.slug("!!!"), "level");
  assert.ok(L.slug("x".repeat(80)).length <= 32);
});

t("every colour in the palette is a legal block colour", () => {
  for (const c of L.PALETTE) assert.ok(c.length === 3 && c.every((v) => Number.isInteger(v) && v >= 0 && v <= 255));
});

t("face shading matches the game (top 255 ... bottom 95)", () => {
  assert.deepEqual(L.FACE_SHADE, [255, 215, 180, 145, 115, 95]);
  assert.deepEqual(L.shade([200, 100, 50], 0), [199, 99, 49]);
});

console.log(`${n} level-library checks${process.exitCode ? ", WITH FAILURES" : ", all passed"}`);
