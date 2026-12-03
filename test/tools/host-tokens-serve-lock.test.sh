#!/usr/bin/env bash
# Copyright (c) 2026 The Camel Authors. All rights reserved.
# SPDX-License-Identifier: MIT
#
# One `serve` per host: the lock it takes, the stale one it takes over, and `install` replacing it.
#
# Every reading here starts a real `serve` in a temporary `CAMEL_HOST_HOME`, so the host's own lock,
# pool and serve are never touched. Four readings:
#
#   1. a single start: the lock names its PID and version, `ready` arrives, and the lock is gone when
#      the serve ends;
#   2. a second start while the first runs: refused (exit 3), and the sentence names the first PID and
#      its version;
#   3. `install` with an old serve running: the old PID is gone, a new serve runs the installed copy,
#      and the lock names the new one;
#   4. a lock whose PID no longer exists (a reboot, a killed serve): the new start says so and takes
#      the lock over instead of being locked out for ever.
#
# Run: bash test/tools/host-tokens-serve-lock.test.sh
# Exit: 0 when every reading holds, 1 otherwise.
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

# A fresh home: the lock directory, the pool and the log all live under it.
fresh_home() {
    local dir
    dir=$(mktemp -d "$hold/home.XXXXXX")
    mkdir -p "$dir/pool"
    printf '%s\n' "$dir"
}

# Start a serve under `$1`'s home and print its PID (the serve itself: a fifo keeps its stdin open, so
# it does not read EOF and leave at once).
start_serve() {
    local home="$1" fifo="$1/serve.stdin" pid
    mkfifo "$fifo"
    ( exec env CAMEL_HOST_HOME="$home" CAMEL_TOKEN_DIR="$home/pool" CAMEL_TOKENS=2 bash "$tool" serve <"$fifo" >"$home/serve.log" 2>&1 ) &
    pid=$!
    ( exec sleep 100000000 >"$fifo" ) >/dev/null 2>&1 &
    printf '%s\n' "$!" >"$home/holder.pid"
    printf '%s\n' "$pid" >"$home/serve.pid"
    local waited=0
    while [ "$waited" -lt 100 ] && ! grep -q '^ready' "$home/serve.log" 2>/dev/null; do
        sleep 0.1
        waited=$((waited + 1))
    done
    printf '%s\n' "$pid"
}

stop_serve() {
    local home="$1"
    kill "$(cat "$home/serve.pid" 2>/dev/null)" 2>/dev/null
    kill "$(cat "$home/holder.pid" 2>/dev/null)" 2>/dev/null
    sleep 0.2
}

version_of() { shasum -a 256 "$1" 2>/dev/null | cut -c1-12; }

# 1. A single start.
h1=$(fresh_home)
p1=$(start_serve "$h1")
lock_pid=$(cat "$h1/tokens/serve.lock/pid" 2>/dev/null)
lock_version=$(cat "$h1/tokens/serve.lock/version" 2>/dev/null)
if [ "$lock_pid" = "$p1" ] && [ "$lock_version" = "$(version_of "$tool")" ] && grep -q ready "$h1/serve.log"; then
    check ok 'a single serve takes the lock with its PID and version, and says ready'
else
    check fail 'a single serve takes the lock with its PID and version, and says ready' "lock_pid=$lock_pid serve=$p1 lock_version=$lock_version log=$(tr '\n' ' ' <"$h1/serve.log")"
fi

# 2. A second serve while the first runs is refused, naming the first.
set +e
second=$(env CAMEL_HOST_HOME="$h1" CAMEL_TOKEN_DIR="$h1/pool" CAMEL_TOKENS=2 bash "$tool" serve </dev/null 2>&1)
second_code=$?
set -e
if [ "$second_code" -eq 3 ] && printf '%s' "$second" | grep -q "already running: pid $p1" && printf '%s' "$second" | grep -q "version $(version_of "$tool")"; then
    check ok 'a second serve is refused with the first one'"'"'s PID and version'
