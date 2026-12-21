#!/usr/bin/env bash
# Copyright (c) 2026 The Camel Authors. All rights reserved.
# Use of this source code is governed by the Apache License 2.0.
#
# camel-run: the one place on the build host that admits a run, and says what it holds.
#
# THE HOST'S ONLY ADMISSION IS THE SLOTS (`host-slots.sh`). A build or a plan run takes one of three
# build slots or three test slots and keeps it until it ends; slot 0 of each kind is the merge seat's, a
# promotion's, a bisect step's and a revert's. There is no second mechanism -- no token pool, no ticket,
# no queue file. Two ways to admit a run that do not know about each other is the same thing as none, and
# the host is shared: it is only asked whether a run is correct, nothing on it is timed, so the width a
# run uses inside its slot is fixed and does not depend on what else the host is doing.
#
# Any `flock` written inline in a generated `run.sh` is a defect for the same reason.
#
# Failures that close, each a place where falling back would be easy and wrong:
#
#   1. this script absent, or not executable        -> the caller exits; it does not inline old code
#   2. the installed sha disagrees with the caller's expectation
#                                                  -> exits and names both, rather than running unknown code
#   3. the install cannot be verified (no checkout, no `.git`, `origin/integration` never fetched)
#                                                  -> exits and says which of the three is missing
#   4. a needed tool is missing (`date`, `awk`)     -> exits and names it
#   5. the installed bytes are not the bytes the install record was written for
#                                                  -> exits and prints both digests (see `version_check`)
#
# One thing opens, because it must not block:
#
#   * the slots script missing          -> `status` says so; a run refuses it (scripts/host-slots-guard.sh)
#
# A plan run:
#
#   * runs the command with `CAMEL_JOBS` set to the width it was asked for (default 16) and prints
#     `HOST_JOBS=<n>`: the width the runner opens, and the whole of what decides how many cases are in
#     flight. Its slot is what says whether it may be on the host at all.
#
# A build runs at `CAMEL_BUILD_TOKENS` (default 8) or at the `CMAKE_BUILD_PARALLEL_LEVEL` the pump passes,
# and nothing narrows it while it runs.
#
# Exit codes, because a run that measured nothing must not look like one that measured a red:
#   0  the command ran; its own code is what the caller sees
#   3  this script could not name its version, or the install is behind the bytes, or a tool is missing
#
# Subcommands:
#   plan      run the command that follows `--` at the job count it asks for; its cases take the permits
#             of the run's own `--jobs`
#   build     run the command at the build width (`CAMEL_BUILD_TOKENS`, default 8)
#   status    print the slots as they are now, by pid
#   self-test check the slot admission against slots of its own (needs `flock` and `/proc`)
#   install   idempotent: put this script and `host-slots.sh` in the install directory and record
#             `<version> <sha256 of this script> <sha256 of the slot script>` beside them, print
#             `installed <version> (...) at <time>`. It refuses a checkout with uncommitted changes to
#             either file: the version would name bytes the commit does not contain.
#
# Usage from a generated run.sh:
#   CAMEL_JOBS=16 "${CAMEL_RUN:=<home>/camel-work/bin/camel-run}" plan --lane "$name" --branch "$branch" -- \
#       bash plan.sh
set -u

SELF="${BASH_SOURCE[0]}"
INSTALL_DIR="${CAMEL_RUN_HOME:-$HOME/camel-work/bin}"
INSTALLED="$INSTALL_DIR/camel-run"
VERSION_FILE="$INSTALL_DIR/camel-run.sha"
# Where the seats are, for the one sentence `install` prints: the slot script decides it for itself
# (`CAMEL_SLOT_DIR`) and this line only repeats the same default.
SLOT_DIR="${CAMEL_SLOT_DIR:-${HOME:-/home/$(id -un)}/camel-slots}"
LANE="${CAMEL_LANE:-$(basename "$PWD")}"
BRANCH="${CAMEL_BRANCH:-}"

say() { printf '[camel-run] %s\n' "$*"; }
die() { printf '[camel-run] %s\n' "$*" >&2; exit 3; }

