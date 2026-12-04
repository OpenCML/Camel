#!/bin/bash
# Figure 4 of the paper: a change that is refused at the graph commit, and the diagnostic that refuses it.
# The figure quotes the sentence; this script makes the sentence and compares it with the phrase the
# figure quotes, word for word (a substring, because the diagnostic carries the programme's own names).
#
#   benchmarks/cc/reproduce/05-commit-diagnostic.sh [--build <install>] [--program <cml>]
#                                                    [--passes "<words>"] [--phrase <text>] [--show-lines <n>]
#
#   --program <cml>   the programme whose pipeline is refused (default:
#                     `benchmarks/rq1/matrix/c1_monte_carlo.cml`, which `std::opt` refuses here).
#   --passes "..."    the passes to run (default: `std::opt`).
#   --phrase <text>   the phrase the figure quotes (default: `PassEffectContainment`).
#
# What it prints: the command it ran, the exit status, the diagnostic **verbatim** (never trimmed to fit),
# and `MATCHED` or `MISMATCHED` for the phrase. A refusal is the expected outcome here: the script exits 0
# when the diagnostic contains the phrase, and 1 when it does not (or when the pipeline was not refused at
# all -- a change that goes through is not the figure's change).
#
# The stderr is written to a file beside the output, so the reader can grep it; `--show-lines` bounds what
# is echoed (the file keeps every line).
#
# Needs: a built tree. No node, no python, no network.
# Exit: 0 refused with the phrase; 1 not refused, or the phrase is missing; 2 usage.
#
# Note on the phrase: at this tree's tip the diagnostic a refused commit produces is
# `error[RuntimeDiag::PassEffectContainment]`, naming `prelude::map<int>` and `:mark/map_arr` in this
# programme. `GraphCommitConflict` does not appear anywhere in this tree (0 hits across `grep`), so a page
# that quotes it is quoting either an older tree or something outside this repository; `--phrase` takes the
# text the page actually quotes, and `MISMATCHED` lists the phrases the diagnostic does carry.
set -u

here=$(cd "$(dirname "$0")" && pwd)
. "$here/_install.sh"
root=$(reproduce_root "$0")

build=""
program="$root/benchmarks/rq1/matrix/c1_monte_carlo.cml"
passes="std::opt"
phrase="PassEffectContainment"
show_lines=40

while [ $# -gt 0 ]; do
    case $1 in
    --build)   [ $# -ge 2 ] || { echo "05-commit-diagnostic: --build needs a directory" >&2; exit 2; }; build=$2; shift 2 ;;
    --build=*) build=${1#--build=}; shift ;;
    --program) [ $# -ge 2 ] || { echo "05-commit-diagnostic: --program needs a file" >&2; exit 2; }; program=$2; shift 2 ;;
    --program=*) program=${1#--program=}; shift ;;
    --passes)  [ $# -ge 2 ] || { echo "05-commit-diagnostic: --passes needs words" >&2; exit 2; }; passes=$2; shift 2 ;;
    --passes=*) passes=${1#--passes=}; shift ;;
    --phrase)  [ $# -ge 2 ] || { echo "05-commit-diagnostic: --phrase needs text" >&2; exit 2; }; phrase=$2; shift 2 ;;
    --phrase=*) phrase=${1#--phrase=}; shift ;;
    --show-lines) [ $# -ge 2 ] || { echo "05-commit-diagnostic: --show-lines needs a number" >&2; exit 2; }; show_lines=$2; shift 2 ;;
    --show-lines=*) show_lines=${1#--show-lines=}; shift ;;
    -h|--help) sed -n '2,24p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "05-commit-diagnostic: unknown argument: $1 (try --help)" >&2; exit 2 ;;
    esac
done

resolve_install "$build" || exit 2
[ -f "$program" ] || { echo "05-commit-diagnostic: no such programme: $program" >&2; exit 2; }

outdir="$root/tmp/reproduce"
mkdir -p "$outdir" || exit 2
err="$outdir/commit-diagnostic.err.txt"
out="$outdir/commit-diagnostic.out.txt"

echo "05-commit-diagnostic: install  $CAMEL_EXE"
echo "05-commit-diagnostic: command  camel $program $passes"
echo "05-commit-diagnostic: phrase   $phrase"
echo

# The pipeline is expected to be refused. Its exit status is the finding, not an error of this script, so
# neither `set -e` nor `|| exit` is used here: the status is captured and printed.
camel_cmd "$program" $passes >"$out" 2>"$err"
status=$?

echo "05-commit-diagnostic: exit $status"
echo "05-commit-diagnostic: stderr ($err), first $show_lines line(s) of $(wc -l < "$err" | tr -d ' ')"
head -n "$show_lines" "$err"
echo

if [ "$status" -eq 0 ]; then
    echo "05-commit-diagnostic: the pipeline was NOT refused (exit 0); the figure's change is a refused one." >&2
    echo "05-commit-diagnostic: stdout was:" >&2
    head -n "$show_lines" "$out" >&2
    exit 1
fi

if grep -qF "$phrase" "$err"; then
    echo "05-commit-diagnostic: MATCHED -- the diagnostic contains: $phrase"
    echo "05-commit-diagnostic: OK"
    exit 0
fi

echo "05-commit-diagnostic: MISMATCHED -- the diagnostic does not contain: $phrase" >&2
echo "05-commit-diagnostic: the phrases it does carry:" >&2
grep -oE '[A-Za-z]+Diag::[A-Za-z]+|error\[[^]]+\]' "$err" | sort -u | sed 's/^/  /' >&2
exit 1