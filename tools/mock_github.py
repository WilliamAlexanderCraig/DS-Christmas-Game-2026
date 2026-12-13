#!/usr/bin/env python3
"""A tiny fake of the parts of api.github.com the bug page uses, for testing the page without a real token.

   python3 tools/mock_github.py [--port 8781]
and open  http://127.0.0.1:8080/bugs/?api=http://127.0.0.1:8781   (the page only honours ?api= on localhost).
Test hooks:  GET /__state   what it has stored and every request it saw
             POST /__reset
             POST /__fail?status=403[&once=1][&path=/issues]   make the next matching call(s) fail
"""
import argparse, json, re, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs

REPO = "WilliamAlexanderCraig/DS-Christmas-Game-2026"
lock = threading.Lock()
S = {}

def reset():
    S.clear()
    S.update(issues=[
        {"number": 3, "title": "[Bug] Enemy walks through the crate", "state": "open", "state_reason": None, "html_url": "https://github.com/x/y/issues/3",
         "labels": [{"name": "bug"}, {"name": "agent:working"}], "created_at": "2026-12-12T10:00:00Z", "comments": 2, "body": ""},
        {"number": 2, "title": "[Feature] Let me pick the skeleton colour", "state": "open", "state_reason": None, "html_url": "https://github.com/x/y/issues/2",
         "labels": [{"name": "enhancement"}, {"name": "agent:ready"}], "created_at": "2026-12-12T09:00:00Z", "comments": 0, "body": ""},
        {"number": 1, "title": "[Bug] Second jump feels floaty", "state": "closed", "state_reason": "completed", "html_url": "https://github.com/x/y/issues/1",
         "labels": [{"name": "bug"}], "created_at": "2026-12-10T09:00:00Z", "comments": 1, "body": ""},
        {"number": 4, "title": "pull request, not an issue", "state": "open", "pull_request": {}, "html_url": "x", "labels": [], "created_at": "2026-12-12T11:00:00Z", "comments": 0},
    ], labels={"bug", "enhancement"}, files={}, branches={"main": "a" * 40}, log=[], fail=[], next=5)
reset()

class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, *a): pass

    def _send(self, code, obj, extra=None):
        data = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Access-Control-Allow-Headers", "Authorization, Content-Type, X-GitHub-Api-Version, Accept")
        self.send_header("Access-Control-Allow-Methods", "GET, POST, PUT, PATCH, DELETE, OPTIONS")
        self.send_header("Access-Control-Expose-Headers", "x-ratelimit-remaining, x-ratelimit-reset")
        for k, v in (extra or {}).items(): self.send_header(k, v)
        self.end_headers()
        self.wfile.write(data)

    def do_OPTIONS(self): self._send(204, {})

    def _body(self):
        n = int(self.headers.get("Content-Length") or 0)
        return json.loads(self.rfile.read(n) or b"{}") if n else {}

    def _handle(self, method):
        u = urlparse(self.path); path = u.path; q = parse_qs(u.query)
        body = self._body() if method in ("POST", "PUT", "PATCH") else {}
        auth = self.headers.get("Authorization", "")
        with lock:
            if path == "/__state": return self._send(200, {k: v for k, v in S.items() if k != "fail"} | {"labels": sorted(S["labels"])})
            if path == "/__reset": reset(); return self._send(200, {"ok": True})
            if path == "/__fail":
                S["fail"].append({"status": int(q["status"][0]), "once": "once" in q, "path": q.get("path", [""])[0]})
                return self._send(200, {"ok": True})
            S["log"].append({"method": method, "path": path + (("?" + u.query) if u.query else ""), "auth": bool(auth), "body": {k: (v if k != "content" else f"<{len(v)} b64 chars>") for k, v in body.items()}})
            for f in list(S["fail"]):
                if f["path"] in path:
                    if f["once"]: S["fail"].remove(f)
                    hdr = {"x-ratelimit-remaining": "0", "x-ratelimit-reset": str(int(time.time()) + 600)} if f["status"] == 403 and f["path"] == "rate" else {}
                    return self._send(f["status"], {"message": "mock failure"}, hdr)
            writes = method in ("POST", "PUT", "PATCH")
            if (path == "/user" or writes) and not auth.startswith("Bearer "):
                return self._send(401, {"message": "Bad credentials"})
            if path == "/user": return self._send(200, {"login": "tester"})
            if path == f"/repos/{REPO}": return self._send(200, {"default_branch": "main", "permissions": {"push": True}})
            if path == f"/repos/{REPO}/issues" and method == "GET":
                return self._send(200, S["issues"])
            if path == f"/repos/{REPO}/issues" and method == "POST":
                if not body.get("title") or not isinstance(body.get("labels"), list): return self._send(422, {"message": "Validation Failed"})
                n = S["next"]; S["next"] += 1
                it = {"number": n, "title": body["title"], "body": body.get("body", ""), "state": "open", "state_reason": None, "labels": [{"name": l} for l in body["labels"]],
                      "html_url": f"https://github.com/{REPO}/issues/{n}", "created_at": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()), "comments": 0}
                S["issues"].insert(0, it)
                return self._send(201, it)
            m = re.fullmatch(rf"/repos/{REPO}/contents/(screenshots/[\w.-]+\.png)", path)
            if m and method == "PUT":
                br = body.get("branch", "main")
                if br not in S["branches"]: return self._send(404, {"message": f"Branch {br} not found"})
                S["files"][f"{br}:{m.group(1)}"] = len(body.get("content", ""))
                return self._send(201, {"content": {"path": m.group(1)}})
            if path == f"/repos/{REPO}/labels" and method == "GET": return self._send(200, [{"name": n} for n in sorted(S["labels"])])
            if path == f"/repos/{REPO}/labels" and method == "POST":
                if body.get("name") in S["labels"]: return self._send(422, {"message": "already_exists"})
                S["labels"].add(body["name"]); return self._send(201, body)
            if path == f"/repos/{REPO}/git/ref/heads/main": return self._send(200, {"object": {"sha": S["branches"]["main"]}})
            if path == f"/repos/{REPO}/git/refs" and method == "POST":
                S["branches"][body["ref"].removeprefix("refs/heads/")] = body["sha"]
                return self._send(201, {"ref": body["ref"]})
            if path == f"/repos/{REPO}/commits":
                return self._send(200, [{"sha": "6da48bf" + "0" * 33, "commit": {"message": "Duo page: mock commit", "committer": {"date": "2026-12-13T14:58:00Z"}}}])
            return self._send(404, {"message": "Not Found"})

    def do_GET(self): self._handle("GET")
    def do_POST(self): self._handle("POST")
    def do_PUT(self): self._handle("PUT")

ap = argparse.ArgumentParser(); ap.add_argument("--port", type=int, default=8781)
a = ap.parse_args()
print("mock github on", a.port, flush=True)
ThreadingHTTPServer(("127.0.0.1", a.port), H).serve_forever()