else
    check fail 'a second serve is refused with the first one'"'"'s PID and version' "exit=$second_code text=$(printf '%s' "$second" | tr '\n' ' ')"
fi

# 3. `install` stops the old serve and starts the new one.
target="$h1/installed/host-tokens.sh"
old_pid=$p1
install_out=$(env CAMEL_HOST_HOME="$h1" CAMEL_RUN_HOME="$h1/installed/.." bash "$tool" install "$target" 2>&1)
new_pid=$(printf '%s\n' "$install_out" | tail -n 1)
lock_pid_after=$(cat "$h1/tokens/serve.lock/pid" 2>/dev/null)
if [ -x "$target" ] && ! kill -0 "$old_pid" 2>/dev/null && [ "$lock_pid_after" = "$new_pid" ] && [ "$(version_of "$target")" = "$(version_of "$tool")" ]; then
    check ok 'install stops the running serve, installs the copy, and starts the new one'
else
    check fail 'install stops the running serve, installs the copy, and starts the new one' "old_alive=$(kill -0 "$old_pid" 2>/dev/null && echo yes || echo no) new=$new_pid lock=$lock_pid_after out=$(printf '%s' "$install_out" | tr '\n' ' ')"
fi
kill "$new_pid" 2>/dev/null
kill "$(cat "$h1/tokens/serve.stdin.holder" 2>/dev/null)" 2>/dev/null
sleep 0.3

# 4. A stale lock (PID gone) is taken over, not obeyed for ever.
h4=$(fresh_home)
mkdir -p "$h4/tokens/serve.lock"
printf '999999\n' >"$h4/tokens/serve.lock/pid"
printf 'deadbeef0000\n' >"$h4/tokens/serve.lock/version"
printf '2026-01-01T00:00:00Z\n' >"$h4/tokens/serve.lock/started"
printf '%s\n' "$h4" >"$h4/tokens/serve.lock/cwd"
p4=$(start_serve "$h4")
lock_pid4=$(cat "$h4/tokens/serve.lock/pid" 2>/dev/null)
if [ "$lock_pid4" = "$p4" ] && grep -q 'which is gone; taking the stale lock over' "$h4/serve.log"; then
    check ok 'a lock whose PID is gone is reported and taken over by the new serve'
else
    check fail 'a lock whose PID is gone is reported and taken over by the new serve' "lock_pid=$lock_pid4 serve=$p4 log=$(tr '\n' ' ' <"$h4/serve.log")"
fi

# 5. The lock is released when the serve leaves.
stop_serve "$h4"
left=0
while [ "$left" -lt 100 ] && [ -d "$h4/tokens/serve.lock" ]; do
    sleep 0.1
    left=$((left + 1))
done
if [ ! -d "$h4/tokens/serve.lock" ]; then
    check ok 'the lock is released when the serve ends'
else
    check fail 'the lock is released when the serve ends' "lock still at $h4/tokens/serve.lock"
fi

# 6. `install` on a host that is not the build host is refused before anything is written, and the
# refusal names both hosts. The expected host comes from CAMEL_INSTALL_HOST here; with a temporary
# CAMEL_HOST_HOME the check is skipped, so this reading leaves it unset on purpose.
rc=0
refuse=$(env -u CAMEL_HOST_HOME CAMEL_INSTALL_HOST=not-this-host bash "$tool" install 2>&1) || rc=$?
if [ "$rc" -eq 4 ] && printf '%s\n' "$refuse" | grep -q 'refusing to install' \
    && printf '%s\n' "$refuse" | grep -q 'not-this-host' \
    && printf '%s\n' "$refuse" | grep -q "$(hostname)"; then
    check ok 'install on a host other than the expected one is refused, naming both hosts'
else
    check fail 'install on a host other than the expected one is refused, naming both hosts' "exit=$rc; $refuse"
fi


echo "host-tokens serve lock: $((checks - failed)) of $checks reading(s) hold"
if [ "$failed" -ne 0 ]; then exit 1; fi
exit 0
