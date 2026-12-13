// Tests for docs/duo/duo-keys.js. Run: node tools/test_duo_keys.mjs
// Add a mutant by setting DUO_MUTANT=<name>; the suite must then FAIL (see tools/run_duo_mutants.sh).
import assert from "node:assert/strict";
import { pathToFileURL } from "node:url";
import path from "node:path";
import fs from "node:fs";
import os from "node:os";

const here = path.dirname(new URL(import.meta.url).pathname);
let src = fs.readFileSync(path.join(here, "../docs/duo/duo-keys.js"), "utf8");

// ---- mutants: each breaks one rule the tests claim to protect ------------------------------------------------
const mutants = {
  // a repeated keydown presses the DS button again
  repeat: ['if (this.held.has(code)) return true;', ''],
  // rebinding forgets to take the key from its old owner
  noDisplace: ['next[p][other] = null;\n        displaced.push', 'displaced.push'],
  // releaseAll does nothing, so a lost-focus key sticks
  noRelease: ['for (const target of this.held.values()) this.send(target.player, target.bit, false);', ''],
  // a stored table with the same key twice is trusted
  noDedupe: ['if (seen.has(code)) table[player][bit] = null;', 'if (false) table[player][bit] = null;'],
  // Escape is bindable, so it could never cancel a rebind
  escape: ['(Escape|Tab|', '(Tab|'],
  // key-up for an unknown key releases something
  upGhost: ['if (!target) return this.index.has(code);', 'if (!target) { this.send("a", 0, false); return this.index.has(code); }'],
};
const mutant = process.env.DUO_MUTANT;
if (mutant) {
  const [from, to] = mutants[mutant];
  assert.ok(src.includes(from), `mutant ${mutant}: pattern not found`);
  src = src.replace(from, to);
}
const tmp = path.join(os.tmpdir(), `duo-keys-${process.pid}.mjs`);
fs.writeFileSync(tmp, src);
const K = await import(pathToFileURL(tmp).href);
fs.unlinkSync(tmp);

let n = 0;
const t = (name, fn) => { fn(); n++; };

// ---- presets ---------------------------------------------------------------------------------------------------
t("every preset binds all 12 buttons for both players", () => {
  for (const name of Object.keys(K.PRESETS)) {
    const table = K.presetTable(name);
    for (const p of K.PLAYERS) for (const { bit } of K.DS_BUTTONS) assert.ok(table[p][bit], `${name}/${p}/${bit}`);
  }
});
t("no preset uses one key twice, within or across players", () => {
  for (const name of Object.keys(K.PRESETS)) {
    const table = K.presetTable(name);
    const codes = [];
    for (const p of K.PLAYERS) for (const { bit } of K.DS_BUTTONS) codes.push(table[p][bit]);
    assert.equal(new Set(codes).size, codes.length, name);
    for (const c of codes) assert.ok(!K.isReserved(c), `${name} uses reserved ${c}`);
  }
});
t("preset tables are copies (editing one does not edit the preset)", () => {
  const a = K.presetTable("split");
  a.a[0] = "KeyZ";
  assert.notEqual(K.presetTable("split").a[0], "KeyZ");
});

// ---- rebind ----------------------------------------------------------------------------------------------------
t("rebind moves a free key", () => {
  const { table, displaced } = K.rebind(K.defaultTable(), "a", 0, "KeyZ");
  assert.equal(table.a[0], "KeyZ");
  assert.deepEqual(displaced, []);
});
t("rebind steals a key from its owner and says so", () => {
  const start = K.defaultTable();
  const victim = start.b[4];                        // P2 Right
  const { table, displaced } = K.rebind(start, "a", 0, victim);
  assert.equal(table.a[0], victim);
  assert.equal(table.b[4], null);
  assert.deepEqual(displaced, [{ player: "b", bit: 4 }]);
});
t("after any rebind each key drives at most one button", () => {
  let table = K.defaultTable();
  const all = ["KeyZ", "KeyX", "Space", "KeyW", "KeyL", "Digit5", "KeyI", "Enter", "KeyG"];
  let seed = 7;
  for (let i = 0; i < 400; i++) {
    seed = (seed * 1103515245 + 12345) & 0x7fffffff;
    const player = K.PLAYERS[seed & 1];
    const bit = (seed >> 3) % 12;
    const code = all[(seed >> 8) % all.length];
    table = K.rebind(table, player, bit, code).table;
    const seen = new Set();
    for (const p of K.PLAYERS) for (const { bit: b } of K.DS_BUTTONS) {
      const c = table[p][b];
      if (!c) continue;
      assert.ok(!seen.has(c), `duplicate ${c} after step ${i}`);
      seen.add(c);
    }
  }
});
t("rebind does not change the table it was given", () => {
  const start = K.defaultTable();
  const copy = JSON.stringify(start);
  K.rebind(start, "a", 0, start.b[0]);
  assert.equal(JSON.stringify(start), copy);
});
t("reserved keys are refused and change nothing", () => {
  for (const code of ["Escape", "Tab", "F5", "MetaLeft", "ControlLeft", "ShiftRight", "AltLeft", "ContextMenu", "", null, 5]) {
    if (code === null) continue;                    // null means "unbind", tested below
    const start = K.defaultTable();
    const r = K.rebind(start, "a", 0, code);
    assert.ok(r.rejected, String(code));
    assert.equal(r.table, start);
  }
});
t("null unbinds", () => {
  const { table } = K.rebind(K.defaultTable(), "b", 3, null);
  assert.equal(table.b[3], null);
});
t("bad player or button throws", () => {
  assert.throws(() => K.rebind(K.defaultTable(), "c", 0, "KeyZ"));
  assert.throws(() => K.rebind(K.defaultTable(), "a", 12, "KeyZ"));
});
t("swapPlayers exchanges the layouts", () => {
  const s = K.defaultTable();
  const w = K.swapPlayers(s);
  assert.deepEqual(w.a, s.b);
  assert.deepEqual(w.b, s.a);
});

