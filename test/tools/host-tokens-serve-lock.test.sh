#!/usr/bin/env bash
# Copyright (c) 2026 The Camel Authors. All rights reserved.
# SPDX-License-Identifier: MIT
#
# One `serve` per host: the lock it takes, the stale one it takes over, `install` replacing it, and the
# copy that is allowed to be the host's serve.
#
# Every reading here starts a real `serve` in a temporary `CAMEL_HOST_HOME`, so the host's own lock,
# pool and serve are never touched. Twelve readings:
#
#   1. a single start: the lock names its PID, version and the script that took it, `ready` arrives, and
#      the lock is gone when the serve ends;
#   2. a second start while the first runs: refused (exit 3), and the sentence names the first PID, its
#      version and its script;
#   3. `install` with an old serve running: the old PID is gone, a new serve runs the installed copy,
#      and the lock names the new one;
#   4. a lock whose PID no longer exists (a reboot, a killed serve): the new start says so and takes
#      the lock over instead of being locked out for ever;
#   5. the lock is released when the serve ends;
#   6. `install` on a host that is not the expected one is refused before anything is written, and the
#      refusal names both hosts;
#   7. a copy that is not the installed one never becomes the host's serve: asked for the host's own home
#      it refuses with the install sentence (exit 4) and starts nothing (D-1204-58);
#   8. two per-run leases at once, from two differently named trees, both take a token: the lock is the
#      daemon's, and `lane=` is a label over one pool, not a pool per tree.
#   9. `install` with a serve running that no lock describes: the copy that started it is said and that
#      PID is stopped, and the install goes on instead of refusing;
#  10. a running serve reads the lock every check interval and takes it back from a lock that names
#      another copy's live serve -- stopping it by that PID; a lock naming the installed copy with
#      another PID is a restart and is left alone.
#  11. the host's broker does not end when its stdin does: started with `/dev/null` it is still up and
#      holds the lock three seconds later, where it used to print `ready` and leave at once -- and it
#      used no more than half a second of CPU while it waited, so it waits rather than spins;
#  12. the serve `install` starts outlives the command that started it (its ppid is 1, which is what the
#      setsid launcher is for), and while it runs a second start is refused naming it; stopped, the lock
#      is free and the next start takes it.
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

# Start a serve of an arbitrary copy of the tool, `$2`, under `$1`'s home, with the lock self-check at
# `$3` seconds; print its PID. The log is `$4`. Used by the readings that fabricate a serve whose script
# is not the installed copy's.
start_serve_of() {
    local home="$1" script="$2" check_s="$3" log="$4" fifo pid
    fifo="$home/copy.stdin.$$"
    mkfifo "$fifo"
    ( exec env CAMEL_HOST_HOME="$home" CAMEL_TOKEN_DIR="$home/pool" CAMEL_TOKENS=2 \
        CAMEL_SERVE_LOCK_CHECK_S="$check_s" bash "$script" serve <"$fifo" >"$log" 2>&1 ) &
    pid=$!
    ( exec sleep 100000000 >"$fifo" ) >/dev/null 2>&1 &
    printf '%s\n' "$!" >"$home/copy.holder.$$"
    local waited=0
    while [ "$waited" -lt 100 ] && ! grep -q '^ready' "$log" 2>/dev/null; do
        sleep 0.1
        waited=$((waited + 1))
    done
    printf '%s\n' "$pid"
}

version_of() { shasum -a 256 "$1" 2>/dev/null | cut -c1-12; }

# 1. A single start.
h1=$(fresh_home)
p1=$(start_serve "$h1")
lock_pid=$(cat "$h1/tokens/serve.lock/pid" 2>/dev/null)
lock_version=$(cat "$h1/tokens/serve.lock/version" 2>/dev/null)
lock_script=$(cat "$h1/tokens/serve.lock/script" 2>/dev/null)
if [ "$lock_pid" = "$p1" ] && [ "$lock_version" = "$(version_of "$tool")" ] && [ "$lock_script" = "$tool" ] && grep -q ready "$h1/serve.log"; then
    check ok 'a single serve takes the lock with its PID, version and script, and says ready'
else
    check fail 'a single serve takes the lock with its PID, version and script, and says ready' "lock_pid=$lock_pid serve=$p1 lock_version=$lock_version lock_script=$lock_script log=$(tr '\n' ' ' <"$h1/serve.log")"
