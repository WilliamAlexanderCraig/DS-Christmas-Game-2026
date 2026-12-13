#!/bin/bash
# Runs the relay tests clean, then once per mutant; every mutant must make the suite fail.
cd "$(dirname "$0")/.." || exit 1
PY=${PY:-/opt/hermes/.venv/bin/python3}
$PY -W ignore tools/test_mp_relay.py >/tmp/relay_clean.log 2>&1 || { echo "CLEAN RUN FAILED"; tail -20 /tmp/relay_clean.log; exit 1; }
tail -2 /tmp/relay_clean.log
bad=0
for m in echo noroom text nolimit block origin; do
  if RELAY_MUTANT=$m timeout 120 $PY -W ignore tools/test_mp_relay.py >/dev/null 2>&1; then
    echo "mutant $m: SURVIVED (test gap)"; bad=1
  else
    echo "mutant $m: caught"
  fi
done
exit $bad