sha_of() {
    # The version this script is, as git knows it. No git, no version -- and then the caller refuses.
    local dir
    dir=$(dirname "$SELF")
    git -C "$dir" rev-parse --short=9 HEAD 2>/dev/null || true
}

digest_of() { sha256sum "$1" 2>/dev/null | cut -d' ' -f1; }

# The paths an install is made of, inside the checkout. They are names of the repository, not of the
# install directory: an install copies these files out of a commit, and the record beside the installed
# copies names that commit, so the bytes can be read again from it and compared. The script and the slot
# script travel together: `camel-run` hands out no seat itself, it asks `host-slots.sh` beside it.
COMMIT_SELF='internal/tools/host/camel-run.sh'
COMMIT_SLOTS='internal/tools/host-slots.sh'
# Where the seats are. The slot script decides this for itself (`CAMEL_SLOT_DIR`), and this line only
# repeats the same default for the sentence `install` prints.
SLOT_DIR="${CAMEL_SLOT_DIR:-${HOME:-/home/$(id -un)}/camel-slots}"

self_sha() { sha_of; }

# The bytes of a path in a commit, as the commit holds them -- never as a working tree holds them. An
# install that copied the working tree would install bytes no commit contains, and then write a record
# saying they are that commit's, which is the one thing the record exists to prevent.
commit_bytes() { # <checkout-or-subdirectory> <commit> <path>
    git -C "$1" show "$2:$3" 2>/dev/null
}

repo_toplevel() { git -C "$1" rev-parse --show-toplevel 2>/dev/null; }

# What version these bytes are, said only when it can be said truthfully; `VERSION` is the one name
# every message uses afterwards, and `SOURCE` is the commit the record says they came from.
#
# The installed copy lives in a directory that is not a checkout, so git cannot name it there. What
# the record has to prove is the bytes: this file's digest and the slot script's are compared with the
# two digests the install wrote, and a disagreement exits with both numbers, because "the installed
# bytes are not what was installed" is the finding and "unknown version" would hide it.
#
# The record's first field is the commit both files were taken from, and it is compared too: two files
# of the same commit is what an install promises, and comparing only the digests would let a record
# that names one commit sit beside a slot script taken from another.
#
# The commit in the record says where those bytes came from, and a reading does not have to be able to
# read it. The host's tools are the host's: every run on this host loads the installed copy, and a tree
# that has not fetched the commit the install names is still a tree whose runs should go.
version_check() {
    local dir have recorded want want_slots mine mine_slots
    VERSION=''
    SOURCE=''
    dir=$(dirname "$SELF")
    have=$(sha_of)
    if [ -n "$have" ]; then
        VERSION="$have"
        return 0
    fi
    if [ ! -f "$VERSION_FILE" ]; then
        die "cannot name this script's version: $dir is not a git checkout and there is no install record at $VERSION_FILE. Run it from a checkout, or install it from one (camel-run.sh install)"
    fi
    recorded=$(awk 'NR == 1 { print $1 }' "$VERSION_FILE" 2>/dev/null)
    want=$(awk 'NR == 1 { print $2 }' "$VERSION_FILE" 2>/dev/null)
    want_slots=$(awk 'NR == 1 { print $3 }' "$VERSION_FILE" 2>/dev/null)
    mine=$(digest_of "$SELF")
    if [ -z "$recorded" ] || [ -z "$want" ] || [ -z "$want_slots" ] || [ -z "$mine" ]; then
        die "the install record $VERSION_FILE cannot name these bytes: it holds '${recorded:-}' '${want:-}' '${want_slots:-}' and $SELF has no digest of its own. Reinstall with a version that records this script and the slot script (camel-run.sh install)"
    fi
    # `sha`, then the script's digest: the two say the record covers bytes, and that this is the same
    # script the record was written for. The slot script's own bytes are next, and a missing one is the
    # install being incomplete rather than the bytes differing.
    mine_slots=$(digest_of "$(dirname "$SELF")/host-slots.sh")
    if [ -z "$mine_slots" ]; then
        mine_slots=$(digest_of "$INSTALL_DIR/host-slots.sh")
    fi
    if [ "$mine" != "$want" ]; then
        die "installed bytes differ from the install record: expected $want (taken from $recorded), found $mine ($SELF). Reinstall from that checkout (camel-run.sh install)"
    fi
    if [ -z "$mine_slots" ]; then
        die "the install is incomplete: host-slots.sh is not beside $SELF, and a run needs the slot script of the version it is. Reinstall from a checkout (camel-run.sh install), which copies both files"
    fi
    if [ "$mine_slots" != "$want_slots" ]; then
        die "installed bytes differ from the install record: expected $want_slots for the slot script (taken from $recorded), found $mine_slots. Reinstall from that checkout (camel-run.sh install)"
    fi
    VERSION=$(printf '%s' "$mine" | cut -c1-12)
    SOURCE="$recorded"
}

