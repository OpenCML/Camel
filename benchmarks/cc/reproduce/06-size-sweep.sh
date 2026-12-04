#!/bin/bash
# Figure 7 of the paper: the whole-run time of one matrix programme over a size sweep, on four back ends --
# one CSV row per run, so each leg of the figure is the rows of one `--sizes` range.
#
#   benchmarks/cc/reproduce/06-size-sweep.sh [--build <install>] [--id <programme>] [--sizes <a..b>]
#                                            [--backends <list>] [--opt 0|1] [--reps <n>] [--out <csv>]
#
#   --id <programme>   the matrix programme id (default: b1; the ids are the first column of
#                      `benchmarks/rq1/matrix/programs.tsv`).
#   --sizes <a..b>     the size range (default: 50..12800). The figure's legs are three invocations of
#                      this script with the three ranges its page names; one invocation is one leg.
#   --backends <list>  comma-separated back ends (default: nvm,fvm,jit,cpp).
#   --opt 0|1          without or with `std::opt` in front (default: 1).
#   --reps <n>         repetitions per size (default: 3).
#   --out <csv>        where the rows go (default: tmp/reproduce/size-sweep-<id>-<sizes>.csv).
#
# A row is the process's whole wall time (start-up, compilation and execution), which is what the
# runtime-cost table's size column reads. The driver is `benchmarks/cc/paper-data/size-sweep.mjs`.
#
# Needs: a built tree, node, a quiet window (these are wall times; a load average is not recorded here, so
# run it when nothing else does, and read the ratios within one table only).
# Exit: 0 the sweep ran; 1 the driver failed or wrote no row; 2 usage.
set -u

here=$(cd "$(dirname "$0")" && pwd)
. "$here/_install.sh"
root=$(reproduce_root "$0")

build=""
id=b1
sizes=50..12800
backends=nvm,fvm,jit,cpp
opt=1
reps=3
out=""

while [ $# -gt 0 ]; do
    case $1 in
    --build)   [ $# -ge 2 ] || { echo "06-size-sweep: --build needs a directory" >&2; exit 2; }; build=$2; shift 2 ;;
    --build=*) build=${1#--build=}; shift ;;
    --id)      [ $# -ge 2 ] || { echo "06-size-sweep: --id needs a programme id" >&2; exit 2; }; id=$2; shift 2 ;;
    --id=*)    id=${1#--id=}; shift ;;
    --sizes)   [ $# -ge 2 ] || { echo "06-size-sweep: --sizes needs a range" >&2; exit 2; }; sizes=$2; shift 2 ;;
    --sizes=*) sizes=${1#--sizes=}; shift ;;
    --backends) [ $# -ge 2 ] || { echo "06-size-sweep: --backends needs a list" >&2; exit 2; }; backends=$2; shift 2 ;;
    --backends=*) backends=${1#--backends=}; shift ;;
    --opt)     [ $# -ge 2 ] || { echo "06-size-sweep: --opt needs 0 or 1" >&2; exit 2; }; opt=$2; shift 2 ;;
    --opt=*)   opt=${1#--opt=}; shift ;;
    --reps)    [ $# -ge 2 ] || { echo "06-size-sweep: --reps needs a number" >&2; exit 2; }; reps=$2; shift 2 ;;
    --reps=*)  reps=${1#--reps=}; shift ;;
    --out)     [ $# -ge 2 ] || { echo "06-size-sweep: --out needs a file" >&2; exit 2; }; out=$2; shift 2 ;;
    --out=*)   out=${1#--out=}; shift ;;
    -h|--help) sed -n '2,24p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "06-size-sweep: unknown argument: $1 (try --help)" >&2; exit 2 ;;
    esac
done

resolve_install "$build" || exit 2
driver="$root/benchmarks/cc/paper-data/size-sweep.mjs"
[ -f "$driver" ] || { echo "06-size-sweep: $driver is missing" >&2; exit 2; }
command -v node >/dev/null 2>&1 || { echo "06-size-sweep: node is not on PATH" >&2; exit 2; }

[ -n "$out" ] || out="$root/tmp/reproduce/size-sweep-$id-$sizes.csv"
mkdir -p "$(dirname "$out")" || exit 2

echo "06-size-sweep: install   $CAMEL_EXE"
echo "06-size-sweep: programme $id   sizes $sizes   backends $backends   opt $opt   reps $reps"

node "$driver" --id "$id" --sizes "$sizes" --backends "$backends" --opt "$opt" --reps "$reps" \
    --out "$out" --camel "$CAMEL_EXE_FOR_CHILD"
driver_status=$?

if [ ! -s "$out" ]; then
    echo "06-size-sweep: the driver wrote no row (exit $driver_status); its own message is above" >&2
    exit 1
fi

echo
echo "06-size-sweep: rows ($out)"
cat "$out"
rows=$(tail -n +2 "$out" | grep -vc '^#' || true)
echo "06-size-sweep: $rows run(s) written"
if [ "$driver_status" -ne 0 ]; then
    echo "06-size-sweep: the driver exited $driver_status; the rows above are what it got through" >&2
    exit 1
fi
echo "06-size-sweep: OK (one leg; run it once per range the figure's page names)"
exit 0