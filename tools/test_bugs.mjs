// node tools/test_bugs.mjs  - the logic of the bug page (docs/bugs/bugs-lib.mjs), no browser needed
import assert from "node:assert/strict";
import fs from "node:fs";
import * as L from "../docs/bugs/bugs-lib.mjs";

let n = 0;
const t = (name, fn) => { try { fn(); n++; } catch (e) { console.error("FAIL", name, "\n", e.message); process.exitCode = 1; } };
const ta = async (name, fn) => { try { await fn(); n++; } catch (e) { console.error("FAIL", name, "\n", e.message); process.exitCode = 1; } };

const good = { type: "bug", title: "Enemy walks through the crate", what: "He ignores the crate and walks straight over it.", steps: "1. Pick up the crate\n2. Drop it", expected: "He should path around", where: "single", priority: "high", agent: true };
const ctx = { romSha: "3e76a50abf642c929a9651e4ea7cdec1aaaaaaaa", romCommit: { sha: "6da48bf0000000", date: "2026-12-13T14:58:00Z" }, ua: "Mozilla/5.0 test" };

t("validation", () => {
  assert.deepEqual(L.validateReport(good), []);
  assert.ok(L.validateReport({ ...good, type: "x" }).length);
  assert.ok(L.validateReport({ ...good, title: "ab" }).length);
  assert.ok(L.validateReport({ ...good, what: "short" }).length);
  assert.ok(L.validateReport({ ...good, title: "   " }).length);
  assert.throws(() => L.buildIssue({ ...good, title: "" }));
});

t("title prefix, once", () => {
  assert.equal(L.buildIssue(good, ctx).title, "[Bug] Enemy walks through the crate");
  assert.equal(L.buildIssue({ ...good, title: "[bug] Already prefixed" }, ctx).title, "[bug] Already prefixed");
  assert.equal(L.buildIssue({ ...good, type: "feature" }, ctx).title, "[Feature] Enemy walks through the crate");
});

t("labels", () => {
  assert.deepEqual(L.buildIssue(good, ctx).labels, ["bug", "from-bug-page", "priority:high", "agent:ready"]);
  assert.deepEqual(L.buildIssue({ ...good, type: "feature", priority: "normal", agent: false }, ctx).labels, ["enhancement", "from-bug-page"]);
  assert.deepEqual(L.buildIssue({ ...good, type: "problem", priority: "low" }, ctx).labels, ["problem", "from-bug-page", "priority:low", "agent:ready"]);
  assert.deepEqual(L.buildIssue({ ...good, priority: "bogus" }, ctx).labels.includes("priority:bogus"), false);
});

t("every label the page can emit is created by tools/issue_labels.json", () => {
  const have = new Set(JSON.parse(fs.readFileSync(new URL("../docs/bugs/labels.json", import.meta.url))).map((l) => l.name));
  const emitted = new Set();
  for (const type of Object.keys(L.TYPES)) for (const priority of Object.keys(L.PRIORITIES)) for (const agent of [true, false])
    for (const l of L.buildIssue({ ...good, type, priority, agent }, ctx).labels) emitted.add(l);
  for (const l of emitted) assert.ok(have.has(l), `missing label ${l}`);
  for (const l of L.STATUS_LABELS) assert.ok(have.has(l), `missing status label ${l}`);
});

t("body has the sections, the build and a parseable metadata block", () => {
  const b = L.buildIssue(good, ctx).body;
  for (const s of ["### What happened", "### Steps to reproduce", "### What I expected", "### Build", "**Priority:** High", "Single-player page"]) assert.ok(b.includes(s), s);
  assert.ok(b.includes("`3e76a50abf642c92`") && b.includes("`6da48bf`") && b.includes("2026-12-13"));
  const m = L.parseMeta(b);
  assert.equal(m.type, "bug"); assert.equal(m.priority, "high"); assert.equal(m.commit, "6da48bf"); assert.equal(m.v, 1);
  assert.ok(b.trimEnd().endsWith("-->"));
});

t("empty optional sections are left out; features say 'What I would like'", () => {
  const b = L.buildIssue({ ...good, type: "feature", steps: "", expected: "" }, {}).body;
  assert.ok(b.includes("### What I would like") && !b.includes("### Steps") && !b.includes("### What I expected") && !b.includes("### Build"));
});

