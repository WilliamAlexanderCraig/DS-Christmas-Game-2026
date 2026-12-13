// node tools/test_editor_core.mjs : the level editor's editing operations
import assert from "node:assert/strict";
import * as L from "../docs/editor/level-lib.mjs";
import * as E from "../docs/editor/editor-core.mjs";

let n = 0;
const t = (name, fn) => { try { fn(); n++; } catch (e) { console.error("FAIL", name, "\n ", e.message); process.exitCode = 1; } };
const lvl = () => L.normalize(L.emptyLevel("T"));
const blk = (x, z, w, d, top, bottom = 0, solid = true) => ({ x, z, w, d, top, bottom, color: [1, 2, 3], solid });

t("snapTo rounds to the grid, halves go up", () => {
  assert.equal(E.snapTo(0.24, 0.5), 0); assert.equal(E.snapTo(0.25, 0.5), 0.5); assert.equal(E.snapTo(-0.26, 0.5), -0.5); assert.equal(E.snapTo(1.3, 0.25), 1.25); assert.equal(E.snapTo(3.4, 1), 3);
  assert.equal(E.snapTo(-0.25, 0.5), 0, "-0.25 rounds up to 0, not to -0.5");
});

t("hitTest priority: spawn, exit, coin, tree, then the highest block", () => {
  const a = lvl(); a.exit = { x: 5, z: 5 };
  a.blocks = [blk(0, 0, 10, 10, 1), blk(0, 0, 4, 4, 2), blk(0, 0, 2, 2, 2), blk(5, 5, 3, 3, 0.5)];
  a.trees = [{ x: 3, z: 3 }]; a.coins = [{ x: 3, z: 3.2, y: 1 }];
  assert.deepEqual(E.hitTest(a, 0, 0), { kind: "spawn" }, "the spawn is drawn over the blocks");
  assert.deepEqual(E.hitTest(a, 1, 0.6), { kind: "block", index: 2 }, "equal tops: the smaller block");
  assert.deepEqual(E.hitTest(a, -1.5, 1.5), { kind: "block", index: 1 }, "the higher block");
  assert.deepEqual(E.hitTest(a, -4, 4), { kind: "block", index: 0 });
  assert.deepEqual(E.hitTest(a, 3, 3.2), { kind: "coin", index: 0 }, "a coin beats the tree beside it");
  assert.deepEqual(E.hitTest(a, 3, 2.7), { kind: "tree", index: 0 });
  assert.deepEqual(E.hitTest(a, 5.2, 5.1), { kind: "exit" });
  assert.equal(E.hitTest(a, -11, -9), null);
});

t("hitTest forgives a small zoom: the target never shrinks below a few pixels", () => {
  const a = lvl(); a.trees = [{ x: 5, z: 5 }];
  assert.equal(E.hitTest(a, 5.7, 5, 30), null);
  assert.deepEqual(E.hitTest(a, 5.7, 5, 8), { kind: "tree", index: 0 }, "zoomed out, 9 px is 1.1 units");
});

t("handles: found near the corners and edge midpoints, resizing keeps the opposite edge", () => {
  const b = blk(2, 2, 4, 2, 1);
  assert.equal(E.handleAt(b, 0.02, 1.05, 30), "nw"); assert.equal(E.handleAt(b, 4, 2, 30), "e"); assert.equal(E.handleAt(b, 2, 0.9, 30), "n"); assert.equal(E.handleAt(b, 2, 2, 30), null);
  E.resizeBlock(b, "e", 7.1, 9, 0.5);
  assert.deepEqual([b.x, b.z, b.w, b.d], [3.5, 2, 7, 2], "east edge to 7, west stays at 0, z untouched");
  E.resizeBlock(b, "nw", -1.1, -0.9, 0.5);
  assert.deepEqual([b.x, b.z, b.w, b.d], [3, 1, 8, 4], "north edge to -1, west to -1, south and east stay");
  E.resizeBlock(b, "w", 50, 0, 0.5);
  assert.equal(b.w, 0.5, "cannot be dragged inside out: it stops one grid cell wide");
  assert.ok(Math.abs(b.x + b.w / 2 - 7) < 1e-9, "the east edge did not move");
  const c = blk(0, 0, 4, 2, 1);                                           // x from -2 to 2
  E.resizeBlock(c, "e", -50, 0, 0.5);
  assert.equal(c.w, 0.5, "dragging the east edge past the west one stops one cell wide"); assert.equal(c.x - c.w / 2, -2, "the west edge stays");
});

t("add / remove / duplicate", () => {
  const a = lvl();
  const s1 = E.addBlock(a, { x: 3.01, z: 4, w: 2, d: 2 }, { ...E.DEFAULT_BLOCK, top: 2, bottom: 5 });
  assert.deepEqual(s1, { kind: "block", index: 0 }); assert.equal(a.blocks[0].x, 3); assert.equal(a.blocks[0].bottom, 1.95, "bottom is kept below the top");
  const s2 = E.addTree(a, 1, 1); assert.deepEqual(s2, { kind: "tree", index: 0 });
  const c = E.addCoin(a, 3, 4); assert.equal(a.coins[0].y, 2, "a coin placed on a block rests on its top");
  E.addCoin(a, -5, -5); assert.equal(a.coins[1].y, 0);
  const d = E.duplicateItem(a, s1, 0.5); assert.deepEqual(d, { kind: "block", index: 1 }); assert.equal(a.blocks[1].x, 3.5);
  a.blocks[1].color[0] = 99; assert.equal(a.blocks[0].color[0], 138, "a duplicate does not share its colour array");
  assert.equal(E.removeItem(a, s1), null); assert.equal(a.blocks.length, 1);
  a.exit = { x: 1, z: 1 }; E.removeItem(a, { kind: "exit" }); assert.equal(a.exit, null);
  assert.deepEqual(E.removeItem(a, { kind: "spawn" }), { kind: "spawn" }, "the spawn cannot be deleted");
  assert.equal(E.removeItem(a, { kind: "coin", index: 9 }), null, "a stale index does nothing");
});

