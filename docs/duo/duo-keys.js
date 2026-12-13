/* Key bindings for two DS consoles driven from one keyboard.
 *
 * Pure logic, no DOM: the page (duo.js) feeds it key events and it answers with "press DS button N on console P".
 * That keeps the rules - one physical key drives at most ONE DS button on ONE console, nothing sticks when focus
 * is lost, key repeat never double-presses - testable in node (tools/test_duo_keys.mjs).
 *
 * Tables are { a: {0: "KeyG", ...}, b: {...} } - DS button bit -> KeyboardEvent.code (or null = unbound).
 */

/* DS button bits as the melonDS core numbers them (the same order as the player's own binding list). */
export const DS_BUTTONS = [
  { bit: 0, label: "A" },
  { bit: 1, label: "B" },
  { bit: 2, label: "Select" },
  { bit: 3, label: "Start" },
  { bit: 4, label: "Right" },
  { bit: 5, label: "Left" },
  { bit: 6, label: "Up" },
  { bit: 7, label: "Down" },
  { bit: 8, label: "R" },
  { bit: 9, label: "L" },
  { bit: 10, label: "X" },
  { bit: 11, label: "Y" },
];

export const PLAYERS = ["a", "b"];

/* Keys the page must keep for itself: Escape cancels a rebind, the rest are browser/OS shortcuts or modifiers. */
const RESERVED = /^(Escape|Tab|F\d{1,2}|Meta.*|OS.*|ContextMenu|ContextMenuKey|CapsLock|NumLock|ScrollLock|Pause|PrintScreen|Alt.*|Control.*|Shift.*|AltGraph)$/;

export function isReserved(code) {
  return typeof code !== "string" || code === "" || RESERVED.test(code);
}

/* Layouts. Each lists every DS button so a preset fully replaces what was there. */
export const PRESETS = {
  /* Player 1 on the left hand, player 2 on the right: two people at one keyboard. */
  split: {
    label: "Split keyboard (P1 WASD, P2 IJKL)",
    a: { 6: "KeyW", 7: "KeyS", 5: "KeyA", 4: "KeyD", 0: "KeyG", 1: "KeyF", 10: "KeyT", 11: "KeyR", 9: "KeyQ", 8: "KeyE", 3: "Digit2", 2: "Digit1" },
    b: { 6: "KeyI", 7: "KeyK", 5: "KeyJ", 4: "KeyL", 0: "Semicolon", 1: "KeyH", 10: "KeyO", 11: "KeyU", 9: "KeyY", 8: "KeyP", 3: "Digit0", 2: "Digit9" },
  },
  /* Player 2 on the arrow keys, buttons along the bottom-right row. */
  arrows: {
    label: "P1 WASD, P2 arrow keys",
    a: { 6: "KeyW", 7: "KeyS", 5: "KeyA", 4: "KeyD", 0: "KeyG", 1: "KeyF", 10: "KeyT", 11: "KeyR", 9: "KeyQ", 8: "KeyE", 3: "Digit2", 2: "Digit1" },
    b: { 6: "ArrowUp", 7: "ArrowDown", 5: "ArrowLeft", 4: "ArrowRight", 0: "Period", 1: "Comma", 10: "Slash", 11: "KeyM", 9: "KeyN", 8: "KeyB", 3: "Enter", 2: "Backspace" },
  },
};

export const DEFAULT_PRESET = "split";

function clonePreset(name) {
  const p = PRESETS[name] || PRESETS[DEFAULT_PRESET];
  return { a: { ...p.a }, b: { ...p.b } };
}

export function defaultTable() {
  return clonePreset(DEFAULT_PRESET);
}

export function presetTable(name) {
  return clonePreset(name);
}

/* Anything read back from storage is untrusted: keep only well-formed entries, fill gaps from the default, and
   drop a code that appears twice (the first holder keeps it) so a hand-edited table cannot make one key drive
   two buttons. */
