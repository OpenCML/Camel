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
# A slot of the build kind also owns a build tree (`~/<workroot>/.slots/build-<slot>/`):
# the sources of whichever lane takes it, plus the `build/` and `out/` that lane's run
# produced. A lane's checkout holds sources only, so the build follows the slot and is
# reused by every lane that takes it. This file only hands out the slot;
# `camel-remote.ps1` fills the tree.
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
#   host-slots.sh self-test                                   the promises, on a scratch directory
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

# The slots are files locked by `flock`, and a host without it cannot hold one. Asked where a lock is
# taken rather than at the top of the file: fingerprinting a tree takes no lock, and the check that
# copies a tree into a slot must be able to ask for it on a machine that has no flock.
need_flock() {
    command -v flock >/dev/null 2>&1 || die "flock is not on this host; the slots are files locked by flock"
}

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
    need_flock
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
    need_flock
    local k="$1" i f first tries
    # A take that is interrupted lets go of what it holds and exits. The descriptor is closed here
    # rather than left to whichever shell forked this one: a slot held by a process the run no longer
    # has is a slot nobody can take. `INT` and `TERM` are what a Ctrl-C and an operator's `kill`
    # deliver, and `HUP` what a session that goes away delivers. The line goes to stderr, because
    # stdout is the answer the caller reads through `eval "$(...)"` and a word added to it would be
    # run as a command.
    trap 'exec 9>&-; echo "host-slots: interrupted; the slot this take held was let go" >&2; exit 2' INT TERM HUP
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

# --- the tree a build directory came from ------------------------------------------------------
# A build directory is only worth keeping for the sources it was configured from: objects built from
# one tree can satisfy another tree's link (a symbol that exists in the old sources, or an older shape
# of a header) and the failure reads as a defect in the new tree. So the tree is fingerprinted, by
# content and not by time: a file whose content changed can carry a time older than the object built
# from it, and only the content says it changed.
#
# The fingerprint is the checksum of one archive of the tree, with the times taken out of its headers
# and its entries in name order, so the same content fingerprints the same however its files' times
# differ, and one changed file fingerprints differently. The archive is left where the caller asked
# for it: the caller extracts those same bytes into the slot, so the fingerprint describes exactly
# what was copied rather than a second read of the tree. `<exclude>` entries are the directories the
# caller keeps out of the copy (a build directory and an install are the slot's, not the tree's).
tree_fingerprint() {
    local src="$1" tarfile="$2" excludes=""
    shift 2
    [ -d "$src" ] || die "no source directory '$src'"
    [ -n "$tarfile" ] || die "tree-fingerprint needs a file to write the archive to"
    for one in "$@"; do
        excludes="$excludes --exclude=$one"
    done
    # shellcheck disable=SC2086  # the excludes are separate words by construction
    # `--force-local`: a path with a drive letter in it is a file, not `host:file` -- the check that
    # reads this function runs on the workstation as well as on the host.
    tar -C "$src" -cf "$tarfile" --force-local --mtime=@0 --sort=name $excludes . ||
        die "could not pack '$src'"
    sha256sum "$tarfile" | cut -d' ' -f1
}

# --- self-test ---------------------------------------------------------------------------------
# What the slots promise, read with this tool and nothing else: a scratch directory (the host's
# slots are not touched), no lease, no clock in the answer. Every check prints one line and the
# last line counts them; the exit code says whether every one held.
st_dir=""
st_checks=0
st_failed=0

st_check() {   # st_check <what> <command...>
    local what="$1"; shift
    st_checks=$((st_checks + 1))
    if "$@" >/dev/null 2>&1; then
        echo "ok   $what"
    else
        st_failed=$((st_failed + 1))
        echo "FAIL $what"
    fi
}

# st_index <kind> [--reserved]: run `take` and print the index it was given.
st_index() {
    local out
    out=$(CAMEL_SLOT_DIR="$st_dir" bash "$0" take "$@" 2>/dev/null) || return 1
    printf '%s\n' "$out" | sed -n 's/^CAMEL_SLOT_INDEX=//p'
}

# st_hold <seconds> <slot-file>: hold one slot file in a child, and print the child's pid. Its
# output is closed so a caller capturing the pid is not kept waiting for the hold to end.
st_hold() {
    ( exec 9>"$st_dir/$2.lock"
      flock -n 9
      sleep "$1" ) >/dev/null 2>&1 &
    echo $!
    sleep 0.2
}

# A run whose build has just ended is the case this check is for: the run that comes next takes
# slot 0 as the build's process exits -- no lease, no poll of the loop, no clock-based pause. The
# first run writes the time just before it exits, so the gap between the release and the take is
# measurable. A reserved caller also takes slots 1 and 2 when 0 is held (that is how the seat is
# never blocked by a lane), so the take that is timed is the one made with 0 free.
st_returns_at_once() {
    local holder exited index acquired
    ( exec 9>"$st_dir/build-0.lock"
      flock -n 9
      sleep 1
      date +%s%N > "$st_dir/exited" ) >/dev/null 2>&1 &
    holder=$!
    wait "$holder"
    exited=$(cat "$st_dir/exited" 2>/dev/null) || return 1
    index=$(st_index build --reserved) || return 1
    acquired=$(date +%s%N)
    [ "$index" = 0 ] && [ $(( acquired - exited )) -lt 300000000 ]
}

# A lane caller is offered slots 1 and 2 only: with both held and slot 0 free, it keeps waiting
# instead of falling back to the reserved slot.
st_lane_waits_for_zero() {
    local one two rc zero
    one=$(st_hold 20 build-1)
    two=$(st_hold 20 build-2)
    timeout 3 env CAMEL_SLOT_DIR="$st_dir" bash "$0" take build >/dev/null 2>&1
    rc=$?
    zero=$(st_index build --reserved 2>/dev/null)
    kill "$one" "$two" 2>/dev/null
    wait 2>/dev/null
    [ "$rc" = 124 ] && [ "$zero" = 0 ]
}

