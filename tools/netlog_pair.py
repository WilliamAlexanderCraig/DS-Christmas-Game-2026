"""netlog_pair.py - compare the two consoles' session logs from one local-multiplayer session.

    host = parse("giftlog/001_host.txt")     # role 'host',   player 0
    join = parse("giftlog/001_join.txt")     # role 'client', player 1
    d = analyse_pair(host, join)
    print(pair_markdown(d, "001_host.txt", "001_join.txt"))
    timeline_csv(host, join, d["offset_ms"], "timeline.csv")

    python3 netlog_pair.py 001_host.txt 001_join.txt     # prints the markdown report
    python3 netlog_pair.py --selftest                    # runs the built-in check

The two consoles' clocks are NOT synchronised.  An exchange of packets gives both the clock offset
(join clock minus host clock) and the minimum one-way latency: the fastest host->join packet gives
d_hj = offset + latency, the fastest join->host packet gives d_jh = latency - offset, so
offset = (d_hj - d_jh) / 2 and latency = (d_hj + d_jh) / 2 (the radio is assumed symmetric).

Standard library only.  See docs/NETLOG.md for the file format.
"""
import csv
import os
import sys
from collections import deque

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from netlog_parse import parse, parse_text, TYPE_NAMES  # noqa: E402

TX_TYPES = (1, 2, 3, 5)                  # 1 HELLO, 2 STATE, 3 EVENT, 5 ENEMY (BYE is not matched)
ARRIVAL_DR_REASONS = ("old", "dupev", "role")   # not 'bad' (unreadable) and not 'self' (our own id)
DELIVERY_TYPES = (("STATE", 2), ("EVENT", 3), ("ENEMY", 5), ("HELLO", 1))
MAX_PENDING = 2                          # per (type, seq): more than this means the seq wrapped
DIRECTIONS = ("host->join", "join->host")


# ------------------------------------------------------------------------------------------------
# step 1: matching one direction
# ------------------------------------------------------------------------------------------------
def _tx_records(log):
    """Every packet this console sent, in file order: kind TX, types 1, 2, 3, 5."""
    return [p for p in log.pkts if p.kind == "TX" and p.type in TX_TYPES]


def _arrival_records(log, player):
    """RX lines, plus DR lines that are still 'an arrival' (old / dupev / role) from `player`."""
    return [p for p in log.pkts
            if (p.kind == "RX" or (p.kind == "DR" and p.reason in ARRIVAL_DR_REASONS))
            and p.player == player]


AHEAD, BACK = 200, 20      # how far (in sent packets of one type) an arrival may be from the previous match


def _match(tx_list, arrivals, offset, sender_is_join, delay=None):
    """Match sent packets to arrivals by ORDER, one packet type at a time, with no clock needed.

    Per type, a pointer walks the sender's TX list. An arrival with seq s takes the first unused TX with that seq at or
    after the pointer (within AHEAD packets; the ones skipped over were lost), else one a little behind it (a reordered
    packet). The seq wraps every 256 packets, so the window must stay well below that. A repeat of a packet that already
    matched (an 'old' or 'dupev' arrival) finds no unused TX and is counted as unmatched.
    EVENT copies all share one seq, so for type 3 (when `delay` = the minimum one-way latency is known) the copy whose send
    time best fits the arrival time is taken instead: that is how 'copies 1 and 2 were lost' is told from 'copies 3 and 4 were lost'.

    Returns (matches, unmatched_arrivals, matched_tx); matches are tuples (tx_ms, rx_ms, type, seq, rx_kind) on the
    respective own clocks, matched_tx maps id(tx) -> that tuple.
    """
    by_type = {}
    for t in tx_list:
        by_type.setdefault(t.type, []).append(t)
    ptr = dict((ty, 0) for ty in by_type)
    matches, matched_tx, unmatched = [], {}, 0
    for a in arrivals:
        lst = by_type.get(a.type)
        if not lst:
            unmatched += 1
            continue
        p = ptr[a.type]
        j = None
        if a.type == 3 and delay is not None:
            t_sender = a.ms + offset if sender_is_join else a.ms - offset
            best = None
            for k, t in enumerate(lst):
                if t.seq != a.seq or id(t) in matched_tx:
                    continue
                err = abs(t_sender - t.ms - delay)
                if best is None or err < best:
                    best, j = err, k
            if best is not None and best > 400:       # no copy was sent anywhere near that time
                j = None
        else:
            for k in range(p, min(len(lst), p + AHEAD)):
                if lst[k].seq == a.seq and id(lst[k]) not in matched_tx:
                    j = k
                    break
            if j is None:
                for k in range(p - 1, max(-1, p - BACK) - 1, -1):
                    if lst[k].seq == a.seq and id(lst[k]) not in matched_tx:
                        j = k
                        break
        if j is None:
            unmatched += 1
            continue
        tx = lst[j]
        m = (tx.ms, a.ms, a.type, a.seq, a.kind)
        matches.append(m)
        matched_tx[id(tx)] = m
        if j >= p and not (a.type == 3 and delay is not None):
            ptr[a.type] = j + 1
    return matches, unmatched, matched_tx


