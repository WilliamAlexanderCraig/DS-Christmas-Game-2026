// Two DS consoles in one page.
//
// Each console is the vendored melonDS player in an iframe (?embed=1). This page owns what the consoles must not
// decide for themselves:
//   * keys   - one keyboard, two binding tables (duo-keys.js); the page forwards "press DS button N" to the right frame
//   * link   - both frames get the same ?room=, so their BroadcastChannel is private to this page (or the same relay room)
//   * status - frames report fps / wifi packet counters every 500 ms; the page turns that into "linked" or not
import {
  DS_BUTTONS, PLAYERS, PRESETS, DEFAULT_PRESET, InputRouter,
  defaultTable, presetTable, sanitize, rebind, swapPlayers, keyLabel,
} from "./duo-keys.js";

const $ = (id) => document.getElementById(id);
const params = new URLSearchParams(location.search);

/* ---- options (every one validated: the URL is user input) ------------------------------------------------------- */
const SAFE_ROM = /^[A-Za-z0-9_.-]+\.nds$/;
const rom = SAFE_ROM.test(params.get("rom") || "") ? params.get("rom") : "fieldtest.nds";
/* ?roma= / ?romb= run a different ROM on one console (used to test a host-only and a client-only build) */
const romFor = {
  a: SAFE_ROM.test(params.get("roma") || "") ? params.get("roma") : rom,
  b: SAFE_ROM.test(params.get("romb") || "") ? params.get("romb") : rom,
};
const only = ["a", "b"].includes(params.get("only")) ? params.get("only") : "";
const roomParam = (params.get("room") || "").replace(/[^A-Za-z0-9_-]/g, "").slice(0, 48);
const room = roomParam || randomRoom();
const BUILD = "1";

function randomRoom() {
  const bytes = new Uint8Array(6);
  crypto.getRandomValues(bytes);
  return "r" + [...bytes].map((b) => b.toString(36).padStart(2, "0")).join("").slice(0, 10);
}

let link = params.get("link") === "relay" ? "relay" : "local";
let relayUrl = (params.get("relay") || "").trim();
if (relayUrl && !/^wss?:\/\/[^\s]+$/i.test(relayUrl)) relayUrl = "";

const frames = { a: $("frame-a"), b: $("frame-b") };
const panes = { a: $("pane-a"), b: $("pane-b") };
const wanted = PLAYERS.filter((p) => !only || p === only);

/* ---- frames ------------------------------------------------------------------------------------------------------ */
function frameUrl(player) {
  const u = new URL("../player/", location.href);
  u.searchParams.set("rom", `../${romFor[player]}`);
  u.searchParams.set("embed", "1");
  u.searchParams.set("slot", player);
  u.searchParams.set("room", room);
  u.searchParams.set("pad", player === "a" ? "0" : "1");
  u.searchParams.set("fps", "0");
  u.searchParams.set("v", BUILD);
  if (params.get("wifitrace") === "1") u.searchParams.set("wifitrace", "1");
  if (link === "relay" && relayUrl) {
    u.searchParams.set("wifi", "websocket");
    u.searchParams.set("relay", relayUrl);
  } else {
    u.searchParams.set("wifi", "local");
  }
  return u.toString();
}

function loadFrames() {
  for (const p of PLAYERS) {
    if (!wanted.includes(p)) { panes[p].hidden = true; continue; }
    status[p] = null;
    prevCounters[p] = null;
    frames[p].src = frameUrl(p);
  }
}

/* ---- key bindings ---------------------------------------------------------------------------------------------- */
const KEYS_STORAGE = "duo.keys.v1";
let table = loadTable();

function loadTable() {
  try { return sanitize(JSON.parse(localStorage.getItem(KEYS_STORAGE) || "null")); } catch { return defaultTable(); }
}
function saveTable() {
  try { localStorage.setItem(KEYS_STORAGE, JSON.stringify(table)); } catch { /* private mode: keep going */ }
}

function post(player, message) {
  const win = frames[player]?.contentWindow;
  if (win) win.postMessage({ duo: 1, ...message }, location.origin);
}

const router = new InputRouter(table, (player, bit, pressed) => {
  post(player, { type: "bit", bit, pressed });
  flashKey(player, bit, pressed);
});

let capture = null;     /* {player, bit} while waiting for a key */
const keyButtons = { a: new Map(), b: new Map() };