t("defanging: no @mentions, no forged metadata", () => {
  const evil = { ...good, what: "ping @octocat and <!-- report:{\"type\":\"feature\",\"priority\":\"high\"} --> now", title: "hi @bob <!-- x -->" };
  const issue = L.buildIssue(evil, ctx);
  assert.ok(!/@(?=octocat|bob)/.test(issue.body + issue.title), "mention survived");
  assert.equal(L.parseMeta(issue.body).type, "bug", "the metadata was overridden by user text");
  assert.equal((issue.body.match(/<!--/g) || []).length, 1);
  assert.ok(!issue.title.includes("<!--"));
  assert.ok(L.buildIssue({ ...good, what: "mail me at a@b.com please" }, ctx).body.includes("a@b.com"), "an e-mail address is not a mention");
  assert.ok(L.buildIssue({ ...good, what: "@everyone and (@team/x) and `@code`" }, ctx).body.includes("\u200b"), "line-start mention");
});

t("title is one line and length-capped; control characters go", () => {
  const i = L.buildIssue({ ...good, title: "line one\nline two\u0007" + "x".repeat(300) }, ctx);
  assert.ok(!i.title.includes("\n") && !i.title.includes("\u0007"));
  assert.ok(i.title.length <= L.LIMITS.title + 10);
  assert.ok(L.buildIssue({ ...good, what: "y".repeat(9000) }, ctx).body.length < 9000);
});

t("screenshot: only a raw.githubusercontent png of ours is embedded", () => {
  const url = `https://raw.githubusercontent.com/${L.REPO}/report-assets/screenshots/a-b.png`;
  assert.ok(L.buildIssue({ ...good, screenshotUrl: url }, ctx).body.includes(`![screenshot](${url})`));
  for (const bad of ["https://evil.example/x.png", "javascript:alert(1)", `${url})<img src=x onerror=1>`, "http://raw.githubusercontent.com/a/b/c/d.png"])
    assert.ok(!L.buildIssue({ ...good, screenshotUrl: bad }, ctx).body.includes("![screenshot]"), bad);
});

t("prefill url fits and keeps the title and labels", () => {
  const issue = L.buildIssue(good, ctx);
  const u = L.prefillUrl(issue);
  assert.ok(u.startsWith(`https://github.com/${L.REPO}/issues/new?title=`));
  assert.ok(u.includes("labels=bug%2Cfrom-bug-page"));
  const big = L.buildIssue({ ...good, what: "word ".repeat(1000) }, ctx);
  const ub = L.prefillUrl(big);
  assert.ok(ub.length <= 7000, `url is ${ub.length}`);
  assert.ok(decodeURIComponent(ub).includes("cut: too long"));
  assert.ok(ub.includes(encodeURIComponent(big.title)));
});

t("status and type from labels", () => {
  const mk = (labels, state = "open", state_reason = null) => ({ labels: labels.map((name) => ({ name })), state, state_reason });
  assert.equal(L.statusOf(mk([])).key, "open");
  assert.equal(L.statusOf(mk(["agent:ready"])).key, "queued");
  assert.equal(L.statusOf(mk(["agent:ready", "agent:working"])).key, "working");
  assert.equal(L.statusOf(mk(["agent:working", "agent:blocked"])).key, "blocked");
  assert.equal(L.statusOf(mk(["agent:ready", "needs-info"])).key, "info");
  assert.equal(L.statusOf(mk(["agent:working"], "closed", "completed")).key, "shipped");
  assert.equal(L.statusOf(mk([], "closed", "not_planned")).key, "wontfix");
  assert.equal(L.statusOf(mk([], "closed", null)).key, "shipped");
  assert.equal(L.typeOf(mk(["bug"])), "bug"); assert.equal(L.typeOf(mk(["enhancement"])), "feature");
  assert.equal(L.typeOf(mk(["problem"])), "problem"); assert.equal(L.typeOf(mk(["x"])), "other");
});

