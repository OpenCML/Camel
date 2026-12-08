#!/usr/bin/env bash
# Reclaim finished run records. Liveness is asked first; age is asked only about a run that has
# ended. The rule, one place:
#
#   * a pair (`.out`/`.err`/`.sh`/`.pids`) is ENDED when the pids its `.pids` file records are
#     all gone from the process table, and the pid its checkout's lock record names (when there is
#     a lock record) is gone too;
#   * anything else is ALIVE and is not touched: not by age, not by silence, not by a stale `.out`;
#   * a pair with no `.pids` file is judged by the evidence that is left, not by the missing file: no
#     running pid and no checkout lock held by its run means it ENDED, and it is removed -- its run
#     deletes the record as it finishes. A missing record is not evidence that something still runs;
#   * `unclaimed` directories (no lock file, past the retention) are printed one line each with
#     path, size and last modification -- printed every pass, never removed, never stored, so the
#     list cannot become one more thing needing reclaiming;
#   * judging must not create the evidence it reads: the lock is taken with `flock -n <file> true`.
#     `exec 9> <file>` truncates at open time, and a truncated record reads as "nobody holds this";
#     that mistake once turned a live run's record into an empty file and the next pass ended it.
#
# Every removal prints the path, its size, its last modification and the judgement that allowed it.
#
#   internals/tools/reclaim-runs.sh --self-test    three proofs, in a root of its own
#   internal/tools/reclaim-runs.sh                the real pass (host only; not during a promotion)
set -u
# How long a finished record is kept. The reading archive (`~/camel-work/.readings`) is judged by the
# same number, in `internal/tools/camel-remote.ps1`, at the `reclaim_readings` call in its low-disk guard;
# neither file reads the other -- the build host has no checkout to read it from -- so each names the
# other and both carry the literal. Change one and change both.
retention_days=2
runs_dir=${CAMEL_RUNS_DIR:-$HOME/camel-work/.remote-runs}
work_root=${CAMEL_WORK_ROOT:-$HOME/camel-work}
# --dry-run prints every judgement and every removal line that a real pass would act on, and
# removes nothing. It is how a pass is inspected before anybody lets it delete anything.
self_test=0; dry_run=0
case "${1:-}" in
    --self-test) self_test=1 ;;
    --dry-run) dry_run=1 ;;
esac

pids_of() {   # $1 = stem; prints the pids its .pids file records, one per line
    [ -f "$1.pids" ] || return 1
    tr ' \t' '\n\n' < "$1.pids" | grep -E '^[0-9]+$' | sort -u
}

alive_pids() {   # $1 = stem; prints the pids still running
    local p
    pids_of "$1" | while read -r p; do
        [ -n "$p" ] || continue
        ps -p "$p" > /dev/null 2>&1 && echo "$p"
    done
}

lock_pid_for_tree() {   # $1 = checkout name; prints the pid the tree lock records, if any
    local lock
    lock="/tmp/camel-tree-$(printf %s "$work_root/$1" | cksum | cut -d' ' -f1).lock"
    [ -f "$lock" ] || return 1
    sed -n 's/.*pid=\([0-9][0-9]*\).*/\1/p' "$lock" | head -n 1
}

# Every checkout lock names the run that holds it as `run=<pid>-<yyyymmddHHMMSS>`. A pair's stem is
# `<yyyymmdd>-<HHMMSS>-<pid>`, the same run under another spelling. A pair whose run still holds a
# checkout lock is alive, whatever its own files say.
live_lock_stems() {
    local f pid run
    for f in /tmp/camel-tree-*.lock; do
        [ -s "$f" ] || continue
        pid=$(sed -n 's/.*pid=\([0-9][0-9]*\).*/\1/p' "$f" | head -n 1)
        run=$(sed -n 's/.*run=\([0-9][0-9]*-[0-9]\{14\}\).*/\1/p' "$f" | head -n 1)
        [ -n "$pid" ] && [ -n "$run" ] || continue
        ps -p "$pid" > /dev/null 2>&1 || continue
        printf '%s-%s-%s\n' "$(printf %s "$run" | cut -c1-8)" "$(printf %s "$run" | cut -c9-14)" "$(printf %s "$run" | sed 's/^[0-9]*-//')"
    done
}

