"""One program, one graph, one dump: `std::gir` prints the same bytes on every run.

The printer draws a node's order predecessors from the graph's own array. That array used to be
written in whatever order the draft held them, and the draft collected them from containers of a
rewrite, so the five order edges of one node could be printed in two different orders by the same
binary on the same input -- 472 lines both times, the same lines, five of them moved. Any gate that
compares dumps byte for byte then reddened about once in ten runs.

This reads `test/cases/linear/byref/order_before_after.cml` twenty times in twenty processes
(each with its own heap, which is what made the order move) and asks for one hash. The file is a
by-reference program -- `modify` takes a `var` -- whose sync body orders the three calls
A -> modify -> B, so the graph it prints carries the ORDER edges the two orders were observed on.

The two files this case was written against are gone. `var_capture_reference.cml` became a refusal
program at `81fa0bac9` (2026-11-16), a closure may not write a `var` of the body around it
(`SemanticDiag::ClosureAssignsCapturedName`), and `feat/linear/var_reference.plan.toml` pins that
refusal on it with `expect_exit = 1`. The substitute that replaced it,
`captured_write_graph.cml`, was deleted with two siblings by `b59dcd8fea` (2026-12-01), when a
`var` at a module's top level became a refusal. A `std::gir` dump of a refused program never runs
and a deleted one cannot be opened, so the probe read "run 1 exited 1" and could not answer its own
question. `order_before_after.cml` is the same family, still in the tree, and green under `std::gir`
in `feat/linear/var_reference.plan.toml#order_graph.before_after`, which asserts the ORDER edges on
the very dump this case hashes.
"""
import hashlib
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

# `--camel <path>` names the install this case measures; without it the install is this tree's
# `out/latest/bin/camel`. One rule, in one place: test/tools/camel_arg.py.
EXE, ARGV = camel_from_argv(ROOT)
CASE = ROOT / "test/cases/linear/byref/order_before_after.cml"
RUNS = 20


def main():
    hashes = {}
    lines = 0
    for run in range(RUNS):
        result = subprocess.run(
            [EXE, str(CASE), "std::gir"], cwd=ROOT, capture_output=True, text=True
        )
        assert result.returncode == 0, f"run {run + 1} exited {result.returncode}: {result.stderr}"
        lines = result.stdout.count("\n")
        digest = hashlib.sha256(result.stdout.encode()).hexdigest()
        hashes.setdefault(digest, []).append(run + 1)
    # A dump of nothing is the same on every run too: the case has to be one the printer has work
    # to do on, or this guard says nothing.
    assert lines > 100, f"the dump is only {lines} lines: {CASE}"
    assert len(hashes) == 1, (
        f"{RUNS} runs printed {len(hashes)} different dumps: "
        + ", ".join(f"{digest[:12]} on runs {runs}" for digest, runs in hashes.items())
    )
    print(
        f"std::gir printed one graph one way: PASS ({RUNS} runs, {lines} lines, "
        f"{next(iter(hashes))[:12]})"
    )


if __name__ == "__main__":
    main()