check_version() {
    # The caller may name the version it expects (a run.sh records the one that generated it). A
    # disagreement is refused with both values, because "which tools took this reading" is the question
    # that cost half a day.
    local want="${CAMEL_RUN_EXPECT:-}"
    local have
    version_check
    have="$VERSION"
    if [ -n "$want" ] && [ "$want" != "$have" ]; then
        die "version mismatch: this script is $have, the run expects $want. Reinstall from origin/integration, or run with CAMEL_RUN_EXPECT=$have if $have is known good"
    fi
}

check_tools() {
    for t in date awk sha256sum; do
        command -v "$t" >/dev/null 2>&1 || die "missing tool: $t"
    done
}

load_line() {
    local l
    l=$(awk '{print $1" "$2" "$3}' /proc/loadavg 2>/dev/null || echo '')
    echo "loadAtStart: $l"
}


# A plan run takes nothing here: the width it opens at (`CAMEL_JOBS`, 16 when unset) is the whole of
# what it decides about concurrency, and whether this run may be on the host at all was settled before
# it started -- `camel-remote` holds a slot for it (`internal/tools/host-slots.sh`) and the guard
# (`scripts/host-slots-guard.sh`) refuses a plan of one of our trees started without one. The command is
# `exec`-ed: nothing here has to outlive it, because there is nothing to give back.
cmd_plan() {
    local want="${CAMEL_JOBS:-16}"
    check_tools
    check_version
    say "CAMEL_RUN $VERSION lane=$LANE branch=${BRANCH:-?} plan jobs=$want"
    case "$want" in
        ''|*[!0-9]*) die "CAMEL_JOBS is not a number: '$want'" ;;
    esac
    [ "$want" -ge 1 ] || die "CAMEL_JOBS is $want; a plan run needs at least one job"
    [ "${1:-}" = '--' ] && shift
    # `HOST_JOBS` is what the local side records as the width the run ran at: the ceiling it asked for.
    echo "HOST_JOBS=$want"
    load_line
    export CAMEL_JOBS="$want"
    [ "$#" -ge 1 ] || return 0
    exec "$@"
}
# A build runs at the width it asks for (`CAMEL_BUILD_TOKENS`, 8 when unset), and `camel-remote` passes
# its own width through `CMAKE_BUILD_PARALLEL_LEVEL`; nothing here narrows it. Concurrency between runs
# is the slot's business, not this command's.
cmd_build() {
    local want="${CAMEL_BUILD_TOKENS:-8}"
    check_tools
    check_version
    say "CAMEL_RUN $VERSION lane=$LANE build width=$want"
    echo "tokensWanted: $want"
    load_line
    [ "$#" -ge 1 ] && [ "$1" = '--' ] && shift
    [ "$#" -ge 1 ] || return 0
    exec "$@"
}
cmd_status() {
    check_tools
    # The same resolution a plan run does, so an install that fell behind is seen here -- by the
    # cheapest command there is -- rather than on the run it would have refused.
    version_check
    say "CAMEL_RUN $VERSION"
    [ -n "$SOURCE" ] && echo "installedFrom: $SOURCE"
    # The slots are the whole of what says who is on the host: three of each kind, one reserved. An
    # install puts both files in the install directory (`camel-run.sh install`); a status asked of a
    # checkout reads the slot script beside itself. The slots the install would hand out are the ones
    # this prints, so the install directory is asked first.
    slots_script="$INSTALL_DIR/host-slots.sh"
    [ -x "$slots_script" ] || slots_script="$(dirname "$SELF")/host-slots.sh"
    if [ -x "$slots_script" ]; then
        bash "$slots_script" status
    else
        echo "slots: no host-slots.sh beside the installed camel-run ($slots_script)"
    fi
    load_line
}

