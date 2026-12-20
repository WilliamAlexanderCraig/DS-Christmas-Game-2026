"""netlog_parse.py - reads the session logs the DS writes to its SD card (fieldtest/source/netlog.c, docs/NETLOG.md).

    log = parse("giftlog/001_host.txt")
    log.role            'host' | 'client' (from the '# role' header line)
    log.build           the build stamp string
    log.recs            every non-comment line, in file order, as Rec
    log.pkts            only TX / TXF / RX / DR lines, as Pkt (a subclass of Rec)
    log.summaries       the 'S' lines as Summary (one per second)
    log.of('H')         all recs of one kind
    log.end_ms          the last timestamp in the file
    log.lost_lines      total lines the logger had to drop (sum of LOST lines): > 0 means the log has holes

Times are milliseconds since that console's log was opened. Two consoles' clocks are NOT synchronised.
"""
from dataclasses import dataclass, field
from typing import List, Optional, Dict

PKT_KINDS = ("TX", "TXF", "RX", "DR")
TYPE_NAMES = {1: "HELLO", 2: "STATE", 3: "EVENT", 4: "BYE", 5: "ENEMY"}


@dataclass
class Rec:
    kind: str
    ms: int
    frame: int
    f: List[str]          # the remaining whitespace-separated fields
    raw: str = ""


@dataclass
class Pkt(Rec):
    reason: str = ""      # DR only: old | self | role | dupev | bad
    type: int = 0
    seq: int = 0
    player: int = 0
    flags: int = 0
    x: int = 0            # 8.8 fixed point world units
    z: int = 0
    y: int = 0
    yaw: int = 0
    aux: int = 0

    @property
    def scene(self) -> int:           # STATE aux: scene is bits 0-1 and bit 15
        return (self.aux & 3) | (((self.aux >> 15) & 1) << 2)


@dataclass
class Summary(Rec):
    d: Dict[str, int] = field(default_factory=dict)   # loops hmax(0.1ms) wmax(0.1ms) rxsec quiet(ms) tx rx drop evdup ringdrop radiocb ...
    me: tuple = (0, 0)                                # 8.8 world units
    peer: tuple = (0, 0)
    me_scene: int = 0
    peer_scene: int = 0
    radio: str = ""


@dataclass
class Log:
    path: str = ""
    role: str = ""
    build: str = ""
    header: List[str] = field(default_factory=list)
    recs: List[Rec] = field(default_factory=list)
    pkts: List[Pkt] = field(default_factory=list)
    summaries: List[Summary] = field(default_factory=list)
    lost_lines: int = 0
    end_ms: int = 0
    bad_lines: int = 0    # lines that could not be parsed (a power cut can truncate the last one)

    def of(self, kind: str) -> List[Rec]:
        return [r for r in self.recs if r.kind == kind]

    def pk(self, kind: str, type: Optional[int] = None, player: Optional[int] = None) -> List[Pkt]:
        return [p for p in self.pkts if p.kind == kind and (type is None or p.type == type) and (player is None or p.player == player)]


def _pkt(kind, ms, fr, f, raw) -> Pkt:
    reason = ""
    if kind == "DR":
        reason = f[0]
        f = f[1:]
    p = Pkt(kind, ms, fr, f, raw, reason)
    if len(f) >= 9:
        p.type, p.seq, p.player = int(f[0]), int(f[1]), int(f[2])
        p.flags = int(f[3], 16)
        p.x, p.z, p.y, p.yaw = int(f[4]), int(f[5]), int(f[6]), int(f[7])
        p.aux = int(f[8], 16)
    elif not (kind == "DR" and reason == "bad"):
        raise ValueError("short packet line")
    return p


def _summary(ms, fr, f, raw) -> Summary:
    s = Summary("S", ms, fr, f, raw)
    scenes = []
    for tok in f:
        if "=" not in tok:
            continue
        k, v = tok.split("=", 1)
        if k == "radio":
            break
        if k in ("me", "peer"):
            a, b = v.split(",")
            setattr(s, k, (int(a), int(b)))
        elif k == "scene":
            scenes.append(int(v))
        else:
            s.d[k] = int(v)
    if len(scenes) >= 2:
        s.me_scene, s.peer_scene = scenes[0], scenes[1]
    if "radio=" in raw:
        s.radio = raw.split("radio=", 1)[1].strip()
    return s


def parse_text(text: str, path: str = "") -> Log:
    log = Log(path=path)
    for line in text.splitlines():
        line = line.rstrip("\r\n")
        if not line.strip():
            continue
        t = line.split()
        try:
            kind = t[0]
            ms, fr = int(t[1]), int(t[2])
            f = t[3:]
            if kind == "#":
                msg = " ".join(f)
                log.header.append(msg)
                if msg.startswith("role "):
                    log.role = msg.split()[1]
                elif msg.startswith("build "):
                    log.build = msg[6:]
                continue
            if kind in PKT_KINDS:
                r = _pkt(kind, ms, fr, f, line)
                log.pkts.append(r)
            elif kind == "S":
                r = _summary(ms, fr, f, line)
                log.summaries.append(r)
            else:
                r = Rec(kind, ms, fr, f, line)
                if kind == "LOST":
                    log.lost_lines += int(f[0])
            log.recs.append(r)
            log.end_ms = max(log.end_ms, ms)
        except (ValueError, IndexError):
            log.bad_lines += 1
    return log


def parse(path: str) -> Log:
    with open(path, "r", errors="replace") as fh:
        return parse_text(fh.read(), path)
