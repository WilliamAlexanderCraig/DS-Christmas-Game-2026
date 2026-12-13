#!/usr/bin/env python3
"""Create / update the labels the bug page and the background agent rely on (docs/bugs/labels.json, which the bug page also reads). Idempotent.

   GITHUB_TOKEN=... tools/setup_issue_labels.py            (or --token-file PATH)
The token needs Issues: Read and write on the repository. It is never printed."""
import argparse, json, os, sys, urllib.request, urllib.error, urllib.parse

REPO = "WilliamAlexanderCraig/DS-Christmas-Game-2026"
HERE = os.path.dirname(os.path.abspath(__file__))

def call(token, method, path, body=None):
    req = urllib.request.Request("https://api.github.com" + path, method=method,
        data=None if body is None else json.dumps(body).encode(),
        headers={"Authorization": "Bearer " + token, "Accept": "application/vnd.github+json",
                 "User-Agent": "ds-christmas-labels", "Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req) as r:
            return r.status, json.load(r)
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b"{}")

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--token-file")
    ap.add_argument("--repo", default=os.environ.get("GITHUB_REPOSITORY", REPO))
    a = ap.parse_args()
    token = os.environ.get("GITHUB_TOKEN") or (open(a.token_file).read().strip() if a.token_file else "")
    if not token:
        sys.exit("set GITHUB_TOKEN or pass --token-file")
    wanted = json.load(open(os.path.join(HERE, "..", "docs", "bugs", "labels.json")))
    for l in wanted:
        name = urllib.parse.quote(l["name"], safe="")
        st, cur = call(token, "GET", f"/repos/{a.repo}/labels/{name}")
        if st == 200:
            if cur["color"] != l["color"] or (cur.get("description") or "") != l["description"]:
                st, r = call(token, "PATCH", f"/repos/{a.repo}/labels/{name}", {"color": l["color"], "description": l["description"]})
                if st >= 300:
                    sys.exit(f"{l['name']}: GitHub answered {st}: {r.get('message')}")
                print(f"updated  {l['name']}")
            else:
                print(f"ok       {l['name']}")
        elif st == 404:
            st, r = call(token, "POST", f"/repos/{a.repo}/labels", l)
            if st >= 300:
                sys.exit(f"{l['name']}: GitHub answered {st}: {r.get('message')}")
            print(f"created  {l['name']}")
        else:
            sys.exit(f"{l['name']}: GitHub answered {st} {cur.get('message')}")

main()