cmd_install() {
    # Idempotent: running it twice changes nothing after the first time, and it says so either way.
    mkdir -p "$INSTALL_DIR" || die "cannot create $INSTALL_DIR"
    local here root sha digest slots_sum changed=0 src dst head tip take fetch_out
    here=$(cd "$(dirname "$SELF")" && pwd)
    root=$(repo_toplevel "$here")
    [ -n "$root" ] || die "cannot take a commit from $here: it is not inside a git checkout, and an install is the bytes of a commit"
    sha=$(self_sha)
    [ -z "$sha" ] && die "cannot name this script's version; install from a checkout of origin/integration"
    # The record names the bytes, so it may only be written for bytes a commit holds. A copy edited on
    # the way in would install under a commit it is not -- which is the one thing the record exists to
    # prevent. The working tree is checked too, so a local edit is refused by name rather than silently
    # ignored in favour of the commit's bytes.
    if [ -n "$(git -C "$root" status --porcelain --untracked-files=no -- "$COMMIT_SELF" "$COMMIT_SLOTS" 2>/dev/null)" ]; then
        die "the checkout at $here has uncommitted changes to this script or the slot script, so $sha would name bytes that commit does not contain. Commit them, then install"
    fi
    # The commit has to be in this checkout before its files are taken from it: it comes from the host's
    # mirror through `origin`, and a mirror that never carried it fails here -- with git's own words --
    # instead of an install that quietly copies whatever the working tree holds. `CAMEL_RUN_INSTALL_ANY_REF=1`
    # installs a commit on purpose, from a tree that may have no mirror at all, so it takes the commit as
    # the checkout has it and the check that it is readable stands for both paths.
    if [ "${CAMEL_RUN_INSTALL_ANY_REF:-0}" != 1 ]; then
        if ! fetch_out=$(git -C "$here" fetch --quiet origin integration 2>&1); then
            die "cannot take the commit to install: git fetch origin integration failed in $here${fetch_out:+ -- }${fetch_out:-}"
        fi
        # Only the tip installs. The installed copy is the one every run on this host loads, so an install from
        # a lane's tree would put that lane's bytes where every lane reads them. The refusal names both commits
        # so the reason is checkable.
        head=$(git -C "$here" rev-parse HEAD 2>/dev/null)
        tip=$(git -C "$here" rev-parse --verify -q 'refs/remotes/origin/integration^{commit}' 2>/dev/null)
        [ -n "$tip" ] || die "not installing: $here cannot read origin/integration, so there is no tip to check this checkout against. Fetch it, then install (or set CAMEL_RUN_INSTALL_ANY_REF=1 to install a non-tip on purpose)"
        [ "$head" = "$tip" ] || die "not installing: this checkout's HEAD ($head) is not the tip of origin/integration ($tip), and the installed copy is what every run on this host loads. Install from a checkout of the tip, or set CAMEL_RUN_INSTALL_ANY_REF=1 to install a non-tip on purpose"
    fi
    git -C "$here" cat-file -e "${sha}^{commit}" 2>/dev/null || die "cannot take the commit to install: $here cannot read $sha after fetching from the mirror, so the files of that commit do not exist here"
    take=$(mktemp -d) || die "cannot make a temporary directory to take the commit's files into"
    commit_bytes "$here" "$sha" "$COMMIT_SELF" > "$take/camel-run" || die "cannot take $COMMIT_SELF from $sha"
    commit_bytes "$here" "$sha" "$COMMIT_SLOTS" > "$take/host-slots.sh" || die "cannot take $COMMIT_SLOTS from $sha"
    [ -s "$take/camel-run" ] && [ -s "$take/host-slots.sh" ] || die "the commit $sha holds an empty $COMMIT_SELF or $COMMIT_SLOTS, and an empty file cannot be the installed copy"
    digest=$(digest_of "$take/camel-run")
    slots_sum=$(digest_of "$take/host-slots.sh")
    if [ -z "$digest" ] || [ -z "$slots_sum" ]; then
        die "cannot compute a digest of the commit's $COMMIT_SELF or $COMMIT_SLOTS, so the record could not be checked. Refusing to install"
    fi
    # The script and the slot script travel together: a run resolves the slots beside the installed copy,
    # and a slot script of another version would hand out seats by rules this version does not hold.
    # `cmp` against the destination is what makes the second install of the same commit say `unchanged`:
    # the bytes compared are the commit's, never the already installed copy's. Each file is replaced by a
    # rename, so a process already reading the old one keeps reading it whole.
    for src in "$take/camel-run" "$take/host-slots.sh"; do
        case "$src" in
            "$take/camel-run") dst="$INSTALLED" ;;
            *) dst="$INSTALL_DIR/host-slots.sh" ;;
        esac
        if [ -f "$dst" ] && [ ! -L "$dst" ] && cmp -s "$src" "$dst"; then continue; fi
        cp "$src" "$dst.tmp" && chmod 755 "$dst.tmp" && mv -f "$dst.tmp" "$dst" || die "install failed at $dst"
        changed=$((changed + 1))
    done
    rm -rf "$take"
    # `<version> <sha256 of this script> <sha256 of the slot script>`: the version, and the bytes it is a
    # version of.
    printf '%s %s %s\n' "$sha" "$digest" "$slots_sum" > "$VERSION_FILE"
    # The cache bound a run gives its build is that run's alone (`CCACHE_MAXSIZE`, exported while the
    # build runs), and it goes away with the run. What a build outside a lane keeps is the cache's own
    # configuration, and an unbounded cache grows until the disk the runs need is gone. Install writes
    # the bound a run falls back to when the disk is not wide enough for the larger one, so the cache
    # reaches that size and no further; a run with room for the larger bound still exports it.
    if command -v ccache >/dev/null 2>&1; then ccache --set-config=max_size=20G || say "ccache: could not set the cache bound; the runs still bound their own cache"; fi
    echo "installed $sha (camel-run $digest, host-slots $slots_sum) at $(date -u +%Y-%m-%dT%H:%M:%SZ) (from $here; $([ "$changed" = 0 ] && echo 'unchanged' || echo "$changed file(s) replaced"))"
    say "installed: $INSTALLED and $INSTALL_DIR/host-slots.sh; the slots are $SLOT_DIR/{build,test}-{0,1,2}.lock"
}

