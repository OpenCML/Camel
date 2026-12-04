#!/bin/bash
# Figure 3 of the paper: the node counts of a programme's graph as the pass builds it, and as it is after
# the optimizer -- read from `std::stats`, which prints `GRAPH_STATS {json}` for the graph it is handed and
# passes it on.
#
#   benchmarks/cc/reproduce/04-graph-node-counts.sh [--build <install>] [--program <cml>]
#                                                   [--passes "<words>"] [--out <csv>] [--expect <json>]
#
#   --program <cml>   the programme to count (default:
#                      `benchmarks/cc/paper-data/training-residual-chain.cml`).
#   --passes "..."    the pipeline whose graph is counted. Two shapes are read by default, and each is one
#                      row: `std::macro` (what the pass builds) and `std::macro std::opt` (after the
#                      optimizer). Pass your own words to read one shape instead.
#   --expect <json>   a JSON of the counts the page quotes, keyed by the row's `shape` column; the script
#                      then prints `same`/`different` per row and exits 1 when any differs. Without it the
#                      counts are printed and nothing is claimed about the page.
#
# What a row is: the `graphs`, `nodes`, `edges`, `opers`, `direct_calls`, `indirect_calls` and `closures`
# counters of the `GRAPH_STATS` line, for one shape. `nodes` is the figure's number; the rest travel with
# it because a node count that moved while `graphs` did not is a different story than one that moved with
# it.
#
# Needs: a built tree, a quiet-free window (no timing is read), python3 only to compare with `--expect`.
# Exit: 0 the shapes were counted (and matched `--expect`, when given); 1 a shape was refused or its line
# could not be read, or a count differs from `--expect`; 2 usage.
#
# What the second row counts: the graphs that are left after `std::opt`. The optimized shape keeps three graphs
# -- `__root__` and the two `*_backward` ones (`split_of_jvp_of_loss__first_with_as_param_backward`,
# `split_of_jvp_of_mlp_backward`) -- 3 graphs / 139 nodes; the forward graphs are gone, fused into the
# backward ones, so the row is "the backward graphs that remain", not a forward/backward pair. The names are
# from `std::gir`/`GRAPH_STATS` output on this tree, not guessed.
#
# `benchmarks/cc/paper-data/macro-gradient-graph.mjs` is **not** a reproduction entry for this figure: it
# groups a shape's graphs by name suffix (`*_forward` / `*_backward`) and stops when one suffix has none,
# and after `std::opt` only the `*_backward` graphs survive -- so its `_forward` row has no graph to group and
# it exits 3. It is not called from here; the counters this script reads are the ones `std::stats` prints for
# the whole shape, which is the count that is not in doubt.
set -u

here=$(cd "$(dirname "$0")" && pwd)
. "$here/_install.sh"
root=$(reproduce_root "$0")

build=""
program="$root/benchmarks/cc/paper-data/training-residual-chain.cml"
passes=""
out=""
expect=""

while [ $# -gt 0 ]; do
    case $1 in
    --build)   [ $# -ge 2 ] || { echo "04-graph-node-counts: --build needs a directory" >&2; exit 2; }; build=$2; shift 2 ;;
    --build=*) build=${1#--build=}; shift ;;
    --program) [ $# -ge 2 ] || { echo "04-graph-node-counts: --program needs a file" >&2; exit 2; }; program=$2; shift 2 ;;
    --program=*) program=${1#--program=}; shift ;;
    --passes)  [ $# -ge 2 ] || { echo "04-graph-node-counts: --passes needs words" >&2; exit 2; }; passes=$2; shift 2 ;;
    --passes=*) passes=${1#--passes=}; shift ;;
    --out)     [ $# -ge 2 ] || { echo "04-graph-node-counts: --out needs a file" >&2; exit 2; }; out=$2; shift 2 ;;
    --out=*)   out=${1#--out=}; shift ;;
    --expect)  [ $# -ge 2 ] || { echo "04-graph-node-counts: --expect needs a json file" >&2; exit 2; }; expect=$2; shift 2 ;;
    --expect=*) expect=${1#--expect=}; shift ;;
    -h|--help) sed -n '2,30p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "04-graph-node-counts: unknown argument: $1 (try --help)" >&2; exit 2 ;;
    esac
