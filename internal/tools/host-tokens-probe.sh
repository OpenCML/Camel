#!/usr/bin/env bash
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# Two runs of the same width against one pool: the first is served its whole width, the second waits in
# the pool's queue and is served only when the first gives its tokens back. That order is the reading the
# core accounting is judged by -- a run is in the pool or in its queue, and the queue is visible -- and it
# is what a pool counted in hours of runs could not show: a run that took a part of its width and grew into
# the rest was never queued, so the machine was filled by halves of runs.
#
#   host-tokens-probe.sh [--cores N] [--hold S] [--pool N]
#
#   --cores N   what each run asks for (default: two fifths of the pool, at least two)
#   --hold S    how long the first run keeps its width, in seconds (default 20)
#   --pool N    run against a pool of N tokens under a temporary host home instead of this host's pool.
#               A private pool is evidence about the script and not about this host: the host's own pool
#               is the reading to hand to a decision, and it takes N tokens for as long as the probe runs.
#
# One line per event: time, run, what happened, and the pool's own census. The last line says whether the
# second run was served only after the first returned. Uses the script beside this one (`host-tokens.sh`),
# so it measures what the tree carries; a host whose installed copy is older is a different reading.

set -u

here=$(cd "$(dirname "$0")" && pwd)
tokens="$here/host-tokens.sh"
[ -r "$tokens" ] || { echo "host-tokens-probe: $tokens is missing" >&2; exit 2; }

cores=''; hold=20; pool=''
while [ "$#" -gt 0 ]; do
    case "$1" in
        --cores) cores="${2:-}"; shift 2 ;;
        --hold) hold="${2:-}"; shift 2 ;;
        --pool) pool="${2:-}"; shift 2 ;;
        *) echo "host-tokens-probe: unknown argument '$1' (--cores N, --hold S, --pool N)" >&2; exit 2 ;;
    esac
done
case "$cores" in
    '') ;;
    *[!0-9]*|0) echo "host-tokens-probe: --cores is not a positive number: '$cores'" >&2; exit 2 ;;
esac
case "$hold" in
    ''|*[!0-9]*) echo "host-tokens-probe: --hold is not a number of seconds: '$hold'" >&2; exit 2 ;;
esac
case "$pool" in
    '') ;;
    *[!0-9]*|0) echo "host-tokens-probe: --pool is not a positive number: '$pool'" >&2; exit 2 ;;
esac

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
log="$work/events"
: > "$log"

# A pool of its own: a temporary host home, so the probe neither takes this host's serve lock nor reads a
# pool another lane is using. The size is the probe's only decision here.
if [ -n "$pool" ]; then
    CAMEL_HOST_HOME="$work/host"
    CAMEL_TOKEN_DIR="$work/pool"
    CAMEL_TOKENS="$pool"
    export CAMEL_HOST_HOME CAMEL_TOKEN_DIR CAMEL_TOKENS
fi
size=$(CAMEL_TOKEN_DIR="${CAMEL_TOKEN_DIR:-/tmp/camel-tokens}" bash "$tokens" show | sed -n 's/.*size=\([0-9][0-9]*\).*/\1/p' | head -1)
case "$size" in ''|*[!0-9]*) size=0 ;; esac
[ "$size" -ge 2 ] || { echo "host-tokens-probe: the pool says its size is '$size'; a probe of two runs needs two tokens" >&2; exit 2; }
if [ -z "$cores" ]; then
    cores=$((size * 2 / 5))
    [ "$cores" -ge 2 ] || cores=2
fi

now() { date +%H:%M:%S.%3N; }
say() { printf '%s %s\n' "$(now)" "$*" | tee -a "$log"; }
census() {
    # The pool's own accounting, on one line: in use, free, and how many are queued for it.
    local line
    line=$(CAMEL_TOKEN_QUIET=1 bash "$tokens" show | grep -m1 '^free=' || true)
    printf 'pool %s' "${line:-unreadable}"
    local q
    q=$(find "${CAMEL_TOKEN_DIR:-/tmp/camel-tokens}/queue" -name 't-*' -type f 2>/dev/null | wc -l)
    printf ', queued %s\n' "$q"
}

# `run` is served its tokens before it starts the command, so the command's first line is the moment the
# run was served: the probe takes its times there rather than from when the wrapper was started.
served_at() {
    local name="$1" seconds="$2"
    CAMEL_LANE="probe-$name" CAMEL_TOKEN_QUIET=1 CAMEL_TOKEN_WAIT_S="${CAMEL_TOKEN_WAIT_S:-300}" \
        bash "$tokens" run "$cores" -- sh -c 'printf "%s %s served\n" "$(date +%H:%M:%S.%3N)" "$1" >> "$2"; sleep "$3"' _ "$name" "$log" "$seconds" \
        > /dev/null
    printf '%s %s ended\n' "$(now)" "$name" >> "$log"
}

say "probe: pool ${size} token(s), each run asks for ${cores}, the first holds for ${hold} s"
say "start a (asks ${cores})"
served_at a "$hold" &
first=$!
# Waited for by its own line, not by a sleep: a loaded host can take a second to be served even with the
# pool empty, and a probe that slept instead would measure the sleep.
i=0
while [ "$i" -lt 600 ]; do
    grep -q '^[0-9:.]* a served$' "$log" && break
    i=$((i + 1)); sleep 0.1
done
grep -q ' a served$' "$log" || { echo "host-tokens-probe: the first run was never served; pool: $(census)" >&2; wait "$first" 2>/dev/null; exit 1; }
say "start b (asks ${cores})"
served_at b "$hold" &
second=$!
sleep 2
say "while b waits: $(census)"
first_served=$(sed -n 's/^\([0-9:.]*\) a served$/\1/p' "$log" | head -1)
first_ended=$(sed -n 's/^\([0-9:.]*\) a ended$/\1/p' "$log" | head -1)
second_served=$(sed -n 's/^\([0-9:.]*\) b served$/\1/p' "$log" | head -1)
wait "$first" 2>/dev/null || true
i=0
while [ "$i" -lt 600 ]; do
    grep -q ' b served$' "$log" && break
    i=$((i + 1)); sleep 0.1
done
if [ -z "$second_served" ]; then
    second_served=$(sed -n 's/^\([0-9:.]*\) b served$/\1/p' "$log" | head -1)
fi
wait "$second" 2>/dev/null || true
first_ended=$(sed -n 's/^\([0-9:.]*\) a ended$/\1/p' "$log" | head -1)
say "after: $(census)"
say "a served ${first_served:-?}, a ended ${first_ended:-?}, b served ${second_served:-?}"
# The order that is the point: b was served after a ended, and neither waited out its time.
if [ -n "$second_served" ] && [ -n "$first_ended" ] && [ "$second_served" \> "$first_ended" ]; then
    say "probe: ok -- b was served only after a returned its ${cores} token(s)"
    exit 0
fi
say "probe: FAIL -- b was served at ${second_served:-never} and a ended at ${first_ended:-never}: the queue did not hold b"
exit 1