#!/usr/bin/env bash
# Run one cell of the matrix and print one CSV line:
#   program,backend,opt,size,status,exec_ms,frontend_ms,passes_ms,startup_ms,wall_ms,translate_ms,compile_ms,detail
#   run_cell.sh <id> <backend: nvm|fvm|jit|prl|cpp> <opt: 0|1> <size: check|bench>
# status: same (output equals the reference) | different | refused (non-zero exit; detail is the
# diagnostic) | timeout. Needs CAMEL_HOME (a build's out/latest), python3 only for a missing
# expected file. The expected output of a size is expected/<id>-<size>.txt.
# Times (milliseconds; see README "Time columns"): exec_ms is the in-process execution (the
# scheduling pass of `camel --time-phases`, or the `camel-time` line a std::cpp program writes with
# CAMEL_TIME=1); the rest of the process is frontend_ms, passes_ms and startup_ms. For cpp the
# translation and the C++ compiler run are translate_ms and compile_ms, and wall_ms is the run of
# the built program. NA where a number does not exist (a cell that did not run).
set -u
here=$(cd "$(dirname "$0")" && pwd)
id=$1; be=$2; opt=$3; size=$4
camel=${CAMEL:-$CAMEL_HOME/bin/camel}
limit=${CELL_TIMEOUT:-600}
# With std::opt and a bound --arg, the optimization time of a recursive program grows with the depth
# (a defect); the check size therefore gives those cells OPT_CHECK_TIMEOUT (default 60 s).
[ "$opt" = 1 ] && [ "$size" = check ] && limit=${OPT_CHECK_TIMEOUT:-60}
col=4; [ "$size" = bench ] && col=5
row=$(awk -F'\t' -v id="$id" '$1==id' "$here/programs.tsv")
file=$here/$(echo "$row" | cut -f3)
args=$(echo "$row" | cut -f$col)
argv=(); for a in $args; do argv+=(--arg "$a"); done
exp="$here/expected/$id-$size.txt"
[ -f "$exp" ] || { mkdir -p "$here/expected"; python3 "$here/reference.py" "$id" $args > "$exp"; }
work=$(mktemp -d)
passes=(); [ "$opt" = 1 ] && passes=(std::opt)
now() { date +%s%N; }
ms() { awk -v a="$1" -v b="$2" 'BEGIN{printf "%.1f", (b-a)/1e6}'; }
# phases <timeline file>: sets fe ps sc tr (milliseconds) from a `--time-phases` file
phases() { read -r fe ps sc tr <<< "$(node "$here/phases.mjs" "$1" 2>/dev/null)"; : "${fe:=NA}" "${ps:=NA}" "${sc:=NA}" "${tr:=NA}"; }
exec_ms=NA; frontend_ms=NA; passes_ms=NA; startup_ms=NA; wall_ms=NA; translate_ms=NA; compile_ms=NA
if [ "$be" = cpp ]; then
  # std::cpp writes C++ source and hands the graph on; std::nop ends the pipeline there. The
  # source is built, and the program takes its arguments at run time.
  # CPP_INCLUDES overrides the include directories (default: the installation's include/). A
  # program that calls an operator with no standalone translation (the warning
  # TranslationLinksRuntime; B1 and C2 use math::bit_xor) is linked with libcamel.
  inc=(); for d in ${CPP_INCLUDES:-$CAMEL_HOME/include}; do inc+=(-I"$d"); done
  if "$camel" "$file" "${passes[@]}" std::cpp std::nop --time-phases="$work/tp.json" > "$work/prog.cpp" 2> "$work/build.log"; then
    phases "$work/tp.json"; frontend_ms=$fe; passes_ms=$ps; translate_ms=$tr
    link=(); grep -q TranslationLinksRuntime "$work/build.log" && link=(-L"$CAMEL_HOME/libs" -lcamel -Wl,-rpath,"$CAMEL_HOME/libs")
    t0=$(now)
    ${CXX:-clang++} -std=c++20 -O2 -ffp-contract=off "${inc[@]}" "$work/prog.cpp" "${link[@]}" -o "$work/prog" >> "$work/build.log" 2>&1; crc=$?
    t1=$(now); compile_ms=$(ms $t0 $t1)
  else crc=1; fi
  if [ "$crc" = 0 ]; then
    t0=$(now)
    CAMEL_TIME=1 timeout "$limit" "$work/prog" "${argv[@]}" > "$work/out" 2> "$work/err"; rc=$?
    t1=$(now); wall_ms=$(ms $t0 $t1)
    ns=$(sed -n 's/^camel-time exec_ns=//p' "$work/err" | tail -1)
    if [ -n "$ns" ]; then
      exec_ms=$(awk -v n="$ns" 'BEGIN{printf "%.1f", n/1e6}')
      startup_ms=$(awk -v w="$wall_ms" -v e="$exec_ms" 'BEGIN{printf "%.1f", w-e}')
    fi
  else
    rc=build; cp "$work/build.log" "$work/err"; : > "$work/out"
  fi
else
  t0=$(now)
  timeout "$limit" "$camel" "$file" "${passes[@]}" "std::$be" "${argv[@]}" --time-phases="$work/tp.json" > "$work/out" 2> "$work/err"; rc=$?
  t1=$(now); wall_ms=$(ms $t0 $t1)
  if [ "$rc" = 0 ]; then
    phases "$work/tp.json"; frontend_ms=$fe; passes_ms=$ps; exec_ms=$sc
    [ "$fe" != NA ] && startup_ms=$(awk -v w="$wall_ms" -v f="$fe" -v p="$ps" -v e="$sc" 'BEGIN{printf "%.1f", w-f-p-e}')
  fi
fi
norm() { sed -e 's/\r$//' -e 's/[ \t]*$//' "$1" | sed -e :a -e '/^\n*$/{$d;N;ba' -e '}'; }
if [ "$rc" = 124 ]; then status=timeout; detail="no result within ${limit}s"
elif [ "$rc" != 0 ]; then
  status=refused
  # the first error line, else the first output lines
  detail=$( (cat "$work/err"; cat "$work/out") | grep -m1 -E 'error(\[|:)' | tr ',' ';' | cut -c1-300)
  [ -z "$detail" ] && detail="exit $rc: $( (cat "$work/err" "$work/out") | grep -v '^\s*$' | head -2 | tr '\n' ' ' | tr ',' ';' | cut -c1-200)"
elif [ "$(norm "$work/out")" = "$(norm "$exp")" ]; then status=same; detail=
else status=different; detail="got: $(norm "$work/out" | head -2 | tr '\n' '|' | tr ',' ';' | cut -c1-120)"
fi
[ "$status" = same ] || { exec_ms=NA; startup_ms=NA; }
opt_name=$([ "$opt" = 1 ] && echo opt || echo plain)
echo "$id,$be,$opt_name,$size,$status,$exec_ms,$frontend_ms,$passes_ms,$startup_ms,$wall_ms,$translate_ms,$compile_ms,$detail"
rm -rf "$work"
