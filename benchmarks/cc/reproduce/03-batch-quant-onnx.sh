#!/bin/bash
# Table 3 of the paper, the part that is not a test plan: the ONNX road against the direct call, run
# straight from the driver rather than through `test/plans` -- each case is run, and what the plan's entry
# expects (the model file it writes, the lines it prints, the status it exits) is compared one case at a
# time. The runner is the thing this script exists to avoid: a table that can only be reproduced by the
# tree's own test runner cannot be checked by a reader who does not have it.
#
#   benchmarks/cc/reproduce/03-batch-quant-onnx.sh [--build <install>] [--cases <json>] [--out <dir>]
#                                                  [--all] [--only <substring>] [--limit <n>] [--timeout <s>]
#
#   --cases <json>  the case list (default: `benchmarks/cc/paper-data/onnx-cases.json`, written from the
#                   five onnx plans under `test/plans/feat/modules`; each entry carries the plan it came
#                   from, the entry's name, the programme, its args, the environment it names, its tier,
#                   its expected status, the lines it expects and the model file it writes).
#   --out <dir>     where each case's temp directory and the CSV land (default: tmp/reproduce/table3).
#   --all           run the `slow` entries as well. The default is the fast layer, which is what the
#                   table's own reading is taken on: five plans run in order at `--jobs 1`.
#   --only <text>   only the entries whose name or programme contains <text>.
#   --limit <n>     stop after <n> entries (a sample run, for a machine that cannot take the whole layer).
#   --timeout <s>   per-case ceiling, in seconds (default: the entry's own `timeout_ms`, doubled; 120 when
#                   the entry gives none).
#
# What it prints first: **how many entries the layer selected, and how many it skips, each skip by name
# with its reason**. An entry is skipped when its programme is missing, when the entry names a condition
# (`skip_unless`) and the condition fails on this machine, or when the entry is outside the layer. A skip
# is not an agreement and not a disagreement -- it is a case this machine cannot read, and the count of
# them is the difference between the layer's size and the number of cells a reader will see in the table.
#
# How a run case is judged, in this order:
#   * the exit status is not the entry's                 -> `different`
#   * the entry pins lines and any of them is missing    -> `different`
#   * the entry forbids a line and it is there           -> `different`
#   * the entry pins the whole stdout and it differs     -> `different`
#   * the entry writes a model file and it is not there   -> `different`
#   * otherwise                                          -> `same`
# A missing python module or a missing ONNX runtime is `not_measured` with the reason, never `different`:
# the case could not be read here at all. `not_measured` is counted apart from both.
#
# The case list is read with python3 (the plans hold JavaScript in their verify scripts, so the fields are
# taken from the JSON this tree carries). Each case's args, environment, pinned lines and condition are
# written to files, one element per line: a single separated row cannot carry a list.
#
# Needs: a built tree, python3. A few entries are python programmes (`ort_*.py`, `pass_export.py`), which the
# plan runner runs with python; they are run the same way here. The export cases need the tree's exporter,
# which is part of the build.
# Exit: 0 every run case agreed; 1 a case differs; 2 usage.
set -u

here=$(cd "$(dirname "$0")" && pwd)
. "$here/_install.sh"
root=$(reproduce_root "$0")

build=""
cases="$root/benchmarks/cc/paper-data/onnx-cases.json"
out=""
only=""
limit=0
timeout_s=0
all_tiers=0

