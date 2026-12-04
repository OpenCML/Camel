#!/usr/bin/env bash
# The two columns of the RQ1 matrix on one machine, one window: std::fvm and std::opt std::fvm.
#
#   fvm-opt-column.sh <camel> <out-dir> [reps]
#
# Row by row over benchmarks/rq1/matrix/programs.tsv, and inside a row the two columns alternate
# rep by rep (plain, opt, plain, opt, ...), so a drift in the machine reaches both columns alike.
#
# The time is the scheduling stage's own row of --time-phases: the time::timed execution segment,
# not the wall clock and not start-up. A row with no expected/<id>-<size>.txt is not a failure of
# the run: it is reported as ran-no-reference and its own output is kept.
set -u
camel=$1
out=$2
reps=${3:-6}
here=$(cd "$(dirname "$0")" && pwd)
matrix=$(cd "$here/../../../benchmarks/rq1/matrix" && pwd)
mkdir -p "$out"

raw="$out/fvm-opt-column.raw.csv"
printf 'program,name,column,size,status,exec_ms,frontend_ms,passes_ms,translate_ms,rep,started_at,load1,output_sha256\n' > "$raw"

load1() { awk '{printf "%.2f", $1}' /proc/loadavg 2>/dev/null || echo NA; }

# The sixteen rows: the twelve of programs.tsv plus the four that commit 61904153c2 registers
# (c3, d1, d2, d3). Sizes are the bench column; d2 takes its own steps.
rows=$(cat <<'EOF'
a1|fib|a1_fib.cml|n=33
a2|binary-trees|../binary-trees/model.cml|max_depth=11
a3|queens|a3_queens.cml|n=10
a4|permute|a4_permute.cml|n=7
b1|mandelbrot|b1_mandelbrot.cml|size=400
b2|nbody|../nbody/model.cml|steps=1800
b3|spectral-norm|../spectral-norm/model.cml|n=160
b4|sieve|b4_sieve.cml|size=2500 rounds=5
c0|markov-chain|../../parallel/cases/markov_chain.cml|states=64 steps=50
c1|monte-carlo|c1_monte_carlo.cml|streams=8 m=4000
c2|mandelbrot-rows|c2_mandelbrot_rows.cml|size=340
c4|pfib|c4_pfib.cml|n=33 cutoff=25
c3|kfold|../../parallel/cases/kfold.cml|n=2000 epochs=100
d1|mlp-2048|../../cc/paper-data/mlp-e-size.cml|n=2048
d2|image-pipeline|../../cc/paper-data/image-pipeline.cml|steps=64
d3|mlp-64|../../cc/paper-data/mlp-e-size.cml|n=64EOF
)

echo "$rows" | while IFS='|' read -r id name file args; do
  [ -z "$id" ] && continue
  prog="$matrix/$file"
  if [ ! -f "$prog" ]; then echo "MISSING $id $prog" >&2; continue; fi
  exp="$matrix/expected/$id-bench.txt"
  rep=1
  while [ "$rep" -le "$reps" ]; do
    for col in plain opt; do
      tp="$out/tp-$id-$col-$rep.json"
      o="$out/out-$id-$col-$rep.txt"
      e="$out/err-$id-$col-$rep.txt"
      started=$(date +%H:%M:%S)
      l1=$(load1)
      argv=("$prog")
      [ "$col" = opt ] && argv+=("std::opt")
      argv+=("std::fvm")
      for a in $args; do argv+=("--arg" "$a"); done
      argv+=("--time-phases=$tp")
      "$camel" "${argv[@]}" >"$o" 2>"$e"
      rc=$?
      front=NA; passes=NA; exec=NA; translate=NA
      if [ -f "$tp" ]; then
        read -r front passes exec translate <<EOF2
$(node "$matrix/phases.mjs" "$tp" 2>/dev/null)
EOF2
      fi
      got=$(tr -d '\r' <"$o")
      status=refused
      if [ $rc -eq 0 ]; then
        if [ -z "$got" ]; then status=empty
        elif [ -f "$exp" ]; then
          want=$(tr -d '\r' <"$exp")
          if [ "$got" = "$want" ]; then status=same; else status=different; fi
        else status=ran-no-reference; fi
      fi
      sha=$(sha256sum "$o" 2>/dev/null | cut -d' ' -f1)
      printf '%s,%s,%s,bench,%s,%s,%s,%s,%s,%s,%s,%s,%s\n' \
        "$id" "$name" "$col" "$status" "$exec" "$front" "$passes" "$translate" "$rep" "$started" "$l1" "$sha" >> "$raw"
      echo "$id $col rep=$rep $status exec=$exec load1=$l1"
      rm -f "$o" "$e" "$tp"
    done
    rep=$((rep + 1))
  done
done
echo "wrote $raw"