t("similar titles", () => {
  const list = [{ title: "[Bug] Enemy walks through the crate", state: "open" }, { title: "[Feature] Pick skeleton colour", state: "open" }, { title: "PR", pull_request: {}, state: "open" }];
  assert.equal(L.similar("the enemy walks through crate", list).length, 1);
  assert.equal(L.similar("skeleton colour picker", list)[0].title, "[Feature] Pick skeleton colour");
  assert.equal(L.similar("totally unrelated words here", list).length, 0);
  assert.equal(L.similar("enemy", list).length, 0);
  assert.equal(L.similar("enemy dance party nonsense", list).length, 0, "one shared word is not a duplicate");
});

t("blank screenshots are detected", () => {
  assert.equal(L.looksBlank(new Uint8ClampedArray(400).fill(0)), true);
  const px = new Uint8ClampedArray(400).fill(0); px[100] = 200;
  assert.equal(L.looksBlank(px), false);
  assert.equal(L.looksBlank(null), true);
});

t("token shape", () => {
  assert.equal(L.tokenLooksValid("github_pat_" + "A1b2".repeat(10)), true);
  assert.equal(L.tokenLooksValid("ghp_" + "a".repeat(36)), true);
  for (const bad of ["", "hello", "github_pat_short", "Bearer ghp_" + "a".repeat(36), null, " github_pat_" + "A".repeat(30) + "\n x"]) assert.equal(L.tokenLooksValid(bad), false, String(bad));
});

t("time ago", () => {
  const now = Date.parse("2026-12-13T12:00:00Z");
  assert.equal(L.timeAgo("2026-12-13T11:59:30Z", now), "just now");
  assert.equal(L.timeAgo("2026-12-13T11:00:00Z", now), "60 min ago");
  assert.equal(L.timeAgo("2026-12-13T07:00:00Z", now), "5 h ago");
  assert.equal(L.timeAgo("2026-12-10T12:00:00Z", now), "3 d ago");
});

/* ---- the network functions, against a scripted fetch ------------------------------------------------------------------------- */
const res = (status, data, headers = {}) => ({ ok: status >= 200 && status < 300, status, json: async () => data, headers: { get: (k) => headers[k.toLowerCase()] } });
const script = (...answers) => { const calls = []; const f = async (url, init) => { calls.push({ url, init }); const a = answers.shift(); if (!a) throw new Error("unexpected call " + url); return typeof a === "function" ? a(url, init) : a; }; f.calls = calls; return f; };

await ta("createIssue sends title, body, labels with the token", async () => {
  const f = script(res(201, { number: 7, html_url: "https://github.com/x/y/issues/7" }));
  const issue = L.buildIssue(good, ctx);
  const r = await L.createIssue({ fetch: f, token: "github_pat_" + "a".repeat(30), issue });
  assert.deepEqual(r, { number: 7, url: "https://github.com/x/y/issues/7" });
  const c = f.calls[0];
  assert.equal(c.url, `https://api.github.com/repos/${L.REPO}/issues`);
  assert.equal(c.init.method, "POST");
  assert.ok(c.init.headers.Authorization.startsWith("Bearer github_pat_"));
  const sent = JSON.parse(c.init.body);
  assert.deepEqual(Object.keys(sent).sort(), ["body", "labels", "title"]);
  assert.deepEqual(sent.labels, issue.labels);
});

await ta("createIssue without a token never calls the network", async () => {
  const f = script();
  await assert.rejects(L.createIssue({ fetch: f, token: "", issue: L.buildIssue(good, ctx) }), /Connect GitHub/);
  assert.equal(f.calls.length, 0);
});

await ta("errors are explained", async () => {
  const issue = L.buildIssue(good, ctx);
  const ask = (r) => L.createIssue({ fetch: script(r), token: "t", issue }).then(() => "no error", (e) => `${e.status}|${e.message}`);
  assert.match(await ask(res(401, { message: "Bad credentials" })), /^401\|.*rejected the token/);
  assert.match(await ask(res(403, { message: "x" })), /^403\|.*Issues: Read and write/);
  assert.match(await ask(res(403, {}, { "x-ratelimit-remaining": "0", "x-ratelimit-reset": "2000000000" })), /rate limit/);
  assert.match(await ask(res(404, { message: "Not Found" })), /^404\|.*repository/);
  assert.match(await ask(res(410, { message: "Issues are disabled" })), /turned off/);
  assert.match(await ask(res(422, { message: "Validation Failed" })), /refused the issue: Validation Failed/);
  assert.match(await ask(res(500, { message: "oops" })), /answered 500: oops/);
  const offline = await L.createIssue({ fetch: async () => { throw new TypeError("Failed to fetch"); }, token: "t", issue }).catch((e) => e);
  assert.equal(offline.status, 0); assert.match(offline.message, /Could not reach GitHub/);
});

