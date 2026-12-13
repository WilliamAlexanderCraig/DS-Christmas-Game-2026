#!/bin/bash
# Runs the duo key tests clean, then once per mutant; every mutant must make the suite fail.
cd "$(dirname "$0")/.." || exit 1
node tools/test_duo_keys.mjs || { echo "CLEAN RUN FAILED"; exit 1; }
bad=0
for m in repeat noDisplace noRelease noDedupe escape upGhost; do
  if DUO_MUTANT=$m node tools/test_duo_keys.mjs >/dev/null 2>&1; then
    echo "mutant $m: SURVIVED (test gap)"; bad=1
  else
    echo "mutant $m: caught"
  fi
done
exit $bad