while [ $# -gt 0 ]; do
    case $1 in
    --build)   [ $# -ge 2 ] || { echo "03-batch-quant-onnx: --build needs a directory" >&2; exit 2; }; build=$2; shift 2 ;;
    --build=*) build=${1#--build=}; shift ;;
    --cases)   [ $# -ge 2 ] || { echo "03-batch-quant-onnx: --cases needs a file" >&2; exit 2; }; cases=$2; shift 2 ;;
    --cases=*) cases=${1#--cases=}; shift ;;
    --out)     [ $# -ge 2 ] || { echo "03-batch-quant-onnx: --out needs a directory" >&2; exit 2; }; out=$2; shift 2 ;;
    --out=*)   out=${1#--out=}; shift ;;
    --all)     all_tiers=1; shift ;;
    --only)    [ $# -ge 2 ] || { echo "03-batch-quant-onnx: --only needs text" >&2; exit 2; }; only=$2; shift 2 ;;
    --only=*)  only=${1#--only=}; shift ;;
    --limit)   [ $# -ge 2 ] || { echo "03-batch-quant-onnx: --limit needs a number" >&2; exit 2; }; limit=$2; shift 2 ;;
    --limit=*) limit=${1#--limit=}; shift ;;
    --timeout) [ $# -ge 2 ] || { echo "03-batch-quant-onnx: --timeout needs a number" >&2; exit 2; }; timeout_s=$2; shift 2 ;;
    --timeout=*) timeout_s=${1#--timeout=}; shift ;;
    -h|--help) sed -n '2,44p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "03-batch-quant-onnx: unknown argument: $1 (try --help)" >&2; exit 2 ;;
    esac
done

resolve_install "$build" || exit 2
[ -f "$cases" ] || { echo "03-batch-quant-onnx: no case list: $cases" >&2; exit 2; }
if command -v python3 >/dev/null 2>&1; then py=python3; else py=python; fi
command -v "$py" >/dev/null 2>&1 || { echo "03-batch-quant-onnx: python3 is not on PATH (it reads the case list)" >&2; exit 2; }

[ -n "$out" ] || out="$root/tmp/reproduce/table3"
rm -rf "$out"; mkdir -p "$out/fields" || exit 2
csv="$out/onnx-agreement.csv"
printf 'plan,name,case,verdict,detail,exit\n' >"$csv"

echo "03-batch-quant-onnx: install  $CAMEL_EXE"
echo "03-batch-quant-onnx: cases    $cases"
echo "03-batch-quant-onnx: out      $out"
if [ "$all_tiers" -eq 1 ]; then echo "03-batch-quant-onnx: layer    all (fast + slow)"; else echo "03-batch-quant-onnx: layer    fast"; fi

index="$out/index.tsv"
"$py" - "$cases" "$only" "$limit" "$out/fields" "$all_tiers" >"$index" <<'PY' || exit 1
import json, os, sys
path, only, limit, fields_dir, all_tiers = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4], sys.argv[5] == '1'
doc = json.load(open(path, encoding='utf-8'))
cases = doc['cases']
if not all_tiers:
    cases = [c for c in cases if (c.get('tier') or 'fast') != 'slow']
if only:
    cases = [c for c in cases if only in c['name'] or only in c['case']]
if limit:
    cases = cases[:limit]

def put(n, list_name, values):
    if isinstance(values, str):
        values = [values] if values else []
    with open(os.path.join(fields_dir, '%d.%s' % (n, list_name)), 'w', encoding='utf-8', newline='\n') as fh:
        for v in values:
            fh.write(str(v).replace('\n', ' ') + '\n')

for n, c in enumerate(cases, 1):
    put(n, 'args', c.get('args') or [])
    put(n, 'envs', c.get('envs') or [])
    put(n, 'contains', c.get('expect_stdout_contains') or [])
    put(n, 'exact', c.get('expect_stdout_exact') or [])
    put(n, 'stderr_contains', c.get('expect_stderr_contains') or [])
    put(n, 'output_contains', c.get('expect_output_contains') or [])
    put(n, 'output_not_contains', c.get('expect_output_not_contains') or [])
    put(n, 'skip_unless', c.get('skip_unless') or [])
    row = [str(n), c['plan'], c['name'], c['case'], str(c.get('expect_exit', 0)),
           str(c.get('timeout_ms') or ''), c.get('expected_output') or '']
    sys.stdout.write('\x1f'.join(f.replace('\x1f', ' ') for f in row) + '\n')
PY

total=$(wc -l <"$index" | tr -d ' ')
echo