def _offset_from_matches(m_hj, m_jh):
    """d_hj, d_jh from the matched STATE packets; returns (offset_ms, latency_min_ms) or (None, None)."""
    dhj = [m[1] - m[0] for m in m_hj if m[2] == 2]
    djh = [m[1] - m[0] for m in m_jh if m[2] == 2]
    if not dhj or not djh:
        return None, None
    a, b = min(dhj), min(djh)
    return (a - b) / 2.0, (a + b) / 2.0


# ------------------------------------------------------------------------------------------------
# small helpers
# ------------------------------------------------------------------------------------------------
def _percentiles(values):
    vals = sorted(values)
    n = len(vals)
    if not n:
        return {"n": 0, "p50": 0.0, "p95": 0.0, "p99": 0.0, "max": 0.0}
    def at(q):
        return vals[int(round(q * (n - 1)))]
    return {"n": n, "p50": at(0.50), "p95": at(0.95), "p99": at(0.99), "max": vals[-1]}


def _to_host(ms, is_join, offset):
    return ms - offset if is_join else ms


def _hitch_dt(rec):
    for tok in rec.f:
        if tok.startswith("dt="):
            try:
                return float(tok[3:])
            except ValueError:
                return None
    return None


# ------------------------------------------------------------------------------------------------
# steps 2-6
# ------------------------------------------------------------------------------------------------
def _delivery(tx_list, matched_tx):
    out = {}
    for name, ptype in DELIVERY_TYPES:
        sent = sum(1 for t in tx_list if t.type == ptype)
        got = sum(1 for t in tx_list if t.type == ptype and id(t) in matched_tx)
        out[name] = {"sent": sent, "matched": got, "lost": sent - got,
                     "loss_pct": (100.0 * (sent - got) / sent) if sent else 0.0}
    return out


def _loss_runs(tx_list, matched_tx, offset, sender_is_join):
    """The longest 5 runs of consecutive lost STATE packets (in TX order), host-clock times."""
    runs = []
    cur = []
    for t in tx_list:
        if t.type != 2:
            continue
        if id(t) in matched_tx:
            if cur:
                runs.append(cur)
                cur = []
        else:
            cur.append(t)
    if cur:
        runs.append(cur)
    out = []
    for run in runs:
        start = _to_host(run[0].ms, sender_is_join, offset)
        end = _to_host(run[-1].ms, sender_is_join, offset)
        out.append({"start_host_ms": start, "dur_ms": end - start, "count": len(run)})
    out.sort(key=lambda r: (-r["count"], r["start_host_ms"]))
    return out[:5]


def _event_groups(tx_list):
    """Group a console's TX EVENT lines into logical events: the copies of one event are sent back
    to back with the same (seq, aux); a new (seq, aux) starts a new event (also after a seq wrap)."""
    groups = []
    cur = []
    cur_key = None
    for t in tx_list:
        if t.type != 3:
            continue
        key = (t.seq, t.aux)
        if cur and key == cur_key:
            cur.append(t)
        else:
            if cur:
                groups.append(cur)
            cur = [t]
            cur_key = key
    if cur:
        groups.append(cur)
    return groups


def _events(tx_list, matched_tx, offset, sender_is_join, sender_name):
    out = []
    for group in _event_groups(tx_list):
        copies_sent = len(group)
        copies_arrived = sum(1 for t in group if id(t) in matched_tx)
        delivered = copies_arrived >= 1
        first_arrived = id(group[0]) in matched_tx
        out.append({
            "sender": sender_name,
            "seq": group[0].seq,
            "aux": "%04x" % (group[0].aux & 0xFFFF),
            "sent_at_host_ms": _to_host(group[0].ms, sender_is_join, offset),
            "copies_sent": copies_sent,
            "copies_arrived": copies_arrived,
            "delivered": delivered,
            "only_by_repeat": delivered and not first_arrived,
        })
    return out


