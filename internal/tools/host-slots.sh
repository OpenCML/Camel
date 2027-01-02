#!/usr/bin/env bash
# Fixed build and test slots on one host.
#
# A build takes one of four slots, a plan run one of five, and keeps it until it
# ends. The slots are plain files under a directory, each held with `flock`: the
# kernel releases a held lock when the last process that holds the descriptor dies,
# so a killed run gives its slot back with no lease, no expiry and no reaper. That
# is the whole mechanism of holding one -- there is no pool and nothing
# to recover.
#
# A slot of the build kind also owns a build tree (`~/<workroot>/.slots/build-<slot>/`):
# the sources of whichever lane takes it, plus the `build/` and `out/` that lane's run
# produced. A lane's checkout holds sources only, so the build follows the slot and is
# reused by every lane that takes it.
#
# `camel-remote.ps1` takes the slot, in the order the runs began to wait and with slot 0 kept for the
# merge seat and a promotion; what it writes into a run is the one place those rules are. This file
# reads who holds the slots, and guards the installs a build writes and a run reads.
#
# Usage:
#   host-slots.sh status                                      what is held, by pid
#   host-slots.sh self-test                                   the promises, on a scratch directory
#   host-slots.sh install-lock-path <dir>                     the lock file that guards the install <dir>
#   host-slots.sh install-lock shared|exclusive <fd> <dir>    lock that install on a descriptor the caller opened
#   host-slots.sh retained-path <key> <tag>                   where the install kept for that key and tag lives
#   host-slots.sh retain <key> <tag> <install>                keep a copy of an install, replacing the key's earlier one
#   host-slots.sh retained-clean [days]                       remove kept installs not built for days (7), unless read;
#                                                             also let go of old instrumented installs, installs whose
#                                                             checkout is gone, and installs over the total cap
#   host-slots.sh retained-enforce                            enforce the retained-keeps rules without the age sweep
#   host-slots.sh retain-promotion <revision> <install> [keep] [published]  keep a promotion's install by its revision, the
#                                                             last <keep> (2), and the one built from <published>
#   host-slots.sh cleanup-labels <slots-root> [minutes]       remove old slot output labels whose run is over (1440)
#   host-slots.sh cleanup-tmp <work-root> [minutes]           remove old compiled-install snapshots under .tmp (1440)
#   host-slots.sh usage [work-root]                           print the retained, readings, slot-label and tmp sizes
#
# The run exports CAMEL_SLOT_KIND, CAMEL_SLOT_INDEX and CAMEL_SLOT_FD and keeps that descriptor open. The
# `CAMEL_SLOT_*` names are what says "this run is in a slot" to everything below it;
# a build or a test run started outside one is refused (scripts/host-slots-guard.sh).
#
# What holds the lock is the process doing the work, not a child that merely outlives
# it: the work a run starts inherits the descriptor (that is how "the run is in a slot"
# reaches the compiler), but a process that only keeps its parent alive must not, or a
# killed holder's death leaves its slot held by a helper the kernel never counted as
# the holder.

set -u

slot_dir="${CAMEL_SLOT_DIR:-$HOME/camel-slots}"
kind=""

die() { echo "host-slots: $*" >&2; exit 2; }

# The slots are files locked by `flock`, and a host without it cannot hold one. Asked where a lock is
# taken rather than at the top of the file: fingerprinting a tree takes no lock, and the check that
# copies a tree into a slot must be able to ask for it on a machine that has no flock.
need_flock() {
    command -v flock >/dev/null 2>&1 || die "flock is not on this host; the slots are files locked by flock"
}

kind_slots() {
    case "$1" in
        build|test) ;;
        *) die "a slot is 'build' or 'test', not '$1'" ;;
    esac
}

path_of() { echo "$slot_dir/$1-$2.lock"; }

# The last slot index of a kind; camel-remote.ps1 ($buildSlotLast, $testSlotLast) hands out the same ones.
last_slot_of() {
    case "$1" in
        test) echo 4 ;;
        *) echo 3 ;;
    esac
}

# Which slots of this kind are held now, one per line: "<index> <pid> <command>".
held() {
    need_flock
    local k="$1" i f holder
    for i in $(seq 0 "$(last_slot_of "$k")"); do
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

# The parent of a process, from its stat line: the command name in parentheses is skipped whole, so
# spaces in it do not shift the fields.
install_ppid() {
    sed 's/^[^)]*) //' "/proc/$1/stat" 2>/dev/null | cut -d' ' -f2
}

# The run shell at the head of a process's lineage, when there is one. A run shell is the bash that
# runs the run directory's `run.sh`; the run that owns it is named by the `CAMEL_RUN_ID` its run.sh
# exports, the same one the run prints and the run panel shows.
install_run_shell() {
    local p="$1" cmd
    while [ -n "$p" ] && [ "$p" != 0 ]; do
        cmd=$(tr '\0' ' ' < "/proc/$p/cmdline" 2>/dev/null)
        case "$cmd" in
            *"/camel-remote-"*"/run.sh"*) printf '%s' "$p"; return 0 ;;
        esac
        p=$(install_ppid "$p")
    done
    return 1
}

# One line for the run whose shell is <pid>: its number, the plan its run.sh names and how long that
# shell has been running (at least as long as the reading it holds).
install_run_owner() {
    local p="$1" cmd word dir='' run='' plan='' age
    cmd=$(tr '\0' ' ' < "/proc/$p/cmdline" 2>/dev/null)
    for word in $cmd; do
        case "$word" in
            */camel-remote-*/run.sh) dir=${word%/*} ;;
        esac
    done
    if [ -n "$dir" ] && [ -f "$dir/run.sh" ]; then
        run=$(sed -n "s/^export CAMEL_RUN_ID='\([^']*\)'.*/\1/p" "$dir/run.sh" 2>/dev/null | head -1)
        plan=$(sed -n "s/^export CAMEL_PLAN_TARGET='\([^']*\)'.*/\1/p" "$dir/run.sh" 2>/dev/null | head -1)
    fi
    age=$(ps -o etimes= -p "$p" 2>/dev/null | tr -d ' ')
    printf 'run %s, plan %s, up %ss\n' "${run:-$p}" "${plan:-none}" "${age:-?}"
}

# Whether <pid> is in the writer's process tree: the writer's run shell (or, outside a run, the
# process that started this helper) and everything below it. That tree holds the same descriptor
# open while the wait line is computed, and is not a reading.
install_writer_process() {
    local p="$1" root="$2"
    while [ -n "$p" ] && [ "$p" != 0 ]; do
        [ "$p" = "$root" ] && return 0
        p=$(install_ppid "$p")
    done
    return 1
}

# The readings on a lock file now, one line per holder: a run's shell by the run number, plan and age
# its run.sh names; any other holder by pid, command and age. The kernel's lock table names the
# short-lived helper that took the lock, which has already exited, so the descriptors themselves are
# read instead: a run carries the install on descriptor 5. This writer's own run tree also holds that
# descriptor open (its shell, collect-out and the children this line is written from); that tree is
# left out, so only the readings are named.
install_reader_owners() {
    local f="$1" entry target p cmd runner='' own='' root='' runs='' others='' owners='' age
    # A process belongs to the run whose shell is the nearest above it. A run started below another run
    # (this file's self-test, when a run carries it) is a run of its own, not part of the outer one.
    own=$(install_run_shell $$ 2>/dev/null) || own=''
    if [ -z "$own" ]; then
        root=$(install_ppid $$ 2>/dev/null) || root=''
    fi
    for entry in /proc/[0-9]*/fd/5; do
        target=$(readlink -- "$entry" 2>/dev/null) || continue
        [ "$target" = "$f" ] || continue
        p=${entry#/proc/}; p=${p%%/*}
        runner=$(install_run_shell "$p") || runner=''
        if [ -n "$own" ] && [ "$runner" = "$own" ]; then
            continue
        fi
        if [ -n "$root" ] && install_writer_process "$p" "$root"; then
            continue
        fi
        if [ -n "$runner" ]; then
            case " $runs " in *" $runner "*) ;; *) runs="$runs $runner" ;; esac
        else
            case " $others " in *" $p "*) ;; *) others="$others $p" ;; esac
        fi
    done
    for p in $runs; do
        owners="${owners}$(install_run_owner "$p")"$'\n'
    done
    for p in $others; do
        cmd=$(tr '\0' ' ' < "/proc/$p/cmdline" 2>/dev/null)
        age=$(ps -o etimes= -p "$p" 2>/dev/null | tr -d ' ')
        owners="${owners}$(printf 'pid %s (%s), up %ss\n' "$p" "$(printf '%s' "$cmd" | cut -c1-80)" "${age:-?}")"$'\n'
    done
    printf '%s' "$owners"
}

