/* The bug page: the game on the left, a report form and the list of problems on the right. Logic is in bugs-lib.mjs. */
import {
  REPO, API, TYPES, buildIssue, ensureLabels, validateReport, prefillUrl, createIssue, listIssues, latestRomCommit, uploadScreenshot,
  whoAmI, tokenLooksValid, statusOf, typeOf, similar, looksBlank, dataUrlToBase64, timeAgo, GhError,
} from "./bugs-lib.mjs?v=202612131635";

const $ = (id) => document.getElementById(id);
const params = new URLSearchParams(location.search);
/* ?api= points the page at a fake GitHub for tests. Honoured on localhost ONLY, or a crafted link could send the token elsewhere. */
const isLocal = ["localhost", "127.0.0.1"].includes(location.hostname);
const api = isLocal && /^http:\/\/(127\.0\.0\.1|localhost):\d+$/.test(params.get("api") || "") ? params.get("api") : API;
const TOKEN_KEY = "dsbugs.token", DRAFT_KEY = "dsbugs.draft";

const state = { token: "", login: "", canPush: false, build: { romSha: "", romCommit: null }, shot: "", issues: [], filter: "active", busy: false };

/* ---- storage (private browsing can throw) ------------------------------------------------------------------------ */
const store = {
  get(k) { try { return localStorage.getItem(k) ?? sessionStorage.getItem(k) ?? ""; } catch { return ""; } },
  set(k, v, persist) { try { (persist ? localStorage : sessionStorage).setItem(k, v); (persist ? sessionStorage : localStorage).removeItem(k); } catch { /* ignore */ } },
  del(k) { try { localStorage.removeItem(k); sessionStorage.removeItem(k); } catch { /* ignore */ } },
};

function say(el, text, kind = "") { el.textContent = text; el.className = `msg ${kind}`.trim(); }
const fetchGh = (...a) => fetch(...a);

/* ---- form ---------------------------------------------------------------------------------------------------------- */
const F = { type: () => document.querySelector("input[name=type]:checked").value };
const WHAT = { bug: ["What happened", "What did you see?"], problem: ["What feels off", "What bothered you?"], feature: ["What I would like", "Describe it as if you were asking a friend."] };

function readReport() {
  return {
    type: F.type(), title: $("title").value, what: $("what").value, steps: $("steps").value, expected: $("expected").value,
    where: $("where").value, priority: $("priority").value, agent: $("agent").checked, screenshotUrl: "",
  };
}

function ctx() {
  return { romSha: state.build.romSha, romCommit: state.build.romCommit, ua: navigator.userAgent };
}

function syncType() {
  const t = F.type();
  $("whatLabel").textContent = WHAT[t][0];
  $("what").placeholder = WHAT[t][1];
  $("stepsField").hidden = t === "feature";
  $("title").placeholder = t === "feature" ? "One line: what should it do?" : "One line: what went wrong?";
}

function saveDraft() {
  const r = readReport();
  delete r.screenshotUrl;
  store.set(DRAFT_KEY, JSON.stringify(r), true);
}
function loadDraft() {
  try {
    const r = JSON.parse(store.get(DRAFT_KEY) || "null");
    if (!r) return;
    const radio = document.querySelector(`input[name=type][value="${r.type}"]`);
    if (radio) radio.checked = true;
    for (const k of ["title", "what", "steps", "expected", "where", "priority"]) if (typeof r[k] === "string") $(k).value = r[k];
    $("agent").checked = r.agent !== false;
  } catch { /* a broken draft is not worth an error */ }
}

function refreshPrefill() {
  try {
    const issue = buildIssue({ ...readReport(), title: $("title").value || "…", what: $("what").value.length >= 10 ? $("what").value : "(not filled in yet)" }, ctx());
    $("prefill").href = prefillUrl(issue);
  } catch { $("prefill").href = `https://github.com/${REPO}/issues/new`; }
}

function refreshDupes() {
  const box = $("dupes");
  const open = state.issues.filter((i) => i.state === "open");
  const hits = similar($("title").value, open);
  box.replaceChildren();
  box.hidden = hits.length === 0;
  if (!hits.length) return;
  box.append(Object.assign(document.createElement("b"), { textContent: "Already reported?" }));
  for (const i of hits) {
    const a = document.createElement("a");
    a.href = i.html_url; a.target = "_blank"; a.rel = "noopener"; a.textContent = `#${i.number} ${i.title}`;
    box.append(a);
  }
}

for (const el of document.querySelectorAll("#form input, #form textarea, #form select")) {
  el.addEventListener("input", () => { saveDraft(); refreshPrefill(); if (el.id === "title") refreshDupes(); });
  el.addEventListener("change", () => { if (el.name === "type") syncType(); saveDraft(); refreshPrefill(); });
}