fi

# 2. A second serve while the first runs is refused, naming the first.
set +e
second=$(env CAMEL_HOST_HOME="$h1" CAMEL_TOKEN_DIR="$h1/pool" CAMEL_TOKENS=2 bash "$tool" serve </dev/null 2>&1)
second_code=$?
set -e
if [ "$second_code" -eq 3 ] && printf '%s' "$second" | grep -q "already running: pid $p1" && printf '%s' "$second" | grep -q "version $(version_of "$tool")" && printf '%s' "$second" | grep -q "script $tool"; then
    check ok 'a second serve is refused with the first one'"'"'s PID, version and script'
else
    check fail 'a second serve is refused with the first one'"'"'s PID, version and script' "exit=$second_code text=$(printf '%s' "$second" | tr '\n' ' ')"
fi

# 3. `install` stops the old serve and starts the new one.
target="$h1/installed/host-tokens.sh"
old_pid=$p1
install_out=$(env CAMEL_HOST_HOME="$h1" CAMEL_RUN_HOME="$h1/installed/.." bash "$tool" install "$target" 2>&1)
new_pid=$(printf '%s\n' "$install_out" | tail -n 1)
lock_pid_after=$(cat "$h1/tokens/serve.lock/pid" 2>/dev/null)
if [ -x "$target" ] && ! kill -0 "$old_pid" 2>/dev/null && [ "$lock_pid_after" = "$new_pid" ] && [ "$(version_of "$target")" = "$(version_of "$tool")" ] && [ "$(cat "$h1/tokens/serve.lock/script" 2>/dev/null)" = "$target" ]; then
    check ok 'install stops the running serve, installs the copy, and starts the new one'
else
    check fail 'install stops the running serve, installs the copy, and starts the new one' "old_alive=$(kill -0 "$old_pid" 2>/dev/null && echo yes || echo no) new=$new_pid lock=$lock_pid_after out=$(printf '%s' "$install_out" | tr '\n' ' ')"
fi
# The serve it replaced was a checkout's, and it says so: the lock's script is how a post-mortem tells
# tonight's failure ("who started the serve every other lane could not lease from") from a normal install.
if printf '%s' "$install_out" | grep -q "it was started by $tool, not by the installed copy $target"; then
    check ok 'install names the copy that started the serve it replaced, and stops it by the lock PID'
else
    check fail 'install names the copy that started the serve it replaced, and stops it by the lock PID' "out=$(printf '%s' "$install_out" | tr '\n' ' ')"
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


# 7. A copy that is not the installed one never becomes the host's serve (D-1204-58). The host's own home
# is a home with no `CAMEL_HOST_HOME`, so `HOME` is pointed at a temporary one here: the refusal happens
# before anything is prepared, and the reading is that nothing was -- no lock, no serve.
h6=$(fresh_home)
installed6="$h6/installed/bin/host-tokens.sh"
set +e
refused=$(env -u CAMEL_HOST_HOME HOME="$h6" CAMEL_TOKEN_DIR="$h6/pool" CAMEL_TOKENS=2 \
    CAMEL_RUN_HOME="$h6/installed/bin" bash "$tool" serve </dev/null 2>&1)
refused_code=$?
set -e
if [ "$refused_code" -eq 4 ] &&
    printf '%s' "$refused" | grep -q '请在构建机执行 `camel-run.sh install`' &&
    printf '%s' "$refused" | grep -q "this is $tool" &&
    printf '%s' "$refused" | grep -q "belongs to the installed copy ($installed6)" &&
    [ ! -d "$h6/.cache/camel-host/tokens/serve.lock" ] && [ ! -d "$h6/tokens/serve.lock" ]; then
    check ok 'a checkout copy refuses to be the host serve, names the installed copy, and starts nothing'
else
    check fail 'a checkout copy refuses to be the host serve, names the installed copy, and starts nothing' "exit=$refused_code lock=$([ -d "$h6/.cache/camel-host/tokens/serve.lock" ] || [ -d "$h6/tokens/serve.lock" ] && echo yes || echo no) text=$(printf '%s' "$refused" | tr '\n' ' ')"
fi

