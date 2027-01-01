#!/usr/bin/env bash
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# host-cleanup-list.sh -- a host cleanup that removes exactly the paths a written list names.
#
# A shell pattern is not a candidate list. A pattern that arrives empty matches every name, and a
# cleanup written as "delete everything under /tmp that is ours and old" took a day's worth of
# scratch trees, snapshots and old promotion copies in one run, before anyone could read what it
# had chosen. So this door takes no pattern at all: the caller writes down the paths, reviews the
# list, and this script judges the whole list before it removes the first path.
#
#   host-cleanup-list.sh LIST             validate and list every path; remove nothing
#   host-cleanup-list.sh --apply LIST     remove the listed paths one at a time; keep the record
#
# Every line of the list is one absolute host path. Blank lines and lines starting with `#` are
# ignored; a list with no path lines is refused. A line is refused -- and with it the whole list,
# nothing removed -- when it
#
#   * is not absolute, contains a pattern character (`*`, `?`, `[`, `]`) or a tab,
#   * is not spelled as its real path: `..`, `.`, `//`, a trailing slash, or a symlink anywhere
#     on the way would all read differently at removal time,
#   * is missing, is a symlink, or is neither a regular file nor a directory,
#   * is owned by another account,
#   * names a protected component (`.slots`, `.readings`, `retained`, `Camel.git`), or
#   * is not strictly under a cleanup root -- the host temporary root (`/tmp`) or the run
#     temporary root (`$HOME/camel-work/.tmp`) -- including being that root itself.
#
# A refusal names the line number. Two lines with the same path are a refusal too.
#
# `--apply` writes `<list>.removed.tsv` beside the list: one line per path as it is removed
# (`REMOVED` or `FAIL`), under a header naming the list. It refuses to run when that record
# already exists, so a second run cannot overwrite the evidence; the list file itself is never
# modified. Keep the list outside the cleanup roots (for example under `~/camel-work/cleanup-lists/`).
#
# Usage:
#   host-cleanup-list.sh [--list] [--home DIR] [--tmp-root DIR] LISTFILE
#   host-cleanup-list.sh --apply  [--home DIR] [--tmp-root DIR] LISTFILE
#   host-cleanup-list.sh --self-test     run this script's own checks on a fake home and temporary root
#
# `--home` and `--tmp-root` name the parents of the two roots (`$HOME` and `/tmp` by default); the
# test harness points them at a fake home and a fake temporary root, so no real path is a candidate.
#
# Exit codes: 0 listed or removed, 1 a removal failed, 2 usage, 3 refused (the list or its record).

set -u
set -f

hc_say() { printf '%s\n' "$*" >&2; }
hc_out() { printf '%s\n' "$*"; }

hc_usage() {
    hc_say 'usage: host-cleanup-list.sh [--list]  [--home DIR] [--tmp-root DIR] LISTFILE'
    hc_say '       host-cleanup-list.sh --apply   [--home DIR] [--tmp-root DIR] LISTFILE'
    hc_say '  (no --apply: validate and list only; --apply removes each listed path and writes LISTFILE.removed.tsv)'
    hc_say '       host-cleanup-list.sh --self-test'
    exit "${1:-2}"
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

    chmod -R u+w "$T" 2>/dev/null
    rm -rf "$T" 2>/dev/null
    if [ "$fails" -eq 0 ]; then pass 'the run itself ended clean'; else bad 'the run itself ended clean' "fails=$fails"; fi
    printf '\n%d checks, %d failed\n' "$checked" "$fails"
    return "$fails"
}


apply=0
list_file=''
home="${HOST_CLEANUP_HOME:-${HOME:-}}"
tmp_root="${HOST_CLEANUP_TMP_ROOT:-/tmp}"
while [ "$#" -gt 0 ]; do
    case "$1" in
        --self-test) shift; [ "$#" -eq 0 ] || hc_usage; hc_selftest; exit $? ;;
        --apply|-apply|-Apply) apply=1; shift ;;
        --list) apply=0; shift ;;
        --home) [ "$#" -ge 2 ] || hc_usage; home=$2; shift 2 ;;
        --tmp-root) [ "$#" -ge 2 ] || hc_usage; tmp_root=$2; shift 2 ;;
        -h|--help) hc_usage 0 ;;
        --) shift; [ "$#" -eq 1 ] || hc_usage; list_file=$1; shift ;;
        -*) hc_say "[host-cleanup-list] unknown option: $1"; hc_usage ;;
        *) [ -z "$list_file" ] || hc_usage; list_file=$1; shift ;;
    esac
done
[ -n "$list_file" ] || hc_usage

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
                .slots|.readings|retained|Camel.git) reason="names the protected component '$c'"; break ;;
            esac
        done
    fi
    if [ -z "$reason" ] && [ -L "$p" ]; then
        reason='is a symlink'
    fi
    if [ -z "$reason" ] && [ ! -e "$p" ]; then
        reason='does not exist'
    fi
    if [ -z "$reason" ]; then
        if [ ! -d "$p" ] && [ ! -f "$p" ]; then reason='is neither a regular file nor a directory'; fi
    fi
    if [ -z "$reason" ]; then
        canon=$(readlink -f -- "$p" 2>/dev/null) || canon=''
        if [ -z "$canon" ] || [ "$canon" != "$p" ]; then
            reason="is not its real path (it resolves to ${canon:-nothing})"
        fi
    fi
    if [ -z "$reason" ]; then
        owner=$(stat -c '%u' -- "$p" 2>/dev/null) || owner='?'
        if [ "$owner" != "$(id -u)" ]; then
            reason="is owned by another account (uid $owner)"
        fi
    fi
    if [ -z "$reason" ]; then
        case "$p" in
            "$tmp_canon"|"$run_root") reason='is a cleanup root itself' ;;
            "$tmp_canon"/*|"$run_root"/*) : ;;
            *) reason="is outside the cleanup roots ($tmp_canon, $run_root)" ;;
        esac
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

hc_kb() {
    local p=$1 b
    if [ -d "$p" ]; then
        du -sk -- "$p" 2>/dev/null | awk '{print $1}'
    else
        b=$(stat -c '%s' -- "$p" 2>/dev/null) || b=0
        printf '%s\n' $(( (b + 1023) / 1024 ))
    fi
}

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
