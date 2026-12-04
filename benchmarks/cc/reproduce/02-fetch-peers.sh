#!/bin/bash
# Item 2 of the reproduction list: fetch the published collections the cross-language rows are timed
# against, and time them -- CPython, Node and handwritten C++ beside the Camel column, one table.
#
#   benchmarks/cc/reproduce/02-fetch-peers.sh [--build <install>] [--refs <dir>] [--reps <n>]
#                                             [--camel-csv <file>] [--python <exe>] [--cxx <exe>]
#                                             [--out <dir>] [--skip-fetch]
#
#   --refs <dir>       where the pinned checkouts live (default: tmp/peers). The fetch is delegated to
#                      `benchmarks/rq1/crosslang/fetch-peers.sh`, which puts AWFY and CLBG at the
#                      revisions `manifest.toml` pins and lays them out where the timing driver looks.
#   --skip-fetch       use what --refs already holds (no network).
#   --camel-csv <file> the matrix's bench-sized cell rows (`benchmarks/rq1/matrix/matrix.sh bench`
#                      writes them; `01-perf-matrix.sh --size bench` runs it). The Camel column of the
#                      table is read from it; without it the ratio column stays empty and the driver
#                      says so.
#   --python/--cxx     the peer toolchains (default: `python3` and `clang++` on PATH).
#   --reps <n>         repetitions per peer (default: 5).
#
# The driver is `benchmarks/cc/paper-data/peer-timing.mjs`; its header says which size, framing, order and
# warm-up the three columns hold. It is the only part of the reproduction that needs the network, and only
# on its first run: with the checkouts mounted, `--skip-fetch` runs offline.
#
# Needs: a built tree, node, python3, clang++ (for the C++ peer), the network on the first run, a quiet
# window (these are wall times). Twenty minutes to half an hour with the default five repetitions.
# Exit: 0 the table was written and every row it planned ran; 1 a row did not run, or the driver failed;
#       2 usage (or a missing tool).
set -u

here=$(cd "$(dirname "$0")" && pwd)
. "$here/_install.sh"
root=$(reproduce_root "$0")

build=""
refs=""
reps=5
camel_csv=""
py=""
cxx=""
out=""
skip_fetch=0

while [ $# -gt 0 ]; do
    case $1 in
    --build)     [ $# -ge 2 ] || { echo "02-fetch-peers: --build needs a directory" >&2; exit 2; }; build=$2; shift 2 ;;
    --build=*)   build=${1#--build=}; shift ;;
    --refs)      [ $# -ge 2 ] || { echo "02-fetch-peers: --refs needs a directory" >&2; exit 2; }; refs=$2; shift 2 ;;
    --refs=*)    refs=${1#--refs=}; shift ;;
    --reps)      [ $# -ge 2 ] || { echo "02-fetch-peers: --reps needs a number" >&2; exit 2; }; reps=$2; shift 2 ;;
    --reps=*)    reps=${1#--reps=}; shift ;;
    --camel-csv) [ $# -ge 2 ] || { echo "02-fetch-peers: --camel-csv needs a file" >&2; exit 2; }; camel_csv=$2; shift 2 ;;
    --camel-csv=*) camel_csv=${1#--camel-csv=}; shift ;;
    --python)    [ $# -ge 2 ] || { echo "02-fetch-peers: --python needs an executable" >&2; exit 2; }; py=$2; shift 2 ;;
    --python=*)  py=${1#--python=}; shift ;;
    --cxx)       [ $# -ge 2 ] || { echo "02-fetch-peers: --cxx needs an executable" >&2; exit 2; }; cxx=$2; shift 2 ;;
    --cxx=*)     cxx=${1#--cxx=}; shift ;;
    --out)       [ $# -ge 2 ] || { echo "02-fetch-peers: --out needs a directory" >&2; exit 2; }; out=$2; shift 2 ;;
    --out=*)     out=${1#--out=}; shift ;;
    --skip-fetch) skip_fetch=1; shift ;;
    -h|--help)   sed -n '2,30p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "02-fetch-peers: unknown argument: $1 (try --help)" >&2; exit 2 ;;
    esac
done

resolve_install "$build" || exit 2
command -v node >/dev/null 2>&1 || { echo "02-fetch-peers: node is not on PATH" >&2; exit 2; }
driver="$root/benchmarks/cc/paper-data/peer-timing.mjs"
fetch="$root/benchmarks/rq1/crosslang/fetch-peers.sh"
[ -f "$driver" ] || { echo "02-fetch-peers: $driver is missing" >&2; exit 2; }
[ -f "$fetch" ] || { echo "02-fetch-peers: $fetch is missing" >&2; exit 2; }

[ -n "$refs" ] || refs="$root/tmp/peers"
[ -n "$out" ] || out="$root/tmp/reproduce/peers"
mkdir -p "$out" || exit 2

echo "02-fetch-peers: install  $CAMEL_EXE"
echo "02-fetch-peers: refs     $refs"
echo "02-fetch-peers: out      $out"

if [ "$skip_fetch" -eq 1 ]; then
    echo "02-fetch-peers: fetching skipped (--skip-fetch): the timing reads what $refs holds"
    if [ ! -d "$refs/benchmarks" ]; then
        echo "02-fetch-peers: $refs/benchmarks is not there; run once without --skip-fetch, or pass --refs" >&2
        exit 2
    fi
else
    echo
    "$fetch" --refs "$refs"
    fetch_status=$?
    if [ "$fetch_status" -ne 0 ]; then
        echo "02-fetch-peers: the fetch exited $fetch_status; the timing is not started" >&2
        exit 1
    fi
fi

echo
timing_args=(--refs "$refs" --out "$out" --reps "$reps")
[ -n "$camel_csv" ] && timing_args+=(--camel-csv "$camel_csv")
[ -n "$py" ] && timing_args+=(--python "$py")
[ -n "$cxx" ] && timing_args+=(--cxx "$cxx")

node "$driver" "${timing_args[@]}" 2>&1 | tee "$out/peer-timing.log"
driver_status=${PIPESTATUS[0]:-0}

echo
echo "02-fetch-peers: the table's rows"
for f in "$out"/*.csv; do
    [ -f "$f" ] || continue
    echo "  $(basename "$f")"
    sed -n '1,20p' "$f" | sed 's/^/    /'
done

if [ "$driver_status" -ne 0 ]; then
    echo "02-fetch-peers: the driver exited $driver_status; its own message is above" >&2
    exit 1
fi
echo "02-fetch-peers: OK"
exit 0