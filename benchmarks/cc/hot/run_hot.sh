#!/bin/bash
# usage (in the container): run_hot.sh <lim> <reps>  -> one line per (backend, variant, rep):
#   backend variant lim rep opt_ms sched_ms compile_ms output
# The variants of one repetition run next to each other, so that the drift of a shared machine
# reaches all of them alike; run in blocks (every repetition of one variant, then the next) they are
# not comparable. Magnitudes only: the machine is shared.
C=${CAMEL:-/work/dm/eval/out/latest/bin/camel}
cd "$(dirname "$0")"
lim=$1; reps=$2
tp=$(mktemp)
for r in $(seq 1 $reps); do
  for b in fvm nvm; do
    for v in plain indirect whole hotstages; do
      case $v in whole) passes="std::opt";; *) passes="";; esac
      out=$(timeout 300 $C a5_collatz_$v.cml $passes std::$b --arg lim=$lim --time-phases=$tp 2>/dev/null)
      echo "$b $v $lim $r $(node phase_ms.mjs $tp) $out"
    done
  done
done
rm -f $tp