# 8. Two per-run leases at once, from two differently named trees, both hold their tokens (D-1204-58).
# The one-serve lock is the daemon's; a per-run lease turns it off (`CAMEL_TOKENS_SERVE_SINGLE=0`, which
# `test/tools/lease.mjs` sets), because the second run of an evening to lease otherwise exited at the
# lock and its cases were `notoken` after `tokenWaitSeconds=0.0` -- it never asked -- while the pool
# showed free tokens. The `lane=` the pool prints is the reading process's own name (the directory it
# runs in, or `CAMEL_LANE`), so two trees are two labels over one pool, never two pools.
h7=$(fresh_home)
pool7="$h7/pool"
mkdir -p "$pool7" "$h7/tree-a" "$h7/tree-b"
# A pool of two, one token each: what is being read is that *both* leases are served, not how wide each
# grew. `grow` never waits, so a `grow` here would let one lease take the free token and the reading
# would be about the race instead of about the lock.
lease_7() {
    # `$1` is the tree to run in, `$2` where its answers go.
    ( cd "$1" && printf 'hold\nstate\nquit\n' |
        CAMEL_HOST_HOME="$h7" CAMEL_TOKEN_DIR="$pool7" CAMEL_TOKENS=2 \
            CAMEL_TOKENS_SERVE_SINGLE=0 CAMEL_TOKEN_LOAD_MAX=0 CAMEL_TOKEN_FUNNEL_RESERVE=0 \
            CAMEL_LEASE_SILENCE_S=10 bash "$tool" serve >"$2" 2>&1 )
}
lease_7 "$h7/tree-a" "$h7/lease-a.log" &
lease_a=$!
lease_7 "$h7/tree-b" "$h7/lease-b.log" &
lease_b=$!
wait "$lease_a" "$lease_b" 2>/dev/null
lane_a=$(cd "$h7/tree-a" && env CAMEL_HOST_HOME="$h7" CAMEL_TOKEN_DIR="$pool7" CAMEL_TOKENS=2 bash "$tool" show 2>/dev/null |
    sed -n 's/^pool: .* lane=\([^ ]*\).*/\1/p' | head -1)
lane_b=$(cd "$h7/tree-b" && env CAMEL_HOST_HOME="$h7" CAMEL_TOKEN_DIR="$pool7" CAMEL_TOKENS=2 bash "$tool" show 2>/dev/null |
    sed -n 's/^pool: .* lane=\([^ ]*\).*/\1/p' | head -1)
if grep -q '^held 1' "$h7/lease-a.log" && grep -q '^held 1' "$h7/lease-b.log" &&
    ! grep -q 'already running' "$h7/lease-a.log" && ! grep -q 'already running' "$h7/lease-b.log" &&
    [ "$lane_a" = 'tree-a' ] && [ "$lane_b" = 'tree-b' ]; then
    check ok 'two leases at once, in two differently named trees, both took a token'
else
    check fail 'two leases at once, in two differently named trees, both took a token' "lane_a=$lane_a lane_b=$lane_b a=$(tr '\n' ' ' <"$h7/lease-a.log") b=$(tr '\n' ' ' <"$h7/lease-b.log")"
fi

# 8. `install` with a serve running that no lock describes (D-1204-71): the serve is found by name among
# this user's processes, its script is not the installed copy's, so it is said and stopped by its PID and
# the install goes on. Refusing here is how a host ended up with a cleaned lock and an install that still
# would not go. The copy that serves is a copy of this tool, not the tool: the reading is about a serve
# whose command line names something other than the installed copy.
h8=$(fresh_home)
mkdir -p "$h8/wild"
cp "$tool" "$h8/wild/host-tokens.sh"
chmod +x "$h8/wild/host-tokens.sh"
p8=$(start_serve_of "$h8" "$h8/wild/host-tokens.sh" 30 "$h8/wild.log")
rm -rf "$h8/tokens/serve.lock" # the serve keeps running; nothing describes it now
target8="$h8/installed/bin/host-tokens.sh"
set +e
install8=$(env CAMEL_HOST_HOME="$h8" CAMEL_RUN_HOME="$h8/installed/bin" bash "$tool" install "$target8" 2>&1)
install8_code=$?
set -e
new8=$(printf '%s\n' "$install8" | tail -n 1)
if [ "$install8_code" -eq 0 ] &&
    printf '%s' "$install8" | grep -q "stopped $p8 started by $h8/wild/host-tokens.sh (cwd " &&
    ! kill -0 "$p8" 2>/dev/null &&
    [ -x "$target8" ] &&
    [ "$(cat "$h8/tokens/serve.lock/pid" 2>/dev/null)" = "$new8" ] &&
    [ "$(cat "$h8/tokens/serve.lock/script" 2>/dev/null)" = "$target8" ]; then
    check ok 'install stops a serve that has no lock, says which copy started it, and installs'