# install_lock <shared|exclusive> <fd> <dir>: lock the descriptor the caller opened on that install's
# lock file. Asked once without waiting; when that is refused, one line says what is waited for and the
# wait is a blocking flock.
install_lock() {
    need_flock
    local mode="$1" fd="$2" dir="$3" flag f n owners
    case "$mode" in
        shared) flag=-s ;;
        exclusive) flag=-x ;;
        *) die "an install lock is 'shared' or 'exclusive', not '$mode'" ;;
    esac
    case "$fd" in ''|*[!0-9]*) die "install-lock needs the number of an open descriptor, not '$fd'" ;; esac
    f=$(install_lock_path "$dir")
    if flock -n $flag "$fd"; then
        [ "$mode" = shared ] && mark_retained_read "$dir"
        return 0
    fi
    n=$(install_readers "$f")
    if [ "$mode" = exclusive ] && [ "$n" -gt 0 ]; then
        owners=$(install_reader_owners "$f" | paste -sd ';' - | sed 's/;/; /g')
        [ -n "$owners" ] || owners='(holder not named)'
        echo "host-slots: waiting for $n reading(s) of $dir to finish: $owners" >&2
    elif [ "$mode" = exclusive ]; then
        echo "host-slots: waiting for the build writing $dir to finish" >&2
    else
        echo "host-slots: waiting for the build writing $dir to finish before it is read" >&2
    fi
    flock $flag "$fd" || die "could not lock $dir"
    [ "$mode" = shared ] && mark_retained_read "$dir"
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
# older copy under the install's exclusive lock (same lock file, same helper). A copy a reading holds is
# left where it is, and the new one goes beside it under `<key>.2`, `<key>.3` and so on: the build that
# keeps it holds a build slot, and the readers may themselves be waiting for a test slot. A search judges
# every kept copy by its stamp, so which of those names holds an install does not matter to it. A copy whose key has not been built for a while is removed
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

# Which retained install was read last. A directory's own time says when it was built, not when a run
# last read it, and a retained install that is read every day must not be let go before one nobody has
# opened for a week. Every read of a retained install touches a marker under `<retained>/.reads`, named
# after the install's full path; a marker that was never written falls back to the install's time, so
# an archive that predates the markers still has an order. The markers are not installs and no count
# or cleanup treats them as one.
retained_read_marker() {
    local dir="$1" root
    root=$(retained_root)
    case "$dir" in
        "$root"/*) ;;
        *) return 0 ;;
    esac
    printf '%s/.reads/%s\n' "$root" "$(printf '%s' "${dir#/}" | tr '/' '_')"
}

mark_retained_read() {
    local marker
    marker=$(retained_read_marker "$1")
    [ -n "$marker" ] || return 0
    mkdir -p "$(dirname -- "$marker")" 2>/dev/null || return 0
    touch -- "$marker" 2>/dev/null || true
}

retained_last_used() {
    local dir="$1" marker
    marker=$(retained_read_marker "$dir")
    if [ -n "$marker" ] && [ -f "$marker" ]; then
        find -- "$marker" -printf '%T@\n' 2>/dev/null | head -n 1
    else
        find -- "$dir" -maxdepth 0 -printf '%T@\n' 2>/dev/null | head -n 1
    fi
}

# What a kept install and its buildtree cost is measured once, when they are written, and the record
# lives inside the directory it describes. A tool that replaces that directory as a whole (an older
# retain, or any copy made outside this file) replaces the record with it, so a copy without a record
# is measured once on first sight and recorded then. A record beside the directory could outlive the
# directory it described and be counted as the size of the new copy. The walk is paid once per item,
# not once per write, and a missing record is measured for that item alone.
install_size_record() { printf '%s/.camel-size\n' "$1"; }

install_size_kib() {
    local dir="$1" sc size mtime
    sc=$(install_size_record "$dir")
    if [ -f "$sc" ]; then
        read -r size _ < "$sc" 2>/dev/null || true
        case "$size" in
            ''|*[!0-9]*) ;;
            *) printf '%s\n' "$size"; return 0;;
        esac
    fi
    # The directory's time is its build time and the fallback read order for an install without a
    # marker; writing the record must not make an old install look new.
    mtime=$(stat -c %Y -- "$dir" 2>/dev/null)
    size=$(du -sk -- "$dir" 2>/dev/null | awk '{print $1}')
    case "$size" in ''|*[!0-9]*) size=0;; esac
    printf '%s\n' "$size" > "$sc" 2>/dev/null || true
    [ -n "$mtime" ] && touch -d "@$mtime" -- "$dir" 2>/dev/null || true
    printf '%s\n' "$size"
}

kept_tree_size_kib() {
    local dir="$1" total=0 size
    size=$(install_size_kib "$dir")
    total=$((total + size))
    if [ -d "$dir.buildtree" ]; then
        size=$(install_size_kib "$dir.buildtree")
        total=$((total + size))
    else
        rm -f -- "$dir.buildtree.size" 2>/dev/null || true
    fi
    printf '%s\n' "$total"
}

# Let go of one kept install and what was kept beside it. The time marker and any legacy size files
# beside it are retained metadata, not copies of the reading, and go with the install; the size record
# inside it goes with the directory.
drop_kept_install() {
    local dir="$1" marker
    marker=$(retained_read_marker "$dir")
    rm -rf -- "$dir" "$dir.buildtree"
    rm -f -- "$dir.size" "$dir.buildtree.size"
    [ -n "$marker" ] && rm -f -- "$marker"
    rmdir -- "$(dirname -- "$dir")" 2>/dev/null || true
}

# retain <key> <tag> <install>: keep a copy of <install> as that key's install of that tag, and print where
# it is. It never waits: it takes the first of the key's places that no reading holds. A promotion's
# install is named by its revision, so one that is held is already the install asked for and stays.
retain() {
    need_flock
    local key="$1" tag="$2" src="$3" dest dir new f n rc
    [ -d "$src" ] || die "retain: $src is not an install directory"
    for n in '' .2 .3 .4 .5 .6 .7 .8 .9; do
        dest=$(retained_path "$key$n" "$tag")
        dir=$(dirname -- "$dest")
        mkdir -p "$dir" "$slot_dir" || die "cannot make $dir"
        new="$dest.new.$$"
        f=$(install_lock_path "$dest")
        rc=0
        (
            exec 5>>"$f" || exit 1
            flock -n -x 5 || exit 3
            rm -rf "$new"
            cp -a -- "$src" "$new" && rm -f -- "$(install_size_record "$new")" && touch "$new" && rm -rf "$dest" "$dest.buildtree" "$dest.size" "$dest.buildtree.size" && mv -- "$new" "$dest"
        ) || rc=$?
        if [ "$rc" = 0 ] || { [ "$rc" = 3 ] && [ "$key" = "$PROMOTION_KEY" ]; }; then
            if [ "$rc" = 0 ]; then
                install_size_kib "$dest" >/dev/null
                mark_retained_read "$dest"
            fi
            echo "$dest"
            [ "$rc" = 0 ] && retained_enforce >&2 || true
            return 0
        fi
        [ "$rc" = 3 ] || { rm -rf "$new"; die "retain: could not keep $src as $dest"; }
    done
    die "retain: every place kept for $key is being read"
}

# The installs a promotion built are kept by the revision they were built from, under one key of their
# own: a promotion's reading is the baseline the next lane compares against, and a later build in the
# same tree must not take that baseline's install away. The newest <keep> are kept and older ones go,
# except one a reading holds; the age cleanup leaves this key alone, since how many is its rule.
PROMOTION_KEY=promotion

# retain_promotion <revision> <install> [keep] [published]: keep <install> as the promotion install of
# <revision>, then remove all but the newest <keep> (2) promotion installs that no reading holds. The
# install built from <published>, the revision `develop` holds, stays beside them and is not counted:
# a run of promotions that publish nothing must not take away what their new reds are compared with.
retain_promotion() {
    local revision="${1:-}" src="${2:-}" keep="${3:-2}" published="${4:-}" root d f name n=0
    [ -n "$revision" ] || die "retain-promotion needs the revision the install was built from"
    case "$keep" in ''|*[!0-9]*|0) die "retain-promotion keeps a whole number of installs, at least 1, not '$keep'" ;; esac
    retain "$PROMOTION_KEY" "$revision" "$src" >/dev/null
    root="$(retained_root)/$PROMOTION_KEY"
    while IFS= read -r d; do
        [ -n "$d" ] || continue
        # A revision is recorded at either length, so one names the other when it begins it.
        name=$(basename -- "$d")
        if [ -n "$published" ]; then
            case "$published" in "$name"*) continue ;; esac
            case "$name" in "$published"*) continue ;; esac
        fi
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

# The retained installs are bounded by what can be built again, not by how many trees once asked for
# one. A copy is let go only while no reading holds it; a promotion's install is not a copy any eviction
# may take, and an instrumented build is kept only for the day after it was made. Where a checkout has
# gone, its copies can never be read again and go at once. What remains is bounded by total size: the
# install read longest ago goes first, and every write to the retained area re-applies the bound.
retained_checkout_keys() {
    local root="${CAMEL_CHECKOUT_ROOT:-}" d n key
    [ -n "$root" ] && [ -d "$root" ] || return 0
    root=${root%/}
    for d in "$root"/*/; do
        [ -d "$d" ] || continue
        n=$(basename -- "${d%/}")
        case "$n" in .*|bin|tmp) continue;; esac
        key="$(printf '%s' "$n" | tr -c 'A-Za-z0-9._-' '_')-$(printf '%s' "$root/$n" | cksum | cut -d' ' -f1)"
        printf '%s\n' "$key"
    done
}

