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
#   host-slots.sh install-lock-path <dir>                     the lock file that guards the install <dir>
#   host-slots.sh install-lock shared|exclusive <fd> <dir>    lock that install on a descriptor the caller opened
#   host-slots.sh retained-path <key> <tag>                   where the install kept for that key and tag lives
#   host-slots.sh retain <key> <tag> <install>                keep a copy of an install, replacing the key's earlier one
#   host-slots.sh retained-clean [days]                       remove kept installs not built for days (7), unless read
#   host-slots.sh retain-promotion <revision> <install> [keep]  keep a promotion's install by its revision, and the last <keep> (2)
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

# Waiters are served in the order they began to wait. Each waiter of one kind and class (lane or
# reserved) leaves a ticket in that queue's directory, named by the time it arrived and its pid, and
# only the ticket at the head tries the slots; polling alone would hand a freed slot to whichever
# waiter happened to look first. A ticket whose process is gone is removed by the next waiter that
# reads the queue, so a killed waiter does not hold the line.
queue_dir() {
    if [ "$reserved" = 1 ]; then echo "$slot_dir/queue-$1-reserved"; else echo "$slot_dir/queue-$1-lane"; fi
}

queue_head() {
    local q="$1" t pid
    for t in $(ls -1 "$q" 2>/dev/null | sort); do
        pid=${t##*-}
        if kill -0 "$pid" 2>/dev/null; then
            echo "$t"
            return 0
        fi
        rm -f -- "${q:?}/${t:?}"
    done
}

take() {
    need_flock
    local k="$1" i f first tries q ticket
    q=$(queue_dir "$k")
    mkdir -p "$q" || die "cannot make $q"
    # The pid is read here, in this shell: inside `$(...)` it would be the substitution's own short-lived
    # subshell, which is gone by the time the next waiter reads the queue and so looks like a dead ticket.
    printf -v ticket '%020d-%s' "$(date +%s%N)" "$BASHPID"
    : > "$q/$ticket" || die "cannot write a ticket in $q"
    # A take that is interrupted lets go of what it holds and exits. The descriptor is closed here
    # rather than left to whichever shell forked this one: a slot held by a process the run no longer
    # has is a slot nobody can take. `INT` and `TERM` are what a Ctrl-C and an operator's `kill`
    # deliver, and `HUP` what a session that goes away delivers. The line goes to stderr, because
    # stdout is the answer the caller reads through `eval "$(...)"` and a word added to it would be
    # run as a command.
    trap 'exec 9>&-; rm -f -- "${q:?}/${ticket:?}"; echo "host-slots: interrupted; the slot this take held was let go" >&2; exit 2' INT TERM HUP
    first=$(first_index)
    while :; do
        if [ "$(queue_head "$q")" != "$ticket" ]; then
            sleep "${CAMEL_SLOT_POLL:-5}"
            continue
        fi
        i=$first
        while [ "$i" -le 2 ]; do
            f=$(path_of "$k" "$i")
            exec 9>"$f" || die "cannot open $f"
            if flock -n 9; then
                rm -f -- "${q:?}/${ticket:?}"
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

# --- the install a build writes and a run reads ------------------------------------------------
# A build writes its install (`out/<tag>`) into the tree of the slot it holds, and a `-NoBuild` run
# reads an install it did not build -- one a lane built earlier, in a slot that lane has since given
# back. The slot is not held while the install is read, so the next lane to take that slot builds over
# it, and a reading that began on one binary ends on another. The slot lock cannot say "this install is
# being read"; a lock of its own on the install can.
#
# One lock file per install directory, `install-<the install's real path, / written as _>.lock`, in
# the slot directory beside the slot locks. A run that reads an install takes it shared, from before
# the install is verified until the run ends; a build that is about to write an install takes it
# exclusive and waits for the readers to finish. Compiling does not wait: only the write does. Readers
# do not wait for each other. The wait is flock's own blocking wait, not a poll on a clock.
#
# The descriptor belongs to the caller: it opens the lock file itself (`exec <fd>>>"$(... install-lock-path
# <dir>)"`) and asks this tool to lock that descriptor. The lock is on the open file, which the tool's
# process shares with the caller, so it outlives the tool and is the caller's -- the process doing the
# work holds it, and the kernel lets it go when that process dies. The same descriptor can be locked
# again in the other mode: a build that wrote the install turns its exclusive lock into a shared one,
# which gives it up to no writer in between, and keeps the install for its own reading.
install_lock_path() {
    local dir="$1" real
    [ -n "$dir" ] || die "install-lock-path needs an install directory"
    real=$(realpath -m -- "$dir" 2>/dev/null) || real="$dir"
    echo "$slot_dir/install-$(printf '%s' "${real#/}" | tr '/' '_').lock"
}

# How many shared locks are held on a lock file now (read from the kernel's lock table; the process
# that holds one is not asked).
install_readers() {
    local f="$1" ino
    ino=$(stat -c %i "$f" 2>/dev/null) || { echo 0; return; }
    awk -v ino="$ino" '$2 == "FLOCK" && $4 == "READ" && $6 ~ (":" ino "$") { n++ } END { print n + 0 }' /proc/locks 2>/dev/null || echo 0
}

# install_lock <shared|exclusive> <fd> <dir>: lock the descriptor the caller opened on that install's
# lock file. Asked once without waiting; when that is refused, one line says what is waited for and the
# wait is a blocking flock.
install_lock() {
    need_flock
    local mode="$1" fd="$2" dir="$3" flag f n
    case "$mode" in
        shared) flag=-s ;;
        exclusive) flag=-x ;;
        *) die "an install lock is 'shared' or 'exclusive', not '$mode'" ;;
    esac
    case "$fd" in ''|*[!0-9]*) die "install-lock needs the number of an open descriptor, not '$fd'" ;; esac
    f=$(install_lock_path "$dir")
    flock -n $flag "$fd" && return 0
    n=$(install_readers "$f")
    if [ "$mode" = exclusive ] && [ "$n" -gt 0 ]; then
        echo "host-slots: waiting for $n reading(s) of $dir to finish" >&2
    elif [ "$mode" = exclusive ]; then
        echo "host-slots: waiting for the build writing $dir to finish" >&2
    else
        echo "host-slots: waiting for the build writing $dir to finish before it is read" >&2
    fi
    flock $flag "$fd" || die "could not lock $dir"
}