function renderKeys() {
  for (const player of PLAYERS) {
    const grid = $(`keys-${player}`);
    grid.replaceChildren();
    keyButtons[player].clear();
    for (const { bit, label } of DS_BUTTONS) {
      const btn = document.createElement("button");
      btn.type = "button";
      btn.className = "key";
      btn.dataset.player = player;
      btn.dataset.bit = String(bit);
      const name = document.createElement("b");
      name.textContent = label;
      const code = document.createElement("span");
      btn.append(name, code);
      btn.addEventListener("click", () => beginCapture(player, bit));
      grid.append(btn);
      keyButtons[player].set(bit, btn);
    }
  }
  refreshKeys();
}

function refreshKeys() {
  for (const player of PLAYERS) {
    for (const { bit } of DS_BUTTONS) {
      const btn = keyButtons[player].get(bit);
      const code = table[player][bit];
      btn.lastChild.textContent = capture && capture.player === player && capture.bit === bit ? "…" : keyLabel(code);
      btn.classList.toggle("unbound", !code);
      btn.classList.toggle("listening", !!capture && capture.player === player && capture.bit === bit);
      btn.title = code ? `${code}: click to change` : "unbound: click to set a key";
    }
  }
}

function flashKey(player, bit, down) {
  keyButtons[player].get(bit)?.classList.toggle("hit", down);
}

function say(text) {
  $("keyMsg").textContent = text;
  clearTimeout(say.timer);
  if (text) say.timer = setTimeout(() => { $("keyMsg").textContent = ""; }, 5000);
}

function beginCapture(player, bit) {
  router.releaseAll();
  capture = { player, bit };
  say(`Press a key for ${player === "a" ? "Player 1" : "Player 2"} ${DS_BUTTONS[bit].label} (Esc cancels, Del unbinds)`);
  refreshKeys();
}

function endCapture() {
  capture = null;
  refreshKeys();
}

function applyTable(next) {
  table = next;
  saveTable();
  router.setTable(table);
  refreshKeys();
}

/* One entry point for a key event, whether it came from this page or from a focused console frame. */
function handleKey(code, pressed, event) {
  if (capture) {
    if (!pressed) return;
    event?.preventDefault();
    if (code === "Escape") { say(""); endCapture(); return; }
    const { player, bit } = capture;
    const next = (code === "Delete") ? rebind(table, player, bit, null) : rebind(table, player, bit, code);
    if (next.rejected) { say(`${keyLabel(code)} is reserved - pick another key`); return; }
    endCapture();
    applyTable(next.table);
    say(next.displaced.length
      ? "Took " + keyLabel(code) + " from " + next.displaced.map((d) => `${d.player === "a" ? "P1" : "P2"} ${DS_BUTTONS[d.bit].label}`).join(", ") + " (now unbound)"
      : "");
    return;
  }
  if (router.key(code, pressed)) event?.preventDefault();
}

function typingInField(target) {
  return target instanceof HTMLElement && !!target.closest("input, textarea, select");
}

window.addEventListener("keydown", (e) => {
  if (typingInField(e.target) && !capture) return;
  if (e.ctrlKey || e.metaKey || e.altKey) return;
  handleKey(e.code, true, e);
});
window.addEventListener("keyup", (e) => {
  if (typingInField(e.target) && !capture) return;
  handleKey(e.code, false, e);
});

/* A key held while focus leaves is never seen going up: let go of everything so no button sticks. */
function releaseEverything() {
  router.releaseAll();
  for (const p of PLAYERS) post(p, { type: "release" });
}
window.addEventListener("blur", releaseEverything);
document.addEventListener("visibilitychange", () => { if (document.hidden) releaseEverything(); });

/* ---- messages from the consoles ----------------------------------------------------------------------------------- */
const status = { a: null, b: null };
const prevCounters = { a: null, b: null };
const rates = { a: { tx: 0, rx: 0 }, b: { tx: 0, rx: 0 } };

window.addEventListener("message", (event) => {
  if (event.origin !== location.origin) return;
  const m = event.data;
  if (!m || m.duo !== 1) return;
  const player = PLAYERS.find((p) => frames[p].contentWindow === event.source);
  if (!player) return;
  if (m.type === "key") {
    if (typeof m.code === "string" && typeof m.pressed === "boolean") handleKey(m.code, m.pressed, null);
  } else if (m.type === "status") {
    const now = performance.now();
    const prev = prevCounters[player];
    if (prev && now > prev.t && Number.isFinite(m.tx) && Number.isFinite(m.rx)) {
      const dt = (now - prev.t) / 1000;
      rates[player] = { tx: Math.max(0, (m.tx - prev.tx) / dt), rx: Math.max(0, (m.rx - prev.rx) / dt) };
    }
    prevCounters[player] = { t: now, tx: Number(m.tx) || 0, rx: Number(m.rx) || 0 };
    status[player] = { txTypes: m.txTypes || {}, rxTypes: m.rxTypes || {}, fps: Number(m.fps) || 0, speed: String(m.speed || ""), wifi: String(m.wifi || ""), text: String(m.status || ""), running: !!m.running };
    renderStatus(player);
  }
});

