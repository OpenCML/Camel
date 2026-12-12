"""`map` over a Range hands its callback the range's element, not the round's index -- whether or
not the callback is inlined.

`map` takes the range as a value, so the `each` inside it reads its rounds from the range's own
numbers: the element of round `k` is `range_nth(r, k)`. When the callback is a named function
whose body is too big to inline into the round, what the callback used to be handed was the round's
index instead: `(1 .. 5)->map<pure>` printed `p=0 p=1 p=2 p=3` and `[0, 1, 2, 3]`, while the same
program with a body small enough to inline printed `[1, 2, 3, 4]`. Every repetition whose arm calls
a function value takes the same ordered-loop shape, so `each for x in r do f(x)`, `r->foreach<f>`
and `r->filter<p>` are read here as well. That is a silent wrong answer -- nothing is reported, the
numbers are just wrong -- so both spellings of the callback are read on every backend, and the
reading must be the same whether the callback is inlined.

Usage: python range_function_value.py   (needs the built camel; no third-party modules)
"""

from __future__ import annotations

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

BACKENDS = ["nvm", "fvm", "prl"]

# The callback has an effect, so its body is not inlined into the round: the EACH has to call the
# function value. Printed for the test, not for the program: the point is which integer arrives.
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
    return subprocess.run(
        [str(exe), program, f"std::{backend}"], cwd=cwd, env=env, capture_output=True, text=True
    )


def without_join_lines(text: str) -> str:
    """The parallel scheduler prints its join timings beside the program's output; they are not the
    program's and no reading here compares them, on either stream."""
    return "".join(line for line in text.splitlines(True) if not line.startswith("[prl-join"))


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
                same = got == expected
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