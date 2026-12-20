#!/usr/bin/env python3
"""test_netlog_tools.py - checks the analysis tools against fake logs whose problems are known (make_fake_netlogs.py).

    python3 tools/test_netlog_tools.py

The generator plants: a 40000 ms clock offset, 8 ms minimum latency, 4% random loss each way, a 1.2 s air burst (host->join,
20.0-21.2 s), a 1.0 s stall of the JOIN console (40-41 s), an EVENT that never arrives (30 s) and one that only arrives by
its 3rd copy (35 s). Every one of them must be found, and found as the right kind of problem."""
import os, subprocess, sys, tempfile, json
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from netlog_parse import parse
from netlog_pair import analyse_pair
from netlog_report import stats

fails = checks = 0
def check(cond, msg):
    global fails, checks
    checks += 1
    if not cond:
        fails += 1
        print("FAIL:", msg)

with tempfile.TemporaryDirectory() as d:
    subprocess.run([sys.executable, os.path.join(HERE, "make_fake_netlogs.py"), d], check=True, stdout=subprocess.DEVNULL)
    truth = json.load(open(os.path.join(d, "truth.json")))
    host, join = parse(os.path.join(d, "host.txt")), parse(os.path.join(d, "join.txt"))
    check(host.bad_lines == 0 and join.bad_lines == 0, "fake logs do not parse cleanly")
    check(host.role == "host" and join.role == "client", "roles")
    r = analyse_pair(host, join)
    check(abs(r["offset_ms"] - truth["offset_ms"]) <= 3, "offset %.1f vs %d" % (r["offset_ms"], truth["offset_ms"]))
    check(abs(r["latency_min_ms"] - truth["latency_min_ms"]) <= 2, "latency %.1f" % r["latency_min_ms"])
    check(r["latency_hj"]["max"] < 25 and r["latency_jh"]["max"] < 25, "latency max %s %s (the radio delay is 8-18 ms)" % (r["latency_hj"]["max"], r["latency_jh"]["max"]))
    ev = {(e["sender"], e["aux"]): e for e in r["events"]}
    e1 = ev.get(("host", "0705")); e2 = ev.get(("join", "0901"))
    check(e1 is not None and not e1["delivered"], "the lost event is not reported as never delivered")
    check(e2 is not None and e2["delivered"] and e2["only_by_repeat"] and e2["copies_arrived"] == 2, "the repeated event: %s" % e2)
    check(len(r["events_undelivered"]) == 1, "undelivered events: %d" % len(r["events_undelivered"]))
    gaps = {g["receiver"]: g for g in r["gaps"] if g["dur_ms"] > 800}
    g_join, g_host = gaps.get("join"), gaps.get("host")
    check(g_join and g_join["cause"] == "air" and 19000 < g_join["t0"] < 21500, "air burst gap: %s" % g_join)
    check(g_host and g_host["cause"] == "sender-stall" and 39000 < g_host["t0"] < 41500, "stall gap: %s" % g_host)
    check(g_host and any(abs(h["dt_ms"] - 1000) < 1 for h in g_host["sender_hitches"]), "the stall's hitch line was not attached to its gap")
    check(len(r["gaps"]) == 2, "%d gaps over 250 ms, expected 2 (4%% random loss must not make gaps)" % len(r["gaps"]))
    lr = r["loss_runs"]["host->join"][0]
    check(lr["count"] >= 22 and 19000 < lr["start_host_ms"] < 21000, "longest lost run host->join: %s" % lr)
    for dirn in ("host->join", "join->host"):
        pct = r["delivery"][dirn]["STATE"]["loss_pct"]
        check(1.0 < pct < 10.0, "%s STATE loss %.1f%% (planted 4%% random%s)" % (dirn, pct, " + the burst" if dirn == "host->join" else ""))
    sh, sj = stats(host), stats(join)
    check(sj["hitch_count"] == 1 and abs(sj["hitch_max_ms"] - 1000) < 1, "join hitch: %s" % sj["hitches"])
    check(sj["tx_gap_max_ms"] >= 1000, "the join console's own TX gap was not seen: %s" % sj["tx_gap_max_ms"])
    check(len(sj["marks"]) == 1 and len(sh["marks"]) == 0, "the MARK")
    check(sh["state_interval_ms"]["max"] >= 1000, "host's worst STATE interval %s" % sh["state_interval_ms"])
    # the CLI end to end, in either order, with the timeline
    rep, csvp = os.path.join(d, "r.md"), os.path.join(d, "t.csv")
    for order in (("host.txt", "join.txt"), ("join.txt", "host.txt")):
        p = subprocess.run([sys.executable, os.path.join(HERE, "netlog_merge.py")] + [os.path.join(d, f) for f in order] + ["-o", rep, "--timeline", csvp], capture_output=True, text=True)
        check(p.returncode == 0, "CLI failed: %s" % p.stderr[-200:])
        txt = open(rep).read()
        check("NEVER DELIVERED" in txt and "SENDER stalled" in txt and "40000.0 ms" in txt, "report lacks the planted findings (%s)" % "/".join(order))
    rows = open(csvp).read().splitlines()
    ts = [float(x.split(",")[0]) for x in rows[1:]]
    check(ts == sorted(ts) and len(rows) > 5000, "timeline not sorted / too short (%d rows)" % len(rows))
    one = subprocess.run([sys.executable, os.path.join(HERE, "netlog_merge.py"), os.path.join(d, "host.txt")], capture_output=True, text=True)
    check(one.returncode == 0 and "host.txt (host" in one.stdout, "single-file mode")
    # a truncated file (power cut in the middle of a line) must still be readable
    cut = open(os.path.join(d, "host.txt")).read()[:-37]
    open(os.path.join(d, "cut.txt"), "w").write(cut)
    one = subprocess.run([sys.executable, os.path.join(HERE, "netlog_merge.py"), os.path.join(d, "cut.txt")], capture_output=True, text=True)
    check(one.returncode == 0, "truncated file: %s" % one.stderr[-200:])
print("%d checks, %d failures" % (checks, fails))
sys.exit(1 if fails else 0)
