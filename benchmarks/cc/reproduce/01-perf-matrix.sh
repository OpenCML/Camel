#!/bin/bash
# Table 2 of the paper: the RQ1 performance matrix -- every matrix programme, on every back end, without
# and with `std::opt` -- as one CSV cell per run, and a summary of it.
#
#   benchmarks/cc/reproduce/01-perf-matrix.sh [--build <install>] [--size check|bench]
#                                             [--ids "a1 a3 b1"] [--out <csv>]
#
#   --build <install>  the install to read (default: CAMEL_HOME). Not found -> the script says how to
#                      build one and stops.
#   --size check|bench the size a cell runs at (default: check). `check` is the small size: the whole
#                      grid in minutes, which is what a reader checking the table's shape wants.
#                      `bench` is the size the paper's table 2 quotes; the whole grid then takes tens of
#                      minutes on a quiet machine.
#   --ids "..."        the programme ids to run (default: every row of `programs.tsv`).
#   --out <csv>        where the cell rows go (default: tmp/reproduce/perf-matrix-<size>.csv).
#
# What is printed: the CSV path, the number of cells, a count per `status`, and the median `exec_ms` per
# back end and `opt` -- the shape the table has. It does not decide whether the numbers are the paper's:
# that comparison is the paper's table, and this script exists so the cells can be re-made.
#
# Needs: a built tree, python3 (only when an expected-output file is missing), a quiet window (the matrix
# records no load average; run it when nothing else does).
# Exit: 0 every cell ran (whatever its status); 1 the driver stopped or a cell could not be read; 2 usage.
set -u

here=$(cd "$(dirname "$0")" && pwd)
. "$here/_install.sh"
root=$(reproduce_root "$0")

build=""
size=check
ids=""
out=""

while [ $# -gt 0 ]; do
    case $1 in
    --build) [ $# -ge 2 ] || { echo "01-perf-matrix: --build needs a directory" >&2; exit 2; }; build=$2; shift 2 ;;
    --build=*) build=${1#--build=}; shift ;;
    --size)  [ $# -ge 2 ] || { echo "01-perf-matrix: --size needs check or bench" >&2; exit 2; }; size=$2; shift 2 ;;
    --size=*) size=${1#--size=}; shift ;;
    --ids)   [ $# -ge 2 ] || { echo "01-perf-matrix: --ids needs a list" >&2; exit 2; }; ids=$2; shift 2 ;;
    --ids=*) ids=${1#--ids=}; shift ;;
    --out)   [ $# -ge 2 ] || { echo "01-perf-matrix: --out needs a file" >&2; exit 2; }; out=$2; shift 2 ;;
    --out=*) out=${1#--out=}; shift ;;
    -h|--help) sed -n '2,26p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "01-perf-matrix: unknown argument: $1 (try --help)" >&2; exit 2 ;;
    esac
done

case $size in
check|bench) ;;
*) echo "01-perf-matrix: --size must be check or bench, got: $size" >&2; exit 2 ;;
esac

resolve_install "$build" || exit 2
[ -d "$root/benchmarks/rq1/matrix" ] || { echo "01-perf-matrix: benchmarks/rq1/matrix is missing" >&2; exit 2; }
[ -n "$out" ] || out="$root/tmp/reproduce/perf-matrix-$size.csv"
mkdir -p "$(dirname "$out")" || exit 2

export CAMEL_HOME="$CAMEL_ROOT"
export CAMEL="$CAMEL_EXE"
echo "01-perf-matrix: install  $CAMEL_EXE"
echo "01-perf-matrix: size     $size"
echo "01-perf-matrix: cells    $out"

# The driver prints the cell rows as it makes them, so its own diagnostics stay visible on the way; the
# pipe is a filter, not a silencer (no `set -e`, no `2>/dev/null`).
"$root/benchmarks/rq1/matrix/matrix.sh" "$size" $ids | tee "$out"
driver_status=${PIPESTATUS[0]:-0}

cells=$(($(wc -l < "$out") - 1))
echo
echo "01-perf-matrix: $cells cell(s) written to $out"
if [ "$cells" -le 0 ]; then
    echo "01-perf-matrix: no cell was written; the rows above say why" >&2
    exit 1
fi

echo "01-perf-matrix: cells by status"
tail -n +2 "$out" | awk -F, 'NF >= 5 { n[$5]++ } END { for (k in n) printf "  %-12s %d\n", k, n[k] }' | sort

echo "01-perf-matrix: median exec_ms per backend and opt (cells that printed one)"
tail -n +2 "$out" | awk -F, 'NF >= 6 && $6 ~ /^[0-9.]+$/ {
        key = $2 "/opt=" $3; v[key, ++c[key]] = $6 + 0
    }
    END {
        for (key in c) {
            n = c[key]
            for (i = 1; i <= n; i++) a[i] = v[key, i]
            for (i = 1; i < n; i++) for (j = i + 1; j <= n; j++) if (a[i] > a[j]) { t = a[i]; a[i] = a[j]; a[j] = t }
            med = (n % 2) ? a[(n + 1) / 2] : (a[n / 2] + a[n / 2 + 1]) / 2
            printf "  %-14s %8.3f  (n=%d)\n", key, med, n
        }
    }' | sort

if [ "$driver_status" -ne 0 ]; then
    echo "01-perf-matrix: the driver exited $driver_status; the cell rows above are what it got through" >&2
    exit 1
fi
echo "01-perf-matrix: OK"
exit 0