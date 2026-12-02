#!/bin/bash
# usage (in the container): run_hot.sh <lim> <reps>  -> one line per (backend, variant, rep):
#   backend variant lim rep opt_ms sched_ms compile_ms output
# Magnitudes only: the machine is shared.
C=${CAMEL:-/work/dm/eval/out/latest/bin/camel}
cd "$(dirname "$0")"
lim=$1; reps=$2
for b in fvm nvm; do
  for v in plain whole hotstages; do
    case $v in whole) passes="std::opt";; *) passes="";; esac
    for r in $(seq 1 $reps); do
      out=$(timeout 300 $C a5_collatz_$v.cml $passes std::$b --arg lim=$lim --time-phases=/tmp/tp.$$.json 2>/dev/null)
      echo "$b $v $lim $r $(node phase_ms.mjs /tmp/tp.$$.json) $out"
    done
  done
done
rm -f /tmp/tp.$$.json
