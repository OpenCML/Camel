#!/usr/bin/env bash
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# host-cleanup-list.sh -- a host cleanup that removes or moves exactly the paths a written list names.
#
# A shell pattern is not a candidate list. A pattern that arrives empty matches every name, and a
# cleanup written as "delete everything under /tmp that is ours and old" took a day's worth of
# scratch trees, snapshots and old promotion copies in one run, before anyone could read what it
# had chosen. So this door takes no pattern at all: the caller writes down the paths, reviews the
# list, and this script judges the whole list before it removes the first path.
#
#   host-cleanup-list.sh LIST             validate and list every path; remove nothing
#   host-cleanup-list.sh --apply LIST     remove the listed paths one at a time; keep the record
#   host-cleanup-list.sh --candidates [--days N] [--out LIST]   print (and optionally write) the
#                                         cold-storage candidates the rules select; never move
#   host-cleanup-list.sh --move --target DIR LIST   move each listed path to DIR: copy, verify
#                                         the hash and the entry count, put a symlink where the
#                                         original was, remove the original; keep the record
#   host-cleanup-list.sh --list --move [--target DIR] LIST   validate a move list and print the
#                                         moves; nothing moved (also `--move --list`)
#
# Every line of a list is one absolute host path. Blank lines and lines starting with `#` are
# ignored; a list with no path lines is refused. A line is refused -- and with it the whole list,
# nothing removed or moved -- when it
#
#   * is not absolute, contains a pattern character (`*`, `?`, `[`, `]`) or a tab,
#   * is not spelled as its real path: `..`, `.`, `//`, a trailing slash, or a symlink anywhere
#     on the way would all read differently later,
#   * is missing, is a symlink (a move list accepts one only when it already points at its own
#     target copy: that is a rerun of a move that was interrupted or finished), or is neither a
#     regular file nor a directory,
#   * is owned by another account,
#   * names a protected component (`.slots`, `.readings`, `retained`, `Camel.git`), or
#   * is not strictly under a cleanup root -- the host temporary root (`/tmp`) or the run
#     temporary root (`$HOME/camel-work/.tmp`) -- including being that root itself.
#
# A refusal names the line number. Two lines with the same path are a refusal too.
#
# A move list is narrower than a removal list: only the host's cold data, never a build slot, a
# compiler cache, a checkout or an install. Its lines may be
#
#   * a packed reading -- a regular `*.tar.gz` directly under `$HOME/camel-work/.readings` -- or
#   * a run temporary item strictly under `$HOME/camel-work/.tmp`: our own top-level file or
#     directory; not a hidden housekeeping name, not a `*.size` record, not the shared fetch
#     scratch `camel-reading-fetch` (the fetch path writes and removes inside it, so it is not
#     moved), and not an item for which a listed line is its ancestor.
#
# `--candidates` selects what the cold rule names, and only prints (or writes under `--out`) the
# explicit paths; a person reviews the list and no move follows from this mode by itself:
#
#   * `.readings`: a regular top-level `*.tar.gz` whose file mtime is at least `--days` (3) old;
#   * `.tmp`: our own top-level item, not one of the excluded names above, whose newest file (or
#     if it holds none, its own mtime) is at least `--days` old and that no process holds open or
#     has as its working directory.
#
# `--out` writes the list and refuses an existing file: a reviewed list is not overwritten by a
# later scan. The scan changes no reading and no temporary item.
#
# The target of a move is a machine-local setting, never a value in this repository. `--move`
# without a target is a usage error; a target that is not an existing real directory, is not ours,
# is not writable, or is inside the cleanup or work roots refuses the whole list before anything
# is copied. Nothing is moved when that check fails.
#
# A move is one item at a time: copy to the target, verify the copy against the source (a file by
# its size and SHA-256; a directory by its entry count and a manifest of names, kinds, link targets
# and file sizes and hashes -- a directory's own inode size is not content), rename the original to
# `.moving-<name>` beside it, put a symlink in its place,
# then remove the renamed original. The order is what makes an interrupted move resumable: a
# rerun at any point finds either the original, the copied target, the renamed original, or the
# symlink, and finishes from there. An item already a symlink to its target copy is skipped. A
# copy that does not match its source is removed and the original stays.
#
# `--apply` writes `<list>.removed.tsv` beside the list: one line per path as it is removed
# (`REMOVED` or `FAIL`), under a header naming the list. It refuses to run when that record
# already exists, so a second run cannot overwrite the evidence; the list file itself is never
# modified. `--move` writes `<list>.moved.tsv` in the same way (`MOVED`, `SKIP`, `FAIL`), but a
# rerun is allowed and appends to it, because a move is expected to be resumed. Keep the list
# outside the cleanup roots (for example under `~/camel-work/cleanup-lists/`).
#
# Test hooks (read only by `--self-test`; not an interface):
# `HOST_CLEANUP_LIST_TEST_CORRUPT_COPY=1` appends to the copy before it is verified,
# `HOST_CLEANUP_LIST_TEST_CORRUPT_SAME_SIZE=1` overwrites one byte of the copy without changing
# its size, and `HOST_CLEANUP_LIST_TEST_STOP_AFTER=copy|mv|link` exits 4 at that step, leaving the
# intermediate state a rerun is meant to finish.
#
# Usage:
#   host-cleanup-list.sh [--list] [--home DIR] [--tmp-root DIR] LISTFILE
#   host-cleanup-list.sh --apply  [--home DIR] [--tmp-root DIR] LISTFILE
#   host-cleanup-list.sh --candidates [--days N] [--out LIST] [--home DIR] [--tmp-root DIR]
#   host-cleanup-list.sh --move --target DIR [--home DIR] [--tmp-root DIR] LISTFILE
#   host-cleanup-list.sh --list --move [--target DIR] [--home DIR] [--tmp-root DIR] LISTFILE
#   host-cleanup-list.sh --self-test     run this script's own checks on a fake home and temporary root
#
# `--home` and `--tmp-root` name the parents of the two roots (`$HOME` and `/tmp` by default); the
# test harness points them at a fake home and a fake temporary root, so no real path is a candidate.
#
# Exit codes: 0 listed, moved or removed; 1 an item failed; 2 usage; 3 refused (the list, target or
# record). Exit 4 is only the test hook above.

set -u
set -f

hc_say() { printf '%s\n' "$*" >&2; }
hc_out() { printf '%s\n' "$*"; }

hc_usage() {
    hc_say 'usage: host-cleanup-list.sh [--list]  [--home DIR] [--tmp-root DIR] LISTFILE'
    hc_say '       host-cleanup-list.sh --apply   [--home DIR] [--tmp-root DIR] LISTFILE'
    hc_say '       host-cleanup-list.sh --candidates [--days N] [--out LIST] [--home DIR] [--tmp-root DIR]'
    hc_say '       host-cleanup-list.sh --move --target DIR [--home DIR] [--tmp-root DIR] LISTFILE'
    hc_say '       host-cleanup-list.sh --list --move [--target DIR] [--home DIR] [--tmp-root DIR] LISTFILE'
    hc_say '  (no --apply and no --move: validate and list only; --apply removes each listed path and writes LISTFILE.removed.tsv)'
    hc_say '  (--move copies to the target, verifies, links and removes the original; --list --move only lists it)'
    hc_say '  (--candidates only prints or writes by --out the paths the cold rules select; it moves nothing)'
    hc_say '       host-cleanup-list.sh --self-test'
    exit "${1:-2}"
}

# --- cold move: the target, the copy/verify step and the resumable swap ---
# The target is a directory on the mechanical disk, named only by the machine-local settings file
# that camel-remote.ps1 reads; this script takes it as `--target` and never stores it.
hc_sha_file() { sha256sum -- "$1" 2>/dev/null | awk '{print $1}'; }

hc_kb() {
    local p=$1 b
    if [ -d "$p" ]; then
        du -sk -- "$p" 2>/dev/null | awk '{print $1}'
    else
        b=$(stat -c '%s' -- "$p" 2>/dev/null) || b=0
        printf '%s\n' $(( (b + 1023) / 1024 ))
    fi
}

# How many entries an item has, for the "entry count" half of the verification: a directory counts
# everything below it; a file counts as one. The manifest below carries the other half.
hc_entries() {
    if [ -d "$1" ]; then
        find -- "$1" -mindepth 1 2>/dev/null | wc -l | tr -d ' '
    else
        printf '1\n'
    fi
}

# A canonical, content-only description of an item: for a directory, every path below it with its
# kind and link target, plus the size and SHA-256 of every regular file -- the root line is included
# so an empty directory and a missing one are not the same text; for a file, its size and SHA-256.
# Two items match when their entry counts and manifest hashes match. A directory's own inode size is
# not content: it is allocated differently on a fresh copy, so it is deliberately left out. Symlinks
# inside a directory are described by their targets and never followed.
hc_manifest() {
    local p=$1 parent name f size
    if [ -d "$p" ]; then
        parent=$(dirname -- "$p")
        name=$(basename -- "$p")
        (
            cd "$parent" || exit 1
            find -- "$name" -printf '%y\t%P\t%l\n' 2>/dev/null | LC_ALL=C sort
            find -- "$name" -type f -printf '%P\t%s\0' 2>/dev/null | LC_ALL=C sort -z |
                while IFS= read -r -d '' f; do
                    size=${f##*$'\t'}
                    f=${f%$'\t'*}
                    printf 'F\t%s\t%s\t' "$f" "$size"
                    sha256sum -- "$name/$f" 2>/dev/null | awk '{print $1}'
                done
        )
    else
        printf 'F\t%s\t%s\n' "$(stat -c '%s' -- "$p" 2>/dev/null)" "$(hc_sha_file "$p")"
    fi
}

# `entries=<n> sha=<hex>` for one item, the comparison key of a copy against its source.
hc_signature() {
    local n h
    n=$(hc_entries "$1")
    h=$(hc_manifest "$1" | sha256sum | awk '{print $1}')
    printf 'entries=%s sha=%s\n' "$n" "$h"
}

hc_same() { [ "$(hc_signature "$1")" = "$(hc_signature "$2")" ]; }

# Whether some process has the item as its working directory or holds it (or a file below it) open.
# lsof is the fast check when it is there (the host has it); /proc is the fallback and also catches a
# process whose working directory is below a directory lsof was not asked about.
hc_in_use() {
    local p=$1 cwd f t
    if command -v lsof >/dev/null 2>&1; then
        if [ -d "$p" ]; then
            [ -n "$(timeout 20 lsof -t +D "$p" 2>/dev/null)" ] && return 0
        else
            [ -n "$(timeout 20 lsof -t -- "$p" 2>/dev/null)" ] && return 0
        fi
        for cwd in /proc/[0-9]*/cwd; do
            [ -L "$cwd" ] || continue
            t=$(readlink -- "$cwd" 2>/dev/null) || continue
            case "$t" in "$p"|"$p"/*) return 0 ;; esac
        done
        return 1
    fi
    for cwd in /proc/[0-9]*/cwd; do
        [ -L "$cwd" ] || continue
        t=$(readlink -- "$cwd" 2>/dev/null) || continue
        case "$t" in "$p"|"$p"/*) return 0 ;; esac
    done
    for f in /proc/[0-9]*/fd/*; do
        [ -L "$f" ] || continue
        t=$(readlink -- "$f" 2>/dev/null) || continue
        case "$t" in "$p"|"$p"/*) return 0 ;; esac
    done
    return 1
}

# Where an item goes under the target: `.readings` packs under `readings/<run>.tar.gz`, run
# temporary items under `tmp/<name>` (mirroring their path below the run temporary root). The same
# mapping is used by the list, the move and the resume, so an interrupted move lands where the
# finished one would have.
hc_target_suffix() {
    case "$1" in
        "$run_root"/*) printf 'tmp/%s\n' "${1#"$run_root"/}" ;;
        "$readings_root"/*) printf 'readings/%s\n' "${1##*/}" ;;
        *) return 1 ;;
    esac
}

