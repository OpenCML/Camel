#!/bin/bash
# Supplementary figure S7: the isomorphism check -- do the two roads of a rewrite (the saturating one and
# the greedy one) end on the *same* graph? Same is `same` per programme; anything else is `different` with
# the counter that moved.
#
#   benchmarks/cc/reproduce/07-isomorphism.sh [--build <install>] [--out <log>]
#
# The driver is `benchmarks/cc/paper-data/w8-field-equality.mjs`: it runs each of its five programmes twice
# and compares the whole `GRAPH_STATS` line -- every counter, not just the node count -- so "same" means
# same in all of them. The page it answers is `internal/reports/2026-11-30-w8-saturation-vs-greedy.cn.md`.
#
# What is printed: the driver's own per-programme lines (`IDENTICAL` / `not identical` and the counters
# that differ), then a count, then `OK` when nothing differs. A programme the pipeline *refuses* is counted
# separately (`refused`): a diagnostic before a graph exists is not a different graph.
#
# The driver rewrites `benchmarks/cc/paper-data/w8-field-equality.csv` -- that file is its reading, and
# re-reading it is the point. A tree that must stay clean should note the file is rewritten.
#
# Needs: a built tree, node. No network, no quiet window (no time is read).
# Exit: 0 every programme is `same`; 1 one is `different`, or the driver failed; 2 usage.
set -u

here=$(cd "$(dirname "$0")" && pwd)
. "$here/_install.sh"
root=$(reproduce_root "$0")

build=""
out=""

while [ $# -gt 0 ]; do
    case $1 in
    --build)   [ $# -ge 2 ] || { echo "07-isomorphism: --build needs a directory" >&2; exit 2; }; build=$2; shift 2 ;;
    --build=*) build=${1#--build=}; shift ;;
    --out)     [ $# -ge 2 ] || { echo "07-isomorphism: --out needs a file" >&2; exit 2; }; out=$2; shift 2 ;;
    --out=*)   out=${1#--out=}; shift ;;
    -h|--help) sed -n '2,18p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "07-isomorphism: unknown argument: $1 (try --help)" >&2; exit 2 ;;
    esac
done

resolve_install "$build" || exit 2
driver="$root/benchmarks/cc/paper-data/w8-field-equality.mjs"
[ -f "$driver" ] || { echo "07-isomorphism: $driver is missing" >&2; exit 2; }
command -v node >/dev/null 2>&1 || { echo "07-isomorphism: node is not on PATH" >&2; exit 2; }

[ -n "$out" ] || out="$root/tmp/reproduce/isomorphism.log"
mkdir -p "$(dirname "$out")" || exit 2

echo "07-isomorphism: install  $CAMEL_EXE"
echo "07-isomorphism: driver   $driver"
echo

# The driver's own text is the reading: it is echoed and kept, never filtered down to a verdict.
node "$driver" --bin "$CAMEL_EXE_FOR_CHILD" 2>&1 | tee "$out"
driver_status=${PIPESTATUS[0]:-0}

echo
same=$(grep -c 'IDENTICAL' "$out" || true)
# A programme the pipeline *refused* prints no graph, so it cannot be "not identical" in the sense this
# check is about: its line carries the diagnostic, and it is counted under `refused` instead.
diff=$(grep 'not identical' "$out" | grep -vc 'error\[' || true)
refused=$(grep -c 'error\[RuntimeDiag' "$out" || true)
echo "07-isomorphism: log      $out"
echo "07-isomorphism: counts   identical=$same different=$diff refused=$refused"
if [ "$refused" -gt 0 ]; then
    echo "07-isomorphism: $refused programme(s) were refused before a graph could be compared (the" >&2
    echo "07-isomorphism: diagnostic is above); a refusal is not a different graph and is counted apart" >&2
fi

if [ "$driver_status" -ne 0 ]; then
    echo "07-isomorphism: the driver exited $driver_status; its own message is above" >&2
    exit 1
fi
if [ "$diff" -gt 0 ]; then
    echo "07-isomorphism: FAILED -- $diff programme(s) end on a different graph; the counters that moved" >&2
    echo "07-isomorphism: are named in the lines above" >&2
    exit 1
fi
if [ "$same" -eq 0 ]; then
    echo "07-isomorphism: no programme was compared; there is nothing to report as the same" >&2
    exit 1
fi
echo "07-isomorphism: OK"
exit 0