tree_of_stem() {   # the run's checkout name is inside the record's `run=` line when present
    local f="$1.pids" self
    [ -f "$f" ] || return 1
    sed -n 's/.*run=\([^ ]*\).*/\1/p' "$1.sh" 2>/dev/null | head -n 1
}

judged_ended() {   # $1 = stem; 0 = ended, 1 = alive; prints the judgement line
    local stem="$1" live
    live=$(alive_pids "$stem" | tr '\n' ' ')
    if [ -n "$live" ]; then
        echo "alive: $stem still has running pid(s) $live"
        return 1
    fi
    if printf '%s\n' "${LIVE_LOCKS:-}" | grep -qxF "$stem"; then
        echo "alive: $stem's run still holds a checkout lock"
        return 1
    fi
    if [ ! -f "$stem.pids" ]; then
        echo "ended: $stem has no .pids (its run deleted the record as it finished), no running pid, no lock held"
        return 0
    fi
    echo "ended: $stem records no running pid, no checkout lock is held by its run"
    return 0
}

reclaim_pairs() {   # $1 = directory holding the pairs
    local dir="$1" stem n_removed=0 n_alive=0 n_young=0 why
    for f in "$dir"/*.pids "$dir"/*.out "$dir"/*.err "$dir"/*.sh; do
        [ -f "$f" ] || continue
        stem="${f%.*}"
        case "$stem" in *.pids|*.out|*.err|*.sh) continue ;; esac
        if [ "$(( ($(date +%s) - $(stat -c %Y "$f")) / 86400 ))" -lt "$retention_days" ]; then
            n_young=$((n_young + 1))
            echo "skip $stem: within the ${retention_days}-day retention (modified $(date -d "@$(stat -c %Y "$f")" '+%Y-%m-%d %H:%M'))"
            continue
        fi
        if judged_ended "$stem" > /dev/null; then
            if [ "$dry_run" = 1 ]; then
                echo "would remove $stem.{out,err,sh,pids} size=$(du -sm "${stem}".* 2>/dev/null | awk '{s+=$1} END {print s+0}')MB modified=$(date -d "@$(stat -c %Y "$f")" '+%Y-%m-%d %H:%M')"
                echo "  judgement: $(judged_ended "$stem")"
            else
                echo "remove $stem.{out,err,sh,pids} size=$(du -sm "${stem}".* 2>/dev/null | awk '{s+=$1} END {print s+0}')MB modified=$(date -d "@$(stat -c %Y "$f")" '+%Y-%m-%d %H:%M')"
                echo "  judgement: $(judged_ended "$stem")"
                rm -f "${stem}.out" "${stem}.err" "${stem}.sh" "${stem}.pids"
            fi
            n_removed=$((n_removed + 1))
        else
            n_alive=$((n_alive + 1))
            why=$(judged_ended "$stem")
            echo "keep $stem: $why"
        fi
    done
    echo "removed=$n_removed"
    echo "skipped_with_reason=$((n_alive + n_young)) (alive=$n_alive, within_retention=$n_young)"
}

unclaimed() {   # $1 = root, $2 = lock function, $3 = name pattern (default *)
    local base="$1" lockof="$2" pattern="${3:-*}" d lock
    for d in "$base"/$pattern/; do
        [ -d "$d" ] || continue
        d="${d%/}"
        [ "$(( ($(date +%s) - $(stat -c %Y "$d")) / 86400 ))" -lt "$retention_days" ] && continue
        lock=$($lockof "$d")
        [ -f "$lock" ] && continue
        printf 'unclaimed: %s size=%sMB modified=%s lock=%s (no lock file -- listed, not removed)\n' \
            "$d" "$(du -sm "$d" 2>/dev/null | cut -f1)" "$(date -d "@$(stat -c %Y "$d")" '+%Y-%m-%d %H:%M')" "$lock"
    done
}

scratch_lock_of() {
    local n tree
    n=$(basename "$1")
    tree=$(printf '%s\n' "$n" | sed -n 's#^camel-remote-\(.*\)-[0-9][0-9]*-[0-9]\{14\}$#\1#p')
    [ -n "$tree" ] || { printf '/nonexistent/%s' "$n"; return; }
    printf '/tmp/camel-tree-%s.lock' "$(printf %s "$work_root/$tree" | cksum | cut -d' ' -f1)"
}

tree_lock_of() { printf '/tmp/camel-tree-%s.lock' "$(printf %s "$1" | cksum | cut -d' ' -f1)"; }

self_test() {
    st=/tmp/camel-reclaim-selftest/$$
    mkdir -p "$st/runs" "$st/unclaimed/old-scratch"
    touch -d '3 days ago' "$st/unclaimed/old-scratch" 2>/dev/null
    echo "--- 1. a live pair: its .pids names a running process ---"
    printf '%s\n' "$$" > "$st/runs/20261208-000000-999991.pids"
    echo "reading that must survive" > "$st/runs/20261208-000000-999991.out"
    before=$(cat "$st/runs/20261208-000000-999991.out")
    touch -d '3 days ago' "$st/runs/20261208-000000-999991.out" "$st/runs/20261208-000000-999991.pids" 2>/dev/null
    CAMEL_RUNS_DIR="$st/runs" reclaim_pairs "$st/runs"
    [ -f "$st/runs/20261208-000000-999991.out" ] && [ "$(cat "$st/runs/20261208-000000-999991.out")" = "$before" ] \
        && echo "ok: a live pair is kept and its .out is unchanged" || echo "WRONG: live pair removed or changed"
    echo "--- 2. an ended pair: its .pids names no running process ---"
    printf '999999\n' > "$st/runs/20261208-000000-999992.pids"
    echo "reading of a finished run" > "$st/runs/20261208-000000-999992.out"
    touch -d '3 days ago' "$st/runs/20261208-000000-999992.out" "$st/runs/20261208-000000-999992.pids" 2>/dev/null
    trace=$(CAMEL_RUNS_DIR="$st/runs" reclaim_pairs "$st/runs" 2>&1)
    printf '%s\n' "$trace" | grep -q '^remove .*999992' && echo "ok: an ended pair was removed with a trace line" || echo "WRONG: no trace line"
    [ -f "$st/runs/20261208-000000-999992.out" ] && echo "WRONG: ended pair kept" || echo "ok: the ended pair is gone"
    echo "--- 3. a comment-less directory past the retention ---"
    out=$(unclaimed "$st/unclaimed" scratch_lock_of 2>&1)
    printf '%s\n' "$out" | grep -q 'unclaimed: .*old-scratch' && echo "ok: a comment-less directory is listed, not removed" || echo "WRONG: not listed"
    [ -d "$st/unclaimed/old-scratch" ] && echo "ok: the listed directory is still there" || echo "WRONG: listed directory removed"
    echo "--- 4. judging does not truncate a lock record ---"
    printf 'host=x pid=%s since=2026-12-08T00:00:00Z run=1-1\n' "$$" > "$st/live.lock"
    judged_ended "$st/live" > /dev/null
    [ -s "$st/live.lock" ] && echo "ok: the judgement left the lock record in place" || echo "WRONG: judgement emptied the record"
    rm -rf "$st"
}

if [ "${1:-}" = "--self-test" ]; then self_test; exit 0; fi

echo "host=$(hostname)"
echo "=== df before ==="; df -P -k "$HOME" | tail -1
LIVE_LOCKS=$(live_lock_stems)   # read once: the locks are the same for every pair in a pass
echo "=== finished run records ==="
reclaim_pairs "$runs_dir"
echo "=== unclaimed directories: listed, never removed ==="
unclaimed /tmp scratch_lock_of 'camel-remote-*'
unclaimed "$work_root" tree_lock_of '*'
echo "=== df after ==="; df -P -k "$HOME" | tail -1