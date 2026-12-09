#!/usr/bin/env bash
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# The guard: a build or a plan of one of *our* trees on the build host runs only inside a slot.
#
# The slots are files under `$HOME/camel-slots` held with `flock` by `internal/tools/host-slots.sh`,
# and `camel-remote` holds one before it starts a build or a plan. This script is what a stage calls
# first, so a stage started any other way -- a shell on the host, a script that forgot the pump -- is
# refused instead of quietly taking the whole machine beside three runs that hold their slots.
#
# What it may judge is only our own trees. Anything outside `$HOME/camel-work` (this account's other
# work, another user's processes, a run from a tree that was never transferred) is left alone: a guard
# that refused work it does not own would be an accident, not a policy.
#
#   host-slots-guard.sh build|test [--quiet]
#
# Exit 0: the stage may run (inside a slot, or outside our trees).
# Exit 3: refuse, with the sentence that says what to do.
set -u

what="${1:-}"
quiet=0
[ "${2:-}" = "--quiet" ] && quiet=1

case "$what" in
    build | test) ;;
    *)
        echo "host-slots-guard: say what is being guarded: build or test" >&2
        exit 2
        ;;
esac

home_dir="${HOME:-/home/$(id -un 2>/dev/null || echo nobody)}"
work_root="$home_dir/camel-work"
here="$(pwd -P 2>/dev/null || pwd)"

# Not one of our trees: this guard has nothing to say about it.
case "$here" in
    "$work_root" | "$work_root"/*) ;;
    *)
        [ "$quiet" = 1 ] || echo "host-slots-guard: $here is not under $work_root; not guarded"
        exit 0
        ;;
esac

# Our tree, and inside a slot: the pump holds it and says so in the environment.
if [ "${CAMEL_SLOT_HELD:-}" = 1 ]; then
    [ "$quiet" = 1 ] || echo "host-slots-guard: $what in $here is inside a slot (build slot ${CAMEL_SLOT_BUILD_INDEX:-none}, test slot ${CAMEL_SLOT_TEST_INDEX:-${CAMEL_SLOT_INDEX:-none}}); allowed"
    exit 0
fi

cat >&2 <<EOF
host-slots-guard: refusing a $what in $here: no slot is held.
    A build or a plan of a tree under $work_root runs only through the pump, which takes a slot
    first (internal/tools/host-slots.sh; build slots 1..2 for a lane, 0 reserved for the merge seat,
    a promotion, a bisect step and a revert). Started any other way it would take the machine beside
    the runs that did book their place.
    Start it with:  pwsh -File internal/tools/camel-remote.ps1 -Path <this tree> [-Plan <plan>]
EOF
exit 3