# --- the install a build keeps for its own tree --------------------------------------------------
# A build writes its install into a slot's tree, and the next lane to take that slot builds over it;
# the `-NoBuild` run that follows the build, later, then finds the slot rebuilt and has to build again.
# The install lock above protects an install only while a run reads it, not in the gap between the build
# and that run. So a build also keeps a copy of its install where no slot can write: a retained install,
# `<the slot directory's parent>/retained/<key>/<tag>`, one per key and tag, with every file the install
# has -- the build stamp included -- so the same guard that judges a slot's install judges it, unchanged.
#
# The key is what camel-remote.ps1 already calls the tree: the checkout the run was asked to build, as
# the checkout's name and the checksum of its path. A newer build of the same key and tag replaces the
# older copy; the replacing takes the install's exclusive lock (same lock file, same helper), so a
# reading of the old copy finishes first. A copy whose key has not been built for a while is removed
# unless a reading holds it. The copy is a real copy, not links: a slot's rebuild must not reach it.
retained_root() { echo "$(dirname -- "$slot_dir")/retained"; }

# A key or tag is a directory name: anything that is not a plain name character becomes `_`.
retained_name() {
    local n
    n=$(printf '%s' "$1" | tr -c 'A-Za-z0-9._-' '_')
    case "$n" in ''|.|..) die "'$1' is not a usable name for a retained install" ;; esac
    echo "$n"
}

# retained_path <key> <tag>: where that key's install of that tag is kept.
retained_path() {
    [ -n "${1:-}" ] && [ -n "${2:-}" ] || die "retained-path needs a key and a tag"
    echo "$(retained_root)/$(retained_name "$1")/$(retained_name "$2")"
}