/* "linked" = packets flow both ways on this console. A host that is only beaconing sends but hears nothing. */
function linkState(player) {
  const s = status[player];
  if (!s) return { cls: "", text: "loading" };
  if (!s.running) return { cls: "warn", text: /fail|not found|missing/i.test(s.text) ? "error" : "loading" };
  const r = rates[player];
  if (/off|error/i.test(s.wifi) && r.tx < 1) return { cls: "warn", text: "wifi off" };
  if (r.tx >= 2 && r.rx >= 2) return { cls: "link", text: "linked" };
  if (r.tx >= 2) return { cls: "run", text: "waiting for peer" };
  return { cls: "run", text: "running" };
}

function renderStatus(player) {
  const s = status[player];
  const { cls, text } = linkState(player);
  const pill = $(`pill-${player}`);
  pill.textContent = text;
  pill.className = `pill ${cls}`;
  $(`meter-${player}`).textContent = s ? `${s.fps} fps  ↑${Math.round(rates[player].tx)} ↓${Math.round(rates[player].rx)}` : "";
  const both = wanted.length === 2 && ["a", "b"].every((p) => linkState(p).text === "linked");
  $("banner").textContent = both
    ? "Linked: both consoles are exchanging wireless packets."
    : "Two emulated consoles in this page, linked over simulated DS wireless.";
}

/* ---- controls ---------------------------------------------------------------------------------------------------- */
function tap(player, bit, ms = 160) {
  post(player, { type: "bit", bit, pressed: true });
  flashKey(player, bit, true);
  setTimeout(() => { post(player, { type: "bit", bit, pressed: false }); flashKey(player, bit, false); }, ms);
}

/* The emulated radio is timing-sensitive: a host that has only just started beaconing can miss the post-beacon window in
   which it listens for a joiner, and then stays deaf. On real DSes the radios are microseconds apart and this does not
   happen; here the frames cross a browser, so a failed join is retried automatically (reset both, start again). */
const LINK_CHECK_MS = 16000, MAX_ATTEMPTS = 3, JOIN_GAP_MS = 1500, REBOOT_MS = 7000;
let startToken = 0;
const bothLinked = () => wanted.length === 2 && wanted.every((p) => linkState(p).text === "linked");

function startSession(attempt, token) {
  if (token !== startToken) return;                         /* cancelled by Restart or a newer Start */
  tap("a", 10);
  setTimeout(() => tap("b", 1), JOIN_GAP_MS);
  setTimeout(() => {
    if (token !== startToken) return;
    if (window.__duo.forceFail && attempt === 1) { /* test hook: pretend the first attempt never linked */ }
    else if (bothLinked()) { say(""); return; }
    if (attempt >= MAX_ATTEMPTS) { say(`The consoles did not link after ${MAX_ATTEMPTS} tries: press Restart both, then Start.`); return; }
    say(`Link did not form: restarting (try ${attempt + 1} of ${MAX_ATTEMPTS})`);
    for (const p of wanted) post(p, { type: "reset" });
    for (const p of PLAYERS) { prevCounters[p] = null; rates[p] = { tx: 0, rx: 0 }; }
    setTimeout(() => startSession(attempt + 1, token), REBOOT_MS);
  }, JOIN_GAP_MS + LINK_CHECK_MS);
}

$("startBtn").addEventListener("click", () => {
  /* the game's boot menu: [X] hosts, [B] joins. Host first so the joiner has a beacon to find.
     With ?only=a/b this page is one side of a two-computer game and presses just its own button. */
  startToken++;
  if (wanted.length === 1) { tap(wanted[0], wanted[0] === "a" ? 10 : 1); return; }
  startSession(1, startToken);
});

/* The emulated radio of a JOINING console stalls about 70 s (emulated time) after it booted: the emulator's DS-wifi model
   leaves the client's transmitter busy for good while it still receives the host's beacons (measured: TXBUSY stuck on the
   joiner, the host healthy, every ROM and every packet rate, so not the game and not GitHub Pages; a real DS has a real
   radio). To keep a long test session alive this page notices "was linked, now this console hears the other but sends
   nothing" and reboots just that console and presses its join button again. */
