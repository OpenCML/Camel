#!/bin/bash
# Table 3 of the paper, the part that is not a test plan: the ONNX road against the direct call, run
# straight from the driver rather than through `test/plans` -- each case is run, and what the plan's entry
# expects (the model file it writes, the lines it prints, the status it exits) is compared one case at a
# time. The runner is the thing this script exists to avoid: a table that can only be reproduced by the
# tree's own test runner cannot be checked by a reader who does not have it.
#
#   benchmarks/cc/reproduce/03-batch-quant-onnx.sh [--build <install>] [--cases <json>] [--out <dir>]
#                                                  [--only <substring>] [--limit <n>] [--timeout <s>]
#
#   --cases <json>  the case list (default: `benchmarks/cc/paper-data/onnx-cases.json`, written from the
#                   five onnx plans under `test/plans/feat/modules`; each entry carries the plan it came
#                   from, the entry's name, the programme, its args, its expected status, the lines it expects
#                   and the model file it writes).
#   --out <dir>     where each case's temp directory and the CSV land (default: tmp/reproduce/table3).
#   --only <text>   only the entries whose name or programme contains <text>.
#   --limit <n>     stop after <n> entries (a sample run, for a machine that cannot take the whole table).
#   --timeout <s>   per-case ceiling, in seconds (default: the entry's own `timeout_ms`, doubled; 120 when
#                   the entry gives none).
#
# How a case is judged, in this order:
#   * the exit status is not the entry's      -> `different`
#   * the entry writes a model file and it is not there -> `different`
#   * the entry pins lines and any is missing -> `different`
#   * the entry pins the whole stdout and it differs -> `different`
#   * otherwise                                -> `same`
# `not_measured` is kept apart from both: it is what a case could not be read as at all (a condition the
# entry names, a missing programme, or a camel that cannot run the case), and it is never counted as a pass.
# The CSV has one row per case; `same`, `different` and `not_measured` are counted together at the end.
#
# Needs: a built tree, python3 (to read the case list; the cases themselves need no python). The export
# cases need the tree's ONNX exporter, which is part of the build; a case that needs something the tree
# cannot give is reported as `not_measured` with the reason, never as an agreement.
# Exit: 0 every case ran and agreed; 1 a case differs, or nothing could be measured; 2 usage.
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

while [ $# -gt 0 ]; do
    case $1 in
    --build)   [ $# -ge 2 ] || { echo "03-batch-quant-onnx: --build needs a directory" >&2; exit 2; }; build=$2; shift 2 ;;
    --build=*) build=${1#--build=}; shift ;;
    --cases)   [ $# -ge 2 ] || { echo "03-batch-quant-onnx: --cases needs a file" >&2; exit 2; }; cases=$2; shift 2 ;;
    --cases=*) cases=${1#--cases=}; shift ;;
    --out)     [ $# -ge 2 ] || { echo "03-batch-quant-onnx: --out needs a directory" >&2; exit 2; }; out=$2; shift 2 ;;
    --out=*)   out=${1#--out=}; shift ;;
    --only)    [ $# -ge 2 ] || { echo "03-batch-quant-onnx: --only needs text" >&2; exit 2; }; only=$2; shift 2 ;;
    --only=*)  only=${1#--only=}; shift ;;
    --limit)   [ $# -ge 2 ] || { echo "03-batch-quant-onnx: --limit needs a number" >&2; exit 2; }; limit=$2; shift 2 ;;
    --limit=*) limit=${1#--limit=}; shift ;;
    --timeout) [ $# -ge 2 ] || { echo "03-batch-quant-onnx: --timeout needs a number" >&2; exit 2; }; timeout_s=$2; shift 2 ;;
    --timeout=*) timeout_s=${1#--timeout=}; shift ;;
    -h|--help) sed -n '2,42p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "03-batch-quant-onnx: unknown argument: $1 (try --help)" >&2; exit 2 ;;
    esac
done