# One tree packed twice fingerprints the same, and a tree with one changed file does not -- the file
# in that second copy carries a time older than the first copy's, which is the case the time-based
# answer gets wrong.
st_same_tree_same_fingerprint() {
    local a b one two
    a="$st_dir/tree-a"; b="$st_dir/tree-b"
    mkdir -p "$a/src" "$b/src"
    printf 'int answer() { return 1; }\n' > "$a/src/one.cpp"
    mkdir -p "$a/src/deep"; printf 'int deep() { return 2; }\n' > "$a/src/deep/two.cpp"
    cp -a "$a/." "$b/"
    sleep 1
    touch "$b/src/one.cpp" "$b/src/deep/two.cpp"
    one=$(bash "$0" tree-fingerprint "$a" "$st_dir/a.tar") || return 1
    two=$(bash "$0" tree-fingerprint "$b" "$st_dir/b.tar") || return 1
    [ -n "$one" ] && [ "$one" = "$two" ]
}

st_changed_content_differs() {
    local a c one three
    a="$st_dir/tree-a"; c="$st_dir/tree-c"
    mkdir -p "$a/src" "$c/src"
    printf 'int answer() { return 1; }\n' > "$a/src/one.cpp"
    cp -a "$a/." "$c/"
    printf 'int answer() { return 3; }\n' > "$c/src/one.cpp"
    # Older than the first copy's file: a time-based comparison would call this file unchanged.
    touch -d '2001-01-01 00:00:00' "$c/src/one.cpp" 2>/dev/null || touch -t 200101010000 "$c/src/one.cpp"
    one=$(bash "$0" tree-fingerprint "$a" "$st_dir/a.tar") || return 1
    three=$(bash "$0" tree-fingerprint "$c" "$st_dir/c.tar") || return 1
    [ -n "$one" ] && [ -n "$three" ] && [ "$one" != "$three" ]
}

# One interrupted take, by signal: it ends with the trap's own exit (2; a take killed by the signal
# would report 130) and nothing of it is left holding either slot it was waiting behind. A take is
# interruptible while it waits -- it leaves as soon as it has a slot -- so this is the window the
# reading is taken in. `--preserve-status` is the test's, not the tool's: without it GNU `timeout`
# answers 124 whenever it had to send the signal, and "did the trap run" could not be read.
st_interrupted_by() {
    local signal="$1" one two rc waited
    one=$(st_hold 3 test-1)
    two=$(st_hold 3 test-2)
    timeout --preserve-status -s "$signal" 1 env CAMEL_SLOT_DIR="$st_dir" CAMEL_SLOT_POLL=0.2 \
        bash "$0" take test >/dev/null 2>"$st_dir/interrupted-$signal.err"
    rc=$?
    kill "$one" "$two" 2>/dev/null
    wait 2>/dev/null
    # The holds end on their own, and what is read after them is that both slot files lock freely: a
    # process left holding a descriptor would keep them locked, so this is the "nothing is left" half.
    waited=0
    while [ "$waited" -lt 60 ]; do
        [ "$(flock -n "$st_dir/test-1.lock" -c 'echo free' 2>/dev/null)" = free ] &&
            [ "$(flock -n "$st_dir/test-2.lock" -c 'echo free' 2>/dev/null)" = free ] && break
        waited=$((waited + 1))
        sleep 0.1
    done
    [ "$rc" = 2 ] &&
        [ "$(flock -n "$st_dir/test-1.lock" -c 'echo free' 2>/dev/null)" = free ] &&
        [ "$(flock -n "$st_dir/test-2.lock" -c 'echo free' 2>/dev/null)" = free ]
}

# The slot is given back, not shut: the caller that comes after an interrupted take takes slot 1 at
# once, on the same slot file. A lock left in a state nobody takes would read the same way in a
# `status` that named no holder, and this is the reading that tells the two apart.
st_interrupt_gives_the_slot_back() {
    local index
    index=$(st_index test) || return 1
    [ "$index" = 1 ]
}

self_test() {
    st_dir=$(mktemp -d "${TMPDIR:-/tmp}/host-slots-selftest.XXXXXX") || die "cannot make a scratch slot directory"
    trap 'rm -rf "$st_dir"' EXIT
    st_check "a lane caller is given slot 1, never the reserved slot 0" [ "$(st_index build)" = 1 ]
    st_check "a reserved caller is given slot 0" [ "$(st_index build --reserved)" = 0 ]
    st_check "slot 0 goes to the next run as the build's process exits, not on a poll" st_returns_at_once
    st_check "a lane caller does not take slot 0 while the seat holds it" st_lane_waits_for_zero
    st_check "one tree packed twice fingerprints the same whatever its files' times" st_same_tree_same_fingerprint
    st_check "a changed file fingerprints differently even with an older time" st_changed_content_differs
    st_check "a take interrupted by INT ends itself and leaves nothing holding a slot" st_interrupted_by INT
    st_check "a take interrupted by TERM ends itself and leaves nothing holding a slot" st_interrupted_by TERM
    st_check "a take interrupted by HUP ends itself and leaves nothing holding a slot" st_interrupted_by HUP
    st_check "the caller after an interrupted take takes the slot at once" st_interrupt_gives_the_slot_back
    echo "selftest: $st_checks checks, $st_failed failed"
    [ "$st_failed" = 0 ]
}

case "${1:-}" in
    tree-fingerprint)
        shift
        tree_fingerprint "$@"
        ;;
    self-test)
        self_test
        exit $?
        ;;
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