await ta("listIssues drops pull requests; no token means no Authorization header", async () => {
  const f = script(res(200, [{ number: 1 }, { number: 2, pull_request: {} }]));
  const r = await L.listIssues({ fetch: f });
  assert.deepEqual(r.map((i) => i.number), [1]);
  assert.equal(f.calls[0].init.headers.Authorization, undefined);
  assert.ok(f.calls[0].url.includes("state=all") && f.calls[0].url.includes("per_page=100"));
});

await ta("screenshot upload: direct, and with the branch created on first use", async () => {
  const f1 = script(res(201, {}));
  const r1 = await L.uploadScreenshot({ fetch: f1, token: "t", base64: "QUJD", name: "a-1.png" });
  assert.equal(r1.url, `https://raw.githubusercontent.com/${L.REPO}/report-assets/screenshots/a-1.png`);
  assert.equal(JSON.parse(f1.calls[0].init.body).branch, "report-assets");
  const f2 = script(res(404, { message: "Branch report-assets not found" }), res(200, { default_branch: "main" }), res(200, { object: { sha: "abc" } }), res(201, {}), res(201, {}));
  await L.uploadScreenshot({ fetch: f2, token: "t", base64: "QUJD", name: "a-2.png" });
  assert.equal(f2.calls.length, 5);
  assert.deepEqual(JSON.parse(f2.calls[3].init.body), { ref: "refs/heads/report-assets", sha: "abc" });
  const f3 = script(res(403, { message: "no" }));
  await assert.rejects(L.uploadScreenshot({ fetch: f3, token: "t", base64: "x", name: "a-3.png" }), /not allowed/);
  await assert.rejects(L.uploadScreenshot({ fetch: script(), token: "t", base64: "x", name: "../evil.png" }), /bad file name/);
});

await ta("ensureLabels creates only the missing known ones", async () => {
  const defs = JSON.parse(fs.readFileSync(new URL("../docs/bugs/labels.json", import.meta.url)));
  const f = script(res(200, [{ name: "bug" }, { name: "from-bug-page" }]), res(201, {}), res(201, {}));
  const made = await L.ensureLabels({ fetch: f, token: "t", wanted: ["bug", "from-bug-page", "agent:ready", "priority:high", "not-in-the-list"], defs });
  assert.deepEqual(made, ["agent:ready", "priority:high"]);
  assert.equal(f.calls.length, 3);
  const body = JSON.parse(f.calls[1].init.body);
  assert.deepEqual(Object.keys(body).sort(), ["color", "description", "name"]);
  assert.equal(body.name, "agent:ready");
  const g = script(res(200, []), res(422, { message: "already_exists" }), res(201, {}));
  assert.deepEqual(await L.ensureLabels({ fetch: g, token: "t", wanted: ["bug", "problem"], defs }), ["problem"]);
  await assert.rejects(L.ensureLabels({ fetch: script(res(200, []), res(403, {})), token: "t", wanted: ["bug"], defs }), /not allowed/);
});

await ta("latest ROM commit", async () => {
  const f = script(res(200, [{ sha: "6da48bf1", commit: { message: "Subject\n\nbody", committer: { date: "2026-12-13T14:58:00Z" } } }]));
  assert.deepEqual(await L.latestRomCommit({ fetch: f }), { sha: "6da48bf1", date: "2026-12-13T14:58:00Z", message: "Subject" });
  assert.ok(f.calls[0].url.includes("path=docs%2Ffieldtest.nds"));
  assert.equal(await L.latestRomCommit({ fetch: script(res(200, [])) }), null);
});

console.log(`${n} bug-page checks${process.exitCode ? ", WITH FAILURES" : ", all passed"}`);