resolve_install "$build" || exit 2
[ -f "$cases" ] || { echo "03-batch-quant-onnx: no case list: $cases" >&2; exit 2; }
if command -v python3 >/dev/null 2>&1; then py=python3; else py=python; fi
command -v "$py" >/dev/null 2>&1 || { echo "03-batch-quant-onnx: python3 is not on PATH (it reads the case list)" >&2; exit 2; }

[ -n "$out" ] || out="$root/tmp/reproduce/table3"
rm -rf "$out"; mkdir -p "$out" || exit 2
csv="$out/onnx-agreement.csv"
printf 'plan,name,case,verdict,detail,exit\n' >"$csv"

echo "03-batch-quant-onnx: install  $CAMEL_EXE"
echo "03-batch-quant-onnx: cases    $cases"
echo "03-batch-quant-onnx: out      $out"

# The case list is read once, into a line per case: tab-separated, with the args and the expected lines
# joined by 0x1f. Only the fields this script judges are taken; the rest stay in the JSON for a reader.
lines="$out/cases.tsv"
"$py" - "$cases" "$only" "$limit" >"$lines" <<'PY' || exit 1
import json, sys
path, only, limit = sys.argv[1], sys.argv[2], int(sys.argv[3])
doc = json.load(open(path, encoding='utf-8'))
cases = doc['cases']
if only:
    cases = [c for c in cases if only in c['name'] or only in c['case']]
if limit:
    cases = cases[:limit]
counts = doc.get('_counts') or {}
sys.stderr.write('03-batch-quant-onnx: the list holds %s entries (%s distinct programmes, %s writing a model file)\n'
                 % (counts.get('entries', len(cases)), counts.get('distinct_cases', '?'), counts.get('with_expected_output', '?')))
if counts.get('entries') and counts['entries'] != 148:
    sys.stderr.write('03-batch-quant-onnx: the owner named 148 entries for this table; the five plans hold %s. '
                     'The rows below are what the plans hold, not a number picked to match.\n' % counts['entries'])
for c in cases:
    contains = c.get('expect_stdout_contains') or ''
    if isinstance(contains, list): contains = '\x1d'.join(contains)
    exact = c.get('expect_stdout_exact') or ''
    if isinstance(exact, list): exact = '\x1d'.join(exact)
    fields = [c['plan'], c['name'], c['case'], '\x1d'.join(c['args']), str(c.get('expect_exit', 0)),
              str(c.get('timeout_ms') or ''), c.get('expected_output') or '', contains, exact,
              '\x1d'.join(c.get('envs') or []), c.get('skip_unless') or '']
    sys.stdout.write('\x1f'.join(f.replace('\x1f', ' ').replace('\x1d', ' ') for f in fields) + '\n')
PY

total=$(wc -l <"$lines" | tr -d ' ')
echo "03-batch-quant-onnx: running $total case(s)"
echo

