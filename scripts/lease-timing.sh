#!/usr/bin/env bash
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# The timing comparison of how a test run holds the host's tokens: no pool, a token per case, a lease.
# It measures time, so it belongs on a quiet host (the build host's measurement line), not on a shared
# container.
#
#   scripts/lease-timing.sh LEASE_TREE PER_CASE_TREE [ROUNDS] [TARGETS...]
#
#   LEASE_TREE      a built checkout with the lease (`test/tools/lease.mjs`)
#   PER_CASE_TREE   a built checkout of the commit before it, where every case asks the helper for a token
#   ROUNDS          how many times each condition is run (default 3; the three are interleaved)
#   TARGETS         what to run (default: the plan directories the 474-case subset was made of)
#
# Per round, in this order, one run of each and its wall clock and its `[PHASES]` / `[TOKEN]` lines:
#
#   nopool     LEASE_TREE, `CAMEL_TOKEN_DIR` unset: the runner's own parallelism, no pool
#   percase    PER_CASE_TREE, an empty pool of its own: a token per case, nobody else holding any
#   lease      LEASE_TREE, an empty pool of its own: one lease for the run
#   percase-c  PER_CASE_TREE, a pool of 24 of which a process holds 18 (the run has 6 for 8 jobs)
#   lease-c    LEASE_TREE, the same pool and the same holder
#
# What to read: `[PHASES]`'s "token take" for percase is the sum of the takes (milliseconds a case),
# for lease it is 0 per case; the wall clock of lease against nopool should not be worse than a fifth;
# in the `-c` runs the lease holds 6 and the per-case helper loses its time to the contended take.
# The load average before each run is printed with it: a run beside a busy neighbour is not a reading.
#
# Every run uses its own pool directory under `$TMPDIR` and removes it; nothing touches the host's
# /tmp/camel-tokens. Run it under `timeout`; each run is minutes at most on a quiet host.
set -u
lease_tree=${1:?lease tree}
old_tree=${2:?per-case tree}
rounds=${3:-3}
shift $(($# < 3 ? $# : 3))
targets=("$@")
[ "${#targets[@]}" -gt 0 ] || targets=(test/plans/feat/consistency test/plans/feat/format test/plans/feat/runtime test/plans/feat/effects test/plans/feat/gate)
work=$(mktemp -d)
holder=''
stop_holder() { [ -n "$holder" ] && pkill -P "$holder" 2> /dev/null; [ -n "$holder" ] && kill "$holder" 2> /dev/null; holder=''; }
trap 'stop_holder; rm -rf "$work"' EXIT

run() { # name tree pool(0|1) holds(0|18)
    local name=$1 tree=$2 pool=$3 holds=$4 log load t0 t1
    log="$work/$name.log"
    if [ "$pool" = 1 ]; then
        export CAMEL_TOKEN_DIR="$work/pool-$name" CAMEL_TOKENS=24 CAMEL_TOKEN_QUIET=1
        mkdir -p "$CAMEL_TOKEN_DIR"
    else
        unset CAMEL_TOKEN_DIR CAMEL_TOKENS
    fi
    if [ "$holds" -gt 0 ]; then
        bash "$tree/internal/tools/host-tokens.sh" run "$holds" -- sleep 3000 > /dev/null 2>&1 &
        holder=$!
        sleep 3
    fi
    load=$(cut -d' ' -f1-3 /proc/loadavg)
    t0=$(date +%s.%N)
    (cd "$tree" && node scripts/test.js "${targets[@]}" --jobs 8) > "$log" 2>&1
    t1=$(date +%s.%N)
    stop_holder
    printf '%-10s load[%s] wall %s s\n' "$name" "$load" "$(awk -v a="$t0" -v b="$t1" 'BEGIN { printf "%.1f", b - a }')"
    sed 's/\x1b\[[0-9;]*m//g' "$log" | grep -E '^\[(SUMMARY|PHASES|TOKEN)\]|INFO\] wall:' | cut -c1-300 | sed 's/^/    /'
}

for round in $(seq 1 "$rounds"); do
    echo "== round $round"
    run nopool "$lease_tree" 0 0
    run percase "$old_tree" 1 0
    run lease "$lease_tree" 1 0
    run percase-c "$old_tree" 1 18
    run lease-c "$lease_tree" 1 18
done