else
    check fail 'install stops a serve that has no lock, says which copy started it, and installs' "exit=$install8_code wild_alive=$(kill -0 "$p8" 2>/dev/null && echo yes || echo no) new=$new8 lock_pid=$(cat "$h8/tokens/serve.lock/pid" 2>/dev/null) lock_script=$(cat "$h8/tokens/serve.lock/script" 2>/dev/null) out=$(printf '%s' "$install8" | tr '\n' '|')"
fi
kill "$new8" 2>/dev/null
kill "$(cat "$h8/copy.holder.$$" 2>/dev/null)" 2>/dev/null
sleep 0.3

# 9. A running serve reads the lock and takes it back from a copy that is not the installed one.
# The installed copy serves; a lock is written to name another copy's live serve -- what a takeover by a
# copy looks like -- and within the check interval the installed serve says so, stops that PID and writes
# its own fields back. A lock that named the installed copy with another PID would be a restart, and is
# not stopped: that is the one reading here that matters for safety.
h9=$(fresh_home)
mkdir -p "$h9/installed/bin" "$h9/wild" "$h9/wild-home"
cp "$tool" "$h9/installed/bin/host-tokens.sh"
cp "$tool" "$h9/wild/host-tokens.sh"
chmod +x "$h9/installed/bin/host-tokens.sh" "$h9/wild/host-tokens.sh"
p9=$(start_serve_of "$h9" "$h9/installed/bin/host-tokens.sh" 2 "$h9/installed.log")
mkdir -p "$h9/wild-home/pool"
p9w=$(start_serve_of "$h9/wild-home" "$h9/wild/host-tokens.sh" 30 "$h9/wild-home/serve.log")
printf '%s\n' "$p9w" >"$h9/tokens/serve.lock/pid"
printf '%s\n' "$h9/wild/host-tokens.sh" >"$h9/tokens/serve.lock/script"
took=0
while [ "$took" -lt 100 ] && [ "$(cat "$h9/tokens/serve.lock/pid" 2>/dev/null)" != "$p9" ]; do
    sleep 0.1
    took=$((took + 1))
done
if grep -q "lock held by $p9w running $h9/wild/host-tokens.sh; that is not the installed copy, stopping it and taking the lock back" "$h9/installed.log" &&
    ! kill -0 "$p9w" 2>/dev/null &&
    [ "$(cat "$h9/tokens/serve.lock/pid" 2>/dev/null)" = "$p9" ] &&
    [ "$(cat "$h9/tokens/serve.lock/script" 2>/dev/null)" = "$h9/installed/bin/host-tokens.sh" ]; then
    check ok 'a serve takes its lock back from a running copy that is not the installed one, and stops it'
else
    check fail 'a serve takes its lock back from a running copy that is not the installed one, and stops it' "wild_alive=$(kill -0 "$p9w" 2>/dev/null && echo yes || echo no) lock_pid=$(cat "$h9/tokens/serve.lock/pid" 2>/dev/null) lock_script=$(cat "$h9/tokens/serve.lock/script" 2>/dev/null) log=$(tr '\n' ' ' <"$h9/installed.log")"
fi
kill "$p9" 2>/dev/null
kill "$(cat "$h9/copy.holder.$$" 2>/dev/null)" 2>/dev/null
kill "$(cat "$h9/wild-home/copy.holder.$$" 2>/dev/null)" 2>/dev/null
sleep 0.3

# 10. The host's broker does not end when its stdin does. Started with /dev/null -- what `setsid ... serve
# </dev/null` gives it, and what a person starting one by hand writes -- it printed `ready` and exited at
# once before this reading existed: the host was then back to having no broker, which is indistinguishable
# from a pool nobody runs. Staying up is not the whole reading: the serve must also be *idle* while it
# waits, so the second half of this reading is the CPU it used while nothing happened.
h10=$(fresh_home)
setsid env CAMEL_TOKENS_BROKER=1 CAMEL_HOST_HOME="$h10" CAMEL_TOKEN_DIR="$h10/pool" CAMEL_TOKENS=2 \
    bash "$tool" serve </dev/null >"$h10/serve.log" 2>&1 &