hc_target_of() {
    local suffix
    suffix=$(hc_target_suffix "$1") || return 1
    printf '%s/%s\n' "$target" "$suffix"
}

# Whether an item passes the two halves of the cold rule. `hc_old_enough p`: the item's newest file
# (or its own mtime when it holds none) is older than the cutoff. `hc_tmp_excluded name` names the
# run-root entries a move never takes.
hc_old_enough() {
    local p=$1 newest
    newest=$(find -- "$p" -type f -printf '%T@\n' 2>/dev/null | sort -nr | head -n 1)
    [ -n "$newest" ] || newest=$(stat -c %Y -- "$p" 2>/dev/null)
    newest=${newest%%.*}
    case "$newest" in ''|*[!0-9]*) return 1 ;; esac
    [ "$newest" -le "$cut_off" ]
}

hc_tmp_excluded() {
    case "$1" in
        .*|*.size|camel-reading-fetch) return 0 ;;
    esac
    return 1
}

# Validate `--target`; set `target` to its canonical path. A missing, non-directory, symlinked,
# foreign-owned, unwritable or in-root target refuses the whole list here, before the move loop.
hc_check_target() {
    local raw=$1 canon owner probe sub
    if [ -z "$raw" ]; then
        hc_say '[host-cleanup-list] refused: --move needs --target DIR'
        return 3
    fi
    case "$raw" in
        *"*"*|*"?"*|*"["*|*"]"*|*$'\t'*) hc_say "[host-cleanup-list] refused: the target contains a pattern character or a tab: $raw"; return 3 ;;
        /*) : ;;
        *) hc_say "[host-cleanup-list] refused: the target is not an absolute path: $raw"; return 3 ;;
    esac
    case "$raw" in
        */) hc_say "[host-cleanup-list] refused: the target is spelled with a trailing slash: $raw"; return 3 ;;
        *//*|*/./*|*/../*|*/.) hc_say "[host-cleanup-list] refused: the target is not spelled as its real path: $raw"; return 3 ;;
    esac
    if [ -L "$raw" ]; then
        hc_say "[host-cleanup-list] refused: the target is a symlink: $raw"
        return 3
    fi
    if [ ! -d "$raw" ]; then
        hc_say "[host-cleanup-list] refused: the target is not a directory: $raw"
        return 3
    fi
    canon=$(readlink -f -- "$raw" 2>/dev/null) || canon=''
    if [ -z "$canon" ] || [ "$canon" != "$raw" ]; then
        hc_say "[host-cleanup-list] refused: the target is not its real path (it resolves to ${canon:-nothing}): $raw"
        return 3
    fi
    owner=$(stat -c %u -- "$raw" 2>/dev/null) || owner='?'
    if [ "$owner" != "$(id -u)" ]; then
        hc_say "[host-cleanup-list] refused: the target is owned by another account (uid $owner): $raw"
        return 3
    fi
    case "$canon" in
        "$tmp_canon"|"$tmp_canon"/*|"$home_canon/camel-work"|"$home_canon/camel-work"/*)
            hc_say "[host-cleanup-list] refused: the target is inside the cleanup or work roots: $canon"
            return 3 ;;
    esac
    probe="$raw/.host-cleanup-list-probe.$$"
    if [ ! -w "$raw" ] || ! : > "$probe" 2>/dev/null; then
        rm -f -- "$probe" 2>/dev/null
        hc_say "[host-cleanup-list] refused: cannot write the target: $raw"
        return 3
    fi
    rm -f -- "$probe" 2>/dev/null
    for sub in readings tmp; do
        if [ -e "$raw/$sub" ] || [ -L "$raw/$sub" ]; then
            if [ -L "$raw/$sub" ] || [ ! -d "$raw/$sub" ]; then
                hc_say "[host-cleanup-list] refused: the target's '$sub' entry is not a directory: $raw/$sub"
                return 3
            fi
            if [ ! -w "$raw/$sub" ]; then
                hc_say "[host-cleanup-list] refused: cannot write the target's '$sub' directory: $raw/$sub"
                return 3
            fi
        fi
    done
    target=$canon
    return 0
}

# Copy one item to the target under a partial name, verify it, and only then give it its final
# name. HC_MOVE_ERR carries the sentence a failed item records. The test hook corrupts the copy
# before verification; nothing else reads it.
HC_MOVE_ERR=''
hc_copy_verify() {
    local src=$1 final=$2 parent base partial same_file
    parent=$(dirname -- "$final")
    base=$(basename -- "$final")
    partial="$parent/.partial-$base.$$"
    rm -rf -- "$partial" 2>/dev/null
    if ! cp -a -- "$src" "$partial" 2>/dev/null; then
        rm -rf -- "$partial" 2>/dev/null
        HC_MOVE_ERR='could not copy to the target'
        return 1
    fi
    if [ "${HOST_CLEANUP_LIST_TEST_CORRUPT_COPY:-}" = 1 ]; then
        if [ -d "$partial" ]; then
            printf 'corrupted copy\n' >> "$partial/.corrupt" 2>/dev/null || true
        else
            printf 'corrupted copy\n' >> "$partial" 2>/dev/null || true
        fi
    fi
    if [ "${HOST_CLEANUP_LIST_TEST_CORRUPT_SAME_SIZE:-}" = 1 ]; then
        if [ -d "$partial" ]; then
            same_file=$(find "$partial" -type f -print -quit 2>/dev/null)
            [ -n "$same_file" ] && printf 'X' | dd of="$same_file" bs=1 seek=0 conv=notrunc 2>/dev/null || true
        else
            printf 'X' | dd of="$partial" bs=1 seek=0 conv=notrunc 2>/dev/null || true
        fi
    fi
    if ! hc_same "$src" "$partial"; then
        rm -rf -- "$partial" 2>/dev/null
        HC_MOVE_ERR='the copy does not match the source (hash or entry count differs)'
        return 1
    fi
    rm -rf -- "$final" 2>/dev/null
    if ! mv -- "$partial" "$final" 2>/dev/null; then
        rm -rf -- "$partial" 2>/dev/null
        HC_MOVE_ERR='could not put the verified copy in place'
        return 1
    fi
    return 0
}

# The self-test's interruption points; a normal run never matches.
hc_test_stop() {
    [ "${HOST_CLEANUP_LIST_TEST_STOP_AFTER:-}" = "$1" ] || return 0
    hc_say "[host-cleanup-list] test hook: stopping after the $1 step"
    exit 4
}

# `--candidates`: select by the cold rule, print, and optionally write the explicit list. Nothing is
# moved, removed or renamed. The list is written under a partial name and renamed only when whole.
hc_candidates() {
    local out=$1 days=$2 p name kb mt newest parent tmpout total=0 n=0 nr=0 nt=0 skip=0
    cut_off=$(( $(date +%s) - days * 86400 ))
    if [ -n "$out" ]; then
        case "$out" in
            *"*"*|*"?"*|*"["*|*"]"*|*$'\t'*) hc_say "[host-cleanup-list] refused: the candidate list contains a pattern character or a tab: $out"; return 3 ;;
            /*) : ;;
            *) hc_say "[host-cleanup-list] refused: the candidate list is not an absolute path: $out"; return 3 ;;
        esac
        if [ -L "$out" ]; then hc_say "[host-cleanup-list] refused: the candidate list is a symlink: $out"; return 3; fi
        if [ -e "$out" ]; then hc_say "[host-cleanup-list] refused: the candidate list already exists: $out (choose a new name; a reviewed list is not overwritten)"; return 3; fi
        parent=$(dirname -- "$out")
        if [ ! -d "$parent" ]; then hc_say "[host-cleanup-list] refused: the candidate list's directory does not exist: $parent"; return 3; fi
        tmpout="$out.partial.$$"
        if ! printf '# host-cleanup-list candidates: readings packs and run temporary items older than %s day(s)\n' "$days" > "$tmpout" 2>/dev/null; then
            hc_say "[host-cleanup-list] refused: cannot write the candidate list: $out"
            return 3
        fi
    fi
    if [ -d "$readings_root" ]; then
        while IFS= read -r -d '' p; do
            [ -f "$p" ] && [ ! -L "$p" ] || continue
            mt=$(stat -c %Y -- "$p" 2>/dev/null) || continue
            [ "$mt" -le "$cut_off" ] || continue
            name=${p##*/}
            kb=$(( ($(stat -c %s -- "$p" 2>/dev/null || echo 0) + 1023) / 1024 ))
            total=$((total + kb)); n=$((n + 1)); nr=$((nr + 1))
            # With --out the list is the output; the scan's own lines stay a summary, so a caller
            # that only returns totals and sizes does not echo a path for every candidate.
            if [ -n "$out" ]; then printf '%s\n' "$p" >> "$tmpout"; else hc_out "candidate  reading-pack  $p  ($kb KB, last write $mt)"; fi
        done < <(find "$readings_root" -mindepth 1 -maxdepth 1 -type f -name '*.tar.gz' ! -name '.*' -print0 2>/dev/null | sort -z)
    fi
    while IFS= read -r -d '' p; do
        name=${p##*/}
        if hc_tmp_excluded "$name"; then continue; fi
        if [ -L "$p" ]; then skip=$((skip + 1)); continue; fi
        [ -e "$p" ] || continue
        [ "$(stat -c %u -- "$p" 2>/dev/null)" = "$(id -u)" ] || continue
        hc_old_enough "$p" || continue
        if hc_in_use "$p"; then skip=$((skip + 1)); continue; fi
        kb=$(hc_kb "$p"); kb=${kb:-0}
        total=$((total + kb)); n=$((n + 1)); nt=$((nt + 1))
        if [ -n "$out" ]; then printf '%s\n' "$p" >> "$tmpout"; else hc_out "candidate  run-temp  $p  ($kb KB)"; fi
    done < <(find "$run_root" -mindepth 1 -maxdepth 1 -print0 2>/dev/null | sort -z)
    if [ -n "$out" ]; then
        if ! mv -- "$tmpout" "$out" 2>/dev/null; then
            rm -f -- "$tmpout" 2>/dev/null
            hc_say "[host-cleanup-list] refused: could not put the candidate list in place: $out"
            return 3
        fi
    fi
    hc_out "[host-cleanup-list] candidates: $n path(s) ($nr reading pack(s), $nt run temp item(s)); $total KB; nothing moved; list: $([ -n "$out" ] && echo written || echo "not written")"
    [ "$skip" -eq 0 ] || hc_out "[host-cleanup-list] candidates: $skip item(s) left out (already linked or in use)"
    return 0
}

