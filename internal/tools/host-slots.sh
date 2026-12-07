#!/usr/bin/env bash
# Fixed build and test slots on one host.
#
# A build or a plan run takes one of three slots of its kind and keeps it until it
# ends. The slots are plain files under a directory, each held with `flock`: the
# kernel releases a held lock when the last process that holds the descriptor dies,
# so a killed run gives its slot back with no lease, no expiry and no reaper. That
# is the whole mechanism -- there is no pool, no ticket, no queue file and nothing
# to recover.
#
# Slot 0 of each kind is kept for the work that must not wait behind a lane: the
# merge seat, a promotion, a bisect step, a revert. Those ask for it with
# `--reserved`; a lane asks without and is offered slots 1 and 2 only, so a lane
# run can never sit in front of the seat. When all the slots a caller may take are
# held, the caller waits, first come first served, and is served when one is let go.
#
# Usage:
#   host-slots.sh take build|test [--reserved] [--print-fd]   hold a slot, print its index
#   host-slots.sh status                                      what is held, by pid
#   host-slots.sh wait-for-free build|test [seconds]           one line, for a check
#
# The holder keeps the descriptor open for the life of its shell: `take` is meant to
# be used as `eval "$(host-slots.sh take build --print-fd)"`, which exports
# CAMEL_SLOT_KIND, CAMEL_SLOT_INDEX and CAMEL_SLOT_FD and keeps that fd open. The
# `CAMEL_SLOT_*` names are what says "this run is in a slot" to everything below it;
# a build or a test run started outside one is refused (scripts/host-slots-guard.sh).
#
# What holds the lock is the process doing the work, not a child that merely outlives
# it: the work a run starts inherits the descriptor (that is how "the run is in a slot"
# reaches the compiler), but a process that only keeps its parent alive must not, or a
# killed holder's death leaves its slot held by a helper the kernel never counted as
# the holder (`hold` below closes the descriptor in its sleep for exactly this reason).

set -u

slot_dir="${CAMEL_SLOT_DIR:-$HOME/camel-slots}"
kind=""
reserved=0
print_fd=0

die() { echo "host-slots: $*" >&2; exit 2; }

command -v flock >/dev/null 2>&1 || die "flock is not on this host; the slots are files locked by flock"

# The highest slot a caller of this class may take. Slot 0 is the reserved one.
first_index() {
    if [ "$reserved" = 1 ]; then echo 0; else echo 1; fi
}

kind_slots() {
    case "$1" in
        build|test) ;;
        *) die "a slot is 'build' or 'test', not '$1'" ;;
    esac
}

path_of() { echo "$slot_dir/$1-$2.lock"; }

# Which slots of this kind are held now, one per line: "<index> <pid> <command>".
held() {
    local k="$1" i f holder
    for i in 0 1 2; do
        f=$(path_of "$k" "$i")
        [ -f "$f" ] || continue
        holder=$(flock -n "$f" -c 'echo free' 2>/dev/null || true)
        [ "$holder" = "free" ] && continue
        echo "$i $(fuser "$f" 2>/dev/null | tr -s ' ' '\n' | grep -v '^$' | paste -sd, -) $(held_by "$f")"
    done
}

# The command of the process holding a slot file's lock, for a person reading it.
held_by() {
    local f="$1" pid
    for pid in $(fuser "$f" 2>/dev/null); do
        tr '\0' ' ' < "/proc/$pid/cmdline" 2>/dev/null | cut -c1-80
        return 0
    done
    echo "?"
}

take() {
    local k="$1" i f first tries
    first=$(first_index)
    while :; do
        i=$first
        while [ "$i" -le 2 ]; do
            f=$(path_of "$k" "$i")
            exec 9>"$f" || die "cannot open $f"
            if flock -n 9; then
                CAMEL_SLOT_KIND="$k"
                CAMEL_SLOT_INDEX="$i"
                CAMEL_SLOT_FD=9
                echo "CAMEL_SLOT_KIND=$k"
                echo "CAMEL_SLOT_INDEX=$i"
                echo "CAMEL_SLOT_FD=9"
                [ "$print_fd" = 1 ] && echo "export CAMEL_SLOT_KIND CAMEL_SLOT_INDEX CAMEL_SLOT_FD"
                return 0
            fi
            exec 9>&-
            i=$((i + 1))
        done
        [ "${CAMEL_SLOT_QUIET:-0}" = 1 ] || \
            echo "host-slots: every $k slot this caller may take is held; waiting" >&2
        sleep "${CAMEL_SLOT_POLL:-5}"
    done
}

case "${1:-}" in
    take)
        shift
        kind="${1:-}"; [ -n "$kind" ] && shift
        kind_slots "$kind"
        while [ $# -gt 0 ]; do
            case "$1" in
                --reserved) reserved=1 ;;
                --print-fd) print_fd=1 ;;
                *) die "unknown option '$1'" ;;
            esac
            shift
        done
        mkdir -p "$slot_dir" || die "cannot make $slot_dir"
        take "$kind"
        ;;
    status)
        kind="${2:-}"
        if [ -z "$kind" ]; then
            echo "build:"; held build
            echo "test:"; held test
        else
            kind_slots "$kind"
            held "$kind"
        fi
        ;;
    hold)   # hold a slot until this process is killed; for a check, not for a run
        kind="${2:-}"; kind_slots "$kind"
        mkdir -p "$slot_dir"
        take "$kind" >/dev/null
        echo "holding $kind-$CAMEL_SLOT_INDEX" >&2 || true
        # The sleep keeps this shell alive between checks and inherits nothing of the slot: with the
        # descriptor closed here the lock belongs to this process alone, so a `kill -9` of it gives
        # the slot back at once instead of leaving it held by a `sleep` that nobody counts.
        while :; do sleep 3600 9>&-; done
        ;;
    *)
        sed -n '2,26p' "$0" | sed 's/^# \{0,1\}//'
        exit 2
        ;;
esac