# retained_key_live <key> <keys>: whether <key>, or the key it is a numbered copy of, is one of <keys>.
retained_key_live() {
    printf '%s\n' "$2" | grep -qxF -- "$1" && return 0
    case "$1" in *.[0-9]) printf '%s\n' "$2" | grep -qxF -- "${1%.*}";; *) return 1;; esac
}

# retained_any_live <root> <keys>: whether any kept install but the promotion's belongs to one of <keys>.
retained_any_live() {
    local d key
    for d in "$1"/*/; do
        [ -d "$d" ] || continue
        key=$(basename -- "${d%/}")
        [ "$key" = "$PROMOTION_KEY" ] && continue
        retained_key_live "$key" "$2" && return 0
    done
    return 1
}

# try_drop_kept <dir>: let go of one kept install only if no reading or build holds it now. The lock
# is asked for without waiting, and the answer is the exit status.
try_drop_kept() {
    local d="$1" f
    f=$(install_lock_path "$d")
    (
        exec 5>>"$f" || exit 1
        flock -n -x 5 || exit 1
        drop_kept_install "$d"
    ) 2>/dev/null
}

retained_enforce() {
    need_flock
    local root now cutoff tag key live="" d f m used total cap_bytes cap_kib size bt btsize u
    local promote
    root=$(retained_root)
    [ -d "$root" ] || return 0
    now=$(date +%s)
    cutoff=$((now - 86400))
    promote="$PROMOTION_KEY"
    if [ -n "${CAMEL_CHECKOUT_ROOT:-}" ] && [ -d "${CAMEL_CHECKOUT_ROOT:-}" ]; then
        live=$(retained_checkout_keys)
        [ -n "$live" ] || echo "[host-slots] retained: no checkout under ${CAMEL_CHECKOUT_ROOT}; leaving checkout-gone copies alone" >&2
        # The key is computed here a second time, by the writer's rule. When it matches no kept install at
        # all, a changed rule or root explains that as well as every checkout being gone, and only one of
        # the two may delete: nothing goes for its checkout, and the size bound below still holds.
        if [ -n "$live" ] && ! retained_any_live "$root" "$live"; then
            echo "[host-slots] retained: no kept install belongs to a checkout under ${CAMEL_CHECKOUT_ROOT}; leaving checkout-gone copies alone" >&2
            live=""
        fi
    fi
    while IFS= read -r -d '' d; do
        [ -d "$d" ] || continue
        tag=$(basename -- "$d")
        key=$(basename -- "$(dirname -- "$d")")
        case "$tag" in *.buildtree|*.buildtree.new|*.new.[0-9]*) continue;; esac
        [ "$key" = "$promote" ] && continue
        # An install whose checkout no longer exists can never be read by the tree that built it, and
        # its sources are gone with the checkout. Both this rule and the instrumented-age rule still
        # leave an install that a reading or a build holds.
        if [ -n "$live" ] && ! retained_key_live "$key" "$live"; then
            try_drop_kept "$d" && echo "[host-slots] retained: removed $key/$tag (checkout gone)" >&2
            continue
        fi
        case "$tag" in
            debug|sanitize-address|sanitize-thread)
                m=$(stat -c %Y -- "$d" 2>/dev/null || echo 0)
                if [ "$m" -lt "$cutoff" ] && try_drop_kept "$d"; then
                    echo "[host-slots] retained: removed $key/$tag (instrumented, older than one day)" >&2
                fi
                ;;
        esac
    done < <(find "$root" -mindepth 2 -maxdepth 2 -type d -print0 2>/dev/null)

    cap_bytes="${CAMEL_RETAINED_CAP_BYTES:-42949672960}"
    case "$cap_bytes" in ''|*[!0-9]*) cap_bytes=42949672960;; esac
    cap_kib=$((cap_bytes / 1024))
    total=0
    while IFS= read -r -d '' d; do
        [ -d "$d" ] || continue
        case "$(basename -- "$d")" in *.buildtree|*.buildtree.new|*.new.[0-9]*) continue;; esac
        size=$(kept_tree_size_kib "$d")
        total=$((total + size))
    done < <(find "$root" -mindepth 2 -maxdepth 2 -type d -print0 2>/dev/null)
    [ "$total" -le "$cap_kib" ] && return 0
    while IFS=$'\t' read -r used d; do
        [ -n "$d" ] || continue
        [ "$total" -le "$cap_kib" ] && break
        size=$(kept_tree_size_kib "$d")
        if try_drop_kept "$d"; then
            total=$((total - size))
            echo "[host-slots] retained: removed $d (over the $((cap_kib / 1024)) MiB cap, least recently read)" >&2
        fi
    done < <(
        find "$root" -mindepth 2 -maxdepth 2 -type d -print0 2>/dev/null | while IFS= read -r -d '' d; do
            tag=$(basename -- "$d")
            key=$(basename -- "$(dirname -- "$d")")
            case "$tag" in *.buildtree|*.buildtree.new|*.new.[0-9]*) continue;; esac
            [ "$key" = "$promote" ] && continue
            u=$(retained_last_used "$d")
            printf '%s\t%s\n' "${u:-0}" "$d"
        done | sort -n
    )
    [ "$total" -le "$cap_kib" ] || echo "[host-slots] retained: $total KiB remains over the ${cap_kib} KiB cap; every remaining copy is read, kept, or not removable" >&2
    return 0
}

# cleanup_labels <slots-root> [minutes]: old output labels under a build slot's out/ are a build from
# before the current one. The tags a live build uses are never labels; any other label whose own node
# is older than the grace and whose install no reading holds is let go.
cleanup_labels() {
    need_flock
    local root="${1:-}" minutes="${2:-1440}" out p name f
    [ -n "$root" ] && [ -d "$root" ] || return 0
    case "$minutes" in ''|*[!0-9]*) die "cleanup-labels needs a number of minutes, not '$minutes'" ;; esac
    for out in "$root"/build-*/out; do
        [ -d "$out" ] || continue
        for p in "$out"/*; do
            [ -e "$p" ] || [ -L "$p" ] || continue
            name=$(basename -- "$p")
            case "$name" in latest|debug|sanitize-address|sanitize-thread|*.size) continue;; esac
            [ -n "$(find -- "$p" -maxdepth 0 -mmin +"$minutes" -print -quit 2>/dev/null)" ] || continue
            f=$(install_lock_path "$p")
            (
                exec 5>>"$f" || exit 1
                flock -n -x 5 || exit 1
                rm -rf -- "$p" "$p.size"
            ) 2>/dev/null || continue
            echo "[host-slots] removed old slot label: $p" >&2
        done
    done
    return 0
}

# cleanup_tmp <work-root> [minutes]: a compiled-install snapshot under .tmp (a directory carrying the
# install's build-info) is a build product and can be made again. It is let go once nothing in it has
# been written for the grace and no process holds it. A source tree or a graph snapshot is not an
# install; it is left alone because this tool cannot prove that it can be made again.
cleanup_tmp() {
    local root="${1:-}" minutes="${2:-1440}" d
    [ -n "$root" ] && [ -d "$root/.tmp" ] || return 0
    case "$minutes" in ''|*[!0-9]*) die "cleanup-tmp needs a number of minutes, not '$minutes'" ;; esac
    root="$root/.tmp"
    for d in "$root"/*; do
        [ -d "$d" ] || continue
        [ -f "$d/build-info.json" ] || continue
        [ -n "$(find "$d" -type f -print -quit 2>/dev/null)" ] || continue
        [ -z "$(find "$d" -type f -mmin -"$minutes" -print -quit 2>/dev/null)" ] || continue
        command -v lsof >/dev/null 2>&1 || continue
        [ -n "$(timeout 20 lsof -t +D "$d" 2>/dev/null)" ] && continue
        rm -rf -- "$d" "$d.size"
        echo "[host-slots] removed old compiled snapshot: $d" >&2
    done
    return 0
}

# A readings directory or a slot label can have a size record beside it (the readings archive writes
# one per run; a slot label gets one the first time this tool counts it). A missing record is measured
# once and written, so later reads add the small records and never walk the trees again -- EXCEPT for
# a legacy `.keep` copy and an old whole-run pack (no `packed=1` mark), which are read-only: measured
# now with du -sk and left without any record beside them, and the `.tmp` items and cold links, which
# are always measured because a run fills a temporary item after any record beside it was taken and
# moving it does not refresh that record.
# Read one item's size record into SIDECAR_SIZE_KIB without a subshell. The usage loops read
# thousands of records; a command substitution per item costs minutes on the build host.
sidecar_read() {
    local path="$1" sc size
    sc="$path.size"
    [ -f "$sc" ] || return 1
    read -r size _ < "$sc" 2>/dev/null || true
    case "$size" in ''|*[!0-9]*) return 1;; esac
    SIDECAR_SIZE_KIB="$size"
}

sidecar_size_kib() {
    local path="$1" sc size newest
    sc="$path.size"
    if sidecar_read "$path"; then
        printf '%s\n' "$SIDECAR_SIZE_KIB"
        return 0
    fi
    size=$(du -sk -- "$path" 2>/dev/null | awk '{print $1}')
    case "$size" in ''|*[!0-9]*) size=0;; esac
    newest=$(find "$path" -type f -printf '%T@\n' 2>/dev/null | sort -nr | head -n 1)
    [ -n "$newest" ] || newest=$(date +%s)
    printf '%s\t%s\n' "$size" "$newest" > "$sc" 2>/dev/null || true
    printf '%s\n' "$size"
}

# Read a pack's record only when it is the one the cap's packing writes: a new pack's
# `<run>.tar.gz.size` carries `packed=1` as its third column, and only a pack with that mark is a
# reading this code may judge (the cap's reclaim takes only such a pack, past the retention and
# unreferenced). An old whole-run pack has no mark; nothing is written beside it and its size is
# measured now with du -sk.
sidecar_pack_read() {
    local path="$1" sc size newest mark rest
    sc="$path.size"
    [ -f "$sc" ] || return 1
    IFS=$'\t' read -r size newest mark rest < "$sc" 2>/dev/null || true
    case "$size" in ''|*[!0-9]*) return 1;; esac
    [ "$mark" = packed=1 ] || return 1
    SIDECAR_SIZE_KIB="$size"
}

# usage [work-root]: the space holders a lane can act on, in MiB, read from the size records. The
# readings and tmp categories are the work root's; the retained category is the slot directory's
# sibling; the slot labels are the tags a live build does not use (the active latest/debug/sanitize tags
# are not counted here). The retained records live inside each install and buildtree; a missing one
# (an item written by a tool that replaced the directory without a record) is measured once and
# written, not the whole category (a legacy `.keep` copy and an old whole-run pack are measured now and
# get nothing written). A `<run>.tar.gz` beside the run directories is a packed reading and counts in
# the readings category through its `<run>.tar.gz.size` record when that record is marked `packed=1`
# (the pack the cap now makes; the cap counts it too); an old whole-run pack is measured with du -sk.
# A dot-named top-level entry (`.removing-<run>`, a directory the cap renamed away before removing it)
# is not a reading and is not counted; neither is a `.partial` pack (not a `*.tar.gz`).
#
# What is a symbolic link is not on the home disk: a reading pack or run temporary item moved to the
# mechanical cold store is a link here and its bytes are there. Those entries are counted in their
# own `cold_MB`, measured with du -skL (following the link); they are NOT counted in readings_MB or
# tmp_MB, and this loop never writes a record beside a link. A record beside a link is not trusted
# here: a run temporary item's record was written before the item was complete, moving it does not
# refresh the record, and a cold pack is one file whose size du gives directly.
# The `.tmp` items that are still here are measured with du -sk for the same reason: a run fills a
# temporary item after any record beside it would have been taken. Their records are not read.
# The numbers therefore still say how much the home disk holds, and the band still sees how much the
# cold store holds.
# The output is one line of key=MiB pairs, which the oversight band reads.
usage() {
    local workroot="${1:-$HOME/camel-work}" root out p name size retained_kib=0 readings_kib=0 labels_kib=0 tmp_kib=0 cold_kib=0 free_mb
    workroot=${workroot%/}
    root=$(retained_root)
    if [ -d "$root" ]; then
        while IFS= read -r -d '' p; do
            [ -d "$p" ] || continue
            case "$(basename -- "$p")" in *.buildtree|*.buildtree.new|*.new.[0-9]*) continue;; esac
            size=$(kept_tree_size_kib "$p")
            retained_kib=$((retained_kib + size))
        done < <(find "$root" -mindepth 2 -maxdepth 2 -type d -print0 2>/dev/null)
    fi
    if [ -d "$workroot/.readings" ]; then
        while IFS= read -r -d '' p; do
            [ -d "$p" ] || continue
            case "$(basename -- "$p")" in
                *.keep)
                    # A legacy keep copy of an old reading: read its record if it has one, measure it
                    # now otherwise, and never write beside it (the cap treats it the same way).
                    if sidecar_read "$p"; then size="$SIDECAR_SIZE_KIB"; else size=$(du -sk -- "$p" 2>/dev/null | awk '{print $1}'); case "$size" in ''|*[!0-9]*) size=0;; esac; fi ;;
                *)
                    if sidecar_read "$p"; then size="$SIDECAR_SIZE_KIB"; else size=$(sidecar_size_kib "$p"); fi ;;
            esac
            readings_kib=$((readings_kib + size))
        done < <(find "$workroot/.readings" -mindepth 1 -maxdepth 1 -type d ! -name '.*' -print0 2>/dev/null)
        # A run packed into `<run>.tar.gz` is still a reading and still counts here; the cap counts it
        # too. A pack this change's cap made carries a marked record (`packed=1`); an old whole-run
        # pack has none, is measured now with du -sk, and nothing is written beside it.
        while IFS= read -r -d '' p; do
            if sidecar_pack_read "$p"; then size="$SIDECAR_SIZE_KIB"; else
                size=$(du -sk -- "$p" 2>/dev/null | awk '{print $1}')
                case "$size" in ''|*[!0-9]*) size=0;; esac
            fi
            readings_kib=$((readings_kib + size))
        done < <(find "$workroot/.readings" -mindepth 1 -maxdepth 1 -type f -name '*.tar.gz' ! -name '.*' -print0 2>/dev/null)
        # A pack moved to the cold store is a symlink here: its bytes are on the mechanical disk. It
        # counts in cold_kib, measured with du -skL; its record is not trusted here, because moving a
        # pack keeps the old record beside the link and the pack is one file du can size directly. It
        # is not counted in readings_kib. Nothing is written beside a link.
        while IFS= read -r -d '' p; do
            size=$(du -skL -- "$p" 2>/dev/null | awk '{print $1}')
            case "$size" in ''|*[!0-9]*) size=0;; esac
            cold_kib=$((cold_kib + size))
        done < <(find "$workroot/.readings" -mindepth 1 -maxdepth 1 -type l -name '*.tar.gz' ! -name '.*' -print0 2>/dev/null)
    fi
    for out in "$workroot"/.slots/build-*/out; do
        [ -d "$out" ] || continue
        for p in "$out"/*; do
            [ -e "$p" ] || [ -L "$p" ] || continue
            name=$(basename -- "$p")
            case "$name" in latest|debug|sanitize-address|sanitize-thread|*.size) continue;; esac
            if sidecar_read "$p"; then size="$SIDECAR_SIZE_KIB"; else size=$(sidecar_size_kib "$p"); fi
            labels_kib=$((labels_kib + size))
        done
    done
    if [ -d "$workroot/.tmp" ]; then
        for p in "$workroot/.tmp"/*; do
            [ -e "$p" ] || [ -L "$p" ] || continue
            name=$(basename -- "$p")
            case "$name" in *.size) continue;; esac
            if [ -L "$p" ]; then
                # A run temporary item moved to the cold store: counted in cold_kib, not in tmp_kib.
                # Its record is not read: it was written before the run filled the item and moving it
                # does not refresh it, so the link is measured now.
                size=$(du -skL -- "$p" 2>/dev/null | awk '{print $1}')
                case "$size" in ''|*[!0-9]*) size=0;; esac
                cold_kib=$((cold_kib + size))
                continue
            fi
            # A run temporary item still here: measured now, not through a record written before the
            # run finished filling it.
            size=$(du -sk -- "$p" 2>/dev/null | awk '{print $1}')
            case "$size" in ''|*[!0-9]*) size=0;; esac
            tmp_kib=$((tmp_kib + size))
        done
    fi
    free_mb=$(df -Pm -- "$HOME" 2>/dev/null | awk 'NR == 2 { print $4 }')
    printf 'retained_MB=%s readings_MB=%s slots_old_MB=%s tmp_MB=%s free_MB=%s cold_MB=%s\n' \
        "$(( (retained_kib + 1023) / 1024 ))" "$(( (readings_kib + 1023) / 1024 ))" \
        "$(( (labels_kib + 1023) / 1024 ))" "$(( (tmp_kib + 1023) / 1024 ))" "${free_mb:-0}" \
        "$(( (cold_kib + 1023) / 1024 ))"
}

# retained_clean <days>: remove each retained install that was last kept more than <days> days ago and
# that no reading holds. The lock is asked for without waiting: a held install is left, whatever its age.
retained_clean() {
    need_flock
    local days="${1:-7}" root d f
    case "$days" in ''|*[!0-9]*) die "retained-clean needs a number of days, not '$days'" ;; esac
    root=$(retained_root)
    [ -d "$root" ] || return 0
    while IFS= read -r -d '' d; do
        [ -n "$d" ] || continue
        case "$(basename -- "$d")" in *.buildtree|*.buildtree.new|*.new.[0-9]*) continue;; esac
        [ "$(basename -- "$(dirname -- "$d")")" = "$PROMOTION_KEY" ] && continue
        try_drop_kept "$d" || true
    done < <(find "$root" -mindepth 2 -maxdepth 2 -type d -mtime +"$days" -print0 2>/dev/null)
    retained_enforce >&2 || true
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
# Each install let go is named on stderr, so a lane whose kept install is gone finds which run took it.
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
    while IFS=$'\t' read -r used d; do
        [ -n "$d" ] || continue
        case "$(basename -- "$d")" in *.buildtree|*.buildtree.new|*.new.[0-9]*) continue;; esac
        [ "$(basename -- "$(dirname -- "$d")")" = "$PROMOTION_KEY" ] && continue
        if try_drop_kept "$d"; then
            echo "[host-slots] make-room: let go of $(basename -- "$(dirname -- "$d")")/$(basename -- "$d")" >&2
        fi
        have=$(avail_kib "$path")
        [ "$have" -ge "$need" ] && return 0
    done < <(
        find "$root" -mindepth 2 -maxdepth 2 -type d -print0 2>/dev/null | while IFS= read -r -d '' d; do
            case "$(basename -- "$d")" in *.buildtree|*.buildtree.new|*.new.[0-9]*) continue;; esac
            [ "$(basename -- "$(dirname -- "$d")")" = "$PROMOTION_KEY" ] && continue
            u=$(retained_last_used "$d")
            printf '%s\t%s\n' "${u:-0}" "$d"
        done | sort -n
    )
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
    if "$@" >"$st_dir/check.said" 2>&1; then
        echo "ok   $what"
    else
        st_failed=$((st_failed + 1))
        echo "FAIL $what"
        tail -n 5 "$st_dir/check.said" | sed 's/^/     /'
    fi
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
    sleep 2
    [ ! -e "$st_dir/writer-a.done" ] || { kill "$reader" 2>/dev/null; return 1; }
    grep -q "waiting for 1 reading(s) of $dir to finish" "$st_dir/writer-a.err" || { kill "$reader" 2>/dev/null; return 1; }
    kill "$reader" 2>/dev/null
    local waited=0
    while [ ! -e "$st_dir/writer-a.done" ] && [ "$waited" -lt 30 ]; do sleep 0.1; waited=$((waited + 1)); done
    [ -e "$st_dir/writer-a.done" ]
}

# The waiting line names the reading it waits for: the run, its plan and the age of its shell.
st_wait_names_reader() {
    local dir="$st_dir/inst-e" run_dir="$st_dir/camel-remote-probe-4242-00000000000000" f reader writer waited=0
    mkdir -p "$dir" "$run_dir"
    f=$(CAMEL_SLOT_DIR="$st_dir" bash "$0" install-lock-path "$dir")
    cat > "$run_dir/run.sh" <<EOF
#!/usr/bin/env bash
set -u
export CAMEL_RUN_ID='4242-00000000000000'
export CAMEL_PLAN_TARGET='test/plans/feat/probe.plan.toml'
exec 5>>'$f'
CAMEL_SLOT_DIR='$st_dir' bash '$0' install-lock shared 5 '$dir'
: > '$st_dir/ready-e'
sleep 40 5>&-
EOF
    rm -f "$st_dir/ready-e"
    bash "$run_dir/run.sh" >/dev/null 2>&1 &
    reader=$!
    while [ ! -e "$st_dir/ready-e" ] && [ "$waited" -lt 300 ]; do sleep 0.1; waited=$((waited + 1)); done
    ( exec 5>>"$f"
      CAMEL_SLOT_DIR="$st_dir" bash "$0" install-lock exclusive 5 "$dir" 2>"$st_dir/writer-e.err"
      sleep 2 5>&- ) >/dev/null 2>&1 &
    writer=$!
    # Read until the line is there: on a loaded host the writer may take seconds to say it, and the
    # reader outlives the whole wait.
    local rc=1
    waited=0
    while [ "$rc" != 0 ] && [ "$waited" -lt 300 ]; do
        grep -qs "waiting for 1 reading(s) of $dir to finish: run 4242-00000000000000, plan test/plans/feat/probe.plan.toml, up [0-9]*s" "$st_dir/writer-e.err"
        rc=$?
        [ "$rc" = 0 ] || sleep 0.1
        waited=$((waited + 1))
    done
    [ "$rc" = 0 ] || sed 's/^/  the writer said: /' "$st_dir/writer-e.err"
    kill "$reader" "$writer" 2>/dev/null
    [ "$rc" = 0 ]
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
    [ "$(find "$(dirname "$p")" -mindepth 1 -maxdepth 1 -type d | wc -l)" = 1 ] || return 1
    # another key's copy is its own
    st_retain keyB latest "$a" || return 1
    [ "$(cat "$p/build-info.json")" = two ]
}

# A tool that replaces an install directory as a whole leaves no record inside the new copy; an old
# record beside the directory is from the copy that went. usage and the cap must measure the new copy
# once and record that, not read the stale outer file.
st_old_replace_latest() {   # st_old_replace_latest <key> <tag>
    local p new
    p=$(st_retained_path "$1" "$2") || return 1
    new="$p.replaced.$$"
    rm -rf -- "$new"
    mkdir -p "$new" || return 1
    echo replaced > "$new/build-info.json"
    head -c 4194304 /dev/zero > "$new/blob" 2>/dev/null ||
        dd if=/dev/zero of="$new/blob" bs=1024 count=4096 2>/dev/null || return 1
    printf '2048\n' > "$p.size"
    rm -rf -- "$p"
    mv -- "$new" "$p"
}

st_stale_record_usage() {
    local old base src p out value before after ok=0
    old="$st_dir"
    base=$(mktemp -d "$st_dir/stale-usage.XXXXXX") || return 1
    mkdir -p "$base/slots"
    st_dir="$base/slots"
    src="$base/src"; mkdir -p "$src"; echo x > "$src/build-info.json"
    st_retain keyU latest "$src" || { st_dir="$old"; return 1; }
    p=$(st_retained_path keyU latest)
    st_old_replace_latest keyU latest || { st_dir="$old"; return 1; }
    before=$(stat -c %Y -- "$p" 2>/dev/null)
    out=$(CAMEL_SLOT_DIR="$st_dir" bash "$0" usage "$base/work" 2>/dev/null)
    after=$(stat -c %Y -- "$p" 2>/dev/null)
    value=$(printf '%s\n' "$out" | sed -n 's/.*retained_MB=\([0-9][0-9]*\).*/\1/p')
    if [ "${value:-0}" -ge 4 ] && [ -f "$p/.camel-size" ] && [ "$before" = "$after" ]; then
        [ "$(cat "$p/.camel-size" 2>/dev/null)" -ge 4096 ] && ok=1
    fi
    st_dir="$old"
    [ "$ok" = 1 ]
}