/* ---- screenshot ---------------------------------------------------------------------------------------------------- */
function captureGame() {
  return new Promise((resolve, reject) => {
    const w = $("game").contentWindow;
    let canvas = null;
    try { canvas = w?.document?.getElementById("screenCanvas"); } catch { /* cross-origin */ }
    if (!canvas) return reject(new Error("The game is not running yet."));
    /* a GPU canvas can only be read in the frame it was drawn: ask for it right after the player's own frame callback */
    w.requestAnimationFrame(() => {
      try {
        const out = document.createElement("canvas");
        out.width = canvas.width * 2; out.height = canvas.height * 2;          /* x2, nearest neighbour: readable in the issue */
        const c = out.getContext("2d", { willReadFrequently: true });
        c.imageSmoothingEnabled = false;
        c.drawImage(canvas, 0, 0, out.width, out.height);
        const probe = c.getImageData(0, 0, out.width, out.height, { colorSpace: "srgb" }).data;
        const sample = new Uint8ClampedArray(Math.ceil(probe.length / 64));
        for (let i = 0, j = 0; i < probe.length; i += 64, j += 4) { sample[j] = probe[i]; sample[j + 1] = probe[i + 1]; sample[j + 2] = probe[i + 2]; sample[j + 3] = 255; }
        if (looksBlank(sample)) return reject(new Error("This browser would not let the page read the game's picture (the capture came out blank). Use your own screenshot and drag it into the issue."));
        resolve(out.toDataURL("image/png"));
      } catch (e) { reject(e); }
    });
  });
}

$("capture").addEventListener("click", async () => {
  say($("msg"), "");
  try {
    state.shot = await captureGame();
    $("shotPreview").src = state.shot; $("shotPreview").hidden = false; $("dropShot").hidden = false;
    $("capture").textContent = "Capture again";
  } catch (e) { say($("msg"), e.message, "err"); }
});
$("dropShot").addEventListener("click", () => { state.shot = ""; $("shotPreview").hidden = true; $("dropShot").hidden = true; $("capture").textContent = "Capture the game now"; });

function downloadShot(name) {
  const a = document.createElement("a");
  a.href = state.shot; a.download = name; document.body.append(a); a.click(); a.remove();
}

/* ---- saving ---------------------------------------------------------------------------------------------------------- */
$("form").addEventListener("submit", async (ev) => {
  ev.preventDefault();
  if (state.busy) return;
  const report = readReport();
  const errors = validateReport(report);
  if (errors.length) return say($("msg"), errors.join("\n"), "err");
  if (!state.token) {
    $("connect").open = true;
    return say($("msg"), "Connect GitHub below to save in one click, or use \u201COpen pre-filled on GitHub\u201D.", "err");
  }
  state.busy = true; $("save").disabled = true;
  try {
    let shotNote = "";
    if (state.shot) {
      say($("msg"), "Uploading the screenshot\u2026");
      const name = `${new Date().toISOString().replace(/[:.]/g, "-")}-${Math.random().toString(36).slice(2, 7)}.png`;
      try {
        const up = await uploadScreenshot({ fetch: fetchGh, api, token: state.token, base64: dataUrlToBase64(state.shot), name });
        report.screenshotUrl = up.url;
      } catch (e) {
        downloadShot(name);
        shotNote = `\nThe screenshot could not be saved to the repo (${e.message}) so it was downloaded to your device: drag it into the issue.`;
      }
    }
    say($("msg"), "Saving the issue\u2026");
    const issue = buildIssue(report, ctx());
    try {
      const defs = await (await fetch("./labels.json")).json();
      await ensureLabels({ fetch: fetchGh, api, token: state.token, wanted: issue.labels, defs });
    } catch { /* labels are a nicety: GitHub also creates unknown ones for people with push access */ }
    const made = await createIssue({ fetch: fetchGh, api, token: state.token, issue });
    store.del(DRAFT_KEY);
    showResult(made, shotNote);
    loadList();
  } catch (e) {
    say($("msg"), e.message || String(e), "err");
  } finally {
    state.busy = false; $("save").disabled = false;
  }
});

function showResult(made, note) {
  $("form").hidden = true; $("connect").hidden = true; $("result").hidden = false;
  const p = $("resultText");
  p.replaceChildren(document.createTextNode("Saved as "));
  const a = document.createElement("a");
  a.href = made.url; a.target = "_blank"; a.rel = "noopener"; a.textContent = `issue #${made.number}`;
  p.append(a, document.createTextNode(`. It is in the Problems list now.${note}`));
}

$("another").addEventListener("click", () => {
  $("form").reset(); $("form").hidden = false; $("connect").hidden = false; $("result").hidden = true;
  state.shot = ""; $("shotPreview").hidden = true; $("dropShot").hidden = true; $("capture").textContent = "Capture the game now";
  say($("msg"), ""); syncType(); refreshPrefill(); refreshDupes(); $("title").focus();
});

/* ---- connecting ------------------------------------------------------------------------------------------------------ */
function showConnected() {
  const on = !!state.token;
  $("connect").classList.toggle("on", on);
  $("forget").hidden = !on;
  $("connectSummary").textContent = on ? `Connected as ${state.login || "…"}${state.canPush === false ? " (read-only!)" : ""}` : "Connect GitHub to save with one click";
  $("save").textContent = on ? "Save to the repo" : "Save to the repo (connect first)";
}