def _gaps(receiver_name, receiver_log, receiver_is_join, sender_log, sender_is_join, offset):
    """Silent gaps > 250 ms on one receiver, on the host clock, with the cause."""
    peer_player = 0 if receiver_is_join else 1
    arrivals = [p for p in receiver_log.pkts
                if p.kind == "RX" and p.type == 2 and p.player == peer_player]
    sender_state = [_to_host(t.ms, sender_is_join, offset)
                    for t in sender_log.pkts if t.kind == "TX" and t.type == 2]
    hitches = []
    for r in sender_log.recs:            # H lines are not packet lines, so not in .pkts
        if r.kind != "H":
            continue
        dt = _hitch_dt(r)
        if dt is not None:
            hitches.append({"ms": _to_host(r.ms, sender_is_join, offset), "dt_ms": dt})

    times = [_to_host(p.ms, receiver_is_join, offset) for p in arrivals]
    gaps = []
    for t0, t1 in zip(times, times[1:]):
        dur = t1 - t0
        if dur <= 250:
            continue
        lo, hi = t0 - 60, t1 - 8
        tx_in_gap = sum(1 for t in sender_state if lo <= t <= hi)
        expected = dur / 50.0
        cause = "air" if tx_in_gap >= 0.6 * expected else "sender-stall"
        gaps.append({
            "receiver": receiver_name,
            "t0": t0,
            "t1": t1,
            "dur_ms": dur,
            "cause": cause,
            "sender_tx_in_gap": tx_in_gap,
            "expected_tx": round(expected, 2),
            "sender_hitches": [h for h in hitches if t0 <= h["ms"] <= t1 + 100],
        })
    return gaps


def _clock_drift(m_hj, m_jh, offset):
    """Offset from the first and last 25% of the matched STATE packets, as ppm."""
    pts = []        # (host_time_ms, direction, rx_minus_tx)
    for m in m_hj:
        if m[2] == 2:
            pts.append((m[0], "hj", m[1] - m[0]))
    for m in m_jh:
        if m[2] == 2:
            pts.append((m[0] - offset, "jh", m[1] - m[0]))
    pts.sort(key=lambda p: p[0])
    n = len(pts)
    k = n // 4
    if k < 1 or 2 * k > n:
        return 0.0

    def window_offset(win):
        dhj = [d for _t, dr, d in win if dr == "hj"]
        djh = [d for _t, dr, d in win if dr == "jh"]
        if not dhj or not djh:
            return None
        return (min(dhj) - min(djh)) / 2.0

    early, late = pts[:k], pts[-k:]
    off_e, off_l = window_offset(early), window_offset(late)
    if off_e is None or off_l is None:
        return 0.0
    t_e = sum(p[0] for p in early) / len(early)
    t_l = sum(p[0] for p in late) / len(late)
    dt = t_l - t_e
    if dt <= 0:
        return 0.0
    return (off_l - off_e) / dt * 1e6


def analyse_pair(host, join):
    """Compare the host log and the join ('client') log; returns the report dict."""
    htx, jtx = _tx_records(host), _tx_records(join)          # host sends, join sends
    jarv = _arrival_records(join, 0)                        # join receives from host (player 0)
    harv = _arrival_records(host, 1)                        # host receives from join (player 1)

    # the offset comes from the order-matched packets; EVENT copies are then re-matched by time (they share one seq)
    m_hj, u_hj, mt_hj = _match(htx, jarv, 0.0, False)
    m_jh, u_jh, mt_jh = _match(jtx, harv, 0.0, True)
    offset, latency_min = _offset_from_matches(m_hj, m_jh)
    if offset is None:                  # no STATE went both ways: cannot align the clocks
        offset, latency_min = 0.0, 0.0
    else:
        m_hj, u_hj, mt_hj = _match(htx, jarv, offset, False, latency_min)
        m_jh, u_jh, mt_jh = _match(jtx, harv, offset, True, latency_min)

    # ---- step 2: latency (STATE), each on the host clock
    lat_hj = [(m[1] - m[0]) - offset for m in m_hj if m[2] == 2]
    lat_jh = [(m[1] - m[0]) + offset for m in m_jh if m[2] == 2]

    # ---- step 3: delivery and lost runs
    delivery = {"host->join": _delivery(htx, mt_hj), "join->host": _delivery(jtx, mt_jh)}
    loss_runs = {
        "host->join": _loss_runs(htx, mt_hj, offset, False),
        "join->host": _loss_runs(jtx, mt_jh, offset, True),
    }

    # ---- step 4: events
    events = _events(htx, mt_hj, offset, False, "host") + _events(jtx, mt_jh, offset, True, "join")
    events.sort(key=lambda e: (e["sent_at_host_ms"], e["sender"], e["seq"]))
    undelivered = [e for e in events if not e["delivered"]]

    # ---- step 5: silent gaps
    gaps = (_gaps("host", host, False, join, True, offset)
            + _gaps("join", join, True, host, False, offset))
    gaps.sort(key=lambda g: g["t0"])

    # ---- step 6: scene mismatch, clock drift
    scene_mismatch = sum(1 for s in host.summaries
                         if s.d.get("live") == 1 and s.me_scene != s.peer_scene)
    drift = _clock_drift(m_hj, m_jh, offset)

    return {
        "offset_ms": offset,
        "latency_min_ms": latency_min,
        "latency_hj": _percentiles(lat_hj),
        "latency_jh": _percentiles(lat_jh),
        "delivery": delivery,
        "loss_runs": loss_runs,
        "events": events,
        "events_undelivered": undelivered,
        "gaps": gaps,
        "unmatched_arrivals": {"host->join": u_hj, "join->host": u_jh},
        "scene_mismatch_s": scene_mismatch,
        "clock_drift_ppm": drift,
    }