// ---- sanitize (storage is untrusted) -----------------------------------------------------------------------------
t("sanitize keeps a valid saved table", () => {
  const saved = K.defaultTable();
  saved.a[0] = "KeyZ";
  assert.equal(K.sanitize(JSON.parse(JSON.stringify(saved))).a[0], "KeyZ");
});
t("sanitize survives garbage", () => {
  for (const junk of [null, undefined, 5, "x", [], { a: 5 }, { a: { 0: 5, 1: {}, 2: [] } }, { a: null, b: "z" }]) {
    const table = K.sanitize(junk);
    assert.deepEqual(Object.keys(table).sort(), ["a", "b"]);
    for (const p of K.PLAYERS) for (const { bit } of K.DS_BUTTONS) assert.ok(typeof table[p][bit] === "string" || table[p][bit] === null);
  }
});
t("sanitize drops a duplicated key and rejects reserved keys", () => {
  const saved = K.defaultTable();
  saved.b[0] = saved.a[0];                          // the same key on both players
  saved.a[1] = "Escape";                            // reserved
  const table = K.sanitize(JSON.parse(JSON.stringify(saved)));
  const codes = [];
  for (const p of K.PLAYERS) for (const { bit } of K.DS_BUTTONS) if (table[p][bit]) codes.push(table[p][bit]);
  assert.equal(new Set(codes).size, codes.length);
  assert.notEqual(table.a[1], "Escape");
});
t("sanitize keeps an explicit unbind", () => {
  const saved = K.defaultTable();
  saved.a[0] = null;
  assert.equal(K.sanitize(JSON.parse(JSON.stringify(saved))).a[0], null);
});

// ---- router -----------------------------------------------------------------------------------------------------
const events = () => { const log = []; return { log, send: (p, b, d) => log.push(`${p}${b}${d ? "+" : "-"}`) }; };

t("a bound key presses and releases its console's button", () => {
  const e = events();
  const r = new K.InputRouter(K.defaultTable(), e.send);
  const table = K.defaultTable();
  assert.equal(r.key(table.a[6], true), true);
  assert.equal(r.key(table.a[6], false), true);
  assert.deepEqual(e.log, ["a6+", "a6-"]);
});
t("each player's keys reach only that player", () => {
  const e = events();
  const table = K.defaultTable();
  const r = new K.InputRouter(table, e.send);
  r.key(table.a[0], true);
  r.key(table.b[0], true);
  assert.deepEqual(e.log, ["a0+", "b0+"]);
  assert.deepEqual(r.pressedBits("a"), [0]);
  assert.deepEqual(r.pressedBits("b"), [0]);
});
t("both players can hold buttons at the same moment", () => {
  const e = events();
  const table = K.defaultTable();
  const r = new K.InputRouter(table, e.send);
  for (const bit of [6, 4, 0]) { r.key(table.a[bit], true); r.key(table.b[bit], true); }
  assert.deepEqual(r.pressedBits("a"), [0, 4, 6]);
  assert.deepEqual(r.pressedBits("b"), [0, 4, 6]);
});
t("key repeat does not press twice", () => {
  const e = events();
  const table = K.defaultTable();
  const r = new K.InputRouter(table, e.send);
  for (let i = 0; i < 5; i++) r.key(table.a[0], true);
  assert.deepEqual(e.log, ["a0+"]);
});
t("an unbound key is not claimed and sends nothing", () => {
  const e = events();
  const r = new K.InputRouter(K.defaultTable(), e.send);
  assert.equal(r.key("KeyZ", true), false);
  assert.equal(r.key("KeyZ", false), false);
  assert.deepEqual(e.log, []);
});
t("releaseAll lets go of everything held (focus lost)", () => {
  const e = events();
  const table = K.defaultTable();
  const r = new K.InputRouter(table, e.send);
  r.key(table.a[6], true); r.key(table.b[7], true);
  e.log.length = 0;
  r.releaseAll();
  assert.deepEqual(e.log.sort(), ["a6-", "b7-"]);
  assert.deepEqual(r.pressedBits("a"), []);
  e.log.length = 0;
  r.key(table.a[6], false);                         // late key-up after the release: harmless
  assert.deepEqual(e.log, []);
});
t("rebinding while a key is held releases the old button", () => {
  const e = events();
  const table = K.defaultTable();
  const r = new K.InputRouter(table, e.send);
  r.key(table.a[6], true);
  e.log.length = 0;
  r.setTable(K.rebind(table, "a", 6, "KeyZ").table);
  assert.deepEqual(e.log, ["a6-"]);
  r.key(table.a[6], false);                         // the old key's key-up must not release anything now
  assert.deepEqual(e.log, ["a6-"]);
});
t("a key whose binding changed while down still releases the button it pressed", () => {
  const e = events();
  const table = K.defaultTable();
  const r = new K.InputRouter(table, e.send);
  r.key(table.b[0], true);
  r.key(table.b[0], false);
  assert.deepEqual(e.log, ["b0+", "b0-"]);
});
t("keyLabel is readable", () => {
  assert.equal(K.keyLabel("KeyG"), "G");
  assert.equal(K.keyLabel("Digit2"), "2");
  assert.equal(K.keyLabel("ArrowUp"), "↑");
  assert.equal(K.keyLabel(null), "-");
});

console.log(`${n} checks passed${mutant ? ` (mutant ${mutant} NOT caught)` : ""}`);