t("moving: snapped, kept on the floor, and a coin re-seats itself on what is under it", () => {
  const a = lvl(); a.blocks = [blk(5, 0, 4, 4, 1.5)];
  E.addCoin(a, -5, 0);
  E.setPosition(a, { kind: "coin", index: 0 }, 5.2, 0.1, 0.5);
  assert.deepEqual([a.coins[0].x, a.coins[0].z, a.coins[0].y], [5, 0, 1.5]);
  E.setPosition(a, { kind: "coin", index: 0 }, 99, 99, 0.5);
  assert.deepEqual([a.coins[0].x, a.coins[0].z], [12, 10], "stopped at the floor edge");
  E.setPosition(a, { kind: "spawn" }, 99, -99, 0.5);
  assert.deepEqual([a.spawn.x, a.spawn.z], [11.7, -9.7], "the spawn keeps clear of the walls");
  E.setExit(a, 0, 99, 1); assert.deepEqual(a.exit, { x: 0, z: 9.7 });
});

t("nudge moves by an exact step", () => {
  const a = lvl(); E.addTree(a, 1, 1); E.nudge(a, { kind: "tree", index: 0 }, 0.05, -0.05); assert.deepEqual(a.trees[0], { x: 1.05, z: 0.95 });
});

t("reseatCoins puts every coin on the surface below it", () => {
  const a = lvl(); a.coins = [{ x: 3, z: 3, y: 0 }, { x: -3, z: 3, y: 4 }]; a.blocks = [blk(3, 3, 2, 2, 1.2)];
  assert.equal(E.reseatCoins(a), 2); assert.deepEqual(a.coins.map((c) => c.y), [1.2, 0]); assert.equal(E.reseatCoins(a), 0);
});

t("fitToFloor drops what falls outside and pulls the spawn and exit in", () => {
  const a = lvl(); a.blocks = [blk(10, 0, 2, 2, 1), blk(-2, 0, 2, 2, 1)]; a.trees = [{ x: 11, z: 0 }]; a.coins = [{ x: -11, z: 0, y: 0 }];
  a.spawn.x = 11.5; a.exit = { x: 11.5, z: 9 };
  a.size = { w: 10, d: 10 };
  assert.equal(E.fitToFloor(a), 3, "one block, one tree and one coin are gone");
  assert.deepEqual([a.blocks.length, a.trees.length, a.coins.length], [1, 0, 0]);
  assert.equal(a.spawn.x, 4.7); assert.deepEqual(a.exit, { x: 4.7, z: 4.7 });
  assert.deepEqual(L.validate(a).errors, []);
});

t("history: undo, redo, a new edit clears the redo branch, identical states are not stored, the limit holds", () => {
  const h = new E.History("a", 3);
  assert.equal(h.push("a"), false); h.push("b"); h.push("c");
  assert.equal(h.undo(), "b"); assert.equal(h.undo(), "a"); assert.equal(h.undo(), "a"); assert.equal(h.canUndo, false);
  assert.equal(h.redo(), "b"); h.push("x"); assert.equal(h.canRedo, false); assert.equal(h.current, "x");
  assert.equal(h.undo(), "b", "after a new edit, undo goes back to where the edit was made, not into the abandoned branch"); h.redo();
  h.push("y"); h.push("z"); assert.equal(h.stack.length, 3); assert.equal(h.undo(), "y"); assert.equal(h.undo(), "x"); assert.equal(h.canUndo, false);
});

t("uniqueName avoids a clash and stays within the name limit", () => {
  assert.equal(E.uniqueName("Yard", ["Other"]), "Yard"); assert.equal(E.uniqueName("Yard", ["yard"]), "Yard 2"); assert.equal(E.uniqueName("Yard", ["Yard", "Yard 2"]), "Yard 3");
  const long = "x".repeat(24); assert.ok(E.uniqueName(long, [long]).length <= 24);
});

t("the GitHub new-file link carries the name and the JSON, and falls back to the upload page when too long", () => {
  const a = lvl(); a.name = "My Level";
  const u = E.githubNewFileUrl(a);
  assert.ok(u.startsWith("https://github.com/WilliamAlexanderCraig/DS-Christmas-Game-2026/new/main/fieldtest/levels?filename=my-level.json&value="));
  const text = decodeURIComponent(u.split("&value=")[1]);
  assert.deepEqual(JSON.parse(text), JSON.parse(L.toJson(a)));
  const big = lvl(); for (let i = 0; i < 59; i++) big.blocks.push(blk(-10 + (i % 20), 5 + Math.floor(i / 20), 0.5, 0.5, 1));
  assert.ok(E.githubNewFileUrl(big).endsWith("/upload/main/fieldtest/levels"));
});

console.log(`${n} editor-core checks${process.exitCode ? ", WITH FAILURES" : ", all passed"}`);
