"""netlog_report.py - radio-link quality report for ONE console's NETLOG session file.

    log = parse("giftlog/001_host.txt")     # netlog_parse.py
    stats(log)                              # plain dict of numbers, for machine use
    report_single(log, "001_host")          # markdown, for a human

The log file format is described in docs/NETLOG.md. Only Python 3 stdlib is used.

What the numbers mean (all times are ms since THIS console opened its log):
  * TX / RX   packets this console sent / received and used; TXF (refused) and DR (dropped) are not counted.
  * gaps      intervals between two consecutive STATE packets from the peer. A long interval is either the air
              losing packets or the peer's console stalling; tx_gap_max_ms says which, for this side.
  * seq_lost  holes in the peer's STATE sequence numbers. STATE shares its counter with HELLO and EVENT, so a few
              EVENT copies also show up as small holes; this analysis ignores that.
  * hitches   game frames slower than 25 ms (H lines). A hitch whose frame was spent writing the card can be blamed
              on the logger: a W (card write) line in the 60 ms before it that took at least half the hitch.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from netlog_parse import parse, parse_text, TYPE_NAMES  # noqa: E402

_TYPE_ORDER = (1, 2, 3, 4, 5)
_TYPE_BY_NAME = {v: k for k, v in TYPE_NAMES.items()}


def _r1(x):
    return round(float(x), 1)


def _pct(sorted_vals, q):
    n = len(sorted_vals)
    if n < 2:
        return 0.0
    return _r1(sorted_vals[int(round(q * (n - 1)))])


def _w_line(r):
    """Parse a W line ('write bytes=N us=N' / 'sync us=N') -> (kind, us) or None."""
    if not r.f:
        return None
    kind = r.f[0]
    us = None
    for tok in r.f[1:]:
        if tok.startswith("us="):
            try:
                us = int(tok[3:])
            except ValueError:
                us = None
    if us is None:
        return None
    return kind, us


def stats(log):
    """All the numbers report_single() uses, as plain ints / floats / lists / dicts."""
    role = log.role or ""
    duration_s = _r1(log.end_ms / 1000.0)
    peer_id = 0 if role == "client" else 1

    tx = log.pk("TX")
    rx = log.pk("RX")

    def _by_type(pkts):
        d = {TYPE_NAMES[t]: 0 for t in _TYPE_ORDER}
        for p in pkts:
            name = TYPE_NAMES.get(p.type)
            if name is not None:
                d[name] += 1
        return d

    tx_by_type = _by_type(tx)
    rx_by_type = _by_type(rx)
    if duration_s > 0:
        rx_rate_hz = {k: round(v / duration_s, 2) for k, v in rx_by_type.items()}
    else:
        rx_rate_hz = {k: 0.0 for k in rx_by_type}

    drops_by_reason = {}
    for p in log.pk("DR"):
        reason = p.reason or "?"
        drops_by_reason[reason] = drops_by_reason.get(reason, 0) + 1

    # ---- STATE arrivals from the peer: intervals, percentiles, worst gaps --------------------------
    state_rx = [p for p in rx if p.type == 2 and p.player == peer_id]
    state_gaps = []
    gap_recs = []          # (start_ms, end_ms, dur_ms, frame_of_later_arrival)
    for a, b in zip(state_rx, state_rx[1:]):
        d = _r1(b.ms - a.ms)
        state_gaps.append(d)
        gap_recs.append((a.ms, b.ms, d, b.frame))

    srt = sorted(state_gaps)
    state_interval_ms = {
        "n": len(state_gaps),
        "p50": _pct(srt, 0.50),
        "p95": _pct(srt, 0.95),
        "p99": _pct(srt, 0.99),
        "max": _r1(srt[-1]) if srt else 0.0,
    }

    worst = sorted([g for g in gap_recs if g[2] > 120], key=lambda g: -g[2])[:8]
    worst_gaps = [
        {"start_ms": g[0], "end_ms": g[1], "dur_ms": g[2], "frame": g[3]}
        for g in worst
    ]

    gaps_over = {str(th): sum(1 for d in state_gaps if d > th) for th in (100, 250, 500, 1000)}

    # ---- sequence holes -----------------------------------------------------------------------------
    seq_lost = 0
    for a, b in zip(state_rx, state_rx[1:]):
        delta = (b.seq - a.seq) % 256
        if 1 <= delta < 128:
            seq_lost += delta - 1
    seq_received = len(state_rx)
    denom = seq_received + seq_lost
    seq_loss_pct = round(100.0 * seq_lost / denom, 2) if denom else 0.0

    # ---- hitches and card writes --------------------------------------------------------------------
    slow_writes = []
    for r in log.of("W"):
        w = _w_line(r)
        if w is None:
            continue
        slow_writes.append({"ms": r.ms, "kind": w[0], "us": w[1]})
    sync_us = [w["us"] for w in slow_writes if w["kind"] == "sync"]
    write_us = [w["us"] for w in slow_writes if w["kind"] == "write"]

    hitches = []
    for r in log.of("H"):
        dt = None
        for tok in r.f:
            if tok.startswith("dt="):
                try:
                    dt = float(tok[3:])
                except ValueError:
                    dt = None
                break
        if dt is None:
            continue
        hitches.append({"ms": r.ms, "frame": r.frame, "dt_ms": _r1(dt)})

    hitch_caused_by_logger = []
    for h in hitches:
        cause = None
        for w in slow_writes:
            if h["ms"] - 60 <= w["ms"] <= h["ms"] and w["us"] >= 0.5 * h["dt_ms"] * 1000.0:
                if cause is None or w["us"] > cause["us"]:
                    cause = w
        if cause is not None:
            hitch_caused_by_logger.append({
                "ms": h["ms"], "frame": h["frame"], "dt_ms": h["dt_ms"],
                "w_ms": cause["ms"], "w_kind": cause["kind"], "w_us": cause["us"],
            })

    # ---- session events -----------------------------------------------------------------------------
    def _events(kind):
        return [{"ms": r.ms, "frame": r.frame, "text": " ".join(r.f)} for r in log.of(kind)]

    joins = _events("JOIN")
    leaves = _events("LEAVE")
    marks = _events("MARK")
    notes = _events("N")
    radio_events = _events("RADIO")

    # ---- one-per-second summaries -------------------------------------------------------------------
    ss = log.summaries
    loops = [s.d.get("loops", 0) for s in ss]
    quiet = [s.d.get("quiet", 0) for s in ss]
    hmax = [s.d.get("hmax", 0) for s in ss]
    ringdrop_total = ss[-1].d.get("ringdrop", 0) if ss else 0
    summary_series = {
        "loops_min": min(loops) if loops else 0,
        "loops_mean": round(sum(loops) / len(loops), 1) if loops else 0.0,
        "quiet_max_ms": max(quiet) if quiet else 0,
        "ringdrop_total": ringdrop_total,
        "hmax_ms_max": _r1(max(hmax) / 10.0) if hmax else 0.0,
        "seconds": len(ss),
    }

    # ---- did THIS console stop sending? --------------------------------------------------------------
    tx_state = [p for p in tx if p.type == 2]
    tx_gap_max_ms = 0.0
    for a, b in zip(tx_state, tx_state[1:]):
        d = b.ms - a.ms
        if d > tx_gap_max_ms:
            tx_gap_max_ms = d
    tx_gap_max_ms = _r1(tx_gap_max_ms)

    return {
        "role": role,
        "duration_s": duration_s,
        "lines": len(log.recs),
        "bad_lines": log.bad_lines,
        "lost_lines": log.lost_lines,
        "tx_by_type": tx_by_type,
        "rx_by_type": rx_by_type,
        "rx_rate_hz": rx_rate_hz,
        "drops_by_reason": drops_by_reason,
        "peer_id": peer_id,
        "state_gaps": state_gaps,
        "state_interval_ms": state_interval_ms,
        "worst_gaps": worst_gaps,
        "gaps_over": gaps_over,
        "seq_lost": seq_lost,
        "seq_received": seq_received,
        "seq_loss_pct": seq_loss_pct,
        "hitches": hitches,
        "hitch_count": len(hitches),
        "hitch_max_ms": _r1(max((h["dt_ms"] for h in hitches), default=0.0)),
        "slow_writes": slow_writes,
        "sync_max_us": max(sync_us) if sync_us else 0,
        "write_max_us": max(write_us) if write_us else 0,
        "hitch_caused_by_logger": hitch_caused_by_logger,
        "joins": joins,
        "leaves": leaves,
        "marks": marks,
        "notes": notes,
        "radio_events": radio_events,
        "summary_series": summary_series,
        "tx_gap_max_ms": tx_gap_max_ms,
    }


def _s(ms):
    return "%.1f s" % (ms / 1000.0)


def _warnings(st):
    w = []
    if st["lost_lines"] > 0:
        w.append("the log has holes: %d lines were lost" % st["lost_lines"])
    if st["bad_lines"] > 1:
        w.append("%d unparseable lines" % st["bad_lines"])
    if st["summary_series"]["ringdrop_total"] > 0:
        w.append("the radio dropped frames because the game was too slow to read them (%d frames)"
                 % st["summary_series"]["ringdrop_total"])
    n500 = st["gaps_over"].get("500", 0)
    if n500 > 0:
        w.append("%d STATE interval(s) longer than 500 ms (worst %s)" % (n500, _s(st["state_interval_ms"]["max"])))
    if st["tx_gap_max_ms"] > 250:
        w.append("this console stopped sending for %.1f ms" % st["tx_gap_max_ms"])
    for lv in st["leaves"]:
        if lv["text"].split()[:1] == ["timeout"]:
            w.append("the peer went silent (LEAVE timeout) at %s" % _s(lv["ms"]))
    return w


def report_single(log, name="log"):
    st = stats(log)
    dur = st["duration_s"]
    L = []
    L.append("## %s (%s, %.1f s)" % (name, st["role"] or "unknown", dur))
    L.append("")
    L.append("%d log lines, %d bad, %d lost." % (st["lines"], st["bad_lines"], st["lost_lines"]))
    L.append("")

    # ---- Packets ------------------------------------------------------------------------------------
    L.append("### Packets")
    L.append("")
    L.append("| type | TX | RX | RX Hz |")
    L.append("|---|---:|---:|---:|")
    for t in _TYPE_ORDER:
        nm = TYPE_NAMES[t]
        L.append("| %s | %d | %d | %.1f |" % (nm, st["tx_by_type"].get(nm, 0), st["rx_by_type"].get(nm, 0),
                                              st["rx_rate_hz"].get(nm, 0.0)))
    L.append("")

    # ---- Jitter -------------------------------------------------------------------------------------
    iv = st["state_interval_ms"]
    L.append("### Jitter (STATE from peer, player %d)" % st["peer_id"])
    L.append("")
    if iv["n"] < 2:
        L.append("Not enough STATE packets from the peer to measure intervals (%d received)." % iv["n"])
    else:
        L.append("Intervals between %d consecutive STATE arrivals:" % iv["n"])
        L.append("")
        L.append("| p50 | p95 | p99 | max |")
        L.append("|---:|---:|---:|---:|")
        L.append("| %.1f ms | %.1f ms | %.1f ms | %.1f ms |" % (iv["p50"], iv["p95"], iv["p99"], iv["max"]))
        L.append("")
        go = st["gaps_over"]
        L.append("Over 100 ms: %d, over 250 ms: %d, over 500 ms: %d, over 1000 ms: %d (%s)."
                 % (go["100"], go["250"], go["500"], go["1000"], _s(iv["max"])))
    if st["worst_gaps"]:
        L.append("")
        L.append("Worst gaps (> 120 ms):")
        L.append("")
        L.append("| from | to | length | frame |")
        L.append("|---|---|---|---:|")
        for g in st["worst_gaps"]:
            L.append("| %s | %s | %.1f ms | %d |" % (_s(g["start_ms"]), _s(g["end_ms"]), g["dur_ms"], g["frame"]))
    L.append("")
    L.append("Longest interval between this console's own STATE sends: %.1f ms." % st["tx_gap_max_ms"])
    L.append("")

    # ---- Loss ---------------------------------------------------------------------------------------
    L.append("### Loss")
    L.append("")
    L.append("STATE packets from the peer: %d received, %d sequence numbers missing (%.2f%% loss)."
             % (st["seq_received"], st["seq_lost"], st["seq_loss_pct"]))
    L.append("")

    # ---- Drops --------------------------------------------------------------------------------------
    L.append("### Drops")
    L.append("")
    if st["drops_by_reason"]:
        for k in sorted(st["drops_by_reason"]):
            L.append("- %s: %d" % (k, st["drops_by_reason"][k]))
    else:
        L.append("None.")
    L.append("")

    # ---- Hitches and slow card writes ---------------------------------------------------------------
    L.append("### Hitches and slow card writes")
    L.append("")
    if st["hitch_count"] == 0:
        L.append("No hitches recorded.")
    else:
        L.append("%d hitch(es), slowest %.1f ms." % (st["hitch_count"], st["hitch_max_ms"]))
        for h in st["hitches"]:
            L.append("- %s (frame %d): %.1f ms" % (_s(h["ms"]), h["frame"], h["dt_ms"]))
    L.append("")
    if st["slow_writes"]:
        L.append("Card write lines: %d (slow writes > 3 ms, plus every fsync); slowest write %.1f ms, "
                 "slowest sync %.1f ms."
                 % (len(st["slow_writes"]), st["write_max_us"] / 1000.0, st["sync_max_us"] / 1000.0))
        for w in st["slow_writes"]:
            L.append("- %s: %s, %.1f ms" % (_s(w["ms"]), w["kind"], w["us"] / 1000.0))
    else:
        L.append("No slow card writes recorded.")
    if st["hitch_count"]:
        L.append("")
    bad = st["hitch_caused_by_logger"]
    if st["hitch_count"] and bad:
        L.append("Probably caused by the logger (a card write in the 60 ms before the hitch took at least half "
                 "of it): %d of %d." % (len(bad), st["hitch_count"]))
        for h in bad:
            L.append("- %s (frame %d): %.1f ms, card %s %.1f ms at %s"
                     % (_s(h["ms"]), h["frame"], h["dt_ms"], h["w_kind"], h["w_us"] / 1000.0, _s(h["w_ms"])))
    elif st["hitch_count"]:
        L.append("None of the hitches look logger-caused: no card write took a large enough share just before them.")
    L.append("")

    # ---- Session events -----------------------------------------------------------------------------
    L.append("### Session events")
    L.append("")
    ev = []
    for j in st["joins"]:
        ev.append((j["ms"], "join", j["text"]))
    for lv in st["leaves"]:
        ev.append((lv["ms"], "leave", lv["text"]))
    for m in st["marks"]:
        ev.append((m["ms"], "mark", m["text"]))
    for r in st["radio_events"]:
        ev.append((r["ms"], "radio", r["text"]))
    for n in st["notes"]:
        ev.append((n["ms"], "note", n["text"]))
    ev.sort(key=lambda e: e[0])
    if ev:
        for ms, what, text in ev:
            L.append("- %s: %s %s" % (_s(ms), what, text))
    else:
        L.append("No joins, leaves, marks, radio changes or notes.")
    L.append("")

    # ---- One-per-second series ----------------------------------------------------------------------
    sr = st["summary_series"]
    if sr["seconds"]:
        L.append("### Per-second summaries")
        L.append("")
        L.append("%d second(s); loops min %d, mean %.1f; worst frame %.1f ms; longest quiet %d ms; "
                 "ring drops %d." % (sr["seconds"], sr["loops_min"], sr["loops_mean"], sr["hmax_ms_max"],
                                     sr["quiet_max_ms"], sr["ringdrop_total"]))
        L.append("")

    # ---- Warnings -----------------------------------------------------------------------------------
    L.append("### Warnings")
    L.append("")
    ws = _warnings(st)
    if ws:
        for x in ws:
            L.append("- " + x)
    else:
        L.append("None.")
    L.append("")
    return "\n".join(L)


def _selftest():
    text = "\n".join([
        "# 2 3 giftlog 1",
        "# 2 3 role host",
        "RX 100 6 2 1 1 00 0 0 0 0 0000",
        "RX 150 9 2 2 1 00 0 0 0 0 0000",
        "RX 200 12 2 3 1 00 0 0 0 0 0000",
        "W 440 26 write bytes=512 us=30000",
        "RX 450 27 2 6 1 00 0 0 0 0 0000",
        "H 460 27 dt=40.0",
        "RX 500 30 2 7 1 00 0 0 0 0 0000",
    ])
    log = parse_text(text, "<selftest>")
    assert not log.bad_lines, "bad lines in selftest"
    st = stats(log)
    assert st["peer_id"] == 1, st["peer_id"]
    assert st["state_gaps"] == [50.0, 50.0, 250.0, 50.0], st["state_gaps"]
    assert st["gaps_over"]["100"] == 1, st["gaps_over"]
    assert st["gaps_over"]["250"] == 0, st["gaps_over"]
    assert st["state_interval_ms"]["max"] == 250.0, st["state_interval_ms"]
    assert st["state_interval_ms"]["n"] == 4, st["state_interval_ms"]
    assert st["seq_lost"] == 2, st["seq_lost"]
    assert st["seq_received"] == 5, st["seq_received"]
    assert st["hitch_count"] == 1, st["hitch_count"]
    assert st["hitch_max_ms"] == 40.0, st["hitch_max_ms"]
    assert len(st["hitch_caused_by_logger"]) == 1, st["hitch_caused_by_logger"]
    assert st["hitch_caused_by_logger"][0]["ms"] == 460, st["hitch_caused_by_logger"]
    assert st["worst_gaps"] == [{"start_ms": 200, "end_ms": 450, "dur_ms": 250.0, "frame": 27}], st["worst_gaps"]
    assert st["write_max_us"] == 30000 and st["sync_max_us"] == 0, st["write_max_us"]
    rep = report_single(log, "selftest")
    assert rep.startswith("## selftest (host, 0.5 s)"), rep.splitlines()[0]
    assert "28.57% loss" in rep, rep  # 100 * 2 / (5 + 2)
    print("selftest OK")


if __name__ == "__main__":
    if len(sys.argv) >= 2 and sys.argv[1] == "--selftest":
        _selftest()
    elif len(sys.argv) >= 2:
        _log = parse(sys.argv[1])
        print(report_single(_log, os.path.basename(sys.argv[1])))
    else:
        sys.stderr.write("usage: python3 netlog_report.py file.txt | --selftest\n")
        sys.exit(2)
