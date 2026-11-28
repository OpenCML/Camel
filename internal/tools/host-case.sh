#!/usr/bin/env bash
# Copyright (c) 2026 The Camel Authors. All rights reserved.
# Use of this source code is governed by the Apache License 2.0.
#
# host-case: the one line of shell in front of every test case on the build host.
#
# Two things belong in front of a case and nowhere else, which is why they are here and not in the
# runner:
#
#   ulimit -c 0   A crashing case is still a red case -- that does not change. What changes is how
#                 long the machine spends writing a core dump and handing it to `apport` before the
#                 next case starts. On 2026-11-24 a plan run held the host's only test slot for
#                 fifty-one minutes, and nobody could say how much of that was `apport`. The limit
#                 is inherited, so setting it here covers the case's whole process tree.
#                 It is this process's own limit: no host setting (`core_pattern`, `/etc/security`)
#                 is touched, because a gate that reconfigures the machine is not a gate.
#
#   a token       One worker process, one token, from the same pool the build and the clang check
#                 use. Taken only when a pool is configured (`CAMEL_TOKEN_DIR` set and the token
#                 tool present), so a lane on a machine without one runs exactly as before.
#
#                 A plan run holds no tokens: it opens its width as a ceiling, and each case takes its
#                 own here, so the run is as wide as the pool allows from one moment to the next. Once
#                 the token is held the tool marks the case as covered (`CAMEL_TOKENS_COVERED=1`,
#                 `CAMEL_TOKENS_HELD=1`) so nothing the case starts waits for more tokens while holding
#                 this one; that rule lives in `host-tokens.sh`, in one place.
#
# The runner may name a descriptor in `CAMEL_CASE_READY_FD`. One byte is written to it when the case is
# about to start -- after the token is held, or at once when no pool is configured -- and the
# descriptor is closed first thing after, so the case does not inherit it. The runner starts the case's
# timeout on that byte: the time spent waiting for a token is not the case's. A case whose token wait
# ran out exits 6 before any byte is written.
#
# `exec` is deliberate: after this line the case *is* this process, so the token is held for exactly
# the case's life and returned by the kernel when it exits -- including when it is killed.
set -u

ulimit -c 0 2>/dev/null || true

here=$(dirname "$0")
tokens="$here/host-tokens.sh"
if [ -n "${CAMEL_TOKEN_DIR:-}" ] && [ -f "$tokens" ] && command -v flock >/dev/null 2>&1; then
    exec bash "$tokens" run-quiet -- "$@"
fi

# No pool: the case starts now, which is the moment its clock starts.
fd="${CAMEL_CASE_READY_FD:-}"
unset CAMEL_CASE_READY_FD
case "$fd" in
    ''|*[!0-9]*) ;;
    *)
        { printf x >&"$fd"; } 2>/dev/null || true
        eval "exec $fd>&-" 2>/dev/null || true
        ;;
esac

exec "$@"