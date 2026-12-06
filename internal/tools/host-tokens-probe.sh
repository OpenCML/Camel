#!/usr/bin/env bash
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# Two runs against one pool, the first asking for the whole pool: it is served all its class may hold,
# the second finds no room, waits in the pool's queue, and is served only when the first gives its tokens
# back. That order is the reading the queue is judged by -- a run is in the pool or in its queue, and the
# queue is visible -- (internal/tools/token-pool/SPEC.cn.md, section 6).
#
#   host-tokens-probe.sh [--cores N] [--hold S] [--pool N]
#
#   --cores N   what the second run asks for (default: two fifths of the pool, at least two)
#   --hold S    how long the first run keeps its tokens, in seconds (default 20)
#   --pool N    run against a pool of N tokens under a directory of its own instead of this host's pool.
#               A private pool is evidence about the script and not about this host: the host's own pool
#               is the reading to hand to a decision, and the first run takes the whole of it for as long
#               as the probe runs.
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

# A pool of its own: a temporary directory, so the probe does not read a pool another lane is using. The
# size is the probe's only decision here.
if [ -n "$pool" ]; then
    CAMEL_TOKEN_DIR="$work/pool"
    CAMEL_TOKENS="$pool"
    export CAMEL_TOKEN_DIR CAMEL_TOKENS
fi
size=$(bash "$tokens" show | sed -n 's/^pool: .* size=\([0-9][0-9]*\).*/\1/p' | head -1)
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
    local shown
    shown=$(CAMEL_TOKEN_QUIET=1 bash "$tokens" show)
    printf 'pool %s, capacity %s, queued %s\n' \
        "$(printf '%s\n' "$shown" | grep -m1 '^free=' || echo unreadable)" \
        "$(printf '%s\n' "$shown" | sed -n 's/^capacity: \([0-9]*\) of .*/\1/p')" \
        "$(printf '%s\n' "$shown" | grep -c '^  ticket ')"
}

# `run` is issued its tokens before it starts the command, so the command's first line is the moment the
# run was served: the probe takes its times there rather than from when the wrapper was started.
served_at() {
    local name="$1" want="$2" seconds="$3"
    CAMEL_LANE="probe-$name" CAMEL_TOKEN_QUIET=1 CAMEL_TOKEN_WAIT_S="${CAMEL_TOKEN_WAIT_S:-300}" \
        bash "$tokens" run "$want" -- sh -c 'printf "%s %s served %s\n" "$(date +%H:%M:%S.%3N)" "$1" "$CAMEL_TOKENS_HELD" >> "$2"; sleep "$3"' _ "$name" "$log" "$seconds" \
        > /dev/null
    printf '%s %s ended\n' "$(now)" "$name" >> "$log"
}

say "probe: pool ${size} token(s); a asks for all of them and holds for ${hold} s, b asks for ${cores}"
say "start a (asks ${size})"
served_at a "$size" "$hold" &
first=$!
# Waited for by its own line, not by a sleep: a loaded host can take a second to be served even with the
# pool empty, and a probe that slept instead would measure the sleep.
i=0
while [ "$i" -lt 600 ]; do
    grep -q '^[0-9:.]* a served ' "$log" && break
    i=$((i + 1)); sleep 0.1
done
grep -q ' a served ' "$log" || { echo "host-tokens-probe: the first run was never served; $(census)" >&2; wait "$first" 2>/dev/null; exit 1; }
say "a was issued $(sed -n 's/^[0-9:.]* a served \([0-9]*\)$/\1/p' "$log" | head -1) token(s)"
say "start b (asks ${cores})"
served_at b "$cores" "$hold" &
second=$!
sleep 2
say "while b waits: $(census)"
first_served=$(sed -n 's/^\([0-9:.]*\) a served .*/\1/p' "$log" | head -1)
wait "$first" 2>/dev/null || true
i=0
while [ "$i" -lt 600 ]; do
    grep -q ' b served ' "$log" && break
    i=$((i + 1)); sleep 0.1
done
second_served=$(sed -n 's/^\([0-9:.]*\) b served .*/\1/p' "$log" | head -1)
wait "$second" 2>/dev/null || true
first_ended=$(sed -n 's/^\([0-9:.]*\) a ended$/\1/p' "$log" | head -1)
say "after: $(census)"
say "a served ${first_served:-?}, a ended ${first_ended:-?}, b served ${second_served:-?}"
# The order that is the point: b was served after a ended, and neither waited out its time.
if [ -n "$second_served" ] && [ -n "$first_ended" ] && [ "$second_served" \> "$first_ended" ]; then
    say "probe: ok -- b was served only after a returned its tokens"
    exit 0
fi
say "probe: FAIL -- b was served at ${second_served:-never} and a ended at ${first_ended:-never}: the queue did not hold b"
exit 1