# ------------------------------------------------------------------------------------------------
# markdown
# ------------------------------------------------------------------------------------------------
def _s(ms):
    return "%.3f" % (ms / 1000.0)


def pair_markdown(d, host_name="host", join_name="join"):
    """Readable report of analyse_pair()."""
    L = []
    L.append("# Pair log report: host = %s, join = %s" % (host_name, join_name))
    L.append("")

    # Clocks
    L.append("## Clocks")
    L.append("")
    L.append("- Clock offset (join clock minus host clock): %.1f ms" % d["offset_ms"])
    L.append("- Minimum one-way latency: %.1f ms" % d["latency_min_ms"])
    L.append("- Clock drift: %.2f ppm (%.2f ms per hour)" % (
        d["clock_drift_ppm"], d["clock_drift_ppm"] * 3.6))
    L.append("")

    # Latency
    L.append("## Latency (STATE packets, ms)")
    L.append("")
    L.append("| direction | n | p50 | p95 | p99 | max |")
    L.append("|---|---:|---:|---:|---:|---:|")
    for label, key in (("host -> join", "latency_hj"), ("join -> host", "latency_jh")):
        s = d[key]
        L.append("| %s | %d | %.1f | %.1f | %.1f | %.1f |" % (
            label, s["n"], s["p50"], s["p95"], s["p99"], s["max"]))
    L.append("")

    # Delivery
    L.append("## Delivery")
    L.append("")
    L.append("| direction | type | sent | lost | loss % |")
    L.append("|---|---|---:|---:|---:|")
    for direction in DIRECTIONS:
        for name, _ptype in DELIVERY_TYPES:
            s = d["delivery"][direction][name]
            L.append("| %s | %s | %d | %d | %.1f |" % (
                direction, name, s["sent"], s["lost"], s["loss_pct"]))
    L.append("")
    for direction in DIRECTIONS:
        runs = d["loss_runs"][direction]
        if runs:
            L.append("Longest lost STATE runs, %s:" % direction)
            for r in runs:
                L.append("- %d consecutive, at %s s, spanning %.0f ms" % (
                    r["count"], _s(r["start_host_ms"]), r["dur_ms"]))
            L.append("")
    ua = sum(d["unmatched_arrivals"].values())
    if ua:
        L.append("Unmatched arrivals (no send record to blame them on): host->join %d, join->host %d."
                 % (d["unmatched_arrivals"]["host->join"], d["unmatched_arrivals"]["join->host"]))
        L.append("")

    # Events
    L.append("## Events")
    L.append("")
    if not d["events"]:
        L.append("No EVENT packets were sent.")
    else:
        for e in d["events"]:
            if not e["delivered"]:
                status = "**NEVER DELIVERED** (%d of %d copies arrived)" % (
                    e["copies_arrived"], e["copies_sent"])
            elif e["only_by_repeat"]:
                status = "ONLY BY REPEAT (%d of %d copies arrived, the first one was lost)" % (
                    e["copies_arrived"], e["copies_sent"])
            else:
                status = "delivered (%d of %d copies arrived)" % (
                    e["copies_arrived"], e["copies_sent"])
            L.append("- %s seq %d aux %s at %s s: %s" % (
                e["sender"], e["seq"], e["aux"], _s(e["sent_at_host_ms"]), status))
    L.append("")

    # Gaps
    L.append("## Silent gaps")
    L.append("")
    if not d["gaps"]:
        L.append("No silent gap longer than 250 ms.")
    else:
        L.append("| who was silent | when (s, host clock) | dur (ms) | cause | sender hitches |")
        L.append("|---|---|---:|---|---|")
        for g in d["gaps"]:
            who = "%s (heard nothing from %s)" % (
                g["receiver"], "host" if g["receiver"] == "join" else "join")
            if g["cause"] == "air":
                cause = "the air lost the packets (sender kept sending %d of ~%.0f)" % (
                    g["sender_tx_in_gap"], g["expected_tx"])
            else:
                cause = "the SENDER stalled (sent only %d of ~%.0f)" % (
                    g["sender_tx_in_gap"], g["expected_tx"])
            hh = ", ".join("%.1f ms at %s s" % (h["dt_ms"], _s(h["ms"]))
                           for h in g["sender_hitches"]) or "none"
            L.append("| %s | %s - %s | %.0f | %s | %s |" % (
                who, _s(g["t0"]), _s(g["t1"]), g["dur_ms"], cause, hh))
    L.append("")

    # Verdict
    L.append("## Verdict")
    L.append("")
    for line in _verdict(d):
        L.append("- " + line)
    L.append("")
    return "\n".join(L)


