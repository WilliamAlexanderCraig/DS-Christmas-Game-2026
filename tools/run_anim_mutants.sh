#!/bin/bash
# The animation-sync test must pass on the real code and FAIL on each deliberately broken copy.
cd "$(dirname "$0")/.." || exit 1
S=fieldtest/source; H=fieldtest/include
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
build() { gcc -O1 -w -I"$1" tools/test_anim.c "$1/anim.c" "$1/net.c" "$1/peer.c" -lm -o "$2" 2>"$W/err" || { cat "$W/err"; return 1; }; }
mkdir -p "$W/clean"; cp $S/anim.c $S/net.c $S/peer.c $H/*.h "$W/clean/"
build "$W/clean" "$W/clean/t" || exit 1
"$W/clean/t" | tail -1 || { echo "CLEAN RUN FAILED"; "$W/clean/t"; exit 1; }
bad=0
mutant() {   # name, file, sed expression
  mkdir -p "$W/$1"; cp $S/anim.c $S/net.c $S/peer.c $H/*.h "$W/$1/"
  sed -i -E "$3" "$W/$1/$2"
  if cmp -s "$W/$1/$2" "$W/clean/$2"; then echo "mutant $1: sed changed nothing"; bad=1; return; fi
  if build "$W/$1" "$W/$1/t" && "$W/$1/t" >/dev/null 2>&1; then echo "mutant $1: SURVIVED (test gap)"; bad=1; else echo "mutant $1: caught"; fi
}
mutant noUrgent      net.h  's/NET_URGENT_MS   16/NET_URGENT_MS   100000/'
mutant noLatencyComp net.h  's/NET_ANIM_LAT_FRAMES 1 /NET_ANIM_LAT_FRAMES 0 /'
mutant overComp      net.h  's/NET_ANIM_LAT_FRAMES 1 /NET_ANIM_LAT_FRAMES 3 /'
mutant noSnap        anim.c 's/d > 3 \|\| d < -3/0/g'
mutant noGaitNudge   anim.c 's/wrapErr\(tgt - \*cur\) \* 0.25f/0.0f/'
mutant noIdleSync    anim.c 's/err > 0.06f \|\| err < -0.06f \? err : err \* 0.2f/0.0f/'
mutant noExtrapolate peer.c 's/if \(age > 100\) age = 100;/age = 0;/'
mutant slowY         peer.c 's/PEER_TAU_Y_MS  35/PEER_TAU_Y_MS  400/'
mutant noMovingFlag  net.h  's/NET_F_MOVING = 1 << 5,/NET_F_MOVING = 0,/'
exit $bad