# retain <key> <tag> <install>: keep a copy of <install> as that key's install of that tag, replacing the
# one kept before. The copy is made beside its place first; only the swap waits for readers.
retain() {
    need_flock
    local key="$1" tag="$2" src="$3" dest dir new f
    [ -d "$src" ] || die "retain: $src is not an install directory"
    dest=$(retained_path "$key" "$tag")
    dir=$(dirname -- "$dest")
    mkdir -p "$dir" "$slot_dir" || die "cannot make $dir"
    new="$dest.new.$$"
    rm -rf "$new"
    cp -a -- "$src" "$new" || { rm -rf "$new"; die "retain: could not copy $src"; }
    touch "$new"
    f=$(install_lock_path "$dest")
    (
        exec 5>>"$f" || exit 1
        install_lock exclusive 5 "$dest"
        rm -rf "$dest"
        mv -- "$new" "$dest"
    ) || { rm -rf "$new"; die "retain: could not replace $dest"; }
}

# The installs a promotion built are kept by the revision they were built from, under one key of their
# own: a promotion's reading is the baseline the next lane compares against, and a later build in the
# same tree must not take that baseline's install away. The newest <keep> are kept and older ones go,
# except one a reading holds; the age cleanup leaves this key alone, since how many is its rule.
PROMOTION_KEY=promotion