async function connect(token, persist) {
  say($("connectMsg"), "Checking\u2026");
  try {
    const who = await whoAmI({ fetch: fetchGh, api, token });
    state.token = token; state.login = who.login; state.canPush = who.canPush;
    store.set(TOKEN_KEY, token, persist);
    $("token").value = "";
    say($("connectMsg"), `Connected as ${who.login}.`, "ok");
    showConnected();
    loadList();
  } catch (e) { say($("connectMsg"), e.message, "err"); }
}

$("connectBtn").addEventListener("click", () => {
  const t = $("token").value.trim();
  if (!tokenLooksValid(t)) return say($("connectMsg"), "That does not look like a GitHub token (it starts with github_pat_ or ghp_).", "err");
  connect(t, $("remember").checked);
});
$("token").addEventListener("keydown", (e) => { if (e.key === "Enter") { e.preventDefault(); $("connectBtn").click(); } });
$("forget").addEventListener("click", () => {
  store.del(TOKEN_KEY); state.token = ""; state.login = ""; say($("connectMsg"), "Token forgotten.", "ok"); showConnected();
});

/* ---- the list --------------------------------------------------------------------------------------------------------- */
const FILTERS = { active: (s) => !["shipped", "wontfix"].includes(s.key), shipped: (s) => s.key === "shipped", all: () => true };

function renderList() {
  const ul = $("issues");
  ul.replaceChildren();
  const rows = state.issues.filter((i) => FILTERS[state.filter](statusOf(i)));
  const active = state.issues.filter((i) => FILTERS.active(statusOf(i))).length;
  $("count").textContent = active ? String(active) : "";
  for (const i of rows) {
    const st = statusOf(i);
    const li = document.createElement("li");
    const a = document.createElement("a");
    a.className = "t"; a.href = i.html_url; a.target = "_blank"; a.rel = "noopener"; a.textContent = `#${i.number} ${i.title}`;
    const meta = document.createElement("div");
    meta.className = "meta";
    const badge = Object.assign(document.createElement("span"), { className: `badge s-${st.key}`, textContent: st.label });
    const ty = typeOf(i);
    meta.append(badge, document.createTextNode(`${ty === "other" ? "" : TYPES[ty].label + " \u00B7 "}${timeAgo(i.created_at)}${i.comments ? ` \u00B7 ${i.comments} comment${i.comments > 1 ? "s" : ""}` : ""}`));
    li.append(a, meta);
    ul.append(li);
  }
  if (!rows.length) say($("listMsg"), state.issues.length ? "Nothing here." : "No reports yet.");
  else say($("listMsg"), "");
  for (const b of document.querySelectorAll("#filters [data-f]")) b.setAttribute("aria-pressed", String(b.dataset.f === state.filter));
}

async function loadList() {
  say($("listMsg"), "Loading\u2026");
  try {
    state.issues = await listIssues({ fetch: fetchGh, api, token: state.token || undefined });
    renderList(); refreshDupes();
  } catch (e) { say($("listMsg"), `Could not load the list: ${e.message}`, "err"); }
}

for (const b of document.querySelectorAll("#filters [data-f]")) b.addEventListener("click", () => { state.filter = b.dataset.f; renderList(); });
$("refresh").addEventListener("click", loadList);

function showTab(which) {
  const rep = which === "report";
  $("panel-report").hidden = !rep; $("panel-list").hidden = rep;
  $("tab-report").setAttribute("aria-selected", String(rep)); $("tab-list").setAttribute("aria-selected", String(!rep));
}
$("tab-report").addEventListener("click", () => showTab("report"));
$("tab-list").addEventListener("click", () => { showTab("list"); loadList(); });

/* ---- which build am I playing ------------------------------------------------------------------------------------------- */
async function loadBuild() {
  const el = $("buildInfo");
  try {
    const res = await fetch("../fieldtest.nds", { cache: "no-cache" });
    const buf = await res.arrayBuffer();
    const digest = await crypto.subtle.digest("SHA-256", buf);
    state.build.romSha = [...new Uint8Array(digest)].map((b) => b.toString(16).padStart(2, "0")).join("");
  } catch { /* offline file:// etc. */ }
  try { state.build.romCommit = await latestRomCommit({ fetch: fetchGh, api }); } catch { /* the commit is a nicety */ }
  const c = state.build.romCommit;
  el.textContent = `build ${state.build.romSha ? state.build.romSha.slice(0, 8) : "?"}${c ? ` \u00B7 commit ${c.sha.slice(0, 7)} \u00B7 ${c.date.slice(0, 10)}` : ""}`;
  el.title = c?.message || "";
  refreshPrefill();
}

$("reloadGame").addEventListener("click", () => {
  $("game").src = `../player/?rom=../fieldtest.nds&fresh=${Date.now()}`;
  loadBuild();
});

/* ---- start ------------------------------------------------------------------------------------------------------------------ */
syncType();
loadDraft();
syncType();
refreshPrefill();
loadBuild();
const saved = store.get(TOKEN_KEY);
if (saved && tokenLooksValid(saved)) connect(saved, !!localStorage.getItem(TOKEN_KEY)); else showConnected();
loadList();
if (params.get("tab") === "list") showTab("list");
window.__bugs = { state, api };   /* read-only handle for tests */