# A new pack (marked `packed=1` in its record) counts through that record; an old whole-run pack with
# no mark is measured now with du -sk and nothing is written beside it, so is a legacy `.keep` copy
# without a record, while a `.keep` copy that has one counts through it untouched. A pack or run
# temporary item that is a symlink (moved to the cold store) is not on this disk: it counts in
# cold_MB, not in readings_MB or tmp_MB, and no record is written beside it.
st_usage_counts_packs() {
    local base out value cold tmp ok=0 exp total
    base=$(mktemp -d "$st_dir/usage-packs.XXXXXX") || return 1
    mkdir -p "$base/work/.readings/20261201_010101_1_aaaa" || return 1
    echo x > "$base/work/.readings/20261201_010101_1_aaaa/f"
    printf '%s\t%s\n' 1024 1700000000 > "$base/work/.readings/20261201_010101_1_aaaa.size"
    head -c 262144 /dev/zero > "$base/work/.readings/20261201_010102_1_bbbb.tar.gz" || return 1
    printf '%s\t%s\tpacked=1\n' 256 1700000000 > "$base/work/.readings/20261201_010102_1_bbbb.tar.gz.size"
    head -c 1048576 /dev/zero > "$base/work/.readings/20261201_010103_1_cccc.tar.gz" || return 1
    head -c 262144 /dev/zero > "$base/work/.readings/20261201_010104_1_dddd.tar.gz" || return 1
    printf '999\t1700000000\n' > "$base/work/.readings/20261201_010104_1_dddd.tar.gz.size"
    mkdir -p "$base/work/.readings/20261201_010105_1_eeee.keep" || return 1
    head -c 1048576 /dev/zero > "$base/work/.readings/20261201_010105_1_eeee.keep/f"
    mkdir -p "$base/work/.readings/20261201_010106_1_ffff.keep" || return 1
    head -c 262144 /dev/zero > "$base/work/.readings/20261201_010106_1_ffff.keep/f"
    printf '512\t4102444800\n' > "$base/work/.readings/20261201_010106_1_ffff.keep.size"
    # A directory the cap renamed away before removing it is not a reading and must not be counted.
    mkdir -p "$base/work/.readings/.removing-20261201_010107_1_gggg" || return 1
    head -c 4194304 /dev/zero > "$base/work/.readings/.removing-20261201_010107_1_gggg/f" || return 1
    # Moved to the cold store: a pack and a run temporary item that are now links to the mechanical
    # disk. Their size records stay beside the links; they count only in cold_MB.
    mkdir -p "$base/cold/readings" "$base/cold/tmp/20261201_010109_1_iiii" "$base/work/.tmp" || return 1
    head -c 524288 /dev/zero > "$base/cold/readings/20261201_010108_1_hhhh.tar.gz"
    ln -s "$base/cold/readings/20261201_010108_1_hhhh.tar.gz" "$base/work/.readings/20261201_010108_1_hhhh.tar.gz" || return 1
    printf '512\t1700000000\tpacked=1\n' > "$base/work/.readings/20261201_010108_1_hhhh.tar.gz.size"
    echo y > "$base/cold/tmp/20261201_010109_1_iiii/f"
    ln -s "$base/cold/tmp/20261201_010109_1_iiii" "$base/work/.tmp/20261201_010109_1_iiii" || return 1
    printf '256\t1700000000\n' > "$base/work/.tmp/20261201_010109_1_iiii.size"
    out=$(CAMEL_SLOT_DIR="$st_dir" bash "$0" usage "$base/work" 2>/dev/null)
    value=$(printf '%s\n' "$out" | sed -n 's/.*readings_MB=\([0-9][0-9]*\).*/\1/p')
    cold=$(printf '%s\n' "$out" | sed -n 's/.*cold_MB=\([0-9][0-9]*\).*/\1/p')
    tmp=$(printf '%s\n' "$out" | sed -n 's/.*tmp_MB=\([0-9][0-9]*\).*/\1/p')
    total=$(( 1024 + 256 + $(du -sk -- "$base/work/.readings/20261201_010103_1_cccc.tar.gz" | awk '{print $1}') \
        + $(du -sk -- "$base/work/.readings/20261201_010104_1_dddd.tar.gz" | awk '{print $1}') \
        + $(du -sk -- "$base/work/.readings/20261201_010105_1_eeee.keep" | awk '{print $1}') + 512 ))
    exp=$(( (total + 1023) / 1024 ))
    if [ "${value:-0}" = "$exp" ] \
        && [ "${cold:-0}" = 1 ] \
        && [ "${tmp:-x}" = 0 ] \
        && [ ! -f "$base/work/.readings/20261201_010103_1_cccc.tar.gz.size" ] \
        && [ "$(cat "$base/work/.readings/20261201_010104_1_dddd.tar.gz.size")" = "$(printf '999\t1700000000')" ] \
        && [ ! -f "$base/work/.readings/20261201_010105_1_eeee.keep.size" ] \
        && [ "$(cat "$base/work/.readings/20261201_010106_1_ffff.keep.size")" = "$(printf '512\t4102444800')" ] \
        && [ "$(cut -f3 "$base/work/.readings/20261201_010102_1_bbbb.tar.gz.size")" = packed=1 ] \
        && [ -L "$base/work/.readings/20261201_010108_1_hhhh.tar.gz" ] \
        && [ -L "$base/work/.tmp/20261201_010109_1_iiii" ]; then ok=1; fi
    [ "$ok" = 1 ]
}