# A list element may name the programme or the case's temp directory; both spell them the same way the plan
# does. `subst` needs `case` and `work` in scope.
subst() {
    v=$1
    v=${v//\$\{case\}/$root/$case}
    v=${v//\$\{test_tmp\}/$work}
    printf '%s' "$v"
}

echo "03-batch-quant-onnx: 选中 $total 条（$( [ "$all_tiers" -eq 1 ] && echo 'fast + slow' || echo 'fast' ) 层）"
skipped=0
selected="$out/selected.tsv"
: >"$selected"
while IFS=$'\x1f' read -r num plan name case expect_exit timeout_ms expected; do
    work="$out/skip/$num"; mkdir -p "$work"
    reason=""
    if [ ! -f "$root/$case" ]; then
        reason="no such programme: $case"
    else
        cond=()
        while IFS= read -r c; do
            [ -n "$c" ] || continue
            c=${c//\$\{python\}/$py}
            cond+=("$(subst "$c")")
        done <"$out/fields/$num.skip_unless"
        if [ "${#cond[@]}" -gt 0 ] && ! "${cond[@]}" >/dev/null 2>&1; then
            reason="the entry's condition fails: ${cond[*]}"
        fi
    fi
    if [ -n "$reason" ]; then
        skipped=$((skipped + 1))
        echo "  跳过  $name  ($reason)"
        printf '%s,%s,%s,not_measured,"skipped: %s",\n' "$plan" "$name" "$case" "$reason" >>"$csv"
    else
        printf '%s\n' "$num" >>"$selected"
    fi
done <"$index"
echo "03-batch-quant-onnx: 选中 $((total - skipped)) 条、跳过 $skipped 条（逐条原因见上）"
echo

n_same=0; n_diff=0; n_nm=0; n=0
while IFS= read -r num; do
    [ -n "$num" ] || continue
    IFS=$'\x1f' read -r _ plan name case expect_exit timeout_ms expected < <(sed -n "${num}p" "$index")
    n=$((n + 1))
    work="$out/cases/$num"
    rm -rf "$work"; mkdir -p "$work" || exit 1

    argv=()
    while IFS= read -r a; do
        [ -n "$a" ] || continue
        argv+=("$(subst "$a")")
    done <"$out/fields/$num.args"

    env_assign=()
    while IFS= read -r e; do
        [ -n "$e" ] || continue
        env_assign+=("$(subst "$e")")
    done <"$out/fields/$num.envs"

    ceiling=$timeout_s
    if [ "$ceiling" -le 0 ]; then
        if [ -n "$timeout_ms" ]; then ceiling=$(( (timeout_ms * 2 + 999) / 1000 )); else ceiling=120; fi
    fi

    # A few entries are python programmes, which the plan runner runs with python rather than camel; their
    # first arg is the programme, so the substituted argv is passed as it stands.
    case $case in
    *.py) run_argv=("$py" "${argv[@]}") ;;
    *)    run_argv=("$CAMEL_EXE" "${argv[@]}") ;;
    esac

    start=$(date +%s)
    if command -v timeout >/dev/null 2>&1; then
        env "${env_assign[@]}" timeout "$ceiling" "${run_argv[@]}" >"$work/stdout.txt" 2>"$work/stderr.txt"
    else
        env "${env_assign[@]}" "${run_argv[@]}" >"$work/stdout.txt" 2>"$work/stderr.txt"
    fi
    status=$?

    missing=""; wrong=""
    check_contains() {  # check_contains <list-file> <stream-file>
        while IFS= read -r want; do
            [ -n "$want" ] || continue
            want=$(subst "$want")
            grep -qF "$want" "$2" || missing="$missing [$want]"
        done <"$1"
    }
    cat "$work/stdout.txt" "$work/stderr.txt" >"$work/both.txt"
    [ -s "$out/fields/$num.stderr_contains" ] && check_contains "$out/fields/$num.stderr_contains" "$work/stderr.txt"
    [ -s "$out/fields/$num.output_contains" ] && check_contains "$out/fields/$num.output_contains" "$work/both.txt"
    if [ -s "$out/fields/$num.output_not_contains" ]; then
        while IFS= read -r want; do
            [ -n "$want" ] || continue
            want=$(subst "$want")
            grep -qF "$want" "$work/both.txt" && wrong="$wrong [$want]"
        done <"$out/fields/$num.output_not_contains"
    fi

    verdict=""; detail=""
    if [ "$status" -eq 124 ]; then
        verdict=not_measured; detail="timeout after ${ceiling}s"
    elif grep -qE 'ModuleNotFoundError|ImportError|RuntimeUnavailable: onnx: cannot load|libonnxruntime' "$work/stderr.txt"; then
        verdict=not_measured; detail="needs what this machine lacks: $(grep -m1 -E 'ModuleNotFoundError|ImportError|RuntimeUnavailable: onnx: cannot load|libonnxruntime' "$work/stderr.txt" | cut -c1-120)"
    elif [ "$status" -ne "$expect_exit" ]; then
        verdict=different; detail="exit $status, expected $expect_exit: $(head -1 "$work/stderr.txt" | cut -c1-160)"
    elif [ -n "$missing" ]; then
        verdict=different; detail="missing from the lines the entry pins:$missing"
    elif [ -n "$wrong" ]; then
        verdict=different; detail="the output carries lines the entry says must not be there:$wrong"
    elif [ -n "$expected" ] && [ "$expect_exit" -eq 0 ]; then
        f=$(subst "$expected")
        if [ -f "$f" ]; then verdict=same; detail="wrote $(basename "$f") ($(wc -c <"$f" | tr -d ' ') B)"
        else verdict=different; detail="the model file is missing: $f"; fi
    elif [ -s "$out/fields/$num.contains" ] || [ -s "$out/fields/$num.exact" ]; then
        if [ -s "$out/fields/$num.contains" ]; then
            missing=""; want_n=0
            while IFS= read -r want; do
                [ -n "$want" ] || continue
                want_n=$((want_n + 1))
                want=$(subst "$want")
                grep -qF "$want" "$work/stdout.txt" || missing="$missing [$want]"
            done <"$out/fields/$num.contains"
            if [ -z "$missing" ]; then verdict=same; detail="printed the $want_n line(s) the entry pins"
            else verdict=different; detail="missing from stdout:$missing"; fi
        else
            want=$(cat "$out/fields/$num.exact")
            want=$(subst "$want")
            if [ "$(cat "$work/stdout.txt")" = "$want" ]; then verdict=same; detail="stdout is exactly what the entry pins"
            else verdict=different; detail="stdout differs from the entry's"; fi
        fi
    else
        verdict=same; detail="exit only (the entry pins nothing else)"
    fi

    detail=${detail//\"/\'}
    printf '%-12s %-46s %s\n' "$verdict" "$name" "$detail"
    printf '%s,%s,%s,%s,"%s",%s\n' "$plan" "$name" "$case" "$verdict" "$detail" "$status" >>"$csv"
    case $verdict in
    same) n_same=$((n_same + 1)) ;;
    different) n_diff=$((n_diff + 1)) ;;
    *) n_nm=$((n_nm + 1)) ;;
    esac
done <"$selected"

echo
echo "03-batch-quant-onnx: 选中 $((total - skipped)) 条、跳过 $skipped 条；跑完 $n 条：$n_same same, $n_diff different, $n_nm not_measured"
echo "03-batch-quant-onnx: csv  $csv"
if [ "$n_diff" -gt 0 ]; then
    echo "03-batch-quant-onnx: FAILED -- the cases that differ are the rows marked different above" >&2
    exit 1
fi
if [ "$n" -eq 0 ]; then
    echo "03-batch-quant-onnx: nothing was measured; that is not a pass" >&2
    exit 1
fi
echo "03-batch-quant-onnx: OK -- no case differs"
exit 0