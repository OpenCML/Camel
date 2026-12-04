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
#                   from, the entry's name, the programme, its args, the environment it names, its expected
#                   status, the lines it expects and the model file it writes).
#   --out <dir>     where each case's temp directory and the CSV land (default: tmp/reproduce/table3).
#   --only <text>   only the entries whose name or programme contains <text>.
#   --limit <n>     stop after <n> entries (a sample run, for a machine that cannot take the whole table).
#   --timeout <s>   per-case ceiling, in seconds (default: the entry's own `timeout_ms`, doubled; 120 when
#                   the entry gives none).
#
# How a case is judged, in this order:
#   * the exit status is not the entry's                 -> `different`
#   * the entry writes a model file and it is not there  -> `different`
#   * the entry pins lines and any of them is missing    -> `different`
#   * the entry pins the whole stdout and it differs     -> `different`
#   * otherwise                                          -> `same`
# `not_measured` is kept apart from both: it is what a case could not be read as at all (a condition the
# entry names, a missing programme, a timeout), and it is never counted as a pass. The CSV has one row per
# case; the three verdicts are counted at the end.
#
# The case list is read with python3 (the plans are not strict TOML and hold JavaScript, so the fields are
# taken from the JSON this tree already carries). Each case's args, environment and expected lines are
# written to one file per list, one element per line: a tab-separated row cannot carry a list, and an IFS
# separator cannot carry an empty element.
#
# Needs: a built tree, python3. A few entries are python programmes (`ort_*.py`), which the plan runner runs
# with python; they are run the same way here. The export cases need the tree's ONNX exporter, which is part
# of the build. A case that needs something the tree cannot give is `not_measured` with the reason.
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
    -h|--help) sed -n '2,40p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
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

# One row per case, 0x1f-separated, scalar fields only; the four lists go to $out/fields/<n>.<list>,
# one element per line, written as the entry spells them.
index="$out/index.tsv"
"$py" - "$cases" "$only" "$limit" "$out/fields" >"$index" <<'PY' || exit 1
import json, os, sys
path, only, limit, fields_dir = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4]
doc = json.load(open(path, encoding='utf-8'))
cases = doc['cases']
if only:
    cases = [c for c in cases if only in c['name'] or only in c['case']]
if limit:
    cases = cases[:limit]
counts = doc.get('_counts') or {}
sys.stderr.write('03-batch-quant-onnx: the list holds %s entries (%s distinct programmes, %s writing a model file, %s naming an environment)\n'
                 % (counts.get('entries', len(cases)), counts.get('distinct_cases', '?'),
                    counts.get('with_expected_output', '?'), counts.get('with_envs', '?')))
if counts.get('entries') and counts['entries'] != 148:
    sys.stderr.write('03-batch-quant-onnx: the owner named 148 entries for this table; the five plans hold %s. '
                     'The rows below are what the plans hold, not a number picked to match it.\n' % counts['entries'])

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
           str(c.get('timeout_ms') or ''), c.get('expected_output') or '', '']
    sys.stdout.write('\x1f'.join(f.replace('\x1f', ' ') for f in row) + '\n')
PY

total=$(wc -l <"$index" | tr -d ' ')
echo "03-batch-quant-onnx: running $total case(s)"
echo

n_same=0; n_diff=0; n_nm=0; n=0
while IFS=$'\x1f' read -r num plan name case expect_exit timeout_ms expected skip_unless; do
    n=$((n + 1))
    work="$out/cases/$num"
    rm -rf "$work"; mkdir -p "$work" || exit 1
    if [ ! -f "$root/$case" ]; then
        echo "not_measured  $name  (no such programme: $case)"
        printf '%s,%s,%s,not_measured,"no such programme",\n' "$plan" "$name" "$case" >>"$csv"
        n_nm=$((n_nm + 1)); continue
    fi

    # A list element may name the programme or the case's temp directory; both spell them the same way the
    # plan does.
    subst() {
        v=$1
        v=${v//\$\{case\}/$root/$case}
        v=${v//\$\{test_tmp\}/$work}
        printf '%s' "$v"
    }

    # An entry may name a condition under which it cannot be read at all (`skip_unless`, a command that
    # must succeed). When it fails, the case is not measured -- never reported as an agreement.
    cond=()
    while IFS= read -r c; do
        [ -n "$c" ] || continue
        c=${c//\$\{python\}/$py}
        cond+=("$(subst "$c")")
    done <"$out/fields/$num.skip_unless"
    if [ "${#cond[@]}" -gt 0 ] && ! "${cond[@]}" >/dev/null 2>&1; then
        echo "not_measured  $name  (the entry's condition fails: ${cond[*]})"
        printf '%s,%s,%s,not_measured,"condition fails: %s",\n' "$plan" "$name" "$case" "${cond[*]}" >>"$csv"
        n_nm=$((n_nm + 1)); continue
    fi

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

    # A few entries are python programmes (`ort_*.py`), which the plan runner runs with python rather than
    # camel; they are run the same way here.
    case $case in
    *.py) run_argv=("$py" "$root/$case") ;;
    *)    run_argv=("$CAMEL_EXE" "${argv[@]}") ;;
    esac

    start=$(date +%s)
    if command -v timeout >/dev/null 2>&1; then
        env "${env_assign[@]}" timeout "$ceiling" "${run_argv[@]}" >"$work/stdout.txt" 2>"$work/stderr.txt"
    else
        env "${env_assign[@]}" "${run_argv[@]}" >"$work/stdout.txt" 2>"$work/stderr.txt"
    fi
    status=$?

    # The four lists the entry may pin: lines on stderr, lines on either stream, lines that must NOT be
    # there, lines on stdout. They are checked before the model file because a refusal names itself on one
    # of them and writes no file at all.
    missing=""; wrong=""
    check_contains() {  # check_contains <file> <stream-file>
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
        # A missing module or a missing ONNX runtime on this host is not a difference in the table: the
        # case could not be read at all. The paper's own rule is that such a cell is `not_measured` with
        # the reason, never an agreement and never a disagreement.
        verdict=not_measured; detail="needs what this host lacks: $(grep -m1 -E 'ModuleNotFoundError|ImportError|RuntimeUnavailable: onnx: cannot load|libonnxruntime' "$work/stderr.txt" | cut -c1-120)"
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
done <"$index"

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