export function sanitize(saved) {
  const table = defaultTable();
  if (!saved || typeof saved !== "object") return table;
  const seen = new Set();
  for (const player of PLAYERS) {
    const src = saved[player];
    if (!src || typeof src !== "object") continue;
    for (const { bit } of DS_BUTTONS) {
      if (!(bit in src) && !(String(bit) in src)) continue;
      const v = src[bit];
      table[player][bit] = v === null ? null : (typeof v === "string" && !isReserved(v) ? v : table[player][bit]);
    }
  }
  /* de-duplicate across both players */
  for (const player of PLAYERS) {
    for (const { bit } of DS_BUTTONS) {
      const code = table[player][bit];
      if (!code) continue;
      if (seen.has(code)) table[player][bit] = null;
      else seen.add(code);
    }
  }
  return table;
}

/* Bind `code` to (player, bit). If the key was already driving something else, that other binding is cleared and
   reported, so the user sees what they took it from instead of a silent swap. Returns a NEW table. */
export function rebind(table, player, bit, code) {
  if (!PLAYERS.includes(player)) throw new Error(`unknown player ${player}`);
  if (!DS_BUTTONS.some((b) => b.bit === bit)) throw new Error(`unknown DS button ${bit}`);
  const next = { a: { ...table.a }, b: { ...table.b } };
  const displaced = [];
  if (code === null) {
    next[player][bit] = null;
    return { table: next, displaced };
  }
  if (isReserved(code)) return { table, displaced, rejected: true };
  for (const p of PLAYERS) {
    for (const { bit: other } of DS_BUTTONS) {
      if (next[p][other] === code && !(p === player && other === bit)) {
        next[p][other] = null;
        displaced.push({ player: p, bit: other });
      }
    }
  }
  next[player][bit] = code;
  return { table: next, displaced };
}

/* Exchange the two players' layouts (so the person on the right can take the left keys). */
export function swapPlayers(table) {
  return { a: { ...table.b }, b: { ...table.a } };
}

/* code -> {player, bit} */
export function buildIndex(table) {
  const index = new Map();
  for (const player of PLAYERS) {
    for (const { bit } of DS_BUTTONS) {
      const code = table[player][bit];
      if (code && !index.has(code)) index.set(code, { player, bit });
    }
  }
  return index;
}

export function keyLabel(code) {
  if (!code) return "-";
  const names = {
    ArrowUp: "↑", ArrowDown: "↓", ArrowLeft: "←", ArrowRight: "→",
    Space: "Space", Enter: "Enter", Backspace: "Bksp", Delete: "Del",
    Semicolon: ";", Comma: ",", Period: ".", Slash: "/", Quote: "'", Backslash: "\\",
    BracketLeft: "[", BracketRight: "]", Minus: "-", Equal: "=", Backquote: "`",
  };
  if (names[code]) return names[code];
  if (code.startsWith("Key")) return code.slice(3);
  if (code.startsWith("Digit")) return code.slice(5);
  if (code.startsWith("Numpad")) return "Num" + code.slice(6);
  return code;
}

/* Turns key events into per-console button changes.
 *
 *   send(player, bit, pressed)   called only on a real change
 *
 * `held` remembers which physical key is down so that key repeat, a keydown that arrives twice (parent + frame),
 * or a rebind while a key is held can never leave a DS button stuck: releaseAll() lets go of everything, and a
 * rebind releases whatever the old binding was holding. */
export class InputRouter {
  constructor(table, send) {
    this.send = send;
    this.held = new Map();      /* code -> {player, bit} for keys currently down */
    this.setTable(table);
  }

  setTable(table) {
    this.releaseAll();
    this.table = table;
    this.index = buildIndex(table);
  }

  /* returns true when the key belongs to a console (the caller then calls preventDefault) */
  key(code, pressed) {
    if (pressed) {
      if (this.held.has(code)) return true;                 /* repeat or duplicate delivery */
      const target = this.index.get(code);
      if (!target) return false;
      this.held.set(code, target);
      this.send(target.player, target.bit, true);
      return true;
    }
    const target = this.held.get(code);
    if (!target) return this.index.has(code);
    this.held.delete(code);
    /* only let go of the DS button if no other held key still maps to it (two keys can't, but stay safe) */
    this.send(target.player, target.bit, false);
    return true;
  }

  releaseAll() {
    if (!this.held) return;
    for (const target of this.held.values()) this.send(target.player, target.bit, false);
    this.held.clear();
  }

  /* is any key currently down for this console? (used by the tests) */
  pressedBits(player) {
    const bits = [];
    for (const t of this.held.values()) if (t.player === player) bits.push(t.bit);
    return bits.sort((x, y) => x - y);
  }
}
