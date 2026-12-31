#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""A Python caller runs an entry program, two generic instances, and the entry program again.

The binding has one context and one graph builder; every program it builds -- the module's entry
program, and each generic instance's program of its own -- has its own root and its own
ProgramAssembly, on that same builder. This case runs the module's entry program (`main`), then
`twice` for an int and for a float (two programs of their own, one per type argument), then the
entry program again, all through `Session.call` on one `Session`: the later programs are built
over the units the first one declared, and the first program still answers what it answered
before.

Run it with the interpreter whose extension module was built:

    python3 test/cases/bindings/python_programs_generic.py
"""

import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve()
CASES = HERE.parent
REPO = HERE.parents[3]

sys.path.insert(0, str(REPO / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

# `--camel <path>` names the install this case measures; without it the install is this tree's
# `out/latest/bin/camel`. One rule, in one place: test/tools/camel_arg.py.
EXE, ARGV = camel_from_argv(REPO)
INSTALL = str(Path(EXE).resolve().parents[1])
os.environ["CAMEL_HOME"] = INSTALL

# The extension module and libcamel are the ones beside that binary; the package is read from its
# directory in this tree, which is not a build product.
sys.path.insert(0, str(REPO / "packaging" / "pypi" / "camel-lang" / "src"))

import camel  # noqa: E402


def check(condition, message):
    if not condition:
        print("FAIL", message)
        raise SystemExit(1)


def main():
    programs = camel.load(str(CASES / "python_programs.cml"))

    # The entry program first: the program whose entry is the module's `main`.
    first = programs.main()
    print(f"entry first:   {first}")

    # Two generic instances: one program of its own per type argument, on the same builder.
    integer = programs.twice(21)
    print(f"generic int:   twice(21) = {integer}")
    floating = programs.twice(2.5)
    print(f"generic float: twice(2.5) = {floating}")

    # The entry program again: the same answer as the first run.
    again = programs.main()
    print(f"entry again:   {again}")

    check(first == 42, f"main() is 42, not {first!r}")
    check(integer == 42, f"twice(21) is 42, not {integer!r}")
    check(floating == 5.0, f"twice(2.5) is 5.0, not {floating!r}")
    check(again == 42, f"main() again is 42, not {again!r}")
    check(again == first, "the entry program gives the same answer after the generic programs")
    print("python programs (generic): PASS")


if __name__ == "__main__":
    main()
