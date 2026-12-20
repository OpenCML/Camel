"""`map` over a Range hands its callback the range's element, not the round's index -- whether or
not the callback is inlined.

`map` takes the range as a value, so the `each` inside it reads its rounds from the range's own
numbers: the element of round `k` is `range_nth(r, k)`. When the callback is a named function
whose body is too big to inline into the round, what the callback used to be handed was the round's
index instead: `(1 .. 5)->map<pure>` printed `p=0 p=1 p=2 p=3` and `[0, 1, 2, 3]`, while the same
program with a body small enough to inline printed `[1, 2, 3, 4]`. Every repetition whose arm calls
a function value is read here as well: `each for x in r do f(x)`, `r->foreach<f>` and
`r->filter<p>`. That is a silent wrong answer -- nothing is reported, the numbers are just wrong --
so both spellings of the callback are read on every backend, and the reading must be the same
whether the callback is inlined.

`map`, `each` and `filter` are EACH: their rounds have no order, so the parallel scheduler may
interleave the callback's prints across rounds. `foreach` is a LOOP and keeps its prints in index
order. The test therefore compares each EACH call's `p=`/`k=` lines as a multiset (one line per
round, in any order), while the `f=` lines and the returned arrays keep their positional order.

Usage: python range_function_value.py [--threads N]   (needs the built camel; no third-party modules)
"""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[2]
sys.path.insert(0, str(REPO_ROOT / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

# `--camel <path>` names the install this case measures; without it the install is this tree's
# `out/latest/bin/camel`. One rule, in one place: test/tools/camel_arg.py.
EXE, ARGV = camel_from_argv(REPO_ROOT)
# The install that binary lives in: the child is given it as CAMEL_HOME, so the compiler this case
# runs and the standard library it reads are the same install whichever one `--camel` named.
INSTALL = str(Path(EXE).resolve().parents[1])

# The plan reads the default width. `--threads N` passes the compiler's own `-t N` to every child,
# so the same contract can be read at a chosen width (`-t 4`).
PARSER = argparse.ArgumentParser(description="The callback element of a range repetition.")
PARSER.add_argument("-t", "--threads", type=int, default=None, metavar="N")
ARGS = PARSER.parse_args(ARGV)

BACKENDS = ["nvm", "fvm", "prl"]

# map, each and filter print from EACH rounds, whose order is unspecified; foreach is a LOOP and
# prints in index order. Printed for the test, not for the program: the point is which integer
# arrives, not the order of the rounds.
NON_INLINED = """func pure(x: int) => int {
    println(format<x>("p={}"))
    return x
}

func mapped(r: Range) => int[] {
    return r->map<pure>
}

func each_over(r: Range) => int[] {
    return each for x in r do pure(x)
}

func shown(r: Range) {
    r->foreach<show>
}

func kept(r: Range) => int[] {
    return r->filter<keep>
}

func show(x: int) {
    println(format<x>("f={}"))
}

func keep(x: int) => bool {
    println(format<x>("k={}"))
    return x % 2 == 0
}

func main() sync {
    println((1 .. 5)->map<pure>)
    println(mapped(to_range(1, 5, 1)))
    println(each_over(to_range(1, 5, 1)))
    shown(to_range(1, 5, 1))
    println(kept(to_range(1, 6, 1)))
}
"""

# The same program with a body small enough to inline: this spelling has always been right, and it
# must stay right -- the fix is in the path both spellings share, not in one of them.
INLINED = """func pure(x: int) => int {
    return x
}

func mapped(r: Range) => int[] {
    return r->map<pure>
}

func each_over(r: Range) => int[] {
    return each for x in r do pure(x)
}

func main() sync {
    println((1 .. 5)->map<pure>)
    println(mapped(to_range(1, 5, 1)))
    println(each_over(to_range(1, 5, 1)))
}
"""

NON_INLINED_EXPECTED = (
    "p=1\np=2\np=3\np=4\n[1, 2, 3, 4]\n"
    "p=1\np=2\np=3\np=4\n[1, 2, 3, 4]\n"
    "p=1\np=2\np=3\np=4\n[1, 2, 3, 4]\n"
    "f=1\nf=2\nf=3\nf=4\n"
    "k=1\nk=2\nk=3\nk=4\nk=5\n[2, 4]\n"
)
INLINED_EXPECTED = "[1, 2, 3, 4]\n[1, 2, 3, 4]\n[1, 2, 3, 4]\n"


def run(cwd: Path, program: str, backend: str) -> subprocess.CompletedProcess:
    exe = EXE
    env = {**os.environ}
    env["CAMEL_HOME"] = INSTALL
    command = [str(exe)]
    if ARGS.threads is not None:
        command += ["-t", str(ARGS.threads)]
    command += [program, f"std::{backend}"]
    return subprocess.run(command, cwd=cwd, env=env, capture_output=True, text=True)


def without_join_lines(text: str) -> str:
    """The parallel scheduler prints its join timings beside the program's output; they are not the
    program's and no reading here compares them, on either stream."""
    return "".join(line for line in text.splitlines(True) if not line.startswith("[prl-join"))


def without_each_round_order(text: str) -> str:
    """Sort each block of `p=`/`k=` lines, the prints of one EACH call's rounds. map, each and
    filter are EACH and their rounds have no order; foreach is a LOOP, so its `f=` lines and the
    returned arrays are left as they are."""
    out, run_lines, run_prefix = [], [], None
    for line in text.splitlines(True):
        prefix = line[:2] if line.startswith(("p=", "k=")) else None
        if prefix is None:
            if run_lines:
                out.extend(sorted(run_lines))
                run_lines = []
            run_prefix = None
            out.append(line)
        else:
            if run_lines and prefix != run_prefix:
                out.extend(sorted(run_lines))
                run_lines = []
            run_prefix = prefix
            run_lines.append(line)
    if run_lines:
        out.extend(sorted(run_lines))
    return "".join(out)


def main() -> int:
    ok = True
    with tempfile.TemporaryDirectory() as t:
        tmp = Path(t)
        (tmp / "non_inlined.cml").write_text(NON_INLINED, encoding="utf-8")
        (tmp / "inlined.cml").write_text(INLINED, encoding="utf-8")
        for name, program, expected in (
            ("non-inlined", "non_inlined.cml", NON_INLINED_EXPECTED),
            ("inlined", "inlined.cml", INLINED_EXPECTED),
        ):
            for backend in BACKENDS:
                proc = run(tmp, program, backend)
                got = without_join_lines(proc.stdout)
                same = without_each_round_order(got) == expected
                print(f"{name} {backend}: exit {proc.returncode} same {same} got {got!r}")
                if not same:
                    print(f"{name} {backend}: want {expected!r}")
                    if proc.stderr.strip():
                        print(f"{name} {backend}: stderr {proc.stderr.strip()!r}")
                ok = ok and same and proc.returncode == 0
    print("range function value: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())