def _verdict(d):
    out = []
    events = d["events"]
    und = d["events_undelivered"]
    if not events:
        out.append("No events were sent.")
    elif und:
        out.append("%d event%s never arrived (of %d sent)." % (
            len(und), "" if len(und) == 1 else "s", len(events)))
    else:
        out.append("All %d events arrived." % len(events))
    rep = sum(1 for e in events if e["only_by_repeat"])
    if rep:
        out.append("%d event%s arrived only because the copies were repeated (first copy lost)."
                   % (rep, "" if rep == 1 else "s"))
    for direction in DIRECTIONS:
        for name, _ptype in DELIVERY_TYPES:
            s = d["delivery"][direction][name]
            if s["sent"] and s["loss_pct"] > 10:
                out.append("Loss above 10%% in direction %s: %s %.1f%% (%d of %d lost)."
                           % (direction, name, s["loss_pct"], s["lost"], s["sent"]))
    gaps = d["gaps"]
    if gaps:
        worst = max(gaps, key=lambda g: g["dur_ms"])
        if worst["cause"] == "air":
            why = "the air lost the packets"
        else:
            why = "a stall on the %s console (the sender stopped sending)" % (
                "host" if worst["receiver"] == "join" else "join")
        out.append("The worst silent gap was %.0f ms at %s s (%s heard nothing), caused by %s."
                   % (worst["dur_ms"], _s(worst["t0"]), worst["receiver"], why))
        airs = sum(1 for g in gaps if g["cause"] == "air")
        out.append("%d silent gap%s over 250 ms: %d caused by the air, %d by a sender stall."
                   % (len(gaps), "" if len(gaps) == 1 else "s", airs, len(gaps) - airs))
    else:
        out.append("No silent gap longer than 250 ms.")
    for direction in DIRECTIONS:
        runs = d["loss_runs"][direction]
        if runs and runs[0]["count"] >= 3:
            out.append("Worst lost run, %s: %d STATE packets in a row at %s s."
                       % (direction, runs[0]["count"], _s(runs[0]["start_host_ms"])))
    if d["scene_mismatch_s"]:
        out.append("The two consoles disagreed about the scene for %d s." % d["scene_mismatch_s"])
    ua = sum(d["unmatched_arrivals"].values())
    if ua:
        out.append("%d arrival%s had no matching send record." % (ua, "" if ua == 1 else "s"))
    if abs(d["clock_drift_ppm"]) > 100:
        out.append("Clock drift is %.1f ppm: the offset estimate is not stable over the session."
                   % d["clock_drift_ppm"])
    return out