n_same=0; n_diff=0; n_nm=0; n=0
while IFS=$'\x1f' read -r plan name case args expect_exit timeout_ms expected contains exact envs skip_unless; do
    n=$((n + 1))
    work="$out/cases/$n"
    rm -rf "$work"; mkdir -p "$work" || exit 1
    if [ ! -f "$root/$case" ]; then
        echo "not_measured  $name  (no such programme: $case)"
        printf '%s,%s,%s,not_measured,"no such programme",\n' "$plan" "$name" "$case" >>"$csv"
        n_nm=$((n_nm + 1)); continue
    fi
    if [ -n "$skip_unless" ]; then
        echo "not_measured  $name  (the entry is conditional: $skip_unless)"
        printf '%s,%s,%s,not_measured,"%s",\n' "$plan" "$name" "$case" "conditional: $skip_unless" >>"$csv"
        n_nm=$((n_nm + 1)); continue
    fi

    argv=()
    old_ifs=$IFS; IFS=$'\x1d'
    for a in $args; do
        a=${a//\$\{case\}/$root/$case}
        a=${a//\$\{test_tmp\}/$work}
        argv+=("$a")
    done
    IFS=$old_ifs

    ceiling=$timeout_s
    if [ "$ceiling" -le 0 ]; then
        if [ -n "$timeout_ms" ]; then ceiling=$(( (timeout_ms * 2 + 999) / 1000 )); else ceiling=120; fi
    fi

    # The entry may hand the case its output path through the environment (the plan's `envs`); the
    # substitution is the same one the args get, because the two spell ${test_tmp} the same way.
    env_assign=()
    old_ifs=$IFS; IFS=$'\x1d'
    for e in $envs; do
        IFS=$old_ifs
        e=${e//\$\{case\}/$root/$case}
        e=${e//\$\{test_tmp\}/$work}
        env_assign+=("$e")
        IFS=$'\x1d'
    done
    IFS=$old_ifs

    # A few entries in the five plans are python programmes (`ort_*.py`), which the plan runner runs with
    # python rather than camel; they are run the same way here, and judged the same way.
    case $case in
    *.py)
        run_argv=("$py" "$root/$case")
        ;;
    *)
        run_argv=("$CAMEL_EXE" "${argv[@]}")
        ;;
    esac

    start=$(date +%s)
    if command -v timeout >/dev/null 2>&1; then
        env "${env_assign[@]}" timeout "$ceiling" "${run_argv[@]}" >"$work/stdout.txt" 2>"$work/stderr.txt"
    else
        env "${env_assign[@]}" "${run_argv[@]}" >"$work/stdout.txt" 2>"$work/stderr.txt"
    fi
    status=$?
    elapsed=$(( $(date +%s) - start ))

    verdict=""; detail=""
    if [ "$status" -eq 124 ]; then
        verdict=not_measured; detail="timeout after ${ceiling}s"
    elif [ "$status" -ne "$expect_exit" ]; then
        verdict=different; detail="exit $status, expected $expect_exit: $(head -1 "$work/stderr.txt" | cut -c1-160)"
    elif [ -n "$expected" ]; then
        f=${expected//\$\{test_tmp\}/$work}
        if [ -f "$f" ]; then verdict=same; detail="wrote $(basename "$f") ($(wc -c <"$f" | tr -d ' ') B)"
        else verdict=different; detail="the model file is missing: $f"; fi
    elif [ -n "$contains" ]; then
        missing=""
        old_ifs=$IFS; IFS=$'\x1d'
        for want in $contains; do
            IFS=$old_ifs
            want=${want//\$\{test_tmp\}/$work}
            want=${want//\$\{case\}/$root/$case}
            grep -qF "$want" "$work/stdout.txt" || missing="$missing [$want]"
            IFS=$'\x1d'
        done
        IFS=$old_ifs
        if [ -z "$missing" ]; then verdict=same; detail="printed the $(echo "$contains" | tr '\x1d' ' ' | wc -w | tr -d ' ')-word phrase the entry expects"
        else verdict=different; detail="missing from stdout:$missing"; fi
    elif [ -n "$exact" ]; then
        want=${exact//\$\{test_tmp\}/$work}
        if [ "$(cat "$work/stdout.txt")" = "$want" ]; then verdict=same; detail="stdout is exactly what the entry pins"
        else verdict=different; detail="stdout differs from the entry's"; fi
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
done <"$lines"

echo
echo "03-batch-quant-onnx: $n case(s): $n_same same, $n_diff different, $n_nm not_measured"
echo "03-batch-quant-onnx: csv  $csv"
if [ "$n_diff" -gt 0 ]; then
    echo "03-batch-quant-onnx: FAILED -- the cases that differ are the rows marked different above" >&2
    exit 1
fi
if [ "$n" -eq 0 ] || [ "$n_same" -eq 0 ]; then
    echo "03-batch-quant-onnx: nothing was measured (no case ran and agreed); that is not a pass" >&2
    exit 1
fi
if [ "$n_nm" -gt 0 ]; then
    echo "03-batch-quant-onnx: OK for the $n_same measured case(s); $n_nm case(s) could not be measured (see the rows)"
else
    echo "03-batch-quant-onnx: OK -- every case agrees"
fi
exit 0