done

resolve_install "$build" || exit 2
[ -f "$program" ] || { echo "04-graph-node-counts: no such programme: $program" >&2; exit 2; }

[ -n "$out" ] || out="$root/tmp/reproduce/graph-node-counts.csv"
mkdir -p "$(dirname "$out")" || exit 2

if [ -n "$passes" ]; then
    shapes=$passes
else
    shapes="std::macro|std::macro std::opt"
fi

echo "04-graph-node-counts: install  $CAMEL_EXE"
echo "04-graph-node-counts: program  $program"
echo "shape,graphs,nodes,edges,opers,direct_calls,indirect_calls,closures" >"$out"
status=0

# `|` separates the shapes above; each shape becomes one run. The diagnostic of a refusal is kept: it is
# the reason a count is missing, and a missing count is a finding, not a zero.
old_ifs=$IFS
IFS='|'
for shape in $shapes; do
    IFS=$old_ifs
    echo
    echo "04-graph-node-counts: shape: ${shape:-<none>}"
    line=$(camel_cmd "$program" $shape std::stats std::nop 2>"${out%.csv}.${shape// /_}.err.txt" | grep -o 'GRAPH_STATS {.*}' | head -1)
    if [ -z "$line" ]; then
        echo "04-graph-node-counts: no GRAPH_STATS for '${shape}'; its stderr is above" >&2
        sed -n '1,8p' "${out%.csv}.${shape// /_}.err.txt" >&2
        echo "${shape:-<none>},,,,,,," >>"$out"
        status=1
        IFS='|'
        continue
    fi
    json=${line#GRAPH_STATS }
    fields=$(printf '%s' "$json" | tr -d '{}"' | awk -F, '{
        for (i = 1; i <= NF; i++) { split($i, kv, ":"); v[kv[1]] = kv[2] }
        printf "%s,%s,%s,%s,%s,%s,%s", v["graphs"], v["nodes"], v["edges"], v["opers"], v["direct_calls"], v["indirect_calls"], v["closures"]
    }')
    echo "  graphs/nodes/edges/opers/calls: $(printf '%s' "$json" | tr -d '"' | cut -c1-120)"
    if [ -n "$shape" ]; then printf '%s,%s\n' "$shape" "$fields" >>"$out"; else printf '%s\n' "$fields" >>"$out"; fi
    IFS='|'
done
IFS=$old_ifs

echo
echo "04-graph-node-counts: rows ($out)"
cat "$out"

if [ -z "$expect" ]; then
    echo "04-graph-node-counts: counts printed; pass --expect <json> to compare them with a page"
    [ "$status" -eq 0 ] && { echo "04-graph-node-counts: OK"; exit 0; }
    exit 1
fi

[ -f "$expect" ] || { echo "04-graph-node-counts: no such file: $expect" >&2; exit 2; }
if command -v python3 >/dev/null 2>&1; then py=python3; else py=python; fi
"$py" - "$out" "$expect" <<'PY'
import csv, json, sys
rows, want = list(csv.DictReader(open(sys.argv[1]))), json.load(open(sys.argv[2]))
bad = 0
for row in rows:
    key = row.get('shape') or ''
    if key not in want:
        print(f"  {key}: not in {sys.argv[2]} (nothing to compare)"); continue
    same = str(want[key]) == str(row.get('nodes'))
    print(f"  {key}: nodes got {row.get('nodes')}, page {want[key]} -> {'same' if same else 'different'}")
    bad += 0 if same else 1
print(f"04-graph-node-counts: {'same' if bad == 0 else str(bad) + ' different'}")
sys.exit(0 if bad == 0 else 1)
PY
exit $?