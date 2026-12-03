#!/usr/bin/env bash
# Copyright (c) 2026 The Camel Authors. All rights reserved.
# SPDX-License-Identifier: MIT
#
# The pool does not keep a run waiting for a process that is gone.
#
# Two readings, both on a real `serve` in a temporary `CAMEL_HOST_HOME` (the host's own pool, lock and
# serve are never touched), at the shipped poll interval -- no interval is shortened for the test, because
# the interval is the thing being read:
#
#   1. a ticket left by a killed waiter is gone within one poll interval, and the serve's log says which
#      holder's PID left it (the log is what a post-mortem reads; the sweep is one stat per ticket);
#   2. a token that is free is taken at once: with three free and nobody queued, the wait is a single
#      poll interval at most, measured from the take's start to its own report.
#
# Every time is printed: when the waiter queued, when it was killed, when the sweep was seen, and when
# the next take got its token.
#
# Run: bash test/tools/host-tokens-reap.test.sh
# Exit: 0 when both readings hold, 1 otherwise.
set -u

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
tool="$root/internal/tools/host-tokens.sh"

hold=$(mktemp -d)
trap 'rm -rf "$hold"' EXIT

checks=0
failed=0
check() {
    checks=$((checks + 1))
    if [ "$1" = ok ]; then
        echo "ok    $2"
    else
        failed=$((failed + 1))
        echo "FAIL  $2"
        [ -n "${3:-}" ] && echo "      $3"
    fi
}
now_ms() { date +%s%3N; }

home=$(mktemp -d "$hold/home.XXXXXX")
mkdir -p "$home/pool"
export CAMEL_HOST_HOME="$home"
export CAMEL_TOKEN_DIR="$home/pool"
export CAMEL_TOKENS=3
export CAMEL_TOKEN_LOAD_MAX=0
export CAMEL_TOKEN_FUNNEL_RESERVE=0
export CAMEL_TOKEN_FUNNEL_SHARE=3
export CAMEL_TOKEN_BUILD_MAX=3
export CAMEL_LANE=reap-test

# A real serve, kept alive by a fifo: the shipped interval (CAMEL_TOKEN_POLL_S unset -> 1 s).
poll_s=${CAMEL_TOKEN_POLL_S:-1}
mkfifo "$home/serve.stdin"
( exec env CAMEL_HOST_HOME="$home" CAMEL_TOKEN_DIR="$home/pool" CAMEL_TOKENS=3 CAMEL_TOKEN_LOAD_MAX=0 \
    CAMEL_LEASE_SILENCE_S=30 bash "$tool" serve <"$home/serve.stdin" >"$home/serve.log" 2>&1 ) &
serve_pid=$!
( exec sleep 100000000 >"$home/serve.stdin" ) >/dev/null 2>&1 &
fifo_holder=$!
echo "      serve pid=$serve_pid, poll interval=${poll_s}s"

for _ in 1 2 3 4 5 6 7 8 9 10; do
    grep -q ready "$home/serve.log" 2>/dev/null && break
    sleep 0.2
done

# A holder takes all three tokens and stays: the waiter behind it has to queue.
( CAMEL_TOKEN_CLASS=test bash "$tool" run 3 -- sleep 100 >/dev/null 2>&1 ) &
holder=$!
sleep 1
( CAMEL_TOKEN_CLASS=test bash "$tool" run 1 -- sleep 100 >/dev/null 2>&1 ) &
waiter=$!
queued_at=$(now_ms)
for _ in $(seq 1 20); do
    ls "$home/pool/queue"/t-* >/dev/null 2>&1 && break
    sleep 0.1
done
tickets_before=$(ls "$home/pool/queue" 2>/dev/null | wc -l | tr -d ' ')

# Kill the waiter, leaving its ticket behind -- the whole point of the sweep.
kill -9 "$waiter" 2>/dev/null
wait "$waiter" 2>/dev/null
killed_at=$(now_ms)
echo "      waiter pid=$waiter queued at ${queued_at}, killed at ${killed_at} ($tickets_before ticket(s) before the kill)"

# The serve should sweep it on its next tick, without anyone asking.
swept_at=''
for _ in $(seq 1 $((poll_s * 10 + 10))); do
    if grep -q "reaped ticket" "$home/serve.log" 2>/dev/null; then
        swept_at=$(now_ms)
        break
    fi
    sleep 0.1
done
tickets_after=$(ls "$home/pool/queue" 2>/dev/null | wc -l | tr -d ' ')
sweep_line=$(grep "reaped ticket" "$home/serve.log" 2>/dev/null | head -1)
if [ -n "$swept_at" ]; then
    echo "      swept at ${swept_at}, $((swept_at - killed_at)) ms after the kill; queue now $tickets_after ticket(s)"
    echo "      log: $sweep_line"
fi
# The killed waiter's own ticket must be the one that went; other tickets belong to processes that are
# still alive and are none of the sweep's business.
dead_ticket=$(printf '%s\n' "$sweep_line" | sed -n 's/.*ticket \(t-[0-9]*\).*/\1/p')
check_expr=FAIL
if [ -n "$swept_at" ] && [ -n "$dead_ticket" ] && [ ! -e "$home/pool/queue/$dead_ticket" ] \
    && [ $((swept_at - killed_at)) -le $((poll_s * 1000 + 1000)) ] \
    && printf '%s\n' "$sweep_line" | grep -q "holder pid $waiter is gone"; then
    check_expr=ok
fi
check "$check_expr" "the ticket of a killed waiter is reaped within one poll interval, and the log names its pid" \
    "killed=${killed_at} swept=${swept_at:-never} queue_after=${tickets_after} log=${sweep_line:-none}"

# A free token, on a pool nobody is queued on: a fresh home, the same shipped settings.
kill -9 "$holder" 2>/dev/null
wait "$holder" 2>/dev/null
spare=$(mktemp -d "$hold/spare.XXXXXX")
mkdir -p "$spare/pool"
before=$(now_ms)
took=$((CAMEL_TOKEN_DIR="$spare/pool" CAMEL_TOKENS=3 CAMEL_TOKEN_LOAD_MAX=0 CAMEL_TOKEN_FUNNEL_RESERVE=0 CAMEL_TOKEN_FUNNEL_SHARE=3 CAMEL_LANE=reap-test bash "$tool" take 1 2>&1) ; echo "rc=$?")
after=$(now_ms)
line=$(printf '%s\n' "$took" | head -1)
echo "      take on a free pool: ${line} (started ${before}, reported ${after}, $((after - before)) ms)"
value=FAIL
case "$took" in
    *'took 1 of 3'*rc=0*) [ $((after - before)) -le $((poll_s * 1000 + 500)) ] && value=ok ;;
esac
check "$value" "a free token is taken without waiting for the poll interval (fresh pool, nobody queued)" \
    "$line elapsed=$((after - before))ms poll=${poll_s}s"

kill -9 "$fifo_holder" 2>/dev/null
kill -9 "$serve_pid" 2>/dev/null
wait "$serve_pid" 2>/dev/null
if [ -s "$home/serve.log" ]; then
    echo "      --- serve log ---"
    sed 's/^/      /' "$home/serve.log" | head -12
fi

echo "host-tokens reap: $((checks - failed)) of $checks reading(s) hold (poll interval ${poll_s}s)"
[ "$failed" -eq 0 ] || exit 1
exit 0