# A run temporary item's record is written before the run fills it, and moving the item to the cold
# store does not refresh the record beside the link. An old pack can likewise keep a record that no
# longer matches the file. tmp_MB and cold_MB must measure both now, not read those records.
st_usage_measures_stale_items() {
    local base out cold tmp exp_tmp exp_cold ok=0
    base=$(mktemp -d "$st_dir/usage-stale.XXXXXX") || return 1
    mkdir -p "$base/work/.tmp/stale-dir" "$base/cold/tmp/stale-link" "$base/cold/readings" "$base/work/.readings" || return 1
    head -c 524288 /dev/zero > "$base/work/.tmp/stale-dir/blob" || return 1
    printf '4\t1700000000\n' > "$base/work/.tmp/stale-dir.size"
    head -c 2097152 /dev/zero > "$base/cold/tmp/stale-link/blob" || return 1
    ln -s "$base/cold/tmp/stale-link" "$base/work/.tmp/stale-link" || return 1
    printf '4\t1700000000\n' > "$base/work/.tmp/stale-link.size"
    head -c 262144 /dev/zero > "$base/cold/readings/20261201_010109_1_jjjj.tar.gz" || return 1
    ln -s "$base/cold/readings/20261201_010109_1_jjjj.tar.gz" "$base/work/.readings/20261201_010109_1_jjjj.tar.gz" || return 1
    printf '4\t1700000000\tpacked=1\n' > "$base/work/.readings/20261201_010109_1_jjjj.tar.gz.size"
    out=$(CAMEL_SLOT_DIR="$st_dir" bash "$0" usage "$base/work" 2>/dev/null)
    cold=$(printf '%s\n' "$out" | sed -n 's/.*cold_MB=\([0-9][0-9]*\).*/\1/p')
    tmp=$(printf '%s\n' "$out" | sed -n 's/.*tmp_MB=\([0-9][0-9]*\).*/\1/p')
    exp_tmp=$(( ($(du -sk -- "$base/work/.tmp/stale-dir" | awk '{print $1}') + 1023) / 1024 ))
    exp_cold=$(( ($(du -skL -- "$base/work/.tmp/stale-link" | awk '{print $1}') \
        + $(du -skL -- "$base/work/.readings/20261201_010109_1_jjjj.tar.gz" | awk '{print $1}') + 1023) / 1024 ))
    if [ "$tmp" = "$exp_tmp" ] && [ "$cold" = "$exp_cold" ] && [ "$exp_tmp" -gt 0 ] && [ "$exp_cold" -gt 0 ]; then ok=1; fi
    [ "$ok" = 1 ]
}

