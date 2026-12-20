#!/usr/bin/env python3
"""netlog_merge.py - read the session logs from the two consoles' SD cards and say what the radio did.

    python3 tools/netlog_merge.py 001_host.txt 001_join.txt -o report.md --timeline merged.csv
    python3 tools/netlog_merge.py 001_host.txt             # one console only: its half of the report

The two files can be given in either order (the role is read from each file's '# role' line).
See docs/NETLOG.md for the format and for what each section means.
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from netlog_parse import parse            # noqa: E402
from netlog_report import report_single   # noqa: E402


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("files", nargs="+", help="one or two log files (host / join)")
    ap.add_argument("-o", "--out", help="write the report here (markdown); default: print it")
    ap.add_argument("--timeline", help="also write both logs merged on one time axis as CSV (needs two files)")
    a = ap.parse_args(argv)
    if len(a.files) > 2:
        ap.error("give one or two log files")
    logs = [parse(f) for f in a.files]
    names = [os.path.basename(f) for f in a.files]
    parts = ["# Multiplayer session report", ""]
    for log, name in zip(logs, names):
        if log.role not in ("host", "client"):
            parts.append("**%s: no '# role' line found: not a giftlog file, or the header was cut off.**\n" % name)
    if len(logs) == 2:
        roles = sorted(l.role for l in logs)
        if roles != ["client", "host"]:
            print("need one host and one client log, got: %s" % ", ".join(l.role or "?" for l in logs), file=sys.stderr)
            return 2
        host, join = (logs[0], logs[1]) if logs[0].role == "host" else (logs[1], logs[0])
        hname, jname = (names[0], names[1]) if logs[0].role == "host" else (names[1], names[0])
        from netlog_pair import analyse_pair, pair_markdown, timeline_csv
        d = analyse_pair(host, join)
        parts.append(pair_markdown(d, hname, jname))
        parts.append("")
        parts.append(report_single(host, hname))
        parts.append("")
        parts.append(report_single(join, jname))
        if a.timeline:
            timeline_csv(host, join, d["offset_ms"], a.timeline)
            parts.append("\nTimeline written to `%s`." % a.timeline)
    else:
        parts.append(report_single(logs[0], names[0]))
        if a.timeline:
            print("--timeline needs two log files", file=sys.stderr)
    text = "\n".join(parts) + "\n"
    if a.out:
        with open(a.out, "w") as fh:
            fh.write(text)
        print("wrote %s (%d lines)" % (a.out, text.count("\n")))
    else:
        print(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