# ------------------------------------------------------------------------------------------------
# merged timeline CSV
# ------------------------------------------------------------------------------------------------
def timeline_csv(host, join, offset_ms, path):
    """Both logs' every record (all kinds) on the host clock, sorted by time, as CSV."""
    rows = []
    for i, r in enumerate(host.recs):
        rows.append((r.ms, 0, i, "host", r))
    for i, r in enumerate(join.recs):
        rows.append((r.ms - offset_ms, 1, i, "join", r))
    rows.sort(key=lambda x: (x[0], x[1], x[2]))
    with open(path, "w", newline="", encoding="utf-8") as fh:
        w = csv.writer(fh)
        w.writerow(["t_host_ms", "console", "kind", "frame", "text"])
        for t, _c, _i, name, r in rows:
            if isinstance(t, float) and t.is_integer():
                t = int(t)
            w.writerow([t, name, r.kind, r.frame, r.raw])


# ------------------------------------------------------------------------------------------------
# self-test
# ------------------------------------------------------------------------------------------------
def _pkt_line(kind, ms, ptype, seq, player):
    return "%s %d 60 %d %d %d 01 0 0 0 0 0000" % (kind, ms, ptype, seq, player)


def _selftest():
    host_txt = ["# role host", "# giftlog 1"]
    join_txt = ["# role client", "# giftlog 1"]
    for i in range(5):
        host_txt.append(_pkt_line("TX", 1000 + 50 * i, 2, i, 0))      # host sends STATE
        host_txt.append(_pkt_line("RX", 1020 + 50 * i, 2, i, 1))      # host hears join
        join_txt.append(_pkt_line("RX", 6010 + 50 * i, 2, i, 0))      # join hears host
        join_txt.append(_pkt_line("TX", 6010 + 50 * i, 2, i, 1))      # join sends STATE
    host = parse_text("\n".join(host_txt))
    join = parse_text("\n".join(join_txt))

    d = analyse_pair(host, join)
    assert d["offset_ms"] == 5000.0, d["offset_ms"]
    assert d["latency_min_ms"] == 10.0, d["latency_min_ms"]
    assert d["latency_hj"]["n"] == 5 and d["latency_jh"]["n"] == 5
    assert d["latency_hj"]["max"] == 10.0 and d["latency_jh"]["max"] == 10.0
    for direction in DIRECTIONS:
        for name in ("STATE", "EVENT", "ENEMY", "HELLO"):
            st = d["delivery"][direction][name]
            assert st["lost"] == 0 and st["loss_pct"] == 0.0, (direction, name, st)
    assert sum(d["unmatched_arrivals"].values()) == 0, d["unmatched_arrivals"]
    assert d["gaps"] == [] and d["loss_runs"]["host->join"] == []
    print("selftest 1 (clean pair): offset %.1f ms, min latency %.1f ms, no loss: OK"
          % (d["offset_ms"], d["latency_min_ms"]))

    # drop the join's RX for seq 2: the host's STATE seq 2 is now lost (host->join, one packet)
    join_txt = [ln for ln in join_txt if not (ln.startswith("RX 6110 ") and " 2 2 0 " in ln)]
    join2 = parse_text("\n".join(join_txt))
    d2 = analyse_pair(host, join2)
    assert d2["delivery"]["host->join"]["STATE"]["lost"] == 1, d2["delivery"]["host->join"]["STATE"]
    assert d2["delivery"]["join->host"]["STATE"]["lost"] == 0
    assert d2["offset_ms"] == 5000.0 and d2["latency_min_ms"] == 10.0
    assert d2["loss_runs"]["host->join"][0]["count"] == 1
    assert d2["loss_runs"]["host->join"][0]["start_host_ms"] == 1100
    print("selftest 2 (one STATE lost host->join): lost %d, run at %.0f ms: OK"
          % (d2["delivery"]["host->join"]["STATE"]["lost"],
             d2["loss_runs"]["host->join"][0]["start_host_ms"]))

    md = pair_markdown(d2)
    assert "## Clocks" in md and "## Latency" in md and "## Verdict" in md
    print("selftest 3 (markdown renders): OK")
    print("selftest OK")


# ------------------------------------------------------------------------------------------------
def main(argv):
    if len(argv) > 1 and argv[1] == "--selftest":
        _selftest()
        return 0
    if len(argv) < 3:
        print("usage: netlog_pair.py HOST.txt JOIN.txt   |   netlog_pair.py --selftest",
              file=sys.stderr)
        return 2
    host, join = parse(argv[1]), parse(argv[2])
    hname, jname = os.path.basename(host.path) or "host", os.path.basename(join.path) or "join"
    if host.role == "client" and join.role == "host":     # given in the wrong order
        host, join = join, host
        hname, jname = jname, hname
    print(pair_markdown(analyse_pair(host, join), hname, jname))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
