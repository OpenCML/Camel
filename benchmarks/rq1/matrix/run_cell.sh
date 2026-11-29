#!/usr/bin/env bash
# Run one cell of the matrix and print one CSV line: program,backend,opt,size,status,detail.
#   run_cell.sh <id> <backend: nvm|fvm|jit|prl|cpp> <opt: 0|1> <size: check|bench>
# status: same (output equals the reference) | different | refused (non-zero exit; detail is the
# diagnostic) | timeout. Needs CAMEL_HOME (a build's out/latest), python3 only for a missing
# expected file. The expected output of a size is expected/<id>-<size>.txt.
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
if [ "$be" = cpp ]; then
  # std::cpp writes C++ source and hands the graph on; std::nop ends the pipeline there. The
  # source is built, and the program takes its arguments at run time.
  # CPP_INCLUDES overrides the include directories (default: the installation's include/). A
  # program that calls an operator with no standalone translation (the warning
  # TranslationLinksRuntime; B1 and C2 use math::bit_xor) is linked with libcamel.
  inc=(); for d in ${CPP_INCLUDES:-$CAMEL_HOME/include}; do inc+=(-I"$d"); done
  if "$camel" "$file" "${passes[@]}" std::cpp std::nop > "$work/prog.cpp" 2> "$work/build.log" \
     && { link=(); grep -q TranslationLinksRuntime "$work/build.log" && link=(-L"$CAMEL_HOME/libs" -lcamel -Wl,-rpath,"$CAMEL_HOME/libs");           ${CXX:-clang++} -std=c++20 -O2 -ffp-contract=off "${inc[@]}" "$work/prog.cpp" "${link[@]}" -o "$work/prog" >> "$work/build.log" 2>&1; }; then
    timeout "$limit" "$work/prog" "${argv[@]}" > "$work/out" 2> "$work/err"; rc=$?
  else
    rc=build; cp "$work/build.log" "$work/err"; : > "$work/out"
  fi
else
  timeout "$limit" "$camel" "$file" "${passes[@]}" "std::$be" "${argv[@]}" > "$work/out" 2> "$work/err"; rc=$?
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
echo "$id,$be,$([ "$opt" = 1 ] && echo opt || echo plain),$size,$status,$detail"
rm -rf "$work"