# retain_promotion <revision> <install> [keep]: keep <install> as the promotion install of <revision>,
# then remove all but the newest <keep> (2) promotion installs that no reading holds.
retain_promotion() {
    local revision="${1:-}" src="${2:-}" keep="${3:-2}" root d f n=0
    [ -n "$revision" ] || die "retain-promotion needs the revision the install was built from"
    case "$keep" in ''|*[!0-9]*|0) die "retain-promotion keeps a whole number of installs, at least 1, not '$keep'" ;; esac
    retain "$PROMOTION_KEY" "$revision" "$src"
    root="$(retained_root)/$PROMOTION_KEY"
    while IFS= read -r d; do
        [ -n "$d" ] || continue
        n=$((n + 1))
        [ "$n" -le "$keep" ] && continue
        f=$(install_lock_path "$d")
        (
            exec 5>>"$f" || exit 1
            flock -n -x 5 || exit 1
            rm -rf "$d"
        ) 2>/dev/null || true
    done < <(ls -1dt "$root"/*/ 2>/dev/null | sed 's:/*$::' | grep -v '.new.[0-9]*$')
    return 0
}

# retained_clean <days>: remove each retained install that was last kept more than <days> days ago and
# that no reading holds. The lock is asked for without waiting: a held install is left, whatever its age.
retained_clean() {
    need_flock
    local days="${1:-7}" root d f
    case "$days" in ''|*[!0-9]*) die "retained-clean needs a number of days, not '$days'" ;; esac
    root=$(retained_root)
    [ -d "$root" ] || return 0
    while IFS= read -r d; do
        [ -n "$d" ] || continue
        [ "$(basename -- "$(dirname -- "$d")")" = "$PROMOTION_KEY" ] && continue
        f=$(install_lock_path "$d")
        (
            exec 5>>"$f" || exit 1
            flock -n -x 5 || exit 1
            rm -rf "$d"
        ) 2>/dev/null && rmdir "$(dirname -- "$d")" 2>/dev/null
    done < <(find "$root" -mindepth 2 -maxdepth 2 -type d -mtime +"$days" 2>/dev/null)
    return 0
}

# The disk the slots live on is shared, and a build needs room on it before it starts, not after it has
# compiled for minutes. make_room frees space by letting go of retained installs, the one that was kept
# longest ago first, until the disk has the room asked for; an install a reading holds is skipped, and
# promotion installs are left, since how many of them are kept is their own rule. It answers whether the
# room is there, so the caller can stop before building rather than fail in the middle.
#
# avail_kib <path>: the kibibytes free on the file system that holds <path>. CAMEL_AVAIL_KIB_COMMAND, when
# set, is run instead; the self-test uses it to stand for a disk it can fill and empty.
avail_kib() {
    if [ -n "${CAMEL_AVAIL_KIB_COMMAND:-}" ]; then
        bash -c "$CAMEL_AVAIL_KIB_COMMAND"
        return
    fi
    df -Pk -- "$1" 2>/dev/null | awk 'NR == 2 { print $4 }'
}

# make_room <path> <kib>: let go of retained installs, oldest first, until <path>'s file system has
# <kib> free. Returns 0 when it has, 1 when every install that could go has gone and it still has not.
make_room() {
    need_flock
    local path="${1:-}" need="${2:-}" root d f have
    [ -n "$path" ] || die "make-room needs the path a build writes to"
    case "$need" in ''|*[!0-9]*) die "make-room needs a number of kibibytes, not '$need'" ;; esac
    have=$(avail_kib "$path")
    case "$have" in ''|*[!0-9]*) die "make-room could not read the free space of $path" ;; esac
    [ "$have" -ge "$need" ] && return 0
    root=$(retained_root)
    [ -d "$root" ] || return 1
    while IFS= read -r d; do
        [ -n "$d" ] || continue
        d=${d#* }
        [ "$(basename -- "$(dirname -- "$d")")" = "$PROMOTION_KEY" ] && continue
        case "$d" in *.new.[0-9]*) continue ;; esac
        f=$(install_lock_path "$d")
        (
            exec 5>>"$f" || exit 1
            flock -n -x 5 || exit 1
            rm -rf "$d"
        ) 2>/dev/null && rmdir "$(dirname -- "$d")" 2>/dev/null
        have=$(avail_kib "$path")
        [ "$have" -ge "$need" ] && return 0
    done < <(find "$root" -mindepth 2 -maxdepth 2 -type d -printf '%T@ %p\n' 2>/dev/null | sort -n)
    return 1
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
# output is closed so a caller capturing the pid is not kept waiting for the hold to end. The child
# execs its sleep, so the pid printed is the process holding the lock and killing it lets the slot go;
# a sleep forked under the child would keep the descriptor after the child was killed.
st_hold() {
    ( exec 9>"$st_dir/$2.lock"
      flock -n 9
      exec sleep "$1" ) >/dev/null 2>&1 &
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

# Two lane callers wait behind both lane slots: the early one polls once a second, the late one twenty
# times a second, so a take that only polled would hand the freed slot to the late one. Served in the
# order they began to wait, the early one is given it first; the late one is given it once the early
# take has ended and let it go. Each holder execs its sleep, so killing it lets the slot go at once,
# and every take is bounded so a broken queue fails the check instead of hanging it.
st_first_come_first_served() {
    local one two early late t_early t_late
    ( exec 9>"$st_dir/build-1.lock"; flock -n 9; exec sleep 20 ) >/dev/null 2>&1 &
    one=$!
    ( exec 9>"$st_dir/build-2.lock"; flock -n 9; exec sleep 20 ) >/dev/null 2>&1 &
    two=$!
    sleep 0.2
    ( CAMEL_SLOT_DIR="$st_dir" CAMEL_SLOT_POLL=1 timeout 15 bash "$0" take build >/dev/null 2>&1 &&
        date +%s%N > "$st_dir/early.at" ) &
    early=$!
    sleep 0.5
    ( CAMEL_SLOT_DIR="$st_dir" CAMEL_SLOT_POLL=0.05 timeout 15 bash "$0" take build >/dev/null 2>&1 &&
        date +%s%N > "$st_dir/late.at" ) &
    late=$!
    sleep 0.5
    kill "$one" 2>/dev/null
    wait "$early" "$late" 2>/dev/null
    kill "$two" 2>/dev/null
    wait 2>/dev/null
    t_early=$(cat "$st_dir/early.at" 2>/dev/null)
    t_late=$(cat "$st_dir/late.at" 2>/dev/null)
    [ -n "$t_early" ] && [ -n "$t_late" ] && [ "$t_early" -lt "$t_late" ]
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

# --- the install lock ---------------------------------------------------------------------------
# st_reader <seconds> <dir> <ready-file>: hold a shared lock on an install in a child, as a run that reads
# it would, and print the child's pid once the lock is held. The sleep gives up the descriptor, so a
# `kill -9` of the child is the whole of "the reader died".
st_reader() {
    local f
    f=$(CAMEL_SLOT_DIR="$st_dir" bash "$0" install-lock-path "$2")
    rm -f "$3"
    ( exec 5>>"$f"
      CAMEL_SLOT_DIR="$st_dir" bash "$0" install-lock shared 5 "$2" || exit 1
      : > "$3"
      sleep "$1" 5>&- ) >/dev/null 2>&1 &
    echo $!
    local waited=0
    while [ ! -e "$3" ] && [ "$waited" -lt 50 ]; do sleep 0.1; waited=$((waited + 1)); done
}

# st_install_try <mode> <dir> <seconds>: the lock asked for by a process of its own, with a time limit
# that is the test's, not the tool's. Exit 0 when it was given, 124 when it was still waiting.
st_install_try() {
    local f
    f=$(CAMEL_SLOT_DIR="$st_dir" bash "$0" install-lock-path "$2")
    timeout "$3" bash -c 'exec 5>>"$1"; CAMEL_SLOT_DIR="$2" exec bash "$3" install-lock "$4" 5 "$5"' _ "$f" "$st_dir" "$0" "$1" "$2"
}

# A writer waits while a reader holds the install, says why in one line, and goes on the moment the
# reader ends -- by the lock's release, with no time passing in between that a poll would add.
st_writer_waits_for_reader() {
    local dir="$st_dir/inst-a" f reader out
    mkdir -p "$dir"
    reader=$(st_reader 4 "$dir" "$st_dir/ready-a")
    f=$(CAMEL_SLOT_DIR="$st_dir" bash "$0" install-lock-path "$dir")
    ( exec 5>>"$f"
      CAMEL_SLOT_DIR="$st_dir" bash "$0" install-lock exclusive 5 "$dir" 2>"$st_dir/writer-a.err"
      date +%s%N > "$st_dir/writer-a.done"
      sleep 3 5>&- ) >/dev/null 2>&1 &
    sleep 1
    [ ! -e "$st_dir/writer-a.done" ] || { kill "$reader" 2>/dev/null; return 1; }
    grep -q "waiting for 1 reading(s) of $dir to finish" "$st_dir/writer-a.err" || { kill "$reader" 2>/dev/null; return 1; }
    kill "$reader" 2>/dev/null
    local waited=0
    while [ ! -e "$st_dir/writer-a.done" ] && [ "$waited" -lt 30 ]; do sleep 0.1; waited=$((waited + 1)); done
    [ -e "$st_dir/writer-a.done" ]
}

# Two runs reading one install do not wait for each other.
st_readers_share() {
    local dir="$st_dir/inst-b" one
    mkdir -p "$dir"
    one=$(st_reader 4 "$dir" "$st_dir/ready-b")
    st_install_try shared "$dir" 3
    local rc=$?
    kill "$one" 2>/dev/null
    [ "$rc" = 0 ]
}

# A reader that dies releases the install with nothing left behind: a writer is given it at once.
st_dead_reader_releases() {
    local dir="$st_dir/inst-c" one rc
    mkdir -p "$dir"
    one=$(st_reader 30 "$dir" "$st_dir/ready-c")
    st_install_try exclusive "$dir" 1
    [ "$?" = 124 ] || { kill -9 "$one" 2>/dev/null; return 1; }
    kill -9 "$one" 2>/dev/null
    wait "$one" 2>/dev/null
    st_install_try exclusive "$dir" 3
}

# A build that wrote an install and then reads it turns its exclusive lock into a shared one on the
# same descriptor: another reader is let in, and a writer is not.
st_downgrade_keeps_the_install() {
    local dir="$st_dir/inst-d" f holder waited=0
    mkdir -p "$dir"
    f=$(CAMEL_SLOT_DIR="$st_dir" bash "$0" install-lock-path "$dir")
    rm -f "$st_dir/ready-d"
    ( exec 5>>"$f"
      CAMEL_SLOT_DIR="$st_dir" bash "$0" install-lock exclusive 5 "$dir" || exit 1
      CAMEL_SLOT_DIR="$st_dir" bash "$0" install-lock shared 5 "$dir" || exit 1
      : > "$st_dir/ready-d"
      sleep 30 5>&- ) >/dev/null 2>&1 &
    holder=$!
    while [ ! -e "$st_dir/ready-d" ] && [ "$waited" -lt 50 ]; do sleep 0.1; waited=$((waited + 1)); done
    st_install_try shared "$dir" 3
    local readers=$?
    st_install_try exclusive "$dir" 1
    local writer=$?
    kill -9 "$holder" 2>/dev/null
    [ "$readers" = 0 ] && [ "$writer" = 124 ]
}

# --- the retained install -----------------------------------------------------------------------
# These run with the scratch directory's `slots` as the slot directory, so the retained directory is
# the scratch directory's own `retained` and nothing outside it is touched. st_dir is the slot directory
# the helpers above lock in; it is set for the length of one check and put back.
st_with_slots() {
    local saved="$st_dir" rc
    mkdir -p "$saved/slots"
    st_dir="$saved/slots"
    "$@"
    rc=$?
    st_dir="$saved"
    return $rc
}

st_retain() { CAMEL_SLOT_DIR="$st_dir" bash "$0" retain "$@"; }
st_retained_path() { CAMEL_SLOT_DIR="$st_dir" bash "$0" retained-path "$@"; }

# Retaining a key's install again replaces the copy kept before: one copy per key and tag, with the new
# bytes, and a change to the source after the copy does not reach it.
st_retain_replaces() {
    local a="$st_dir/../src-a" b="$st_dir/../src-b" p
    mkdir -p "$a" "$b"
    echo one > "$a/build-info.json"; echo old > "$a/only-in-old"
    echo two > "$b/build-info.json"
    st_retain keyA latest "$a" || return 1
    p=$(st_retained_path keyA latest)
    [ "$(cat "$p/build-info.json")" = one ] || return 1
    echo changed > "$a/build-info.json"
    [ "$(cat "$p/build-info.json")" = one ] || return 1
    st_retain keyA latest "$b" || return 1
    [ "$(cat "$p/build-info.json")" = two ] && [ ! -e "$p/only-in-old" ] || return 1
    [ "$(ls "$(dirname "$p")" | wc -l)" = 1 ] || return 1
    # another key's copy is its own
    st_retain keyB latest "$a" || return 1
    [ "$(cat "$p/build-info.json")" = two ]
}

# A reading that holds the retained install keeps its replacement waiting, and the replacement goes on
# the moment the reading ends.
st_retain_waits_for_reader() {
    local src="$st_dir/../src-c" p reader waited=0
    mkdir -p "$src"; echo new > "$src/build-info.json"
    mkdir -p "$src/x"
    local old="$st_dir/../src-c-old"; mkdir -p "$old"; echo old > "$old/build-info.json"
    st_retain keyC latest "$old" || return 1
    p=$(st_retained_path keyC latest)
    reader=$(st_reader 4 "$p" "$st_dir/ready-r")
    ( st_retain keyC latest "$src"; date +%s > "$st_dir/retain-c.done" ) >/dev/null 2>&1 &
    sleep 1
    [ ! -e "$st_dir/retain-c.done" ] && [ "$(cat "$p/build-info.json")" = old ] || { kill "$reader" 2>/dev/null; return 1; }
    kill "$reader" 2>/dev/null
    while [ ! -e "$st_dir/retain-c.done" ] && [ "$waited" -lt 50 ]; do sleep 0.1; waited=$((waited + 1)); done
    [ -e "$st_dir/retain-c.done" ] && [ "$(cat "$p/build-info.json")" = new ]
}

# Promotion installs are kept by revision, the newest two of them; a third promotion takes the oldest
# away, and the age cleanup leaves them however old they are.
st_promotion_keeps_two() {
    local src="$st_dir/../src-p" one two three
    mkdir -p "$src"; echo x > "$src/build-info.json"
    CAMEL_SLOT_DIR="$st_dir" bash "$0" retain-promotion aaa "$src" || return 1
    CAMEL_SLOT_DIR="$st_dir" bash "$0" retain-promotion bbb "$src" || return 1
    one=$(st_retained_path promotion aaa); two=$(st_retained_path promotion bbb)
    [ -d "$one" ] && [ -d "$two" ] || return 1
    touch -d '11 days ago' "$one"; touch -d '10 days ago' "$two"
    CAMEL_SLOT_DIR="$st_dir" bash "$0" retained-clean 7 || return 1
    [ -d "$one" ] && [ -d "$two" ] || return 1
    CAMEL_SLOT_DIR="$st_dir" bash "$0" retain-promotion ccc "$src" || return 1
    three=$(st_retained_path promotion ccc)
    [ ! -e "$one" ] && [ -d "$two" ] && [ -d "$three" ]
}

# The cleanup removes a key's copy that was last kept long ago and leaves a recent one; a copy that a
# reading holds stays however old it is.
st_clean_spares_held() {
    local src="$st_dir/../src-d" old held fresh reader
    mkdir -p "$src"; echo x > "$src/build-info.json"
    st_retain keyOld latest "$src" || return 1
    st_retain keyHeld latest "$src" || return 1
    st_retain keyFresh latest "$src" || return 1
    old=$(st_retained_path keyOld latest)
    held=$(st_retained_path keyHeld latest)
    fresh=$(st_retained_path keyFresh latest)
    touch -d '10 days ago' "$old" "$held"
    reader=$(st_reader 6 "$held" "$st_dir/ready-h")
    CAMEL_SLOT_DIR="$st_dir" bash "$0" retained-clean 7 || { kill "$reader" 2>/dev/null; return 1; }
    local gone=0 kept=0
    [ ! -e "$old" ] && gone=1
    [ -d "$held" ] && [ -d "$fresh" ] && kept=1
    kill "$reader" 2>/dev/null
    [ "$gone" = 1 ] && [ "$kept" = 1 ]
}

# make_room lets go of the install kept longest ago first, skips one a reading holds and the promotion
# installs, and stops as soon as the room is there.
st_make_room_oldest_first() {
    local src="$st_dir/../src-r" a b c held reader root rc
    mkdir -p "$src"; echo x > "$src/build-info.json"
    for k in roomA roomB roomC roomHeld; do st_retain "$k" latest "$src" || return 1; done
    CAMEL_SLOT_DIR="$st_dir" bash "$0" retain-promotion ppp "$src" || return 1
    a=$(st_retained_path roomA latest); b=$(st_retained_path roomB latest)
    c=$(st_retained_path roomC latest); held=$(st_retained_path roomHeld latest)
    touch -d '4 days ago' "$held"; touch -d '3 days ago' "$a"; touch -d '2 days ago' "$b"; touch -d '1 day ago' "$c"
    root="$(dirname -- "$st_dir")/retained"
    reader=$(st_reader 6 "$held" "$st_dir/ready-r")
    # The stand-in disk has 100 free less 30 for each of this check's four installs still kept. The
    # slot directory is shared with the checks before this one: their installs may go too, but they
    # do not count. Four kept leave none; 40 free means two have to go, and the held one is not one.
    CAMEL_AVAIL_KIB_COMMAND="n=\$(ls -d '$root'/room*/latest 2>/dev/null | wc -l); echo \$((100 - n * 30 < 0 ? 0 : 100 - n * 30))" \
        CAMEL_SLOT_DIR="$st_dir" bash "$0" make-room "$st_dir" 40
    rc=$?
    kill "$reader" 2>/dev/null
    [ "$rc" = 0 ] && [ -d "$held" ] && [ ! -e "$a" ] && [ ! -e "$b" ] && [ -d "$c" ] && [ -d "$(st_retained_path promotion ppp)" ]
}

