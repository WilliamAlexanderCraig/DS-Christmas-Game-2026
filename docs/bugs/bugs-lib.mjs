/* bugs-lib.mjs - the logic of the bug / feature page, with no DOM so it can be tested under node.
 *
 * The page turns a report into a GitHub Issue (title + markdown body + labels). A background agent later reads the issues
 * with the labels below (see docs/AGENT_WORKFLOW.md), so the labels and the hidden <!-- report:{...} --> block are a contract.
 */

export const REPO = "WilliamAlexanderCraig/DS-Christmas-Game-2026";
export const API = "https://api.github.com";
export const ASSET_BRANCH = "report-assets";            /* screenshots live here, not on main, so they never redeploy the site */
export const SOURCE_LABEL = "from-bug-page";

export const TYPES = {
  bug:     { label: "Bug",             prefix: "[Bug]",     gh: "bug" },
  problem: { label: "Problem",         prefix: "[Problem]", gh: "problem" },
  feature: { label: "Feature request", prefix: "[Feature]", gh: "enhancement" },
};

export const WHERE = {
  single: "Single-player page (browser)",
  duo:    "Two-console page (browser)",
  ds:     "Real DS (flashcart)",
  other:  "Somewhere else",
};

export const PRIORITIES = { low: "Low", normal: "Normal", high: "High" };
export const AGENT_READY = "agent:ready";
export const STATUS_LABELS = ["agent:ready", "agent:working", "agent:blocked", "needs-info"];

export const LIMITS = { title: 120, what: 5000, steps: 3000, expected: 2000 };

/* ---- text hygiene ---------------------------------------------------------------------------------------------- */

export function clean(s, max) {
  return String(s ?? "")
    .replace(/\r\n?/g, "\n")
    .replace(/[\u0000-\u0008\u000B\u000C\u000E-\u001F\u007F]/g, "")
    .trim()
    .slice(0, max);
}

