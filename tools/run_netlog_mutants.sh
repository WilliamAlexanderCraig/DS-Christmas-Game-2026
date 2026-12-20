#!/bin/bash
# Builds the netlog test clean (PC, real files in a scratch dir), then against deliberately broken copies of netlog.c:
# every mutant must FAIL the test.
cd "$(dirname "$0")/.." || exit 1
SRC=fieldtest/source/netlog.c
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
build() { gcc -O1 -w -DNETLOG_TEST -Ifieldtest/include tools/test_netlog.c "$1" fieldtest/source/net.c fieldtest/source/nifi.c -o "$2" 2>"$W/err" || { cat "$W/err"; return 1; }; }
build $SRC "$W/clean" || exit 1
"$W/clean" | tail -5 || { echo "CLEAN RUN FAILED"; exit 1; }
bad=0
mutant() {   # name, sed expression
  cp $SRC "$W/$1.c"; sed -i -E "$2" "$W/$1.c"
  if cmp -s "$W/$1.c" $SRC; then echo "mutant $1: sed changed nothing"; bad=1; return; fi
  if build "$W/$1.c" "$W/$1" && "$W/$1" >/dev/null 2>&1; then echo "mutant $1: SURVIVED (test gap)"; bad=1; else echo "mutant $1: caught"; fi
}
mutant markNotSynced  's/if \(mark\) \{ L.marks\+\+; put\("MARK", "n=%d", L.marks\); flushAll\(\); \}/if (mark) { L.marks++; put("MARK", "n=%d", L.marks); }/'
mutant noLostLine     's/L.lostTotal \+= L.lost; L.lost = 0;//'
mutant lostNotCounted 's/L.lost\+\+; return; \}/return; }/'
mutant bigChunks      's/#define NLOG_CHUNK +512/#define NLOG_CHUNK      60000/'
mutant bigChunksBacklog 's/#define NLOG_CHUNK_BIG 2048/#define NLOG_CHUNK_BIG 60000/'
mutant noHitchLine    's/#define NLOG_HITCH_US  25000u/#define NLOG_HITCH_US  25000000u/'
mutant noSummary      's/if \(us - L.lastSumUs >= 1000000u\)/if (0)/'
mutant noJoinLine     's/case NET_L_JOIN:       put\("JOIN"[^;]*;/case NET_L_JOIN: break;/'
mutant noLeaveLine    's/case NET_L_TIMEOUT:    put\("LEAVE"[^;]*;/case NET_L_TIMEOUT: break;/'
mutant txAsRx         's/case NET_L_TX:         put\("TX"/case NET_L_TX:         put("RX"/'
mutant dropReasonLost 's/put\("DR", "old " PKT_FMT/put("DR", "xxx " PKT_FMT/'
mutant noClose        's/put\("#", "closed"\);//'
mutant fileNameReused 's/if \(stat\(path, &st\) != 0 && stat\(other, &st\) != 0\) break;/break;/'
exit $bad
