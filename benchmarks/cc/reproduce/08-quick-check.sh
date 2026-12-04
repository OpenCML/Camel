#!/bin/bash
# Item 8 of the reproduction list: one command that checks the tree in about half an hour -- the pieces of
# the reproduction that are cheap enough to run together, each followed by what it should have said.
#
#   benchmarks/cc/reproduce/08-quick-check.sh [--build <install>]
#
# The steps, and what each one settles:
#
#   1  `camel --version` and the install's build-info, if it has one: which build is being read.
#   2  a smoke programme: `fib10_pipeline.cml` must print `Fibonacci(10) = 55`.
#   3  two matrix cells (a1 on fvm, a1 on nvm) at the check size, through `run_cell.sh`: the cell's
#      `status` must be `same`, i.e. the output equals the reference the tree carries.
#   4  the isomorphism check (`07-isomorphism.sh`): every programme it compares must be `IDENTICAL`.
#   5  the node counts (`04-graph-node-counts.sh`): the two shapes are counted and printed.
#
# Each step prints its own output and its own elapsed seconds; the last line is `OK` or `FAILED` with the
# steps that failed and the total. A step that fails does not stop the others: the point of the quick check
# is to say which parts of the tree are wrong, not to stop at the first.
#
# Needs: a built tree, node, python3 (only where a driver needs it). No network. Thirty minutes is the
# ceiling, not the expectation: on a quiet machine this is a few minutes.
# Exit: 0 every step passed; 1 at least one did not; 2 usage.
set -u

here=$(cd "$(dirname "$0")" && pwd)
. "$here/_install.sh"
root=$(reproduce_root "$0")

build=""
while [ $# -gt 0 ]; do
    case $1 in
    --build)   [ $# -ge 2 ] || { echo "08-quick-check: --build needs a directory" >&2; exit 2; }; build=$2; shift 2 ;;
    --build=*) build=${1#--build=}; shift ;;
    -h|--help) sed -n '2,30p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "08-quick-check: unknown argument: $1 (try --help)" >&2; exit 2 ;;
    esac
done

resolve_install "$build" || exit 2
outdir="$root/tmp/reproduce/quick"
mkdir -p "$outdir" || exit 2

failed=""
total_start=$(date +%s)

step() {  # step <name> <command...>
    name=$1; shift
    echo
    echo "== $name"
    start=$(date +%s)
    "$@"
    code=$?
    end=$(date +%s)
    echo "-- $name: exit $code, $((end - start)) s"
    if [ "$code" -ne 0 ]; then failed="$failed $name"; fi
    return 0
}

echo "08-quick-check: install  $CAMEL_EXE"
echo "08-quick-check: tree     $root"
if [ -f "$CAMEL_ROOT/build-info.json" ]; then
    echo "08-quick-check: build    $(tr -d '\n' < "$CAMEL_ROOT/build-info.json" | cut -c1-200)"
fi

step "version" camel_cmd --version

step "smoke fib10" sh -c "\"$CAMEL_EXE\" '$root/test/cases/smoke/core/fib10_pipeline.cml' std::fvm | grep -F 'Fibonacci(10) = 55'"

# Two cells of the matrix, through the driver the table uses, so a failure here is the table's own path.
two_cells() {
    status=0
    for cell in "a1 fvm 0" "a1 nvm 0"; do
        # shellcheck disable=SC2086
        # `bash`, not the file itself: the driver is committed mode 100644 in this tree, so calling it by
        # path is `Permission denied` -- and it is a bash script either way.
        line=$(CAMEL_HOME="$CAMEL_ROOT" CAMEL="$CAMEL_EXE" bash "$root/benchmarks/rq1/matrix/run_cell.sh" $cell check 2>&1 | tail -1)
        echo "  $cell -> $line"
        case $line in
        *",same,"*) ;;
        *) status=1 ;;
        esac
    done
    return $status
}
step "matrix cells (a1 fvm/nvm, check size)" two_cells

step "isomorphism" bash "$here/07-isomorphism.sh" --build "$CAMEL_ROOT" --out "$outdir/isomorphism.log"
step "node counts" bash "$here/04-graph-node-counts.sh" --build "$CAMEL_ROOT" --out "$outdir/graph-node-counts.csv"

total_end=$(date +%s)
echo
echo "08-quick-check: total $((total_end - total_start)) s"
if [ -n "$failed" ]; then
    echo "08-quick-check: FAILED -- steps failed:$failed" >&2
    exit 1
fi
echo "08-quick-check: OK"
exit 0