# When every install that may go has gone and the room is still short, make_room says so.
st_make_room_reports_short() {
    local src="$st_dir/../src-s"
    mkdir -p "$src"; echo x > "$src/build-info.json"
    st_retain keyOnly latest "$src" || return 1
    ! CAMEL_AVAIL_KIB_COMMAND="echo 10" CAMEL_SLOT_DIR="$st_dir" bash "$0" make-room "$st_dir" 40
}

self_test() {
    st_dir=$(mktemp -d "${TMPDIR:-/tmp}/host-slots-selftest.XXXXXX") || die "cannot make a scratch slot directory"
    trap 'rm -rf "$st_dir"' EXIT
    st_check "a lane caller is given slot 1, never the reserved slot 0" [ "$(st_index build)" = 1 ]
    st_check "a reserved caller is given slot 0" [ "$(st_index build --reserved)" = 0 ]
    st_check "slot 0 goes to the next run as the build's process exits, not on a poll" st_returns_at_once
    st_check "a lane caller does not take slot 0 while the seat holds it" st_lane_waits_for_zero
    st_check "two waiting callers are served in the order they began to wait" st_first_come_first_served
    st_check "one tree packed twice fingerprints the same whatever its files' times" st_same_tree_same_fingerprint
    st_check "a changed file fingerprints differently even with an older time" st_changed_content_differs
    st_check "a take interrupted by INT ends itself and leaves nothing holding a slot" st_interrupted_by INT
    st_check "a take interrupted by TERM ends itself and leaves nothing holding a slot" st_interrupted_by TERM
    st_check "a take interrupted by HUP ends itself and leaves nothing holding a slot" st_interrupted_by HUP
    st_check "the caller after an interrupted take takes the slot at once" st_interrupt_gives_the_slot_back
    st_check "a writer waits while a reader holds the install, says so, and goes on when the reader ends" st_writer_waits_for_reader
    st_check "two readers of one install do not block each other" st_readers_share
    st_check "a reader that dies gives the install back" st_dead_reader_releases
    st_check "a build's exclusive lock turned shared lets readers in and keeps writers out" st_downgrade_keeps_the_install
    st_check "a retained install of a key is replaced by the next one of that key" st_with_slots st_retain_replaces
    st_check "replacing a retained install waits for the reading that holds it" st_with_slots st_retain_waits_for_reader
    st_check "the cleanup removes an old key's copy and spares a held one and a recent one" st_with_slots st_clean_spares_held
    st_check "promotion installs are kept by revision, the newest two, and the age cleanup leaves them" st_with_slots st_promotion_keeps_two
    st_check "making room lets go of the oldest retained install first, sparing a held one and the promotion installs" st_with_slots st_make_room_oldest_first
    st_check "making room says so when the room is still short after everything that may go has gone" st_with_slots st_make_room_reports_short
    echo "selftest: $st_checks checks, $st_failed failed"
    [ "$st_failed" = 0 ]
}

case "${1:-}" in
    tree-fingerprint)
        shift
        tree_fingerprint "$@"
        ;;
    install-lock-path)
        install_lock_path "${2:-}"
        ;;
    install-lock)
        mkdir -p "$slot_dir" 2>/dev/null || true
        install_lock "${2:-}" "${3:-}" "${4:-}"
        ;;
    retained-path)
        retained_path "${2:-}" "${3:-}"
        ;;
    retain)
        retain "${2:-}" "${3:-}" "${4:-}"
        ;;
    retained-clean)
        retained_clean "${2:-7}"
        ;;
    retain-promotion)
        retain_promotion "${2:-}" "${3:-}" "${4:-2}"
        ;;
    make-room)
        make_room "${2:-}" "${3:-}"
        exit $?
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
        sed -n '2,31p' "$0" | sed 's/^# \{0,1\}//'
        exit 2
        ;;
esac
