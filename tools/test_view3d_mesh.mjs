// node tools/test_view3d_mesh.mjs : the 3D preview's mesh
import assert from "node:assert/strict";
import * as L from "../docs/editor/level-lib.mjs";
import { buildMesh, tint, triangleCount, gameCamera } from "../docs/editor/view3d-mesh.mjs";

let n = 0;
const t = (name, fn) => { try { fn(); n++; } catch (e) { console.error("FAIL", name, "\n ", e.message); process.exitCode = 1; } };
const lvl = () => L.normalize(L.emptyLevel("T"));

t("an empty level: floor + 4 walls (5 faces each, no underside) + player body and nose (6 faces each)", () => {
  const m = buildMesh(lvl());
  assert.equal(m.n, (1 + 4) * 5 * 4 + 2 * 6 * 4);
  assert.equal(triangleCount(m), (1 + 4) * 5 * 2 + 2 * 6 * 2);
});

t("one block adds 5 faces (no underside, it sits on something) and fits 16-bit indices at the legal limit", () => {
  const a = lvl(); a.blocks = [{ x: 3, z: 3, w: 2, d: 2, top: 1, bottom: 0, color: [138, 130, 116], solid: true }];
  assert.equal(buildMesh(a).n - buildMesh(lvl()).n, 20);
  const big = lvl(); big.trees = Array.from({ length: 24 }, (_, i) => ({ x: -11 + i * 0.9, z: -8 }));
  big.blocks = Array.from({ length: 35 }, (_, i) => ({ x: -11 + i * 0.6, z: 8, w: 0.5, d: 0.5, top: 1, bottom: 0, color: [1, 2, 3], solid: i % 2 === 0 }));
  big.coins = Array.from({ length: 40 }, (_, i) => ({ x: -11 + i * 0.5, z: 5, y: 0 }));
  assert.ok(buildMesh(big).n < 65536, "vertex count must fit a Uint16 index");
});

t("the top face is lit fully, the sides by the game's shade table", () => {
  const a = lvl(); a.blocks = [{ x: 3, z: 3, w: 2, d: 2, top: 1, bottom: 0, color: [200, 100, 50], solid: true }];
  const m = buildMesh(a), base = 5 * 5 * 4;                 /* the floor and the four walls come first */
  const col = (face) => [0, 1, 2].map((k) => Math.round(m.col[(base + face * 4) * 3 + k] * 255));
  assert.deepEqual(col(0), L.shade([200, 100, 50], 0)); assert.deepEqual(col(1), L.shade([200, 100, 50], 1)); assert.deepEqual(col(4), L.shade([200, 100, 50], 4));
});

t("a selection lightens only that item", () => {
  const a = lvl(); a.blocks = [{ x: 3, z: 3, w: 2, d: 2, top: 1, bottom: 0, color: [100, 100, 100], solid: true }, { x: -3, z: 3, w: 2, d: 2, top: 1, bottom: 0, color: [100, 100, 100], solid: true }];
  const plain = buildMesh(a), picked = buildMesh(a, { kind: "block", index: 1 });
  const base = 5 * 5 * 4;
  const g = (m, b) => m.col[(base + b * 20) * 3];
  assert.equal(g(plain, 0), g(picked, 0), "the other block is unchanged"); assert.ok(g(picked, 1) > g(plain, 1), "the selected one is lighter");
  assert.deepEqual(tint([0, 100, 255], 0.5), [128, 178, 255]);
});

t("the spawn nose sits on the facing side", () => {
  for (const [yaw, dx, dz] of [[0, 1, 0], [90, 0, 1], [180, -1, 0], [270, 0, -1]]) {
    const a = lvl(); a.spawn.yaw = yaw;
    const m = buildMesh(a); const noseStart = (m.n - 24) * 3;
    let cx = 0, cz = 0; for (let i = 0; i < 24; i++) { cx += m.pos[noseStart + i * 3]; cz += m.pos[noseStart + i * 3 + 2]; }
    cx /= 24; cz /= 24;
    assert.ok(Math.abs(cx - 0.34 * dx) < 1e-6 && Math.abs(cz - 0.34 * dz) < 1e-6, `yaw ${yaw}: nose at ${cx},${cz}`);
  }
});

t("the game camera: 3.6 behind and 4.6 up in the open, pulled in by a wall behind the spawn, never closer than 1.2", () => {
  const a = lvl(); a.spawn = { x: 0, z: 0, yaw: 90 };
  let g = gameCamera(a);
  assert.deepEqual(g.eye.map((v) => Math.round(v * 100) / 100 + 0), [0, 4.6, -3.6]); assert.equal(g.dist, 3.6);
  a.spawn = { x: 0, z: -8.6, yaw: 90 };                       // 1.4 from the north wall, camera behind (north): the wall is in the way
  g = gameCamera(a); assert.ok(g.dist < 3.6 && g.dist >= 1.2, `dist ${g.dist}`);
  a.spawn = { x: 0, z: -9.7, yaw: 90 };                       // against the wall: the minimum
  assert.equal(gameCamera(a).dist, 1.2);
  const b = lvl(); b.spawn = { x: 0, z: 0, yaw: 0 }; b.blocks = [{ x: -2, z: 0, w: 1, d: 3, top: 3, bottom: 0, color: [1, 2, 3], solid: true }];
  assert.ok(gameCamera(b).dist < 3.6, "a solid block behind the player shortens the boom");
  b.blocks[0].solid = false; assert.equal(gameCamera(b).dist, 3.6, "a decor block does not");
  b.blocks[0].solid = true; b.blocks[0].top = 0.4; assert.equal(gameCamera(b).dist, 3.6, "a low block is under the boom");
});

console.log(`${n} mesh checks${process.exitCode ? ", WITH FAILURES" : ", all passed"}`);
