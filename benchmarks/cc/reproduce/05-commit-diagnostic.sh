#!/bin/bash
# Figure 4 of the paper: a change that is refused at the graph commit, and the diagnostic that refuses it.
# The figure quotes the sentence; this script makes the sentence and compares it with the phrase the figure
# quotes, word for word (a substring, because the diagnostic carries the programme's own names).
#
#   benchmarks/cc/reproduce/05-commit-diagnostic.sh [--build <install>] [--program <cml>]
#                                                    [--passes "<words>"] [--phrase <text>] [--show-lines <n>]
#
#   --program <cml>   the programme whose commit is refused (default:
#                     `test/cases/modules/graph_function/inline_leaves_the_writes_unordered_and_the_commit_refuses.cml`).
#   --passes "..."    the passes to run (default: `std::nvm`; the refusal happens inside the programme, so
#                     the backend only has to execute it and print what the block answered).
#   --phrase <text>   the sentence the figure quotes (default: `GraphInvalid: 'graph::commit'`).
#
# What it prints: the command it ran, the exit status, the diagnostic **verbatim** (never trimmed to fit),
# the sentence it matched, and `MATCHED` or `MISMATCHED`. A refusal is the expected outcome here: the script
# exits 0 when the sentence is there and 1 when it is not.
#
# The figure's sentence is `GraphInvalid: 'graph::commit' committed a graph whose conflicting effects are not
# ordered ...`: the commit's own check is the one that refuses, and in this tree the refusal arrives as the
# edited block's value, which the programme prints and reads on (exit 0) -- see the case's own comment,
# design `graph-editing` 6.4. A refusal that ended the run instead would be matched just the same; the script
# says which of the two it saw.
#
# The stderr and stdout are written to files beside the output, so the reader can grep them; `--show-lines`
# bounds what is echoed (the files keep every line).
#
# The default programme is the figure's own: `inline_leaves_the_writes_unordered_and_the_commit_refuses.cml`,
# two inline splices that add a console write to a region that already has one, so the commit's order check
# refuses it. It prints the sentence both ways -- `std::nvm` and `std::macro std::opt std::fvm` both end with
# `[refused] GraphInvalid: 'graph::commit' committed a graph whose conflicting effects are not ordered ...` --
# so the reading does not depend on which stage the refusal is observed at. The sibling case
# `commit_refused_is_the_blocks_value.cml` is the same refusal seen as a block's value (design
# `graph-editing` 6.4); it prints the same sentence. The programme the matrix table records as refused at `std::opt` (`benchmarks/rq1/matrix/a3_queens.cml`)
# is *not* the default: at this tree's tip the optimizer refuses it earlier, in `std::defunctionalize`, with
# `PassEffectContainment`, so the sentence the figure quotes never appears -- which is exactly the mismatch
# this script is here to catch.
#
# Needs: a built tree. No node, no python, no network.
# Exit: 0 the sentence is there; 1 it is not, or the run did not refuse; 2 usage.
set -u

here=$(cd "$(dirname "$0")" && pwd)
. "$here/_install.sh"
root=$(reproduce_root "$0")

build=""
program="$root/test/cases/modules/graph_function/inline_leaves_the_writes_unordered_and_the_commit_refuses.cml"
passes="std::nvm"
phrase="GraphInvalid: 'graph::commit'"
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
    -h|--help) sed -n '2,38p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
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

# The refusal is the expected outcome, so its exit status is a finding, not an error of this script.
camel_cmd "$program" $passes >"$out" 2>"$err"
status=$?

echo "05-commit-diagnostic: exit $status"
echo "05-commit-diagnostic: stderr ($err), first $show_lines line(s) of $(wc -l < "$err" | tr -d ' ')"
head -n "$show_lines" "$err"
echo "05-commit-diagnostic: stdout ($out), first $show_lines line(s) of $(wc -l < "$out" | tr -d ' ')"
head -n "$show_lines" "$out"
echo

# Both streams: this tree prints the refusal as the block's value on stdout, and a pipeline refusal on
# stderr; the figure's sentence may therefore be in either.
where=""
if grep -qF "$phrase" "$err" 2>/dev/null; then where=stderr
elif grep -qF "$phrase" "$out" 2>/dev/null; then where=stdout
fi

if [ -n "$where" ]; then
    if [ "$status" -eq 0 ]; then
        echo "05-commit-diagnostic: the run was not ended by the refusal (exit 0): this tree's commit refusal"
        echo "05-commit-diagnostic: is the block's value, which the programme prints and reads on."
    fi
    echo "05-commit-diagnostic: MATCHED -- the $where contains: $phrase"
    echo "05-commit-diagnostic: OK"
    exit 0
fi

echo "05-commit-diagnostic: MISMATCHED -- the output does not contain: $phrase" >&2
if [ "$status" -eq 0 ]; then
    echo "05-commit-diagnostic: the pipeline was NOT refused (exit 0); the figure's change is a refused one." >&2
fi
echo "05-commit-diagnostic: the refusal-shaped lines it does carry:" >&2
grep -hoE '(error|warning)\[[A-Za-z0-9_:]+\]|\[refused\] [A-Za-z]+: [^:]*|GraphInvalid[A-Za-z ]*' "$err" "$out" 2>/dev/null | sort -u | sed 's/^/  /' >&2
exit 1