/* A report is public text on a public repo: stop it pinging people, and stop it forging the hidden metadata block. */
export function defang(s) {
  return s
    .replace(/(^|[^\w`])@(?=[A-Za-z0-9_-])/g, "$1@\u200b")
    .replace(/<!--/g, "&lt;!--")
    .replace(/-->/g, "--&gt;");
}

const oneLine = (s, max) => defang(clean(s, max).replace(/\s*\n\s*/g, " "));

/* ---- a report -> an issue -------------------------------------------------------------------------------------- */

export function validateReport(r) {
  const errors = [];
  if (!TYPES[r?.type]) errors.push("Pick a type.");
  const title = clean(r?.title, LIMITS.title);
  if (title.length < 4) errors.push("Give it a title (at least 4 characters).");
  if (clean(r?.what, LIMITS.what).length < 10) errors.push("Describe it in a sentence or two (at least 10 characters).");
  return errors;
}

export function buildIssue(report, ctx = {}) {
  const errors = validateReport(report);
  if (errors.length) throw new Error(errors.join(" "));
  const t = TYPES[report.type];
  let title = oneLine(report.title, LIMITS.title);
  if (!title.toLowerCase().startsWith(t.prefix.toLowerCase())) title = `${t.prefix} ${title}`;
  const priority = PRIORITIES[report.priority] ? report.priority : "normal";
  const where = WHERE[report.where] ? report.where : "other";

  const what = defang(clean(report.what, LIMITS.what));
  const steps = defang(clean(report.steps, LIMITS.steps));
  const expected = defang(clean(report.expected, LIMITS.expected));
  const heading = report.type === "feature" ? "What I would like" : "What happened";

  const lines = [];
  lines.push(`**Type:** ${t.label} · **Priority:** ${PRIORITIES[priority]} · **Where:** ${WHERE[where]}`, "");
  lines.push(`### ${heading}`, what, "");
  if (steps) lines.push("### Steps to reproduce", steps, "");
  if (expected) lines.push("### What I expected", expected, "");

  const build = [];
  if (ctx.romSha) build.push(`- ROM sha256: \`${String(ctx.romSha).slice(0, 16)}\``);
  if (ctx.romCommit?.sha) build.push(`- Shipped in commit \`${String(ctx.romCommit.sha).slice(0, 7)}\`${ctx.romCommit.date ? ` (${String(ctx.romCommit.date).slice(0, 10)})` : ""}`);
  if (ctx.ua) build.push(`- Browser: ${oneLine(ctx.ua, 160)}`);
  if (build.length) lines.push("### Build", ...build, "");

  const shot = typeof report.screenshotUrl === "string" && /^https:\/\/raw\.githubusercontent\.com\/[\w.-]+\/[\w.-]+\/[\w./%-]+\.png$/.test(report.screenshotUrl) ? report.screenshotUrl : "";
  if (shot) lines.push("### Screenshot", `![screenshot](${shot})`, "");

  /* the machine-readable part. JSON.stringify never emits "-->" but a title could contain "<": escape it anyway. */
  const meta = {
    v: 1, type: report.type, priority, where,
    rom: ctx.romSha ? String(ctx.romSha).slice(0, 16) : null,
    commit: ctx.romCommit?.sha ? String(ctx.romCommit.sha).slice(0, 7) : null,
    shot: shot || null,
  };
  lines.push(`<!-- report:${JSON.stringify(meta).replace(/</g, "\\u003c").replace(/>/g, "\\u003e")} -->`);

  const labels = [t.gh, SOURCE_LABEL];
  if (priority !== "normal") labels.push(`priority:${priority}`);
  if (report.agent) labels.push(AGENT_READY);
  return { title, body: lines.join("\n"), labels };
}

export function parseMeta(body) {
  const m = /<!-- report:(\{[^\n]*?\}) -->/.exec(String(body ?? ""));
  if (!m) return null;
  try { return JSON.parse(m[1]); } catch { return null; }
}

/* A link that opens GitHub's own "new issue" page already filled in: works with no token at all (the user is logged in on
   github.com), at the price of one more click. Browsers and servers choke on huge URLs, so the body is cut to fit. */
export function prefillUrl(issue, repo = REPO, maxLen = 7000) {
  const mk = (body) => `https://github.com/${repo}/issues/new?title=${encodeURIComponent(issue.title)}&labels=${encodeURIComponent(issue.labels.join(","))}&body=${encodeURIComponent(body)}`;
  let url = mk(issue.body);
  if (url.length <= maxLen) return url;
  let body = issue.body.replace(/\n?<!-- report:.*? -->/s, "");
  const note = "\n\n_(cut: too long for a link; paste the rest below)_";
  while (body.length > 200) {
    url = mk(body + note);
    if (url.length <= maxLen) return url;
    body = body.slice(0, Math.floor(body.length * 0.85));
  }
  return mk(body + note);
}

/* ---- the list --------------------------------------------------------------------------------------------------- */

const labelNames = (issue) => (issue.labels || []).map((l) => (typeof l === "string" ? l : l.name));

export function statusOf(issue) {
  const labels = labelNames(issue);
  if (issue.state === "closed") {
    return issue.state_reason === "not_planned" ? { key: "wontfix", label: "Closed" } : { key: "shipped", label: "Shipped" };
  }
  if (labels.includes("agent:blocked")) return { key: "blocked", label: "Blocked" };
  if (labels.includes("needs-info")) return { key: "info", label: "Needs info" };
  if (labels.includes("agent:working")) return { key: "working", label: "In progress" };
  if (labels.includes("agent:ready")) return { key: "queued", label: "Queued" };
  return { key: "open", label: "Open" };
}

export function typeOf(issue) {
  const labels = labelNames(issue);
  if (labels.includes("bug")) return "bug";
  if (labels.includes("problem")) return "problem";
  if (labels.includes("enhancement")) return "feature";
  return "other";
}

const STOP = new Set("the and for you that with this when but not are was has have its from what why how can does did out too then than into onto just very some any all get got now still again".split(" "));
const words = (s) => new Set(String(s).toLowerCase().replace(/\[[^\]]*\]/g, " ").split(/[^a-z0-9]+/).filter((w) => w.length >= 3 && !STOP.has(w)));

/* "Already reported?": open issues whose titles share most of their words with what is being typed */
export function similar(title, issues, n = 3) {
  const a = words(title);
  if (a.size < 2) return [];
  const out = [];
  for (const it of issues) {
    if (it.pull_request) continue;
    const b = words(it.title);
    if (!b.size) continue;
    let common = 0;
    for (const w of a) if (b.has(w)) common++;
    const score = common / Math.min(a.size, b.size);
    if (common >= 2 && score >= 0.6) out.push({ issue: it, score });
  }
  return out.sort((x, y) => y.score - x.score).slice(0, n).map((x) => x.issue);
}

/* a screenshot of a canvas the browser would not let us read comes back as one flat colour */
export function looksBlank(rgba) {
  if (!rgba || rgba.length < 8) return true;
  const r0 = rgba[0], g0 = rgba[1], b0 = rgba[2];
  for (let i = 4; i < rgba.length; i += 4) {
    if (Math.abs(rgba[i] - r0) > 2 || Math.abs(rgba[i + 1] - g0) > 2 || Math.abs(rgba[i + 2] - b0) > 2) return false;
  }
  return true;
}

/* ---- talking to GitHub ------------------------------------------------------------------------------------------ */

export class GhError extends Error {
  constructor(status, message) { super(message); this.status = status; }
}

export function tokenLooksValid(t) {
  return typeof t === "string" && /^(github_pat_[A-Za-z0-9_]{20,}|gh[pousr]_[A-Za-z0-9]{20,})$/.test(t.trim());
}

function explain(status, data, headers) {
  const msg = data && typeof data.message === "string" ? data.message : "";
  if (status === 401) return "GitHub rejected the token (wrong, expired or revoked). Make a new one and reconnect.";
  if (status === 403) {
    const remaining = headers?.get?.("x-ratelimit-remaining");
    if (remaining === "0") {
      const reset = Number(headers.get("x-ratelimit-reset"));
      return `GitHub's rate limit is used up${reset ? `; it resets at ${new Date(reset * 1000).toLocaleTimeString()}` : ""}.`;
    }
    return "The token is not allowed to do that. It needs 'Issues: Read and write' on this repository.";
  }
  if (status === 404) return msg && /branch/i.test(msg) ? msg : "GitHub says the repository was not found, or the token cannot see it: choose this repository when you create the token.";
  if (status === 410) return "Issues are turned off for this repository.";
  if (status === 422) return `GitHub refused the issue: ${msg || "validation failed"}`;
  return `GitHub answered ${status}${msg ? `: ${msg}` : ""}.`;
}

async function gh(f, api, path, { token, method = "GET", body } = {}) {
  const headers = { Accept: "application/vnd.github+json", "X-GitHub-Api-Version": "2022-11-28" };
  if (token) headers.Authorization = `Bearer ${token}`;
  if (body !== undefined) headers["Content-Type"] = "application/json";
  let res;
  try {
    res = await f(`${api}${path}`, { method, headers, body: body === undefined ? undefined : JSON.stringify(body) });
  } catch (e) {
    throw new GhError(0, "Could not reach GitHub (offline, or blocked by the browser).");
  }
  let data = null;
  try { data = await res.json(); } catch { /* no body */ }
  if (!res.ok) throw new GhError(res.status, explain(res.status, data, res.headers));
  return data;
}

export async function whoAmI({ fetch: f, api = API, repo = REPO, token }) {
  const [me, r] = await Promise.all([gh(f, api, "/user", { token }), gh(f, api, `/repos/${repo}`, { token })]);
  return { login: me.login, canPush: !!r.permissions?.push };
}

export async function createIssue({ fetch: f, api = API, repo = REPO, token, issue }) {
  if (!token) throw new GhError(0, "Connect GitHub first (or use the pre-filled link).");
  const data = await gh(f, api, `/repos/${repo}/issues`, { token, method: "POST", body: { title: issue.title, body: issue.body, labels: issue.labels } });
  return { number: data.number, url: data.html_url };
}

export async function listIssues({ fetch: f, api = API, repo = REPO, token, state = "all", perPage = 100 } = {}) {
  const data = await gh(f, api, `/repos/${repo}/issues?state=${state}&per_page=${perPage}&sort=created&direction=desc`, { token });
  return data.filter((i) => !i.pull_request);
}

export async function latestRomCommit({ fetch: f, api = API, repo = REPO, path = "docs/fieldtest.nds" } = {}) {
  const data = await gh(f, api, `/repos/${repo}/commits?path=${encodeURIComponent(path)}&per_page=1`);
  const c = data?.[0];
  return c ? { sha: c.sha, date: c.commit?.committer?.date || c.commit?.author?.date || "", message: (c.commit?.message || "").split("\n")[0] } : null;
}

/* The labels an issue needs may not exist yet (a fresh fork, or a label someone deleted). Create the missing ones; best effort. */
export async function ensureLabels({ fetch: f, api = API, repo = REPO, token, wanted, defs }) {
  const have = new Set((await gh(f, api, `/repos/${repo}/labels?per_page=100`, { token })).map((l) => l.name));
  const created = [];
  for (const name of wanted) {
    if (have.has(name)) continue;
    const d = defs.find((x) => x.name === name);
    if (!d) continue;
    try {
      await gh(f, api, `/repos/${repo}/labels`, { token, method: "POST", body: { name: d.name, color: d.color, description: d.description } });
      created.push(name);
    } catch (e) {
      if (!(e instanceof GhError) || e.status !== 422) throw e;          /* 422 = it appeared meanwhile */
    }
  }
  return created;
}

/* Screenshots go to a side branch through the Contents API (needs 'Contents: Read and write'); the branch is created on first use. */
export async function uploadScreenshot({ fetch: f, api = API, repo = REPO, token, base64, name }) {
  if (!/^[\w.-]+\.png$/.test(name)) throw new Error("bad file name");
  const path = `/repos/${repo}/contents/screenshots/${name}`;
  const put = () => gh(f, api, path, { token, method: "PUT", body: { message: `Report screenshot ${name}`, content: base64, branch: ASSET_BRANCH } });
  try {
    await put();
  } catch (e) {
    if (!(e instanceof GhError) || e.status !== 404) throw e;
    const base = await gh(f, api, `/repos/${repo}`, { token });
    const ref = await gh(f, api, `/repos/${repo}/git/ref/heads/${base.default_branch}`, { token });
    await gh(f, api, `/repos/${repo}/git/refs`, { token, method: "POST", body: { ref: `refs/heads/${ASSET_BRANCH}`, sha: ref.object.sha } });
    await put();
  }
  return { url: `https://raw.githubusercontent.com/${repo}/${ASSET_BRANCH}/screenshots/${name}` };
}

export const dataUrlToBase64 = (u) => String(u).replace(/^data:image\/png;base64,/, "");

export function timeAgo(iso, now = Date.now()) {
  const s = Math.max(0, Math.round((now - Date.parse(iso)) / 1000));
  if (!Number.isFinite(s)) return "";
  if (s < 90) return "just now";
  if (s < 5400) return `${Math.round(s / 60)} min ago`;
  if (s < 129600) return `${Math.round(s / 3600)} h ago`;
  return `${Math.round(s / 86400)} d ago`;
}