const STALL_MS = 4000, HEAL_POLL_MS = 1000;
const stall = { a: { was: false, since: 0 }, b: { was: false, since: 0 } };
let healCount = 0;
function healTick() {
  const now = performance.now();
  for (const p of wanted) {
    const st = stall[p], r = rates[p];
    if (!status[p] || !status[p].running) { st.was = false; st.since = 0; continue; }
    if (r.tx >= 2 && r.rx >= 2) { st.was = true; st.since = 0; continue; }          /* linked and well */
    if (!st.was) continue;                                                           /* never linked since boot: the start-up retry handles that */
    const deaf = r.tx < 0.5 && r.rx >= 2;                                            /* hears the other console, transmits nothing */
    if (!deaf) { st.since = 0; continue; }
    if (!st.since) st.since = now;
    if (now - st.since < STALL_MS) continue;
    healCount++;
    say(`Player ${p === "a" ? 1 : 2}'s emulated radio stalled: rejoining (${healCount})`);
    st.was = false; st.since = 0;
    post(p, { type: "reset" });
    prevCounters[p] = null; rates[p] = { tx: 0, rx: 0 };
    const token = startToken;
    setTimeout(() => { if (token === startToken) tap(p, p === "a" ? 10 : 1); }, REBOOT_MS);
  }
}
setInterval(healTick, HEAL_POLL_MS);

$("resetBtn").addEventListener("click", () => {
  startToken++;                                              /* a manual restart cancels any pending auto-retry */
  for (const p of wanted) post(p, { type: "reset" });
  for (const p of PLAYERS) { prevCounters[p] = null; rates[p] = { tx: 0, rx: 0 }; }
});

let paused = false;
$("pauseBtn").addEventListener("click", () => {
  paused = !paused;
  $("pauseBtn").textContent = paused ? "Resume" : "Pause";
  for (const p of wanted) post(p, { type: "pause", on: paused });
});

$("audioSel").addEventListener("change", () => {
  const who = $("audioSel").value;
  for (const p of wanted) post(p, { type: "audio", on: p === who });
});

$("linkSel").value = link;
$("relayUrl").value = relayUrl;
$("relayUrl").hidden = link !== "relay";
$("linkSel").addEventListener("change", () => {
  link = $("linkSel").value;
  $("relayUrl").hidden = link !== "relay";
  if (link === "local") loadFrames();
  else if (relayUrl) loadFrames();
  else $("relayUrl").focus();
});
$("relayUrl").addEventListener("change", () => {
  const v = $("relayUrl").value.trim();
  if (/^wss?:\/\/[^\s]+$/i.test(v)) { relayUrl = v; loadFrames(); $("banner").textContent = "Reconnecting both consoles through the relay…"; }
  else $("banner").textContent = "That is not a ws:// or wss:// address.";
});

/* ---- presets / swap ---------------------------------------------------------------------------------------------- */
const presetSel = $("presetSel");
for (const [id, p] of Object.entries(PRESETS)) {
  const o = document.createElement("option");
  o.value = id;
  o.textContent = p.label;
  presetSel.append(o);
}
presetSel.value = DEFAULT_PRESET;
presetSel.addEventListener("change", () => { applyTable(presetTable(presetSel.value)); say(""); });
$("swapBtn").addEventListener("click", () => { applyTable(swapPlayers(table)); say("Keys swapped"); });
$("resetKeysBtn").addEventListener("click", () => { applyTable(presetTable(presetSel.value)); say("Keys reset"); });

/* ---- gamepads ---------------------------------------------------------------------------------------------------- */
function showPads() {
  const pads = navigator.getGamepads ? navigator.getGamepads() : [];
  $("pad-a").textContent = pads[0] ? "gamepad 1 connected" : "";
  $("pad-b").textContent = pads[1] ? "gamepad 2 connected" : "";
}
window.addEventListener("gamepadconnected", showPads);
window.addEventListener("gamepaddisconnected", showPads);

/* ---- boot ---------------------------------------------------------------------------------------------------------- */
renderKeys();
showPads();
loadFrames();
if (only) $("startBtn").textContent = only === "a" ? "Host (Player 1)" : "Join (Player 2)";
window.__duo = { forceFail: new URLSearchParams(location.search).has("forcefail"), room, wanted, get table() { return table; }, rates, status, linkState, get healCount() { return healCount; } };   /* read-only handles for tests */
