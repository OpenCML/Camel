#!/usr/bin/env bash
# Copyright (c) 2026 The Camel Authors. All rights reserved.
# Use of this source code is governed by the Apache License 2.0.
#
# host-tokens: the build host's token pool. One token is one core, held by one process.
#
# This is the command every caller runs. The pool is token-pool/pool.mjs beside it, and what the pool
# guarantees -- capacity, classes, order, reclaiming, the lease, the wait, the alarm -- is
# token-pool/SPEC.cn.md. The shell is here for the one thing Node cannot do: run a command *as* the
# process the tokens were issued to. `run`, `run-quiet` and `take-up-to` ask the pool for tokens on behalf
# of this shell's own pid and then `exec` the command, which keeps that pid: the tokens are held for
# exactly the command's life and come back when it exits, however it exits.
#
#   show                   the pool now: capacity, limits, holders, queue, status, alarm, census
#   take N                 take up to N tokens for this process, say how many, give them back
#   run N -- CMD           take up to N tokens and run CMD on them; CAMEL_TOKENS_HELD is what it got
#   take-up-to N -- CMD    the same, printing `HOST_BUILD_JOBS=<k>` first and exporting
#                          CMAKE_BUILD_PARALLEL_LEVEL=<k>: a build runs at the width it was given
#   run-quiet -- CMD       one token, silently, then CMD (the per-compile and per-check path); writes one
#                          byte to the descriptor CAMEL_CASE_READY_FD names once the token is held
#   lease                  one run's holding, one request per line on stdin (SPEC.cn.md, section 8)
#   self-test              the pool's tests (token-pool/pool.test.mjs, in a checkout)
#
# Under CAMEL_TOKENS_COVERED=1, a request whose process is covered by a holder (an ancestor that holds
# tokens, or the owner of a lease) takes nothing; a claim no holder backs is said and not believed.
#
# Exit codes: the command's own once it runs; 6 when no token came within CAMEL_TOKEN_WAIT_S (300 s);
# 2 when the request is malformed or the pool cannot be read or written.
set -u

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" 2>/dev/null && pwd)
pool="$here/token-pool/pool.mjs"

die() { echo "host-tokens: $*" >&2; exit 2; }

# The node that runs the pool. CAMEL_NODE when a caller names one; then the one `camel-run.sh install`
# recorded beside the installed copy (a non-interactive ssh shell may have no node on its PATH); then the
# PATH; then the usual places. Builtins only: this runs in front of every compile.
find_node() {
    NODE=''
    if [ -n "${CAMEL_NODE:-}" ]; then NODE=$CAMEL_NODE; return 0; fi
    local c=''
    if [ -r "$here/token-pool/node.path" ]; then
        { read -r c < "$here/token-pool/node.path"; } 2>/dev/null || c=''
        if [ -n "$c" ] && [ -x "$c" ]; then NODE=$c; return 0; fi
    fi
    if command -v node >/dev/null 2>&1; then NODE=node; return 0; fi
    for c in "${HOME:-/nonexistent}"/.nvm/versions/node/*/bin/node; do [ -x "$c" ] && NODE=$c; done
    [ -n "$NODE" ] && return 0
    for c in /usr/local/bin/node /usr/bin/node; do [ -x "$c" ] && { NODE=$c; return 0; }; done
    die "no node to run the pool: set CAMEL_NODE, or run camel-run.sh install from a shell whose PATH has node"
}

# Ask the pool for tokens for this shell ($$), which then becomes the command. Sets GRANTED, WAITED_MS,
# COVERED_NOW and WANT, or exits with the pool's code (6: the wait ran out; 2: a malformed request).
grant() { # <verb> <want>
    local line rc
    line=$("$NODE" "$pool" grant "$1" "$2" "$$")
    rc=$?
    [ "$rc" -eq 0 ] || exit "$rc"
    read -r GRANTED WAITED_MS COVERED_NOW WANT <<<"$line"
    case "$GRANTED:$WAITED_MS:$COVERED_NOW:$WANT" in
        *[!0-9:]*|*::*|:*|*:) die "the pool answered '$line', not a grant" ;;
    esac
}

[ -f "$pool" ] || die "the pool's implementation is missing: $pool (install with camel-run.sh install, which copies it beside this script)"

cmd="${1:-show}"
shift || true
case "$cmd" in
    show|take|lease|serve)
        find_node
        exec "$NODE" "$pool" "$cmd" "$@"
        ;;
    self-test)
        find_node
        [ -f "$here/token-pool/pool.test.mjs" ] || die "self-test runs from a checkout: $here/token-pool/pool.test.mjs is not here"
        exec "$NODE" "$here/token-pool/pool.test.mjs" "$@"
        ;;
    run|take-up-to)
        want="${1:-}"
        shift 2>/dev/null || true
        [ "${1:-}" = '--' ] && shift
        [ "$#" -ge 1 ] || die "$cmd needs a command after --"
        find_node
        grant "$cmd" "$want"
        # A cover that was claimed and found untrue is not passed on: the command runs on this grant.
        [ "$COVERED_NOW" = 1 ] || unset CAMEL_TOKENS_COVERED
        if [ "$cmd" = take-up-to ]; then
            echo "host-tokens: running at $GRANTED of $WANT worker(s) (lane=${CAMEL_LANE:-${PWD##*/}}, $((WAITED_MS / 1000))s to take them)"
            echo "HOST_BUILD_JOBS=$GRANTED"
            export CAMEL_TOKENS_HELD="$GRANTED" CMAKE_BUILD_PARALLEL_LEVEL="$GRANTED"
        elif [ "$COVERED_NOW" != 1 ]; then
            export CAMEL_TOKENS_HELD="$GRANTED"
        fi
        exec "$@"
        ;;
    run-quiet)
        [ "${1:-}" = '--' ] && shift
        [ "$#" -ge 1 ] || die 'run-quiet needs a command after --'
        find_node
        grant run-quiet 1
        # The runner starts the command's clock on this byte, so the queue is not charged to it; the
        # descriptor is closed before the command starts, so the command does not inherit it.
        fd="${CAMEL_CASE_READY_FD:-}"
        unset CAMEL_CASE_READY_FD
        case "$fd" in
            ''|*[!0-9]*) ;;
            *)
                { printf x >&"$fd"; } 2>/dev/null || true
                eval "exec $fd>&-" 2>/dev/null || true
                ;;
        esac
        # Whatever the command starts is inside this token and takes nothing more.
        [ "$COVERED_NOW" = 1 ] || export CAMEL_TOKENS_COVERED=1 CAMEL_TOKENS_HELD=1
        exec "$@"
        ;;
    install)
        die "install is camel-run.sh install: it puts this script, token-pool/pool.mjs and camel-run in place together, from one commit"
        ;;
    *)
        die "unknown command '$cmd' (show, take, run, take-up-to, run-quiet, lease, self-test)"
        ;;
esac
