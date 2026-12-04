#!/usr/bin/env bash
# A1/B1/C2: correctness and timing of `std::opt`, one pass over both.
# Install: F_0800's Release install (the one the matrix cells use).
# exec = the scheduling stage's own row of the --time-phases timeline (in-process execution), never
# the process wall clock.
set -u
INST=/home/zjwei/camel-work/f0800/out/install-Release-f555a
MX=/home/zjwei/camel-work/f0800/benchmarks/rq1/matrix
export CAMEL_HOME=$INST
CAMEL=$INST/bin/camel
OUT=/tmp/abc-opt-correctness
rm -rf "$OUT"; mkdir -p "$OUT"
PY=$(command -v python3 || echo /home/zjwei/camel-eval/venv-bench/bin/python3)

echo "META install $INST"
echo "META revision $(cat "$INST/footprint" 2>/dev/null | head -1)"
echo "META load $(cut -d' ' -f1-3 /proc/loadavg) nproc $(nproc)"
echo "META kernel $(uname -r)"
echo "META camel $($CAMEL --version 2>&1 | head -2 | tr '\n' ' ')"
echo "META python $PY"

exec_ms() {  # $1 = phases json ; prints the scheduling pass row in ms
    "$PY" - "$1" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
rows = [p for p in d['phases'] if p['depth'] == 0]
sched = [p for p in rows if p['name'] == 'pass' and p['detail'] in ('std::fvm', 'std::nvm', 'std::jit', 'std::prl')]
print('%.4f' % (sched[0]['wall_ns'] / 1e6) if sched else 'NA')
PY
}
passes_ms() {
    "$PY" - "$1" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
rows = [p for p in d['phases'] if p['depth'] == 0 and p['name'] == 'pass']
sched = [p for p in rows if p['detail'] in ('std::fvm', 'std::nvm', 'std::jit', 'std::prl')]
print('%.4f' % (sum(p['wall_ns'] for p in rows if p not in sched) / 1e6))
PY
}
total_ms() {
    "$PY" - "$1" <<'PY'
import json, sys
print('%.4f' % (json.load(open(sys.argv[1]))['total_ns'] / 1e6))
PY
}
phase_keys() {
    "$PY" - "$1" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
print(len(d['phases']))
PY
}

now() { date +%s%N; }

# one cell: run_cell <id> <file> <label> <size> <args...>
run_variant() {
    id=$1; file=$2; variant=$3; size=$4; shift 4
    args=""
    for a in "$@"; do args="$args --arg $a"; done
    passes=""
    [ "$variant" = opt ] && passes="std::opt"
    tag="$id-$variant-$size"
    # 1. output (no stats, no timeline noise)
    # shellcheck disable=SC2086
    timeout 300 "$CAMEL" "$file" $passes std::fvm $args > "$OUT/$tag.out" 2> "$OUT/$tag.err"
    echo "RUN $tag output rc=$? bytes=$(wc -c < "$OUT/$tag.out")"
    # 2. graph counts after the pipeline
    # shellcheck disable=SC2086
    timeout 300 "$CAMEL" "$file" $passes std::stats std::fvm $args > "$OUT/$tag.stats.out" 2> "$OUT/$tag.stats.err"
    grep -o 'GRAPH_STATS .*' "$OUT/$tag.stats.out" | head -1 > "$OUT/$tag.stats"
    echo "STATS $tag $(cat "$OUT/$tag.stats")"
    # 3. timed repetitions on the run that is the cell
    for r in 1 2 3 4 5; do
        w0=$(now)
        # shellcheck disable=SC2086
        timeout 300 "$CAMEL" "$file" $passes std::fvm --time-phases="$OUT/$tag-$r.json" $args > /dev/null 2> "$OUT/$tag-$r.err"
        rc=$?
        w1=$(now)
        if [ $rc -ne 0 ]; then echo "REP $tag $r rc=$rc"; continue; fi
        e=$(exec_ms "$OUT/$tag-$r.json"); p=$(passes_ms "$OUT/$tag-$r.json"); t=$(total_ms "$OUT/$tag-$r.json"); k=$(phase_keys "$OUT/$tag-$r.json")
        wall=$(( (w1 - w0) / 1000000 ))
        echo "REP $tag $r exec_ms=$e passes_ms=$p total_ms=$t wall_ms=$wall phases=$k"
    done
}

echo "=== a1 (fib): check n=20, bench n=33"
run_variant a1 "$MX/a1_fib.cml" plain check n=20
run_variant a1 "$MX/a1_fib.cml" opt   check n=20
run_variant a1 "$MX/a1_fib.cml" plain bench n=33
run_variant a1 "$MX/a1_fib.cml" opt   bench n=33
echo "=== b1 (mandelbrot): check size=500, bench size=400"
run_variant b1 "$MX/b1_mandelbrot.cml" plain check size=500
run_variant b1 "$MX/b1_mandelbrot.cml" opt   check size=500
run_variant b1 "$MX/b1_mandelbrot.cml" plain bench size=400
run_variant b1 "$MX/b1_mandelbrot.cml" opt   bench size=400
echo "=== c2 (mandelbrot rows): check size=500, bench size=340"
run_variant c2 "$MX/c2_mandelbrot_rows.cml" plain check size=500
run_variant c2 "$MX/c2_mandelbrot_rows.cml" opt   check size=500
run_variant c2 "$MX/c2_mandelbrot_rows.cml" plain bench size=340
run_variant c2 "$MX/c2_mandelbrot_rows.cml" opt   bench size=340

echo "=== diffs plain vs opt (stdout, byte and line)"
for id in a1 b1 c2; do
  for size in check bench; do
    a="$OUT/$id-plain-$size.out"; b="$OUT/$id-opt-$size.out"
    if cmp -s "$a" "$b"; then echo "DIFF $id $size identical ($(wc -c < "$a") bytes, $(wc -l < "$a") lines)"; else
      echo "DIFF $id $size DIFFERENT"; diff -u "$a" "$b" | head -20; fi
  done
done
echo "=== outputs (plain / opt), first 3 lines each"
for id in a1 b1 c2; do
  for size in check bench; do
    echo "OUT $id $size plain: $(head -3 "$OUT/$id-plain-$size.out" | tr '\n' '|')"
    echo "OUT $id $size opt:   $(head -3 "$OUT/$id-opt-$size.out" | tr '\n' '|')"
  done
done
echo "=== references"
for pair in "a1 check n=20" "a1 bench n=33" "b1 check size=500" "b1 bench size=400" "c2 check size=500" "c2 bench size=340"; do
  set -- $pair; id=$1; size=$2; shift 2
  if [ -f "$MX/expected/$id-$size.txt" ]; then echo "REF $id $size $(head -3 "$MX/expected/$id-$size.txt" | tr '\n' '|')"; fi
done
echo "DONE"