#!/bin/bash
# Builds the net tests clean, then against deliberately broken copies of net.c / net.h: every mutant must FAIL the tests.
cd "$(dirname "$0")/.." || exit 1
SRC=fieldtest/source/net.c; HDR=fieldtest/include/net.h
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
build() { gcc -O1 -w -I"$1" tools/test_net.c "$2" -o "$3" 2>"$W/err" || { cat "$W/err"; return 1; }; }
build fieldtest/include $SRC "$W/clean" || exit 1
"$W/clean" | tail -3 || { echo "CLEAN RUN FAILED"; exit 1; }
bad=0
mutant() {   # name, file(net.c|net.h), sed expression
  mkdir -p "$W/m/$1"; cp $HDR "$W/m/$1/net.h"; cp $SRC "$W/m/$1/net.c"
  sed -i -E "$3" "$W/m/$1/$2"
  if cmp -s "$W/m/$1/$2" "$( [ $2 = net.c ] && echo $SRC || echo $HDR )"; then echo "mutant $1: sed changed nothing"; bad=1; return; fi
  if build "$W/m/$1" "$W/m/$1/net.c" "$W/m/$1/t" && "$W/m/$1/t" >/dev/null 2>&1; then echo "mutant $1: SURVIVED (test gap)"; bad=1; else echo "mutant $1: caught"; fi
}
mutant noDedupe      net.c 's/n->evSeen\[i\] == key && \(uint32_t\)\(nowMs - n->evSeenAt\[i\]\) < NET_EVENT_SEEN_MS/0/'
mutant dedupeForever net.c 's/ && \(uint32_t\)\(nowMs - n->evSeenAt\[i\]\) < NET_EVENT_SEEN_MS//'
mutant noRepeats     net.h 's/NET_EVENT_REPEATS [0-9]+ /NET_EVENT_REPEATS 0 /'
mutant oldEnemyWins  net.c 's/if \(d <= 0\) \{ n->pktsDropped\+\+; NLOG\(n, NET_L_DROP_OLD, p\); return; \}   \/\* old or duplicate \*\//(void)d;/'
mutant hostTakesEnemy net.c 's/if \(n->role != NET_ROLE_CLIENT \|\| p->player != 0\)/if (0)/'
mutant enemyNeverStale net.c 's/ \|\| \(uint32_t\)\(nowMs - n->enemyMs\) > NET_TIMEOUT_MS//'
mutant noEnemySend   net.c 's/n->role == NET_ROLE_HOST && n->enemySet/0/'
mutant sceneLost      net.c 's/NET_AUX\(scene, /NET_AUX(0, /'
mutant eventAtMe     net.c 's/p.x = \(int16_t\)x8; p.z = \(int16_t\)z8;//'
mutant yLost         net.c 's/out\[i\+\+\] = \(uint8_t\)\(p->y & 0xFF\);/out[i++] = 0;/'
mutant idleLost       net.c 's/\| \(\(p->idle & 63\) << 2\)/| 0/'
mutant noUrgent      net.h 's/NET_URGENT_MS   16/NET_URGENT_MS   100000/'
mutant swingInKey    net.c 's/\(NET_AUX_SWING\(p->aux\) != 0\) << 10/NET_AUX_SWING(p->aux) << 10/'
mutant noTxLog       net.c 's/NLOG\(n, NET_L_TX, p\);//'
mutant noRxLog       net.c 's/NLOG\(n, NET_L_RX, p\);//'
mutant noJoinLog     net.c 's/if \(justJoined\) NLOG\(n, NET_L_JOIN, p\);//'
mutant noTimeoutLog  net.c 's/NLOG\(n, NET_L_TIMEOUT, &peer->cur\);//'
mutant noByeLog      net.c 's/NLOG\(n, NET_L_BYE, &p\);//'
mutant noDupLog      net.c 's/NLOG\(n, NET_L_DROP_DUPEV, p\); //'
mutant noOldLog      net.c 's/n->pktsDropped\+\+; NLOG\(n, NET_L_DROP_OLD, p\); return; \}   \/\* old or duplicate: drop \*\//n->pktsDropped++; return; }/'
mutant badWithPacket net.c 's/NLOG\(n, NET_L_DROP_BAD, 0\)/NLOG(n, NET_L_DROP_BAD, \&p)/'
exit $bad
