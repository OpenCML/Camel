#!/bin/bash
# Runs the parallel-scheduler cases on std::fvm, std::nvm and std::prl with the one reading tool
# (prl_timing.py) and prints one table per case.
#
#   benchmarks/parallel/run.sh [--arg name=value ...] [case ...]
#
#   with no case: every case under cases/. --arg names a parameter of a case's main; the four cases
#   whose main takes parameters (kfold, mandelbrot_rows, markov_chain, monte_carlo) already default
#   to the sizes in `sized_args` below, and a name given with --arg replaces that default instead of
#   being passed a second time. A name is passed only to the cases that take it: one run may size
#   two cases at once (`--arg m=... --arg n=...`), and a name no case of the run takes is an error.
#
# Environment:
#   REPS=5                    timed runs per configuration (configurations are interleaved within a
#                             round, and the run rotates their order)
#   BUILDS="new=$CAMEL_HOME"  one or two builds, "name=CAMEL_HOME name=CAMEL_HOME"; with two, the
#                             table gives the ratio of the first to the second
#   CONFIGS="..."             overrides the configurations (prl_timing.py --configs syntax)
#   OUT=tmp/prl_bench         directory for the per-case JSON (every sample) and table; with
#                             RESUME=1 the runs are added to what is already there as a further
#                             cluster
#   TIMEOUT=120               seconds a single run may take
#   CPUS=0-15                 cores to pin to (default: unpinned, and the header then says 不可比)
#
# The load of the machine is recorded for every run and printed in the header of each table; on a
# busy machine only the comparison within a table means anything, and the header says so.
set -u
here=$(cd "$(dirname "$0")" && pwd)
reps=${REPS:-5}
out=${OUT:-tmp/prl_bench}
builds=${BUILDS:-new=${CAMEL_HOME:?CAMEL_HOME is not set}}
configs=${CONFIGS:-std::fvm std::nvm std::prl:1,4 std::prl}
mkdir -p "$out"

# The sizes of the cases whose `main` takes parameters; the names on the left of `=` are also the
# parameters the case takes. They have no defaults of their own: without these words camel refuses
# the run ("no value for the parameter"), and a table of dashes measures nothing. The sizes are the
# small end -- a default run of the four (5 runs, 4 configurations) finishes in about a minute --
# and are the numbers the tables in the README are read against; pass --arg to size a case for a
# real measurement.
sized_args() {
    case $1 in
    kfold) echo "n=2000 epochs=5" ;;
    mandelbrot_rows) echo "n=200" ;;
    markov_chain) echo "states=64 steps=200" ;;
    monte_carlo) echo "seeds=8 m=20000" ;;
    esac
}

cases=()
overrides=()
while [ $# -gt 0 ]; do
    case $1 in
    --arg)
        [ $# -ge 2 ] || { echo "--arg needs name=value" >&2; exit 2; }
        overrides+=("$2"); shift 2 ;;
    --arg=*)
        overrides+=("${1#--arg=}"); shift ;;
    *) cases+=("$1"); shift ;;
    esac
done
for o in ${overrides[@]+"${overrides[@]}"}; do
    case $o in
    *=*) ;;
    *) echo "--arg needs name=value, got: $o" >&2; exit 2 ;;
    esac
done
if [ ${#cases[@]} -eq 0 ]; then
    for f in "$here"/cases/*.cml; do cases+=("$(basename "$f" .cml)"); done
fi

# Every --arg name must be a parameter of at least one case of this run: a name nothing takes is
# dropped per case (see below), so without this check a typo would silently measure the default.
run_params=" "
for name in "${cases[@]}"; do
    for d in $(sized_args "$name"); do run_params="$run_params${d%%=*} "; done
done
for o in ${overrides[@]+"${overrides[@]}"}; do
    case $run_params in
    *" ${o%%=*} "*) ;;
    *) echo "--arg ${o%%=*}: no case in this run takes that parameter" >&2; exit 2 ;;
    esac
done

status=0
for name in "${cases[@]}"; do
    file="$here/cases/$name.cml"
    [ -f "$file" ] || { echo "no such case: $name" >&2; status=2; continue; }
    # The case's defaults, then the command line: a name given with --arg replaces the default, and
    # a name this case does not take belongs to another case of the run and is left out here.
    params=" "
    for d in $(sized_args "$name"); do params="$params${d%%=*} "; done
    argwords=()
    for d in $(sized_args "$name"); do
        default_name=${d%%=*}
        replaced=
        for o in ${overrides[@]+"${overrides[@]}"}; do
            [ "${o%%=*}" = "$default_name" ] && replaced=1
        done
        [ -n "$replaced" ] || argwords+=(--arg "$d")
    done
    for o in ${overrides[@]+"${overrides[@]}"}; do
        case $params in
        *" ${o%%=*} "*) argwords+=(--arg "$o") ;;
        esac
    done
    args=()
    for b in $builds; do args+=(--build "$b"); done
    for c in $configs; do
        # The first line of a case may name passes that must run before the scheduler.
        pre=$(sed -n 's|^// *passes: *||p' "$file" | head -1)
        if [ -n "$pre" ]; then c="${pre// /+}+$c"; fi
        args+=(--config "$c")
    done
    [ -n "${CPUS:-}" ] && args+=(--cpus "$CPUS")
    [ -n "${RESUME:-}" ] && args+=(--resume)
    echo "## $name  ($(date -u +%FT%TZ), load $(cut -d' ' -f1 /proc/loadavg 2>/dev/null || echo '?'))"
    python3 "$here/prl_timing.py" "${args[@]}" ${argwords[@]+"${argwords[@]}"} \
        --runs "$reps" --warmup 0 --clusters 1 --quiet --timeout "${TIMEOUT:-120}" \
        --json "$out/$name.json" --out "$out/$name.txt" "$file" || status=$?
    echo
done
exit $status