# The slots, against a slot directory of this test's own (a temporary directory, so nothing here
# touches the seats of the runs on the host). It needs what the slots need -- `flock` and a readable
# `/proc` -- and says so and stops where either is missing, instead of reporting a pass it could not
# have measured.
#
# Every wait is a bounded poll on `host-slots.sh status`, never a clock reading: a loaded host
# stretches every wait, so "it took under N seconds" would only say how busy the machine was.
cmd_self_test() {
    local root bad=0 out code i pid holders slots checks
    if ! command -v flock >/dev/null 2>&1; then
        echo 'skip  camel-run self-test: this host has no flock, and the slots are files locked by it; run it on the build host'
        return 0
    fi
    if [ ! -r /proc/self/stat ]; then
        echo 'skip  camel-run self-test: /proc is not readable here (the status reading names a holder by it); run it on the build host'
        return 0
    fi
    # In a checkout the slots script is beside this script; an installed copy has its own beside itself,
    # and that is the one a run on this host uses. The test reads the tree it is testing, so it falls
    # back to the checkout's copy.
    slots="$(dirname "$INSTALLED")/host-slots.sh"
    [ -f "$slots" ] || slots="$(cd "$(dirname "$SELF")" && pwd)/../host-slots.sh"
    [ -f "$slots" ] || die "self-test needs $slots"
    version_check
    root=$(mktemp -d "${TMPDIR:-/tmp}/camel-run-selftest.XXXXXX") || die "cannot make a test directory"
    # The test's own seats: a directory of its own, so nothing here touches the slots the host's runs
    # hold, and a poll short enough to keep the checks quick without reading a clock.
    export CAMEL_SLOT_DIR="$root/slots" CAMEL_SLOT_POLL=0.1 CAMEL_SLOT_QUIET=1 CAMEL_LANE=selftest
    mkdir -p "$CAMEL_SLOT_DIR"

    # Wait until `status <kind>` shows PATTERN, at most about 30 s. Every wait in these checks is this
    # poll, never a clock reading: a loaded host stretches every wait, so "it took under N seconds" would
    # only say how busy the machine was.
    # `status <kind>` prints one line per held slot, the slot's index first; the slot is held when a
    # line's first field is that index.
    settle_status() { # <kind> <index>
        i=0
        while :; do
            out=$(bash "$slots" status "$1" 2>/dev/null)
            printf '%s\n' "$out" | awk -v want="$2" '$1 == want { found = 1 } END { exit !found }' && return 0
            i=$((i + 1))
            [ "$i" -lt 300 ] || return 1
            sleep 0.1
        done
    }
    # A holder of this test's own: `hold` takes a slot and sleeps until it is killed, so the lock lives
    # exactly as long as the shell that holds it -- the property the slots are built on.
    hold_slot() { # <kind> [--reserved]
        bash "$slots" hold "$@" >/dev/null 2>&1 &
        echo $!
    }
    # Every descendant of a pid, newest last, for killing a whole holder.
    tree_of() {
        local p
        echo "$1"
        for p in $(ps -o pid= --ppid "$1" 2>/dev/null); do tree_of "$p"; done
    }
    kill_tree() { # <pid>
        local p
        for p in $(tree_of "$1" | sort -rn); do kill -9 "$p" 2>/dev/null; done
    }

    # 1. a lane takes slot 1, never 0: slot 0 is the merge seat's, and a lane that took it would sit in
    #    front of the work that must not wait.
    out=$( ( eval "$(bash "$slots" take build --print-fd)" && echo "kind=$CAMEL_SLOT_KIND index=$CAMEL_SLOT_INDEX" ) 2>&1 )
    case "$out" in
        *'kind=build index=1'*) echo 'ok    a lane takes build slot 1, not the reserved slot 0' ;;
        *) echo "FAIL  a lane take: $out"; bad=$((bad + 1)) ;;
    esac

    # 2. a lane's two slots held, and the lane waits instead of taking 0 -- while `--reserved` is given
    #    0 at once. The waiting take is bounded by `timeout`: what is read is that it did not take a slot,
    #    not how long it waited.
    holders=$(hold_slot build); pid=$(hold_slot build)
    settle_status build 1 && settle_status build 2 || echo 'FAIL  the test could not fill slots 1 and 2'
    out=$(timeout 3 bash "$slots" take build --print-fd 2>&1)
    code=$?
    case "$code:$out" in
        124:*) echo 'ok    with slots 1 and 2 held a lane waits for a slot rather than taking the reserved one' ;;
        *index=0*) echo "FAIL  a lane take on a full lane set was given slot 0: $out"; bad=$((bad + 1)) ;;
        *) echo "FAIL  a lane take on a full lane set: exit $code: $out"; bad=$((bad + 1)) ;;
    esac
    out=$( ( eval "$(bash "$slots" take build --reserved --print-fd)" && echo "index=$CAMEL_SLOT_INDEX" ) 2>&1 )
    case "$out" in
        *'index=0'*) echo 'ok    the reserved caller takes slot 0 while both lane slots are held' ;;
        *) echo "FAIL  a reserved take on a full lane set: $out"; bad=$((bad + 1)) ;;
    esac

    # 3. a killed holder gives its slot back with nothing reading a lease or reaping it: the kernel drops
    #    a `flock` when the last descriptor that holds it dies.
    kill_tree "$pid"
    i=0
    while :; do
        out=$(bash "$slots" status build 2>/dev/null)
        case "$out" in *' 2 '*) i=$((i + 1)); [ "$i" -lt 50 ] && sleep 0.2 ;; *) break ;; esac
    done
    case "$out" in
        *' 2 '*) echo 'FAIL  a killed holder kept its slot'; bad=$((bad + 1)) ;;
        *) echo 'ok    a killed holder gives its slot back, with no lease, no expiry and no reaper' ;;
    esac

    # 4. `status` says who holds what, by pid and by the command that holds it: the line a person reads
    #    when a slot is not coming free.
    out=$(bash "$slots" status build 2>/dev/null)
    case "$out" in
        *" $holders "*) echo 'ok    status names the holder by pid' ;;
        *) echo "FAIL  status does not name the holder $holders: $out"; bad=$((bad + 1)) ;;
    esac
    case "$out" in
        *host-slots*) echo 'ok    status names the command that holds the slot' ;;
        *) echo "FAIL  status names no command for a held slot: $out"; bad=$((bad + 1)) ;;
    esac

    # 5. the command's own exit code reaches the caller through `plan`
    CAMEL_JOBS=1 "$SELF" plan -- bash -c 'exit 6' >/dev/null 2>&1
    code=$?
    [ "$code" = 6 ] && echo "ok    the command's own exit code 6 reaches the caller as 6" || { echo "FAIL  exit 6 became $code"; bad=$((bad + 1)); }
    kill_tree "$holders"
    wait 2>/dev/null

    local checks=7
    # 6. an install copies the slot script beside the script and records both digests, and a slot script
    #    changed after the install is refused by name. Only a checkout can install, so this check says
    #    `skip` from an installed copy.
    if [ -n "$(sha_of)" ]; then
        out=$(CAMEL_HOST_HOME="$root/ihome" CAMEL_RUN_HOME="$root/bin" CAMEL_RUN_INSTALL_ANY_REF=1 \
            bash "$SELF" install 2>&1 \
            && CAMEL_HOST_HOME="$root/ihome" CAMEL_RUN_HOME="$root/bin" bash "$root/bin/camel-run" status 2>&1)
        code=$?
        case "$code:$out" in
            0:*'CAMEL_RUN '*)
                if [ -f "$root/bin/host-slots.sh" ] && [ -x "$root/bin/host-slots.sh" ] \
                    && [ "$(awk 'NR == 1 { print NF }' "$root/bin/camel-run.sha")" = 3 ]; then
                    echo 'ok    an install copies the slot script beside the script and records both digests'
                else
                    echo "FAIL  the install left no slot script or a record without its digest: $(ls "$root/bin" 2>&1)"; bad=$((bad + 1))
                fi
                ;;
            *) echo "FAIL  an install from this checkout: exit $code: $out"; bad=$((bad + 1)) ;;
        esac
        echo '# changed after the install' >> "$root/bin/host-slots.sh"
        out=$(CAMEL_HOST_HOME="$root/ihome" CAMEL_RUN_HOME="$root/bin" bash "$root/bin/camel-run" status 2>&1)
        code=$?
        case "$code:$out" in
            3:*'installed bytes differ from the install record'*) echo 'ok    an installed copy refuses a slot script whose bytes are not the ones its record names' ;;
            *) echo "FAIL  a changed slot script was not refused: exit $code: $out"; bad=$((bad + 1)) ;;
        esac
    else
        echo 'skip  the install checks: this copy is not in a checkout, and only a checkout can install'
    fi
    rm -rf "$root"
    if [ "$bad" -eq 0 ]; then echo "selftest: $checks checks, 0 failed"; return 0; fi
    echo "selftest: $bad failed"; return 1
}

cmd="${1:-status}"
shift || true
case "$cmd" in
    plan)
        # --lane/--branch are convenience; the environment is authoritative, because the generated run.sh
        # already exports both.
        while [ "$#" -gt 0 ]; do
            case "$1" in
                --lane) LANE="$2"; shift 2 ;;
                --branch) BRANCH="$2"; shift 2 ;;
                --) shift; break ;;
                *) break ;;
            esac
        done
        cmd_plan "$@"
        ;;
    build) cmd_build "$@" ;;
    status) cmd_status ;;
    install) cmd_install ;;
    self-test) cmd_self_test ;;
    *) die "unknown subcommand '$cmd' (plan, build, status, self-test, install)" ;;
esac