broker=$!
printf '%s\n' "$broker" >"$h10/serve.pid"
sleep 3
if kill -0 "$broker" 2>/dev/null && [ "$(cat "$h10/tokens/serve.lock/pid" 2>/dev/null)" = "$broker" ]; then
    check ok 'the host broker stays up when its stdin is /dev/null'
else
    check fail 'the host broker stays up when its stdin is /dev/null' "pid=$broker alive=$(kill -0 "$broker" 2>/dev/null && echo yes || echo no) log=$(tr '\n' ' ' <"$h10/serve.log" 2>/dev/null)"
fi
# A serve that is alive is not evidence that it is waiting: `read -t` returns at once on a closed stdin,
# so a loop that treats EOF as a poll spins at a full core while it holds the host's pool. The reading is
# the CPU time this process used over the three seconds above -- a broker on its own poll interval uses a
# small fraction of half a second, and one that spins uses all of it.
cpu_ticks=$(awk '{ print $14 + $15 }' "/proc/$broker/stat" 2>/dev/null)
cpu_hz=$(getconf CLK_TCK 2>/dev/null || echo 100)
cpu_ms=$(( ${cpu_ticks:-0} * 1000 / cpu_hz ))
if [ "$cpu_ms" -le 500 ]; then
    check ok "the host broker waits for its next line instead of spinning (${cpu_ms} ms of CPU in 3 s)"
else
    check fail "the host broker waits for its next line instead of spinning (${cpu_ms} ms of CPU in 3 s)"
fi
kill "$broker" 2>/dev/null || true
sleep 0.2

# 11. What `install` starts is not a child of the command that started it: a serve whose session was
# torn down when the install returned is a host with no serve at all, and a broker that dies a minute
# after it was installed is the same failure with a delay. The launcher is `setsid` when the host has
# it, so the reading is its ppid. One host has one serve while it runs: the lock refuses a second start
# by name, and a stopped one frees it.
h11=$(fresh_home)
target11="$h11/installed/host-tokens.sh"
out11=$(env CAMEL_HOST_HOME="$h11" CAMEL_RUN_HOME="$h11/installed/.." bash "$tool" install "$target11" 2>&1)
pid11=$(printf '%s\n' "$out11" | tail -n 1)
ppid11=$(ps -o ppid= -p "$pid11" 2>/dev/null | tr -d ' ')
if [ -n "$pid11" ] && kill -0 "$pid11" 2>/dev/null && [ "$ppid11" = 1 ]; then
    check ok "the serve install starts is detached (ppid 1, pid $pid11)"
else
    check fail "the serve install starts is detached (ppid 1, pid $pid11)" "ppid=$ppid11 alive=$(kill -0 "$pid11" 2>/dev/null && echo yes || echo no) out=$(printf '%s' "$out11" | tr '\n' ' ')"
fi
set +e
second11=$(env CAMEL_HOST_HOME="$h11" CAMEL_TOKEN_DIR="$h11/pool" CAMEL_TOKENS=2 bash "$tool" serve </dev/null 2>&1)
code11=$?
set -e
if [ "$code11" -ne 0 ] && printf '%s' "$second11" | grep -q "already running: pid $pid11"; then
    check ok "while the installed serve runs, a second start is refused (exit $code11, naming pid $pid11)"
else
    check fail "while the installed serve runs, a second start is refused (exit $code11, naming pid $pid11)" "text=$(printf '%s' "$second11" | tr '\n' ' ')"
fi
kill "$pid11" 2>/dev/null
freed=0
while [ "$freed" -lt 100 ] && [ -d "$h11/tokens/serve.lock" ]; do
    sleep 0.1
    freed=$((freed + 1))
done
p11b=$(start_serve "$h11")
if [ "$(cat "$h11/tokens/serve.lock/pid" 2>/dev/null)" = "$p11b" ]; then
    check ok 'with the installed serve stopped, the next start takes the lock'
else
    check fail 'with the installed serve stopped, the next start takes the lock' "lock=$(cat "$h11/tokens/serve.lock/pid" 2>/dev/null) serve=$p11b"
fi
stop_serve "$h11"

echo "host-tokens serve lock: $((checks - failed)) of $checks reading(s) hold"
if [ "$failed" -ne 0 ]; then exit 1; fi
exit 0
