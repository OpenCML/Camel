#!/usr/bin/env bash
# Run one cell of the matrix and print one CSV line:
#   program,backend,opt,size,status,exec_ms,frontend_ms,passes_ms,startup_ms,wall_ms,translate_ms,compile_ms,detail
#   run_cell.sh <id> <backend: nvm|fvm|jit|prl|cpp> <opt: 0|1> <size: check|bench>
# status: same (output equals the reference) | different | refused (non-zero exit; detail is the
# diagnostic) | timeout. Needs CAMEL_HOME (a build's out/latest), python3 only for a missing
# expected file. The expected output of a size is expected/<id>-<size>.txt.
# Environment: CAMEL (the executable), CXX (the C++ compiler), CPP_INCLUDES (include directories)
# and CPP_LIBS (library directories for a host whose libstdc++ is older than the static archives';
# see the cpp branch) override the defaults; CELL_TIMEOUT / OPT_CHECK_TIMEOUT bound a run.
# Times (milliseconds; see README "Time columns" for the whole table):
#   exec_ms   the in-process execution: the scheduling stage's `pass` row of the `camel
#             --time-phases` timeline, or the `camel-time` line a std::cpp program writes with
#             CAMEL_TIME=1.
#   frontend_ms, passes_ms, translate_ms   the other depth-0 rows of that timeline: parse+compile+
#             encode, every pass that is not the scheduling one, and std::cpp.
# startup_ms   the start-up as the paper defines it: **the whole process's wall clock minus the
#             interval the program spends inside its own `main` body** (整进程墙钟 − 程序内 main 体区间).
#             What is left is the loader,
#             the runtime's start-up, everything the pipeline does before `main` runs (parse, the
#             front end, the passes) and the exit path -- the user's view of start-up, which is the
#             one the paper keeps.
#             For the Camel back ends the `main` body is the scheduling stage (`exec_ms` is its row),
#             so the cell subtracts `exec_ms` from the process wall.
#             For `cpp` the body is read from the executable itself: `main-body.mjs` writes a copy
#             of the generated source with two `steady_clock` reads framing `main`'s body, that copy
#             is what gets built and run, and its stderr line `CAMEL_MAIN_BODY_NS=<n>` is the
#             interval. The same insertion `cpp-three-part.mjs` uses for the paper's cpp row, so the
#             two agree by construction rather than by coincidence.
#             NOT this column any more, and not to be mixed with pages that carry it: an earlier
#             revision computed `wall_ms - exec_ms - frontend_ms - passes_ms` (cpp: `wall_ms -
#             exec_ms`), which excludes the front end and the passes and is a much smaller number
#             (17 ms against 127 ms on b1/fvm/opt/bench). Those pages are frozen at that reading.
#   wall_ms   wall clock of the process the cell runs: `camel` for the Camel back ends, the built
#             program for `cpp`. For cpp, translate_ms and compile_ms cover the toolchain steps.
# NA where a number does not exist (a cell that did not run).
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
  # CPP_INCLUDES overrides the include directories (default: the installation's include/). The
  # generated source's CAMEL_LINK manifest names the archives to link: every program has the
  # kernel archive, and a bridged program (B1 and C2 use math::bit_xor) also names std, fmt and its
  # module archives. They are static, so the executable needs no loader path for Camel.
  inc=(); for d in ${CPP_INCLUDES:-$CAMEL_HOME/include}; do inc+=(-I"$d"); done
  # CPP_LIBS (space separated) adds library search directories and an explicit -lstdc++ in front of
  # the compiler's own choice. It is for a host whose system libstdc++ is older than the one the
  # static archives were built against: with GLIBCXX_3.4.30 in /usr/lib and an archive needing
  # 3.4.36, the link dies with "undefined reference to ...@GLIBCXX_3.4.36" and the cell is recorded
  # as refused. Empty (the default) leaves the link line exactly as it was.
  libs=(); [ -n "${CPP_LIBS:-}" ] && { for d in $CPP_LIBS; do libs+=(-L"$d"); done; libs+=(-lstdc++); }
  if "$camel" "$file" "${passes[@]}" std::cpp std::nop --time-phases="$work/tp.json" > "$work/prog.cpp" 2> "$work/build.log"; then
    phases "$work/tp.json"; frontend_ms=$fe; passes_ms=$ps; translate_ms=$tr
    link=()
    manifest=$(sed -n 's|^// CAMEL_LINK: \(.*\)|\1|p' "$work/prog.cpp" | head -1)
    libraries=$(printf '%s\n' "$manifest" | sed -n 's/.*libraries=\([^;]*\).*/\1/p')
    link_ok=1
    if [ -z "$libraries" ]; then
      echo "the generated C++ has no CAMEL_LINK libraries" >> "$work/build.log"
      link_ok=0
    else
      IFS=',' read -r -a libnames <<< "$libraries"
      for libname in "${libnames[@]}"; do
        case "$libname" in
          camel-kernel) archive="$CAMEL_HOME/libs/libcamel-kernel.a" ;;
          camel-std) archive="$CAMEL_HOME/libs/libcamel-std.a" ;;
          fmt) archive="$CAMEL_HOME/libs/libfmt.a" ;;
          camel-module-*) archive="$CAMEL_HOME/libs/lib${libname}.a" ;;
          *) echo "the CAMEL_LINK manifest names an unknown library '$libname'" >> "$work/build.log"; link_ok=0; continue ;;
        esac
        if [ ! -f "$archive" ]; then
          echo "the CAMEL_LINK manifest names $archive, which is not installed" >> "$work/build.log"
          link_ok=0
          continue
        fi
        link+=("$archive")
      done
    fi
    # The copy that gets built is the instrumented one: it prints the `main` body interval at exit
    # and is otherwise the cell's program (same stdout). A translation with no `int main(` fails
    # here rather than silently building the uninstrumented source, which would leave startup_ms
    # measuring something else.
    node "$here/main-body.mjs" "$work/prog.cpp" "$work/prog-timed.cpp" >> "$work/build.log" 2>&1; irc=$?
    t0=$(now)
    if [ "$irc" = 0 ] && [ "$link_ok" = 1 ]; then
      ${CXX:-clang++} -std=c++20 -O2 -ffp-contract=off "${inc[@]}" "$work/prog-timed.cpp" "${link[@]}" "${libs[@]}" -o "$work/prog" >> "$work/build.log" 2>&1; crc=$?
    else
      crc=1
      [ "$irc" != 0 ] && crc=$irc
    fi
    t1=$(now); compile_ms=$(ms $t0 $t1)
  else crc=1; fi
  if [ "$crc" = 0 ]; then
    t0=$(now)
    # The archives are static; the executable needs no loader path for Camel.
    CAMEL_TIME=1 timeout "$limit" "$work/prog" "${argv[@]}" > "$work/out" 2> "$work/err"; rc=$?
    t1=$(now); wall_ms=$(ms $t0 $t1)
    ns=$(sed -n 's/^camel-time exec_ns=//p' "$work/err" | tail -1)
    [ -n "$ns" ] && exec_ms=$(awk -v n="$ns" 'BEGIN{printf "%.1f", n/1e6}')
    mb=$(sed -n 's/^CAMEL_MAIN_BODY_NS=//p' "$work/err" | tail -1)
    # whole process wall - the interval inside `main`: loader, runtime start-up and exit path.
    [ -n "$mb" ] && startup_ms=$(awk -v w="$wall_ms" -v m="$mb" 'BEGIN{printf "%.1f", w-m/1e6}')
  else
    rc=build; cp "$work/build.log" "$work/err"; : > "$work/out"
  fi
else
  t0=$(now)
  timeout "$limit" "$camel" "$file" "${passes[@]}" "std::$be" "${argv[@]}" --time-phases="$work/tp.json" > "$work/out" 2> "$work/err"; rc=$?
  t1=$(now); wall_ms=$(ms $t0 $t1)
  if [ "$rc" = 0 ]; then
    phases "$work/tp.json"; frontend_ms=$fe; passes_ms=$ps; exec_ms=$sc
    # whole process wall - the scheduling stage, which is the program's own `main` body here.
    [ "$sc" != NA ] && startup_ms=$(awk -v w="$wall_ms" -v e="$sc" 'BEGIN{printf "%.1f", w-e}')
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