# `--move --target DIR LIST`: the resumable move. Per item the states are all on the filesystem:
#   original present, target absent or partial  -> copy (under a partial name), verify, name it
#   original present, verified target present   -> rename the original to `.moving-<name>`
#   original renamed, target verified           -> put the symlink in place, remove the renamed copy
#   original a symlink to its target, `.moving-*` -> remove the renamed original
#   original a symlink, nothing else            -> already moved: skip (record SKIP)
# Any other state is a failure: nothing is guessed and nothing else is removed.
hc_move_run() {
    local perform=$1 record="$list_abs.moved.tsv"
    local p final hold parent kind kb sig_src sig_tgt moved=0 skipped=0 failed=0
    if [ "$perform" -eq 0 ]; then
        total=0
        for p in "${paths[@]}"; do
            kb=$(hc_kb "$p"); kb=${kb:-0}; total=$((total + kb))
            if [ -n "$target" ]; then final=$(hc_target_of "$p"); else final="<target>/$(hc_target_suffix "$p")"; fi
            if [ -L "$p" ]; then
                hc_out "would skip   $p  (already a link to $final)"
            else
                hc_out "would move   $p -> $final  ($kb KB)"
            fi
        done
        hc_out "[host-cleanup-list] $entries paths, $total KB; nothing moved (list only; --move --target DIR moves them)"
        hc_out "record would be: $record"
        [ -n "$target" ] || hc_out '[host-cleanup-list] no target given: the real target comes from the machine-local settings (camel-remote reads it); it was not checked here'
        return 0
    fi
    # Preflight: the target's two subdirectories, then the record. Nothing is copied before both
    # are known good, and a refusal here leaves every listed item as it was.
    if ! mkdir -p -- "$target/readings" "$target/tmp" 2>/dev/null; then
        hc_say "[host-cleanup-list] refused: cannot make the target's readings and tmp directories: $target"
        return 3
    fi
    if [ -e "$record" ] || [ -L "$record" ]; then
        if [ -L "$record" ] || [ ! -f "$record" ] || [ ! -w "$record" ]; then
            hc_say "[host-cleanup-list] refused: the move record is not a writable regular file: $record"
            return 3
        fi
        printf '# retry\n' >> "$record" 2>/dev/null || { hc_say "[host-cleanup-list] refused: cannot write the move record: $record"; return 3; }
    else
        if ! : > "$record" 2>/dev/null; then
            hc_say "[host-cleanup-list] refused: cannot write the move record: $record"
            return 3
        fi
        {
            printf '#host-cleanup-list-move 1\n'
            printf 'list\t%s\n' "$list_abs"
            printf 'target\t%s\n' "$target"
            printf 'entries\t%s\n' "$entries"
        } >> "$record"
    fi
    hc_try_fail() { # $1 = item, $2 = target path, $3 = kind, $4 = reason
        failed=$((failed + 1))
        printf 'FAIL\t%s\t%s\t%s\t%s\n' "$1" "$2" "$3" "$4" >> "$record"
        hc_say "FAIL  $1  ($4)"
    }
    for p in "${paths[@]}"; do
        final=$(hc_target_of "$p") || { hc_try_fail "$p" '' '' 'has no target mapping'; continue; }
        parent=$(dirname -- "$final")
        hold="$(dirname -- "$p")/.moving-$(basename -- "$p")"
        kb=$(hc_kb "$p"); kb=${kb:-0}
        kind='run-tmp'
        case "$p" in "$readings_root"/*) kind='reading-pack' ;; esac
        if ! mkdir -p -- "$parent" 2>/dev/null; then
            hc_try_fail "$p" "$final" "$kind" 'cannot make the target directory'
            continue
        fi
        if [ -L "$p" ]; then
            if [ "$(readlink -- "$p")" != "$final" ]; then
                hc_try_fail "$p" "$final" "$kind" 'is a symlink that does not point at the target'
                continue
            fi
            if [ -e "$hold" ] || [ -L "$hold" ]; then
                if ! hc_same "$hold" "$final"; then
                    hc_try_fail "$p" "$final" "$kind" 'the renamed original does not match the target copy'
                    continue
                fi
                if [ -d "$hold" ]; then rm -rf -- "$hold" 2>/dev/null; else rm -f -- "$hold" 2>/dev/null; fi
                if [ -e "$hold" ] || [ -L "$hold" ]; then
                    hc_try_fail "$p" "$final" "$kind" 'the renamed original could not be removed'
                    continue
                fi
                moved=$((moved + 1))
                printf 'MOVED\t%s\t%s\t%s\t%s\t%s\t%s\tresumed\n' "$p" "$final" "$kind" "$(hc_entries "$final")" "$(hc_signature "$final" | awk '{print $2}')" "$kb" >> "$record"
                hc_out "moved  $p -> $final  (resumed; the link was already in place)"
            else
                skipped=$((skipped + 1))
                printf 'SKIP\t%s\t%s\t%s\talready a link to the target\n' "$p" "$final" "$kind" >> "$record"
                hc_out "skip   $p  (already a link to $final)"
            fi
            continue
        fi
        if [ ! -e "$p" ]; then
            if [ -e "$hold" ] || [ -L "$hold" ]; then
                if [ ! -e "$final" ] || [ -L "$final" ]; then
                    hc_try_fail "$p" "$final" "$kind" 'the original is at the aside name and the target copy is missing'
                    continue
                fi
                if ! hc_same "$hold" "$final"; then
                    hc_try_fail "$p" "$final" "$kind" 'the renamed original does not match the target copy'
                    continue
                fi
                if ! ln -s -- "$final" "$p" 2>/dev/null; then
                    hc_try_fail "$p" "$final" "$kind" 'could not place the symlink'
                    continue
                fi
                hc_test_stop link
                if [ -d "$hold" ]; then rm -rf -- "$hold" 2>/dev/null; else rm -f -- "$hold" 2>/dev/null; fi
                if [ -e "$hold" ] || [ -L "$hold" ]; then
                    hc_try_fail "$p" "$final" "$kind" 'the renamed original could not be removed'
                    continue
                fi
                moved=$((moved + 1))
                printf 'MOVED\t%s\t%s\t%s\t%s\t%s\t%s\tresumed\n' "$p" "$final" "$kind" "$(hc_entries "$final")" "$(hc_signature "$final" | awk '{print $2}')" "$kb" >> "$record"
                hc_out "moved  $p -> $final  (resumed after the original was renamed aside)"
                continue
            fi
            hc_try_fail "$p" "$final" "$kind" 'is gone'
            continue
        fi
        if [ -e "$hold" ] || [ -L "$hold" ]; then
            hc_try_fail "$p" "$final" "$kind" 'both the original and its aside name exist'
            continue
        fi
        if hc_in_use "$p"; then
            hc_try_fail "$p" "$final" "$kind" 'is in use by a running process'
            continue
        fi
        sig_src=$(hc_signature "$p")
        if [ -e "$final" ] && [ ! -L "$final" ]; then
            if [ "$(hc_signature "$final")" != "$sig_src" ]; then
                rm -rf -- "$final" 2>/dev/null
                if ! hc_copy_verify "$p" "$final"; then
                    hc_try_fail "$p" "$final" "$kind" "$HC_MOVE_ERR"
                    continue
                fi
            fi
        elif [ -L "$final" ]; then
            hc_try_fail "$p" "$final" "$kind" 'the target path is a symlink'
            continue
        else
            if ! hc_copy_verify "$p" "$final"; then
                hc_try_fail "$p" "$final" "$kind" "$HC_MOVE_ERR"
                continue
            fi
        fi
        hc_test_stop copy
        # The source must still be what was copied: an item that changed between the copy and the
        # swap is copied once more; if it keeps changing the move stops with the original in place.
        if ! hc_same "$p" "$final"; then
            if ! hc_copy_verify "$p" "$final"; then
                hc_try_fail "$p" "$final" "$kind" "$HC_MOVE_ERR"
                continue
            fi
            if ! hc_same "$p" "$final"; then
                hc_try_fail "$p" "$final" "$kind" 'the source changed while it was being moved'
                continue
            fi
        fi
        if ! mv -- "$p" "$hold" 2>/dev/null; then
            hc_try_fail "$p" "$final" "$kind" 'could not move the original aside'
            continue
        fi
        hc_test_stop mv
        if ! ln -s -- "$final" "$p" 2>/dev/null; then
            mv -- "$hold" "$p" 2>/dev/null
            hc_try_fail "$p" "$final" "$kind" 'could not place the symlink'
            continue
        fi
        if [ ! -L "$p" ] || [ "$(readlink -- "$p")" != "$final" ]; then
            rm -f -- "$p" 2>/dev/null
            mv -- "$hold" "$p" 2>/dev/null
            hc_try_fail "$p" "$final" "$kind" 'the symlink did not appear where expected'
            continue
        fi
        hc_test_stop link
        if [ -d "$hold" ]; then rm -rf -- "$hold" 2>/dev/null; else rm -f -- "$hold" 2>/dev/null; fi
        if [ -e "$hold" ] || [ -L "$hold" ]; then
            hc_try_fail "$p" "$final" "$kind" 'the renamed original could not be removed (the link is in place; a rerun finishes it)'
            continue
        fi
        moved=$((moved + 1))
        printf 'MOVED\t%s\t%s\t%s\t%s\t%s\t%s\n' "$p" "$final" "$kind" "$(hc_entries "$final")" "$(hc_signature "$final" | awk '{print $2}')" "$kb" >> "$record"
        hc_out "moved  $p -> $final  ($(hc_entries "$final") entries, $kb KB)"
    done
    hc_out "[host-cleanup-list] moved $moved of $entries, already moved $skipped, failed $failed; target: $target; record: $record"
    [ "$failed" -eq 0 ] || return 1
    return 0
}

hc_selftest() {
    local S T H R TR TAB fails checked out rc
    local -a comps
    set -u
    S=$(readlink -f -- "$0") || { echo "FAIL cannot resolve the script path"; echo "0 checks, 1 failed"; return 1; }
    [ -f "$S" ] || { echo "FAIL the script was not shipped"; echo "0 checks, 1 failed"; return 1; }
    T=$(mktemp -d)
    H=$T/home
    R=$H/camel-work/.tmp
    TR=$T/tmp
    TAB=$(printf '\t')
    mkdir -p "$R/lane-old/sub" "$R/lane-keep" "$TR/old-scratch" "$TR/other-keep" "$TR/s-snap" "$TR/crlf-dir" "$TR/ro"
    printf 'x\n' > "$R/lane-old/sub/f"
    printf 'keep\n' > "$R/lane-keep/keep"
    printf 'a\n' > "$TR/old-scratch/a"
    printf 'b\n' > "$TR/other-keep/b"
    printf 's\n' > "$TR/s-snap/s"
    printf 'one\n' > "$TR/one-file"
    mkdir -p "$H/camel-work/.slots/build-1" "$H/camel-work/.readings/r1" "$H/camel-work/retained/x" "$H/camel-work/Camel.git" "$H/camel-work/projects/p1"
    ln -s "$H/camel-work/projects/p1" "$TR/link-out"
    ln -s "$H/camel-work/projects/p1" "$R/lane-old/out-link"
    ln -s "$TR" "$T/alias-tmp"

    fails=0
    checked=0
    pass() { checked=$((checked+1)); printf 'PASS %s\n' "$1"; }
    bad() { checked=$((checked+1)); fails=$((fails+1)); printf 'FAIL %s %s\n' "$1" "${2:-}"; }
    hc() { bash "$S" --home "$H" --tmp-root "$TR" "$@"; }
    has() { case "$1" in *"$2"*) return 0 ;; esac; return 1; }
    want() { if has "$2" "$3"; then pass "$1"; else bad "$1" "missing '$3' in: $2"; fi; }

    # --- 1. the default mode only lists ------------------------------------------------------------
    L1=$T/list-1.txt
    printf '%s\n' '# the candidates' '' '# another comment' "$TR/s-snap" > "$L1"
    out=$(hc "$L1" 2>&1); rc=$?
    [ "$rc" = 0 ] && pass '1a default mode exits 0 on a valid list' || bad '1a default mode exits 0' "rc=$rc out=$out"
    want '1b it lists the path' "$out" "would remove  $TR/s-snap"
    want '1c it says nothing was removed' "$out" 'nothing removed'
    [ -d "$TR/s-snap" ] && pass '1d the listed directory is still there' || bad '1d listed directory still there'
    [ ! -e "$L1.removed.tsv" ] && pass '1e no record is written by the default mode' || bad '1e no record by default'

    # --- 2. an empty list is refused ---------------------------------------------------------------
    : > "$T/list-empty.txt"
    out=$(hc "$T/list-empty.txt" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '2a a list with no lines is refused (rc=3)' || bad '2a empty list rc=3' "rc=$rc out=$out"
    want '2b it says the list is empty' "$out" 'empty'
    out=$(hc --apply "$T/list-empty.txt" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '2c --apply refuses an empty list too' || bad '2c apply empty rc=3' "rc=$rc out=$out"
    printf '# comment only\n\n   \n' > "$T/list-comment-only.txt"
    out=$(hc "$T/list-comment-only.txt" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '2d comments and blanks are not a list' || bad '2d comment-only rc=3' "rc=$rc out=$out"

    # --- 3. a pattern character is refused, and takes the whole list with it -----------------------
    L3=$T/list-wild.txt
    printf '%s\n' "$TR/*" > "$L3"
    out=$(hc "$L3" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '3a a wildcard is refused (rc=3)' || bad '3a wildcard rc=3' "rc=$rc out=$out"
    want '3b the refusal names the line' "$out" 'line 1:'
    want '3c the reason is the pattern character' "$out" 'pattern character'
    out=$(hc --apply "$L3" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '3d --apply refuses a wildcard list too' || bad '3d apply wildcard rc=3' "rc=$rc out=$out"
    L4=$T/list-mixed.txt
    printf '%s\n' "$TR/old-scratch" "$TR/other-*" > "$L4"
    out=$(hc --apply "$L4" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '3e one bad line refuses the whole list' || bad '3e mixed rc=3' "rc=$rc out=$out"
    want '3f the bad line is named' "$out" 'line 2:'
    want '3g the refusal says nothing was removed' "$out" 'nothing was removed'
    [ -d "$TR/old-scratch" ] && [ -d "$TR/other-keep" ] && pass '3h both entries are still there' || bad '3h entries still there'
    [ ! -e "$L4.removed.tsv" ] && pass '3i no record is written for a refused list' || bad '3i no record for a refused list'

    # --- 4. relative spellings are refused ---------------------------------------------------------
    L5=$T/list-rel.txt
    printf '%s\n' 'old-scratch' > "$L5"
    out=$(hc "$L5" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '4a a relative path is refused' || bad '4a relative rc=3' "rc=$rc out=$out"
    want '4b it says not absolute' "$out" 'not an absolute path'
    printf '%s\n' '../old-scratch' > "$L5"
    out=$(hc "$L5" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '4c ../ is refused' || bad '4c ../ rc=3' "rc=$rc out=$out"
    want '4d it names the line' "$out" 'line 1:'

    # --- 5. the list file itself: missing, unreadable, a directory ---------------------------------
    out=$(hc "$T/no-such-list.txt" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '5a a missing list file is refused' || bad '5a missing list rc=3' "rc=$rc out=$out"
    want '5b it says the list does not exist' "$out" 'does not exist'
    L6=$T/list-unreadable.txt
    printf '%s\n' "$TR/other-keep" > "$L6"
    chmod 000 "$L6"
    out=$(hc "$L6" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '5c an unreadable list file is refused' || bad '5c unreadable list rc=3' "rc=$rc out=$out"
    want '5d it says not readable' "$out" 'not readable'
    chmod 644 "$L6"
    out=$(hc "$T" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '5e a directory as the list is refused' || bad '5e directory list rc=3' "rc=$rc out=$out"
    want '5f it says the list is a directory' "$out" 'is a directory'

    # --- 6. the protected components ---------------------------------------------------------------
    L7=$T/list-protected.txt
    printf '%s\n' "$H/camel-work/.slots/build-1" "$H/camel-work/.readings/r1" "$H/camel-work/retained/x" "$H/camel-work/Camel.git" > "$L7"
    out=$(hc --apply "$L7" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '6a protected components are refused' || bad '6a protected rc=3' "rc=$rc out=$out"
    for i in 1 2 3 4; do want "6b line $i is named" "$out" "line $i:"; done
    want '6c .slots is named protected' "$out" "protected component '.slots'"
    want '6d .readings is named protected' "$out" "protected component '.readings'"
    want '6e retained is named protected' "$out" "protected component 'retained'"
    want '6f Camel.git is named protected' "$out" "protected component 'Camel.git'"
    [ -d "$H/camel-work/.slots/build-1" ] && [ -d "$H/camel-work/.readings/r1" ] && [ -d "$H/camel-work/retained/x" ] && [ -d "$H/camel-work/Camel.git" ] && pass '6g all four are still there' || bad '6g protected still there'
    [ ! -e "$L7.removed.tsv" ] && pass '6h no record for a refused list' || bad '6h no record for a refused list'

    # --- 7. outside the roots, another account's path, the roots themselves -----------------------
    L8=$T/list-outside.txt
    printf '%s\n' "$H/camel-work/projects/p1" > "$L8"
    out=$(hc "$L8" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '7a a checkout outside the cleanup roots is refused' || bad '7a outside roots rc=3' "rc=$rc out=$out"
    want '7b it says outside the cleanup roots' "$out" 'outside the cleanup roots'
    printf '%s\n' '/etc/hostname' > "$L8"
    out=$(hc "$L8" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '7c a path owned by another account is refused' || bad '7c another account rc=3' "rc=$rc out=$out"
    want '7d it says owned by another account' "$out" 'owned by another account'
    printf '%s\n' "$TR" > "$L8"
    out=$(hc "$L8" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '7e the temporary root itself is refused' || bad '7e tmp root rc=3' "rc=$rc out=$out"
    want '7f it says a cleanup root itself' "$out" 'is a cleanup root itself'
    printf '%s\n' "$R" > "$L8"
    out=$(hc "$L8" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '7g the run temporary root itself is refused' || bad '7g run root rc=3' "rc=$rc out=$out"
    want '7h it says a cleanup root itself' "$out" 'is a cleanup root itself'

    # --- 8. symlink entries ------------------------------------------------------------------------
    printf '%s\n' "$TR/link-out" > "$L8"
    out=$(hc "$L8" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '8a a symlink entry is refused' || bad '8a symlink rc=3' "rc=$rc out=$out"
    want '8b it says symlink' "$out" 'is a symlink'
    [ -L "$TR/link-out" ] && pass '8c the symlink is still there' || bad '8c symlink still there'
    printf '%s\n' "$R/lane-old/out-link" > "$L8"
    out=$(hc "$L8" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '8d a symlink in the run root is refused' || bad '8d run-root symlink rc=3' "rc=$rc out=$out"

    # --- 9. spellings that read differently later --------------------------------------------------
    printf '%s\n' "$TR/old-scratch/" > "$L8"
    out=$(hc "$L8" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '9a a trailing slash is refused' || bad '9a trailing slash rc=3' "rc=$rc out=$out"
    want '9b it names the trailing slash' "$out" 'trailing slash'
    printf '%s\n' "$TR//old-scratch" > "$L8"
    out=$(hc "$L8" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '9c an empty component is refused' || bad '9c empty component rc=3' "rc=$rc out=$out"
    printf '%s\n' "$TR/old-scratch/../other-keep" > "$L8"
    out=$(hc "$L8" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '9d a .. component is refused' || bad '9d .. rc=3' "rc=$rc out=$out"
    printf '%s\n' "$T/alias-tmp/old-scratch" > "$L8"
    out=$(hc "$L8" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '9e a symlinked ancestor is refused' || bad '9e symlinked ancestor rc=3' "rc=$rc out=$out"
    want '9f it names the real path' "$out" 'not its real path'

    # --- 10. a missing entry and a duplicate -------------------------------------------------------
    printf '%s\n' "$TR/nope" > "$L8"
    out=$(hc "$L8" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '10a a missing entry is refused' || bad '10a missing entry rc=3' "rc=$rc out=$out"
    want '10b it says does not exist' "$out" 'does not exist'
    printf '%s\n' "$TR/other-keep" "$TR/other-keep" > "$L8"
    out=$(hc "$L8" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '10c a duplicate line is refused' || bad '10c duplicate rc=3' "rc=$rc out=$out"
    want '10d it names the first line' "$out" 'duplicates line 1'

    # --- 11. --apply removes exactly the list and keeps the record ---------------------------------
    L9=$T/list-apply.txt
    printf '%s\n' "$TR/s-snap" "$TR/one-file" "$R/lane-old" > "$L9"
    out=$(hc --apply "$L9" 2>&1); rc=$?
    [ "$rc" = 0 ] && pass '11a --apply exits 0' || bad '11a apply rc=0' "rc=$rc out=$out"
    want '11b it reports the removed path' "$out" "removed  $TR/s-snap"
    [ ! -e "$TR/s-snap" ] && [ ! -e "$TR/one-file" ] && [ ! -e "$R/lane-old" ] && pass '11c the three listed paths are gone' || bad '11c listed gone'
    [ -d "$R/lane-keep" ] && [ -d "$TR/other-keep" ] && pass '11d the unlisted siblings stay' || bad '11d unlisted stay'
    [ -f "$L9.removed.tsv" ] && pass '11e the record is written beside the list' || bad '11e record beside list'
    REC=$(cat "$L9.removed.tsv" 2>/dev/null)
    want '11f the record header names the format' "$REC" '#host-cleanup-list 1'
    want '11g the record names the list' "$REC" "list${TAB}$L9"
    [ "$(grep -c '^REMOVED' "$L9.removed.tsv" 2>/dev/null)" = 3 ] && pass '11h exactly three paths are recorded' || bad '11h three REMOVED lines'
    want '11i the record names the removed path' "$REC" "REMOVED${TAB}$R/lane-old"
    [ -f "$L9" ] && pass '11j the list file itself is untouched' || bad '11j list untouched'

    # --- 12. an existing record refuses the run ----------------------------------------------------
    L10=$T/list-apply2.txt
    printf '%s\n' "$TR/other-keep" > "$L10"
    printf '# an earlier record\n' > "$L10.removed.tsv"
    out=$(hc --apply "$L10" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '12a an existing record refuses the run' || bad '12a existing record rc=3' "rc=$rc out=$out"
    want '12b it says the record already exists' "$out" 'record already exists'
    [ -d "$TR/other-keep" ] && pass '12c nothing was removed' || bad '12c nothing removed'
    [ "$(cat "$L10.removed.tsv" 2>/dev/null)" = '# an earlier record' ] && pass '12d the old record is untouched' || bad '12d old record untouched'

    # --- 13. --apply with one bad line deletes nothing ---------------------------------------------
    L11=$T/list-apply-bad.txt
    printf '%s\n' "$TR/crlf-dir" "$TR/s-*" > "$L11"
    out=$(hc --apply "$L11" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '13a --apply refuses a list with one bad line' || bad '13a apply bad rc=3' "rc=$rc out=$out"
    [ -d "$TR/crlf-dir" ] && pass '13b the valid entry is not removed' || bad '13b valid entry not removed'
    [ ! -e "$L11.removed.tsv" ] && pass '13c no record is written' || bad '13c no record for a refused apply'

    # --- 14. a record that cannot be written refuses before removing anything ----------------------
    L12=$TR/ro/list.txt
    printf '%s\n' "$TR/crlf-dir" > "$L12"
    chmod 555 "$TR/ro"
    out=$(hc --apply "$L12" 2>&1); rc=$?
    chmod 755 "$TR/ro"
    [ "$rc" = 3 ] && pass '14a an unwritable record refuses the run' || bad '14a unwritable record rc=3' "rc=$rc out=$out"
    want '14b it says the record cannot be written' "$out" 'cannot write the record'
    [ -d "$TR/crlf-dir" ] && pass '14c nothing was removed' || bad '14c nothing removed'

    # --- 15. CRLF, comments, blanks and --list -----------------------------------------------------
    printf '%s\r\n' "# CRLF list" "$TR/crlf-dir" > "$T/list-crlf.txt"
    out=$(hc "$T/list-crlf.txt" 2>&1); rc=$?
    [ "$rc" = 0 ] && pass '15a a CRLF list is read' || bad '15a crlf rc=0' "rc=$rc out=$out"
    want '15b the path is listed' "$out" "would remove  $TR/crlf-dir"
    out=$(hc --list "$T/list-crlf.txt" 2>&1); rc=$?
    [ "$rc" = 0 ] && pass '15c --list is the default mode' || bad '15c --list rc=0' "rc=$rc out=$out"

    # --- 16. usage ---------------------------------------------------------------------------------
    out=$(hc --bogus 2>&1); rc=$?
    [ "$rc" = 2 ] && pass '16a an unknown option is rc=2' || bad '16a unknown option rc=2' "rc=$rc out=$out"
    out=$(bash "$S" --home "$H" --tmp-root "$TR" 2>&1); rc=$?
    [ "$rc" = 2 ] && pass '16b no list file is rc=2' || bad '16b no list rc=2' "rc=$rc out=$out"
    out=$(hc --help 2>&1); rc=$?
    [ "$rc" = 0 ] && pass '16c --help is rc=0' || bad '16c --help rc=0' "rc=$rc out=$out"

    # --- 17. candidates: the cold rule selects, prints and writes; nothing moves -------------------
    C=$T/cold
    CRO=$T/cold-ro
    RD=$H/camel-work/.readings
    mkdir -p "$C" "$CRO" "$RD" "$T/rp-src/20260101_010101_1_aaaa" "$R/mv-dir/sub" "$R/mv-keep" \
        "$R/cand-old" "$R/cand-fresh" "$R/camel-reading-fetch/20260101_010102_1_bbbb" "$R/mismatch-dir"
    printf 'opened\n' > "$T/rp-src/20260101_010101_1_aaaa/plan.txt"
    RPK=$RD/20260101_010101_1_aaaa.tar.gz
    tar -czf "$RPK" -C "$T/rp-src" 20260101_010101_1_aaaa || bad '17 setup: a reading pack could be made'
    printf '8\t1700000000\tpacked=1\n' > "$RPK.size"
    RPFRESH=$RD/20260102_010101_1_cccc.tar.gz
    printf 'fresh\n' > "$RPFRESH"
    printf 'mvdir\n' > "$R/mv-dir/sub/f"
    printf 'mvfile\n' > "$R/mv-file"
    printf 'keep\n' > "$R/mv-keep/keep"
    printf 'old run temp\n' > "$R/cand-old/f"
    printf 'fresh run temp\n' > "$R/cand-fresh/f"
    printf 'fetch scratch\n' > "$R/camel-reading-fetch/20260101_010102_1_bbbb/f"
    ln -s "$C/tmp/cand-linked" "$R/cand-linked"
    mkdir -p "$C/readings"
    printf 'moved\n' > "$C/readings/20260101_010103_1_dddd.tar.gz"
    ln -s "$C/readings/20260101_010103_1_dddd.tar.gz" "$RD/20260101_010103_1_dddd.tar.gz"
    touch -d '5 days ago' "$RPK" "$RPK.size" "$R/cand-old/f" "$R/camel-reading-fetch/20260101_010102_1_bbbb/f"

    out=$(hc --candidates --days 3 2>&1); rc=$?
    [ "$rc" = 0 ] && pass '17a candidates exits 0' || bad '17a candidates rc=0' "rc=$rc out=$out"
    want '17b it names the old reading pack' "$out" "candidate  reading-pack  $RPK"
    want '17c it names the old run temp item' "$out" "candidate  run-temp  $R/cand-old"
    [ "$(printf '%s\n' "$out" | grep -c '^candidate  ')" = 2 ] && pass '17d exactly the two old items are candidates' || bad '17d two candidates' "out=$out"
    case "$out" in *"$RPFRESH"*) bad '17e a fresh pack is not a candidate' ;; *) pass '17e a fresh pack is not a candidate' ;; esac
    case "$out" in *"$R/cand-fresh"*) bad '17f a fresh run temp item is not a candidate' ;; *) pass '17f a fresh run temp item is not a candidate' ;; esac
    case "$out" in *camel-reading-fetch*) bad '17g the shared fetch scratch is not a candidate' ;; *) pass '17g the shared fetch scratch is not a candidate' ;; esac
    case "$out" in *cand-linked*) bad '17h an item already a link is not a candidate' ;; *) pass '17h an item already a link is not a candidate' ;; esac
    want '17i the summary says nothing moved' "$out" 'nothing moved'
    [ -f "$RPK" ] && [ ! -L "$RPK" ] && [ -d "$R/cand-old" ] && [ ! -L "$R/cand-old" ] && pass '17j the scan changed nothing' || bad '17j scan changed nothing'
    out=$(hc --candidates --days 3 --out "$T/cand.txt" 2>&1); rc=$?
    [ "$rc" = 0 ] && pass '17k --out writes the candidate list' || bad '17k --out rc=0' "rc=$rc out=$out"
    [ "$(grep -c '^/' "$T/cand.txt" 2>/dev/null)" = 2 ] && pass '17l the written list holds exactly two explicit paths' || bad '17l two paths in candidate list'
    want '17m the list names the old pack' "$(cat "$T/cand.txt" 2>/dev/null)" "$RPK"
    want '17n the list names the old temp item' "$(cat "$T/cand.txt" 2>/dev/null)" "$R/cand-old"
    [ "$(printf '%s\n' "$out" | grep -c '^candidate  ')" = 0 ] && pass '17n2 with --out the scan prints no candidate path, only the summary' || bad '17n2 with --out the scan is quiet' "out=$out"
    case "$out" in *"list: written"*) case "$out" in *"$T"*) bad '17n3 the summary names no list path' "out=$out";; *) pass '17n3 the summary says the list was written and names no path';; esac;; *) bad '17n3 the summary says the list was written' "out=$out";; esac
    out=$(hc --candidates --days 3 --out "$T/cand.txt" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '17o an existing candidate list is not overwritten' || bad '17o candidate list existing rc=3' "rc=$rc out=$out"
    out=$(hc --move --list --target "$C" "$T/cand.txt" 2>&1); rc=$?
    [ "$rc" = 0 ] && pass '17p the written list validates as a move list' || bad '17p candidate list as move list' "rc=$rc out=$out"

    L17=$T/list-move-protected.txt
    printf '%s\n' "$H/camel-work/.slots/build-1" "$H/camel-work/.readings/r1" "$H/camel-work/retained/x" "$H/camel-work/Camel.git" > "$L17"
    out=$(hc --move --list --target "$C" "$L17" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '17q --move refuses the protected components' || bad '17q move protected rc=3' "rc=$rc out=$out"
    want '17r a reading directory is not a packed reading' "$out" 'is not a packed reading'
    printf '%s\n' "$R/camel-reading-fetch/20260101_010102_1_bbbb" > "$L17"
    out=$(hc --move --list --target "$C" "$L17" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '17s --move refuses the shared fetch scratch' || bad '17s move fetch scratch rc=3' "rc=$rc out=$out"
    want '17t it says which scratch' "$out" 'shared fetch scratch'
    : > "$R/mv-file.size"
    printf '%s\n' "$R/mv-file.size" > "$L17"
    out=$(hc --move --list --target "$C" "$L17" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '17u --move refuses a size record' || bad '17u move size record rc=3' "rc=$rc out=$out"
    printf '%s\n' "$R/mv-dir" "$R/mv-dir/sub" > "$L17"
    out=$(hc --move --list --target "$C" "$L17" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '17v overlapping move lines are refused' || bad '17v overlap rc=3' "rc=$rc out=$out"
    want '17w it says the second is inside the first' "$out" 'is inside'

    # --- 18. an empty list, a target that is not there or is not writable, usage --------------------
    : > "$T/list-move-empty.txt"
    out=$(hc --move --target "$C" "$T/list-move-empty.txt" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '18a --move refuses an empty list' || bad '18a move empty rc=3' "rc=$rc out=$out"
    want '18b it says the list is empty' "$out" 'empty'
    L18=$T/list-move-one.txt
    printf '%s\n' "$R/cand-old" > "$L18"
    chmod 555 "$CRO"
    out=$(hc --move --target "$CRO" "$L18" 2>&1); rc=$?
    chmod 755 "$CRO"
    [ "$rc" = 3 ] && pass '18c an unwritable target refuses the whole list' || bad '18c unwritable target rc=3' "rc=$rc out=$out"
    want '18d it says the target cannot be written' "$out" 'cannot write the target'
    [ -d "$R/cand-old" ] && [ ! -L "$R/cand-old" ] && pass '18e the item was not touched' || bad '18e item untouched'
    [ ! -e "$L18.moved.tsv" ] && pass '18f no record for a refused move' || bad '18f no record refused'
    out=$(hc --move --target "$T/no-such-target" "$L18" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '18g a target that is not there refuses the whole list' || bad '18g target missing rc=3' "rc=$rc out=$out"
    want '18h it says the target is not a directory' "$out" 'not a directory'
    out=$(hc --move --target "$TR" "$L18" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '18i a target under the cleanup roots is refused' || bad '18i target in tmp root rc=3' "rc=$rc out=$out"
    out=$(hc --move --target "$H/camel-work/projects" "$L18" 2>&1); rc=$?
    [ "$rc" = 3 ] && pass '18j a target under the work root is refused' || bad '18j target in work root rc=3' "rc=$rc out=$out"
    out=$(hc --move "$L18" 2>&1); rc=$?
    [ "$rc" = 2 ] && pass '18k --move without a target is a usage error' || bad '18k move no target rc=2' "rc=$rc out=$out"
    out=$(hc --apply --move --target "$C" "$L18" 2>&1); rc=$?
    [ "$rc" = 2 ] && pass '18l --apply and --move together are a usage error' || bad '18l apply+move rc=2' "rc=$rc out=$out"
    out=$(hc --move --list --target "$C" "$L18" 2>&1); rc=$?
    [ "$rc" = 0 ] && pass '18m --list --move lists the item' || bad '18m list move rc=0' "rc=$rc out=$out"
    want '18n it says where the item would go' "$out" "would move   $R/cand-old -> $C/tmp/cand-old"
    [ -d "$R/cand-old" ] && [ ! -L "$R/cand-old" ] && pass '18o listing moved nothing' || bad '18o listing moved nothing'
    out=$(hc --list --move "$L18" 2>&1); rc=$?
    [ "$rc" = 0 ] && pass '18p --list --move works without a target' || bad '18p list move no target rc=0' "rc=$rc out=$out"
    want '18q without a target it names the placeholder' "$out" '<target>/tmp/cand-old'

    # --- 19. the move: copy, verify, link, remove; the record; a rerun skips ----------------------
    L19=$T/list-move-ok.txt
    printf '%s\n' "$RPK" "$R/mv-dir" "$R/mv-file" > "$L19"
    sha_pack=$(sha256sum -- "$RPK" | awk '{print $1}')
    out=$(hc --move --target "$C" "$L19" 2>&1); rc=$?
    [ "$rc" = 0 ] && pass '19a --move exits 0' || bad '19a move rc=0' "rc=$rc out=$out"
    want '19b it reports the moved pack' "$out" "moved  $RPK -> $C/readings/20260101_010101_1_aaaa.tar.gz"
    [ -L "$RPK" ] && [ "$(readlink -- "$RPK")" = "$C/readings/20260101_010101_1_aaaa.tar.gz" ] && pass '19c the reading pack is now a link to its target copy' || bad '19c pack link'
    [ "$(sha256sum -- "$C/readings/20260101_010101_1_aaaa.tar.gz" | awk '{print $1}')" = "$sha_pack" ] && pass '19d the target copy has the pack bytes' || bad '19d target bytes'
    tar -tzf "$RPK" 2>/dev/null | grep -q 'plan.txt' && pass '19e reading through the link still works' || bad '19e read through link'
    [ -f "$RPK.size" ] && pass '19f the pack sidecar stays beside the link' || bad '19f sidecar stays'
    [ -L "$R/mv-dir" ] && [ "$(readlink -- "$R/mv-dir")" = "$C/tmp/mv-dir" ] && pass '19g the run temp directory is a link to its target copy' || bad '19g dir link'
    [ "$(cat "$C/tmp/mv-dir/sub/f" 2>/dev/null)" = 'mvdir' ] && pass '19h the target copy holds the directory content' || bad '19h dir content'
    [ -L "$R/mv-file" ] && [ "$(cat "$R/mv-file" 2>/dev/null)" = 'mvfile' ] && pass '19i the run temp file is a link that reads its content' || bad '19i file link'
    [ -d "$R/mv-keep" ] && [ ! -L "$R/mv-keep" ] && pass '19j the unlisted sibling stays a real directory' || bad '19j sibling stays'
    [ "$(grep -c '^MOVED' "$L19.moved.tsv" 2>/dev/null)" = 3 ] && pass '19k the record has one MOVED line per item' || bad '19k three MOVED'
    want '19l the record names the source and the target' "$(cat "$L19.moved.tsv")" "MOVED${TAB}$RPK${TAB}$C/readings/20260101_010101_1_aaaa.tar.gz"
    out=$(hc --move --target "$C" "$L19" 2>&1); rc=$?
    [ "$rc" = 0 ] && pass '19m a rerun over moved items exits 0' || bad '19m rerun rc=0' "rc=$rc out=$out"
    want '19n the rerun says the item is already a link' "$out" 'already a link'
    [ "$(grep -c '^SKIP' "$L19.moved.tsv" 2>/dev/null)" = 3 ] && pass '19o the rerun records the three as SKIP' || bad '19o three SKIP'
    [ -f "$L19" ] && pass '19p the move list itself is untouched' || bad '19p list untouched'

    # --- 20. a copy that does not verify leaves the original and keeps no target copy --------------
    printf 'mismatch\n' > "$R/mismatch-dir/f"
    L20=$T/list-move-bad.txt
    printf '%s\n' "$R/mismatch-dir" > "$L20"
    out=$(HOST_CLEANUP_LIST_TEST_CORRUPT_COPY=1 bash "$S" --home "$H" --tmp-root "$TR" --move --target "$C" "$L20" 2>&1); rc=$?
    [ "$rc" = 1 ] && pass '20a a copy that does not verify fails the run' || bad '20a mismatch rc=1' "rc=$rc out=$out"
    want '20b it says the copy does not match the source' "$out" 'does not match the source'
    [ -d "$R/mismatch-dir" ] && [ ! -L "$R/mismatch-dir" ] && pass '20c the original is still a real directory' || bad '20c original stays'
    [ ! -e "$C/tmp/mismatch-dir" ] && pass '20d no target copy with the final name is kept' || bad '20d no final copy'
    [ -z "$(find "$C/tmp" -maxdepth 1 -name '.partial-*' -print -quit 2>/dev/null)" ] && pass '20e no partial copy is left behind' || bad '20e no partial'
    want '20f the record says FAIL and why' "$(cat "$L20.moved.tsv")" 'does not match the source'
    printf 'mismatch-pack\n' > "$RPFRESH"
    L20B=$T/list-move-bad-pack.txt
    printf '%s\n' "$RPFRESH" > "$L20B"
    out=$(HOST_CLEANUP_LIST_TEST_CORRUPT_COPY=1 bash "$S" --home "$H" --tmp-root "$TR" --move --target "$C" "$L20B" 2>&1); rc=$?
    if [ "$rc" = 1 ] && [ -f "$RPFRESH" ] && [ ! -L "$RPFRESH" ] && [ ! -e "$C/readings/20260102_010101_1_cccc.tar.gz" ]; then
        pass '20g a pack whose copy does not verify stays in place and no target copy is kept'
    else
        bad '20g pack mismatch' "rc=$rc out=$out"
    fi

    # --- 21. an interrupted move resumes from every step ------------------------------------------
    mkdir -p "$R/int-copy" "$R/int-mv" "$R/int-link"
    printf 'stop after copy\n' > "$R/int-copy/f"
    printf 'stop after mv\n' > "$R/int-mv/f"
    printf 'stop after link\n' > "$R/int-link/f"
    int_stop() {
        local item="$R/$1" hold="$R/.moving-$1" list="$T/list-move-int-$1.txt" out rc
        printf '%s\n' "$item" > "$list"
        out=$(HOST_CLEANUP_LIST_TEST_STOP_AFTER=$2 bash "$S" --home "$H" --tmp-root "$TR" --move --target "$C" "$list" 2>&1); rc=$?
        [ "$rc" = 4 ] && pass "21 $1: the run stops after the $2 step (rc=4)" || bad "21 $1 stop after $2 rc=4" "rc=$rc out=$out"
        case "$2" in
            copy) [ -d "$item" ] && [ ! -L "$item" ] && [ -d "$C/tmp/$1" ] && pass "21 $1: the original and a verified target copy exist" || bad "21 $1 copy state" ;;
            mv) [ ! -e "$item" ] && [ ! -L "$item" ] && [ -d "$hold" ] && [ -d "$C/tmp/$1" ] && pass "21 $1: the original is renamed aside and the target copy exists" || bad "21 $1 mv state" ;;
            link) [ -L "$item" ] && [ -d "$hold" ] && pass "21 $1: the link is in place and the original is still aside" || bad "21 $1 link state" ;;
        esac
        out=$(hc --move --target "$C" "$list" 2>&1); rc=$?
        [ "$rc" = 0 ] && pass "21 $1: a rerun finishes the move" || bad "21 $1 resume rc=0" "rc=$rc out=$out"
        [ -L "$item" ] && [ "$(readlink -- "$item")" = "$C/tmp/$1" ] && pass "21 $1: the link points at the target copy" || bad "21 $1 link target"
        [ ! -e "$hold" ] && [ ! -L "$hold" ] && pass "21 $1: the renamed original is gone" || bad "21 $1 hold gone"
        [ "$(cat "$item/f" 2>/dev/null)" = "$(printf 'stop after %s' "$2")" ] && pass "21 $1: the moved content is intact" || bad "21 $1 content"
        want "21 $1: the record has the MOVED line" "$(cat "$list.moved.tsv" 2>/dev/null)" "MOVED${TAB}$item${TAB}$C/tmp/$1"
    }
    int_stop int-copy copy
    int_stop int-mv mv
    int_stop int-link link

    # --- 22. a directory is identified by its entries, not by its own inode size -------------------
    # Growing a directory's inode with entries that are then removed leaves its size above what a
    # fresh copy of the same entries gets. The source and the copy hold the same manifest.
    sized="$R/sized-dir"
    mkdir -p "$sized"
    printf 'sized\n' > "$sized/f"
    for i in $(seq 1 600); do : > "$sized/.pad-$i"; done
    rm -f "$sized"/.pad-*
    fresh="$T/fresh-sized"
    mkdir -p "$fresh"
    printf 'sized\n' > "$fresh/f"
    if [ "$(stat -c '%s' -- "$sized")" != "$(stat -c '%s' -- "$fresh")" ]; then
        pass '22a the source directory inode size differs from a fresh copy of the same entries'
    else
        bad '22a a fresh copy has a different directory inode size' "sized=$(stat -c '%s' -- "$sized") fresh=$(stat -c '%s' -- "$fresh")"
    fi
    rm -rf -- "$fresh"
    L22=$T/list-move-dir-size.txt
    printf '%s\n' "$sized" > "$L22"
    out=$(hc --move --target "$C" "$L22" 2>&1); rc=$?
    [ "$rc" = 0 ] && pass '22b a directory whose copy gets a different inode size moves (rc=0)' || bad '22b dir size not content rc=0' "rc=$rc out=$out"
    want '22c it reports the moved directory' "$out" "moved  $sized -> $C/tmp/sized-dir"
    [ -L "$sized" ] && [ "$(cat "$sized/f" 2>/dev/null)" = 'sized' ] && pass '22d the link reads the copied content' || bad '22d dir-size link content'
    want '22e the record has the MOVED line' "$(cat "$L22.moved.tsv" 2>/dev/null)" "MOVED${TAB}$sized${TAB}$C/tmp/sized-dir"

    # --- 23. a target name that already holds different content is replaced ------------------------
    mkdir -p "$C/tmp/reuse-dir/old" "$R/reuse-dir"
    printf 'old payload\n' > "$C/tmp/reuse-dir/old/old.txt"
    printf 'new file\n' > "$R/reuse-dir/f"
    L23=$T/list-move-reuse-dir.txt
    printf '%s\n' "$R/reuse-dir" > "$L23"
    out=$(hc --move --target "$C" "$L23" 2>&1); rc=$?
    [ "$rc" = 0 ] && pass '23a a directory whose target name holds another copy moves (rc=0)' || bad '23a dir name reuse rc=0' "rc=$rc out=$out"
    if [ -L "$R/reuse-dir" ] && [ "$(cat "$C/tmp/reuse-dir/f" 2>/dev/null)" = 'new file' ] && [ ! -e "$C/tmp/reuse-dir/old" ]; then
        pass '23b the target now holds the source copy, not the old one'
    else
        bad '23b dir name reuse content'
    fi
    want '23c the record has the MOVED line' "$(cat "$L23.moved.tsv" 2>/dev/null)" "MOVED${TAB}$R/reuse-dir${TAB}$C/tmp/reuse-dir"
    RPK2=$RD/20260103_010101_1_ffff.tar.gz
    printf 'reused pack\n' > "$RPK2"
    printf 'old pack\n' > "$C/readings/$(basename -- "$RPK2")"
    L23B=$T/list-move-reuse-pack.txt
    printf '%s\n' "$RPK2" > "$L23B"
    out=$(hc --move --target "$C" "$L23B" 2>&1); rc=$?
    [ "$rc" = 0 ] && pass '23d a pack whose target name holds another pack moves (rc=0)' || bad '23d pack name reuse rc=0' "rc=$rc out=$out"
    [ -L "$RPK2" ] && [ "$(cat "$C/readings/$(basename -- "$RPK2")" 2>/dev/null)" = 'reused pack' ] && pass '23e the target now holds the source pack bytes' || bad '23e pack name reuse content'
    want '23f the record has the MOVED line' "$(cat "$L23B.moved.tsv" 2>/dev/null)" "MOVED${TAB}$RPK2${TAB}$C/readings/$(basename -- "$RPK2")"

    # --- 24. a directory's files are compared by content hash, not only by size --------------------
    mkdir -p "$R/hash-dir/sub" "$R/hash-dir-other/sub"
    printf 'aaaa' > "$R/hash-dir/sub/f"
    printf 'bbbb' > "$R/hash-dir/g"
    printf 'cccc' > "$R/hash-dir-other/sub/f"
    printf 'dddd' > "$R/hash-dir-other/g"
    if hc_manifest "$R/hash-dir" | awk -F"$TAB" '$1 == "F" { n++; if (length($4) != 64 || $4 !~ /^[0-9a-f]+$/) bad = 1 } END { exit !(n == 2 && !bad) }'; then
        pass '24a every regular file in a directory manifest carries a 64-hex digest'
    else
        bad '24a directory manifest file digests'
    fi
    sig_a=$(hc_signature "$R/hash-dir")
    sig_b=$(hc_signature "$R/hash-dir-other")
    if [ "$sig_a" != "$sig_b" ]; then
        pass '24b two directories with equal names and sizes but different file contents have different signatures'
    else
        bad '24b same-size content change signature' "sig=$sig_a"
    fi
    L24=$T/list-move-hash-dir.txt
    printf '%s\n' "$R/hash-dir" > "$L24"
    out=$(HOST_CLEANUP_LIST_TEST_CORRUPT_SAME_SIZE=1 bash "$S" --home "$H" --tmp-root "$TR" --move --target "$C" "$L24" 2>&1); rc=$?
    [ "$rc" = 1 ] && pass '24c a copy whose same-size file content differs fails the run' || bad '24c same-size mismatch rc=1' "rc=$rc out=$out"
    want '24d it says the copy does not match the source' "$out" 'does not match the source'
    [ -d "$R/hash-dir" ] && [ ! -L "$R/hash-dir" ] && pass '24e the original is still a real directory' || bad '24e original stays'
    [ ! -e "$C/tmp/hash-dir" ] && pass '24f no target copy with the final name is kept' || bad '24f no final copy'

    chmod -R u+w "$T" 2>/dev/null
    rm -rf "$T" 2>/dev/null
    if [ "$fails" -eq 0 ]; then pass 'the run itself ended clean'; else bad 'the run itself ended clean' "fails=$fails"; fi
    printf '\n%d checks, %d failed\n' "$checked" "$fails"
    return "$fails"
}


apply=0
list_flag=0
move=0
candidates=0
target=''
days=3
out=''
list_file=''
home="${HOST_CLEANUP_HOME:-${HOME:-}}"
tmp_root="${HOST_CLEANUP_TMP_ROOT:-/tmp}"
while [ "$#" -gt 0 ]; do
    case "$1" in
        --self-test) shift; [ "$#" -eq 0 ] || hc_usage; hc_selftest; exit $? ;;
        --apply|-apply|-Apply) apply=1; list_flag=0; shift ;;
        --list) apply=0; list_flag=1; shift ;;
        --move) move=1; shift ;;
        --candidates) candidates=1; shift ;;
        --target) [ "$#" -ge 2 ] || hc_usage; target=$2; shift 2 ;;
        --days) [ "$#" -ge 2 ] || hc_usage; days=$2; shift 2 ;;
        --out) [ "$#" -ge 2 ] || hc_usage; out=$2; shift 2 ;;
        --home) [ "$#" -ge 2 ] || hc_usage; home=$2; shift 2 ;;
        --tmp-root) [ "$#" -ge 2 ] || hc_usage; tmp_root=$2; shift 2 ;;
        -h|--help) hc_usage 0 ;;
        --) shift; [ "$#" -eq 1 ] || hc_usage; list_file=$1; shift ;;
        -*) hc_say "[host-cleanup-list] unknown option: $1"; hc_usage ;;
        *) [ -z "$list_file" ] || hc_usage; list_file=$1; shift ;;
    esac
done
case "$days" in ''|*[!0-9]*) hc_usage ;; esac
if [ "$candidates" -eq 1 ]; then
    [ "$apply" -eq 0 ] && [ "$move" -eq 0 ] && [ "$list_flag" -eq 0 ] && [ -z "$target" ] && [ -z "$list_file" ] || hc_usage
else
    [ -z "$out" ] || hc_usage
    [ -n "$list_file" ] || hc_usage
    if [ "$move" -eq 1 ]; then
        [ "$apply" -eq 0 ] || hc_usage
    else
        [ -z "$target" ] || hc_usage
    fi
fi

if [ -z "$home" ]; then
    hc_say '[host-cleanup-list] refused: no home directory; give --home'
    exit 3
fi
if [ ! -d "$home" ]; then
    hc_say "[host-cleanup-list] refused: the home is not a directory: $home"
    exit 3
fi
home_canon=$(readlink -f -- "$home") || { hc_say "[host-cleanup-list] refused: cannot resolve the home: $home"; exit 3; }
if [ ! -d "$tmp_root" ]; then
    hc_say "[host-cleanup-list] refused: the temporary root is not a directory: $tmp_root"
    exit 3
fi
tmp_canon=$(readlink -f -- "$tmp_root") || { hc_say "[host-cleanup-list] refused: cannot resolve the temporary root: $tmp_root"; exit 3; }
run_root="$home_canon/camel-work/.tmp"
if [ ! -d "$run_root" ]; then
    hc_say "[host-cleanup-list] refused: the run temporary root is not a directory: $run_root"
    exit 3
fi
run_root=$(readlink -f -- "$run_root") || { hc_say "[host-cleanup-list] refused: cannot resolve the run temporary root: $run_root"; exit 3; }
readings_root="$home_canon/camel-work/.readings"
if [ -L "$readings_root" ]; then
    hc_say "[host-cleanup-list] refused: the readings root is a symlink: $readings_root"
    exit 3
fi

# --- candidates: print and optionally write, then stop (no list, no move) ---------------------
if [ "$candidates" -eq 1 ]; then
    hc_candidates "$out" "$days"
    exit $?
fi

# --- the move target and the record, judged before any listed item is touched -----------------
if [ "$move" -eq 1 ]; then
    if [ -n "$target" ]; then
        hc_check_target "$target" || exit 3
    fi
fi

# --- the list file ------------------------------------------------------------
if [ -L "$list_file" ]; then
    hc_say "[host-cleanup-list] refused: the list is a symlink: $list_file"
    exit 3
fi
if [ ! -e "$list_file" ]; then
    hc_say "[host-cleanup-list] refused: the list file does not exist: $list_file"
    exit 3
fi
if [ -d "$list_file" ]; then
    hc_say "[host-cleanup-list] refused: the list file is a directory: $list_file"
    exit 3
fi
if [ ! -f "$list_file" ]; then
    hc_say "[host-cleanup-list] refused: the list file is not a regular file: $list_file"
    exit 3
fi
if [ ! -r "$list_file" ]; then
    hc_say "[host-cleanup-list] refused: the list file is not readable: $list_file"
    exit 3
fi
list_abs=$(readlink -f -- "$list_file") || { hc_say "[host-cleanup-list] refused: cannot resolve the list file: $list_file"; exit 3; }

# --- validate the whole list before touching anything -------------------------
declare -A seen=()
paths=()
lineno=0
entries=0
errors=0
while IFS= read -r raw || [ -n "$raw" ]; do
    lineno=$((lineno + 1))
    line=${raw%$'\r'}
    line="${line#"${line%%[![:space:]]*}"}"
    line="${line%"${line##*[![:space:]]}"}"
    [ -n "$line" ] || continue
    case "$line" in "#"*) continue ;; esac
    entries=$((entries + 1))
    p=$line
    reason=''
    case "$p" in
        *"*"*|*"?"*|*"["*|*"]"*) reason='contains a pattern character' ;;
    esac
    if [ -z "$reason" ]; then
        case "$p" in *$'\t'*) reason='contains a tab' ;; esac
    fi
    if [ -z "$reason" ]; then
        case "$p" in /*) ;; *) reason='not an absolute path' ;; esac
    fi
    if [ -z "$reason" ] && [ "$p" = '/' ]; then
        reason='is the filesystem root'
    fi
    if [ -z "$reason" ]; then
        case "$p" in */) reason='is spelled with a trailing slash' ;; esac
    fi
    if [ -z "$reason" ]; then
        case "$p" in *//*) reason='is spelled with an empty component' ;; esac
    fi
    if [ -z "$reason" ]; then
        rest=${p#/}
        old_ifs=$IFS
        IFS='/'
        read -r -a comps <<< "$rest"
        IFS=$old_ifs
        for c in "${comps[@]}"; do
            case "$c" in
                .|..) reason="has a '$c' component"; break ;;
                .readings)
                    if [ "$move" -eq 1 ]; then
                        case "$p" in "$readings_root"/*) : ;; *) reason="names the protected component '.readings'"; break ;; esac
                    else
                        reason="names the protected component '.readings'"; break
                    fi ;;
                .slots|retained|Camel.git) reason="names the protected component '$c'"; break ;;
            esac
        done
    fi
    if [ -z "$reason" ] && [ "$move" -eq 1 ]; then
        # A move list is narrower than a removal list: packed readings and run temporary items only.
        case "$p" in
            "$readings_root"/*)
                if [ "$(dirname -- "$p")" != "$readings_root" ]; then
                    reason='is not a packed reading directly under .readings'
                else
                    case "${p##*/}" in
                        .*|*.keep|*.size) reason='is not a packed reading (a <run>.tar.gz directly under .readings)' ;;
                        *.tar.gz) : ;;
                        *) reason='is not a packed reading (a <run>.tar.gz directly under .readings)' ;;
                    esac
                fi ;;
            "$run_root"/*)
                rel=${p#"$run_root"/}
                case "$rel" in
                    camel-reading-fetch|camel-reading-fetch/*) reason='is the shared fetch scratch, not a run item to move' ;;
                    *.size) reason='is a size record, not a run item to move' ;;
                    */.*|.*) reason='is a hidden housekeeping name, not a run item to move' ;;
                esac ;;
            "$tmp_canon"/*) reason='is under the host temporary root; a move takes only .readings packs and run temporary items' ;;
            *) reason="is outside the move sources (.readings packs and the run temporary root $run_root)" ;;
        esac
    fi
    resume_link=0
    if [ -z "$reason" ] && [ -L "$p" ]; then
        if [ "$move" -eq 1 ] && [ -n "$target" ]; then
            want=$(hc_target_of "$p" 2>/dev/null) || want=''
            if [ -n "$want" ] && [ "$(readlink -- "$p" 2>/dev/null)" = "$want" ]; then
                resume_link=1
            else
                reason='is a symlink that does not point at the move target'
            fi
        else
            reason='is a symlink'
        fi
    fi
    # An interrupted move can have renamed the original to `.moving-<name>` before the symlink was
    # placed: the listed path is then missing and the aside name exists. That is a resumable state,
    # allowed here only for a move with a known target; the move loop finishes it.
    resume_aside=0
    if [ -z "$reason" ] && [ "$move" -eq 1 ] && [ -n "$target" ] && [ "$resume_link" -eq 0 ] && [ ! -e "$p" ] && [ ! -L "$p" ]; then
        hold_candidate="$(dirname -- "$p")/.moving-$(basename -- "$p")"
        if [ -e "$hold_candidate" ] || [ -L "$hold_candidate" ]; then
            resume_aside=1
        fi
    fi
    if [ -z "$reason" ] && [ "$resume_link" -eq 0 ] && [ "$resume_aside" -eq 0 ]; then
        if [ ! -e "$p" ]; then
            reason='does not exist'
        fi
    fi
    if [ -z "$reason" ] && [ "$resume_link" -eq 0 ] && [ "$resume_aside" -eq 0 ]; then
        if [ ! -d "$p" ] && [ ! -f "$p" ]; then reason='is neither a regular file nor a directory'; fi
    fi
    if [ -z "$reason" ] && [ "$resume_link" -eq 0 ] && [ "$resume_aside" -eq 0 ]; then
        canon=$(readlink -f -- "$p" 2>/dev/null) || canon=''
        if [ -z "$canon" ] || [ "$canon" != "$p" ]; then
            reason="is not its real path (it resolves to ${canon:-nothing})"
        fi
    fi
    if [ -z "$reason" ] && [ "$resume_link" -eq 0 ] && [ "$resume_aside" -eq 0 ]; then
        owner=$(stat -c '%u' -- "$p" 2>/dev/null) || owner='?'
        if [ "$owner" != "$(id -u)" ]; then
            reason="is owned by another account (uid $owner)"
        fi
    fi
    if [ -z "$reason" ]; then
        if [ "$move" -eq 1 ]; then
            case "$p" in
                "$run_root"/*|"$readings_root"/*) : ;;
                *) reason="is outside the move sources (.readings packs and the run temporary root $run_root)" ;;
            esac
        else
            case "$p" in
                "$tmp_canon"|"$run_root") reason='is a cleanup root itself' ;;
                "$tmp_canon"/*|"$run_root"/*) : ;;
                *) reason="is outside the cleanup roots ($tmp_canon, $run_root)" ;;
            esac
        fi
    fi
    if [ -z "$reason" ]; then
        if [ -n "${seen[$p]+x}" ]; then reason="duplicates line ${seen[$p]}"; fi
    fi
    if [ -n "$reason" ]; then
        errors=$((errors + 1))
        hc_say "line $lineno: $p: $reason"
    else
        seen[$p]=$lineno
        paths+=("$p")
    fi
done < "$list_abs"

if [ "$entries" -eq 0 ]; then
    hc_say "[host-cleanup-list] refused: the list is empty: $list_abs (no path lines)"
    exit 3
fi
if [ "$errors" -gt 0 ]; then
    hc_say "[host-cleanup-list] refused: $errors of $entries path lines are bad; nothing was removed"
    exit 3
fi

# A move never takes an item together with something inside it: the parent would become a symlink
# before the child is reached, and the child's own path would then be followed into the target.
# Two overlapping lines refuse the whole list, before anything is copied.
if [ "$move" -eq 1 ]; then
    overlap=0
    npaths=${#paths[@]}
    i=0
    while [ "$i" -lt "$npaths" ]; do
        j=$((i + 1))
        while [ "$j" -lt "$npaths" ]; do
            case "${paths[$j]}" in
                "${paths[$i]}"/*)
                    hc_say "[host-cleanup-list] refused: ${paths[$j]} is inside ${paths[$i]}; two moved paths must not overlap"
                    overlap=$((overlap + 1)) ;;
            esac
            j=$((j + 1))
        done
        i=$((i + 1))
    done
    if [ "$overlap" -gt 0 ]; then exit 3; fi
    if [ "$list_flag" -eq 0 ] && [ -z "$target" ]; then
        hc_say '[host-cleanup-list] refused: --move needs --target DIR (or use --list --move to list only)'
        exit 2
    fi
    if [ "$list_flag" -eq 0 ]; then
        hc_move_run 1
    else
        hc_move_run 0
    fi
    exit $?
fi

if [ "$apply" -eq 0 ]; then
    total=0
    for p in "${paths[@]}"; do
        kb=$(hc_kb "$p"); kb=${kb:-0}
        total=$((total + kb))
        hc_out "would remove  $p  ($kb KB)"
    done
    hc_out "[host-cleanup-list] $entries paths, $total KB; nothing removed (list only; --apply removes them)"
    hc_out "record would be: $list_abs.removed.tsv"
    exit 0
fi

record="$list_abs.removed.tsv"
if [ -e "$record" ] || [ -L "$record" ]; then
    hc_say "[host-cleanup-list] refused: the record already exists: $record (a second run would overwrite the evidence)"
    exit 3
fi
if ! : > "$record" 2>/dev/null; then
    hc_say "[host-cleanup-list] refused: cannot write the record: $record"
    exit 3
fi
{
    printf '#host-cleanup-list 1\n'
    printf 'list\t%s\n' "$list_abs"
    printf 'entries\t%s\n' "$entries"
} >> "$record"

removed=0
failed=0
freed=0
for p in "${paths[@]}"; do
    kb=$(hc_kb "$p"); kb=${kb:-0}
    if [ -L "$p" ]; then
        failed=$((failed + 1))
        printf 'FAIL\t%s\t%s\t%s\n' "$p" "$kb" 'became a symlink' >> "$record"
        hc_say "FAIL  $p  (became a symlink)"
        continue
    fi
    if [ ! -e "$p" ]; then
        failed=$((failed + 1))
        printf 'FAIL\t%s\t%s\t%s\n' "$p" "$kb" 'is gone' >> "$record"
        hc_say "FAIL  $p  (is gone)"
        continue
    fi
    rm -rf -- "$p" 2>/dev/null
    if [ ! -e "$p" ] && [ ! -L "$p" ]; then
        removed=$((removed + 1))
        freed=$((freed + kb))
        printf 'REMOVED\t%s\t%s\n' "$p" "$kb" >> "$record"
        hc_out "removed  $p  ($kb KB)"
    else
        failed=$((failed + 1))
        printf 'FAIL\t%s\t%s\t%s\n' "$p" "$kb" 'was not removed' >> "$record"
        hc_say "FAIL  $p  (was not removed)"
    fi
done
hc_out "[host-cleanup-list] removed $removed of $entries, freed $freed KB, failed $failed; record: $record"
if [ "$failed" -gt 0 ]; then exit 1; fi
exit 0