st_stale_record_enforce() {
    local old base src p ok=0
    old="$st_dir"
    base=$(mktemp -d "$st_dir/stale-enforce.XXXXXX") || return 1
    mkdir -p "$base/slots"
    st_dir="$base/slots"
    src="$base/src"; mkdir -p "$src"; echo x > "$src/build-info.json"
    st_retain keyE latest "$src" || { st_dir="$old"; return 1; }
    p=$(st_retained_path keyE latest)
    st_old_replace_latest keyE latest || { st_dir="$old"; return 1; }
    CAMEL_RETAINED_CAP_BYTES=$((3 * 1024 * 1024)) CAMEL_SLOT_DIR="$st_dir" bash "$0" retained-enforce >/dev/null 2>&1
    [ ! -e "$p" ] && ok=1
    st_dir="$old"
    [ "$ok" = 1 ]
}

# A reading that holds the retained install neither loses it nor keeps the next build waiting: the new
# copy goes to the key's next place, and to the first one again once the reading has ended.
st_retain_beside_reader() {
    local src="$st_dir/../src-c" p reader second
    mkdir -p "$src"; echo new > "$src/build-info.json"
    mkdir -p "$src/x"
    local old="$st_dir/../src-c-old"; mkdir -p "$old"; echo old > "$old/build-info.json"
    st_retain keyC latest "$old" || return 1
    p=$(st_retained_path keyC latest)
    reader=$(st_reader 4 "$p" "$st_dir/ready-r")
    second=$(CAMEL_SLOT_DIR="$st_dir" timeout 3 bash "$0" retain keyC latest "$src")
    [ -n "$second" ] && [ "$second" != "$p" ] && [ "$(cat "$second/build-info.json")" = new ] &&
        [ "$(cat "$p/build-info.json")" = old ] || { kill "$reader" 2>/dev/null; return 1; }
    kill "$reader" 2>/dev/null
    timeout 5 flock -x "$(CAMEL_SLOT_DIR="$st_dir" bash "$0" install-lock-path "$p")" true || return 1
    [ "$(st_retain keyC latest "$src")" = "$p" ] && [ "$(cat "$p/build-info.json")" = new ]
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

# The install of the published revision outlives any number of promotions that published nothing, at
# either length of its name, and goes once another revision is the published one.
st_promotion_keeps_published() {
    local old="$st_dir" base rc
    # A folder of its own: an install another check kept would take one of the two places.
    base=$(mktemp -d "$st_dir/published.XXXXXX") || return 1
    mkdir -p "$base/slots"
    st_dir="$base/slots"
    st_published_steps "$base/src"
    rc=$?
    st_dir="$old"
    return $rc
}

st_published_steps() {
    local src="$1" rev age=8
    mkdir -p "$src"; echo x > "$src/build-info.json"
    CAMEL_SLOT_DIR="$st_dir" bash "$0" retain-promotion abcdef1234 "$src" 2 || return 1
    touch -d '9 days ago' "$(st_retained_path promotion abcdef1234)"
    for rev in e1 e2 e3; do
        CAMEL_SLOT_DIR="$st_dir" bash "$0" retain-promotion "$rev" "$src" 2 abcdef123456789 || return 1
        # An install's time is kept to the second, and these are made within one: each is given its own.
        touch -d "$age days ago" "$(st_retained_path promotion "$rev")"
        age=$((age - 1))
    done
    [ -d "$(st_retained_path promotion abcdef1234)" ] && [ ! -e "$(st_retained_path promotion e1)" ] &&
        [ -d "$(st_retained_path promotion e2)" ] && [ -d "$(st_retained_path promotion e3)" ] || return 1
    CAMEL_SLOT_DIR="$st_dir" bash "$0" retain-promotion e4 "$src" 2 e3 || return 1
    [ ! -e "$(st_retained_path promotion abcdef1234)" ] && [ -d "$(st_retained_path promotion e3)" ]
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

# Put a marker's time at a chosen age; the order of retained installs is the order they were read.
st_mark_read_time() {
    local p marker
    p=$(st_retained_path "$1" "$2") || return 1
    marker="$(dirname -- "$(dirname -- "$p")")/.reads/$(printf '%s' "${p#/}" | tr '/' '_')"
    mkdir -p "$(dirname -- "$marker")" || return 1
    touch -d "$3" -- "$marker"
}

# The cap is applied by a write: the least recently read installs go, the one a reading holds and the
# most recently read ones stay. The order comes from the read markers, not from the build time.
st_cap_least_recently_read() {
    local old base src a b c held reader total_kib install_kib cap_bytes
    old="$st_dir"
    base=$(mktemp -d "$st_dir/cap.XXXXXX") || return 1
    mkdir -p "$base/slots"
    st_dir="$base/slots"
    src="$base/src"; mkdir -p "$src"; printf 'x\n' > "$src/build-info.json"
    head -c 65536 /dev/zero > "$src/blob" 2>/dev/null || dd if=/dev/zero of="$src/blob" bs=1024 count=64 2>/dev/null
    for k in capA capB capC capHeld; do
        st_retain "$k" latest "$src" || { st_dir="$old"; return 1; }
    done
    a=$(st_retained_path capA latest); b=$(st_retained_path capB latest)
    c=$(st_retained_path capC latest); held=$(st_retained_path capHeld latest)
    st_mark_read_time capA latest '5 days ago'; st_mark_read_time capB latest '4 days ago'
    st_mark_read_time capC latest '3 days ago'; st_mark_read_time capHeld latest '2 days ago'
    reader=$(st_reader 6 "$held" "$base/ready-cap")
    total_kib=$(du -sk "$(dirname -- "$(dirname -- "$a")")" | awk '{print $1}')
    install_kib=$(du -sk "$a" | awk '{print $1}')
    cap_bytes=$(( (total_kib - install_kib * 2 + 1) * 1024 ))
    CAMEL_RETAINED_CAP_BYTES="$cap_bytes" CAMEL_SLOT_DIR="$st_dir" bash "$0" retained-enforce >/dev/null 2>&1
    kill "$reader" 2>/dev/null
    local ok=0
    [ ! -e "$a" ] && [ ! -e "$b" ] && [ -d "$c" ] && [ -d "$held" ] && ok=1
    st_dir="$old"
    [ "$ok" = 1 ]
}

# An instrumented install is kept for a day after it was made and then let go; the same age on a
# latest install is not a reason to remove it. The buildtree beside an instrumented install goes with it.
st_instrumented_age() {
    local old base src latest dbg asan tsan
    old="$st_dir"
    base=$(mktemp -d "$st_dir/instr.XXXXXX") || return 1
    mkdir -p "$base/slots"
    st_dir="$base/slots"
    src="$base/src"; mkdir -p "$src"; echo x > "$src/build-info.json"
    st_retain keyI latest "$src" || { st_dir="$old"; return 1; }
    st_retain keyI debug "$src" || { st_dir="$old"; return 1; }
    st_retain keyI sanitize-address "$src" || { st_dir="$old"; return 1; }
    st_retain keyI sanitize-thread "$src" || { st_dir="$old"; return 1; }
    latest=$(st_retained_path keyI latest); dbg=$(st_retained_path keyI debug)
    asan=$(st_retained_path keyI sanitize-address); tsan=$(st_retained_path keyI sanitize-thread)
    mkdir -p "$dbg.buildtree"; echo x > "$dbg.buildtree/file"
    touch -d '2 days ago' "$latest" "$dbg" "$asan" "$tsan"
    CAMEL_SLOT_DIR="$st_dir" bash "$0" retained-enforce >/dev/null 2>&1
    local ok=0
    [ -d "$latest" ] && [ ! -e "$dbg" ] && [ ! -e "$dbg.buildtree" ] && [ ! -e "$asan" ] && [ ! -e "$tsan" ] && ok=1
    st_dir="$old"
    [ "$ok" = 1 ]
}

# A kept install whose checkout is gone goes at once, buildtree and all; the one whose checkout is
# still present stays, even though it is just as old.
st_checkout_gone() {
    local old base src live gone live_key gone_key live_dir
    old="$st_dir"
    base=$(mktemp -d "$st_dir/checkout.XXXXXX") || return 1
    mkdir -p "$base/slots" "$base/checkouts/live"
    st_dir="$base/slots"
    src="$base/src"; mkdir -p "$src"; echo x > "$src/build-info.json"
    live_key="live-$(printf '%s' "$base/checkouts/live" | cksum | cut -d' ' -f1)"
    gone_key="gone-$(printf '%s' "$base/checkouts/gone" | cksum | cut -d' ' -f1)"
    st_retain "$live_key" latest "$src" || { st_dir="$old"; return 1; }
    st_retain "$gone_key" latest "$src" || { st_dir="$old"; return 1; }
    live_dir=$(st_retained_path "$live_key" latest)
    gone_dir=$(st_retained_path "$gone_key" latest)
    mkdir -p "$gone_dir.buildtree"; echo x > "$gone_dir.buildtree/file"
    touch -d '2 days ago' "$live_dir" "$gone_dir"
    CAMEL_CHECKOUT_ROOT="$base/checkouts" CAMEL_SLOT_DIR="$st_dir" bash "$0" retained-enforce >/dev/null 2>&1
    local ok=0
    [ -d "$live_dir" ] && [ ! -e "$gone_dir" ] && [ ! -e "$gone_dir.buildtree" ] && ok=1
    st_dir="$old"
    [ "$ok" = 1 ]
}

# When no kept install belongs to any checkout there is, the keys and the checkouts do not speak of the
# same thing: nothing is removed for its checkout.
st_checkout_none_match() {
    local old base src one
    old="$st_dir"
    base=$(mktemp -d "$st_dir/nomatch.XXXXXX") || return 1
    mkdir -p "$base/slots" "$base/checkouts/live"
    st_dir="$base/slots"
    src="$base/src"; mkdir -p "$src"; echo x > "$src/build-info.json"
    st_retain other-1 latest "$src" || { st_dir="$old"; return 1; }
    one=$(st_retained_path other-1 latest)
    CAMEL_CHECKOUT_ROOT="$base/checkouts" CAMEL_SLOT_DIR="$st_dir" bash "$0" retained-enforce >/dev/null 2>&1
    local ok=0
    [ -d "$one" ] && ok=1
    st_dir="$old"
    [ "$ok" = 1 ]
}

# A slot label from a build other than the active tags is let go after the grace, with the current
# tags left alone; a summary file in out/ is a label of that shape too.
st_cleanup_labels_old() {
    local old base out
    old="$st_dir"
    base=$(mktemp -d "$st_dir/labels.XXXXXX") || return 1
    mkdir -p "$base/slots" "$base/work/.slots/build-1/out/old-label" "$base/work/.slots/build-1/out/latest"
    st_dir="$base/slots"
    out="$base/work/.slots/build-1/out"
    echo x > "$out/old-label/file"; echo x > "$out/old-label-summary.json"; echo x > "$out/latest/file"
    touch -d '2 days ago' "$out/old-label" "$out/old-label-summary.json" "$out/latest"
    CAMEL_SLOT_DIR="$st_dir" bash "$0" cleanup-labels "$base/work/.slots" 1440 >/dev/null 2>&1
    local ok=0
    [ ! -e "$out/old-label" ] && [ ! -e "$out/old-label-summary.json" ] && [ -d "$out/latest" ] && ok=1
    st_dir="$old"
    [ "$ok" = 1 ]
}

self_test() {
    # The scratch retained installs are fixtures: their keys name no checkout of this machine, and
    # their sizes and free space are not this machine's either. A host run exports
    # CAMEL_CHECKOUT_ROOT for the real work root, and a retained write re-applies that rule, so an
    # inherited root would take every fixture for an install whose checkout is gone. Clear the
    # caller's settings before making the scratch directory; st_checkout_gone and
    # st_make_room_oldest_first put back the one setting their own check is about.
    unset CAMEL_CHECKOUT_ROOT CAMEL_RETAINED_CAP_BYTES CAMEL_AVAIL_KIB_COMMAND CAMEL_SLOT_DIR
    st_dir=$(mktemp -d "${TMPDIR:-/tmp}/host-slots-selftest.XXXXXX") || die "cannot make a scratch slot directory"
    trap 'rm -rf "$st_dir"' EXIT
    st_check "one tree packed twice fingerprints the same whatever its files' times" st_same_tree_same_fingerprint
    st_check "a changed file fingerprints differently even with an older time" st_changed_content_differs
    st_check "a writer waits while a reader holds the install, says so, and goes on when the reader ends" st_writer_waits_for_reader
    st_check "the waiting line names the run, its plan and its age" st_wait_names_reader
    st_check "two readers of one install do not block each other" st_readers_share
    st_check "a reader that dies gives the install back" st_dead_reader_releases
    st_check "a build's exclusive lock turned shared lets readers in and keeps writers out" st_downgrade_keeps_the_install
    st_check "a retained install of a key is replaced by the next one of that key" st_with_slots st_retain_replaces
    st_check "usage measures an install replaced without its record, not a stale file beside it" st_stale_record_usage
    st_check "usage counts a marked pack through its record and an old pack or keep copy measured now, writing nothing beside them" st_usage_counts_packs
    st_check "usage measures .tmp items and cold links instead of reading a stale record beside them" st_usage_measures_stale_items
    st_check "the cap measures an install replaced without its record, not a stale file beside it" st_stale_record_enforce
    st_check "keeping an install neither waits for a reading of the earlier one nor takes it away" st_with_slots st_retain_beside_reader
    st_check "the cleanup removes an old key's copy and spares a held one and a recent one" st_with_slots st_clean_spares_held
    st_check "promotion installs are kept by revision, the newest two, and the age cleanup leaves them" st_with_slots st_promotion_keeps_two
    st_check "the published revision's install outlives promotions that published nothing" st_with_slots st_promotion_keeps_published
    st_check "making room lets go of the oldest retained install first, sparing a held one and the promotion installs" st_with_slots st_make_room_oldest_first
    st_check "making room says so when the room is still short after everything that may go has gone" st_with_slots st_make_room_reports_short
    st_check "the cap lets go of the least recently read installs, sparing a held one and newer reads" st_cap_least_recently_read
    st_check "an instrumented install older than a day and its buildtree go, while a latest of that age stays" st_instrumented_age
    st_check "an install whose checkout is gone goes at once, while one whose checkout remains stays" st_checkout_gone
    st_check "no install is taken for a gone checkout when no key matches any checkout" st_checkout_none_match
    st_check "old slot labels go after the grace, while the active tags stay" st_cleanup_labels_old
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
    retained-enforce)
        retained_enforce
        ;;
    cleanup-labels)
        cleanup_labels "${2:-}" "${3:-1440}"
        ;;
    cleanup-tmp)
        cleanup_tmp "${2:-}" "${3:-1440}"
        ;;
    usage)
        usage "${2:-}"
        ;;
    retain-promotion)
        retain_promotion "${2:-}" "${3:-}" "${4:-2}" "${5:-}"
        ;;
    make-room)
        make_room "${2:-}" "${3:-}"
        exit $?
        ;;
    self-test)
        self_test
        exit $?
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
    *)
        sed -n '2,28p' "$0" | sed 's/^# \{0,1\}//'
        exit 2
        ;;
esac
