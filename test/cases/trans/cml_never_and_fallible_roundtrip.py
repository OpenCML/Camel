"""`std::cml` writes the two types a signature can name: `never` and a fallible `T!`.

`never` is a type the language writes in a signature (`func boom() => never`, and the corpus'
`consistency/fail_never/` family does), and `T!` is written by the same sentence that writes `T?`
(design principles 3.9; `text.cpp#tupleParts` spells it `payload` + `!`). Both used to be refused
by the printer -- `never` fell off the auxiliary-type table, and `isTagged()` was refused together
with `isCell()` -- so a program that named either in a signature could not be printed at all.

The reading is the round trip, in the shape `print_and_recompile` uses and not a matter of exit
status:

  * `camel never_and_fallible.cml std::cml` prints the program, and the text names both types;
  * the printed text is fed back in: `camel <printed> std::cml` prints it again, and the second
    text is byte-identical to the first -- printing a printed program changes nothing;
  * the printed program runs, and prints the same stdout and exits with the same status as the
    original, on `std::nvm`.

A cell tuple keeps its refusal: it has no source form, and inventing one is a language decision
rather than the printer's. That is measured in `cml_contract.py` (`refuse/tagged_node.cml` is the
tagged node; a cell tuple is a graph the source cannot write).

One line per reading -- `text=`, `spelling=`, `bytes=`, `run=` -- so the reading says which
spellings it saw, not just that the whole thing passed.
"""
import subprocess
import tempfile
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

# The install this case measures: `--camel <path>` names it; without it this tree's `out/latest/bin/camel`. One rule, in one place: test/tools/camel_arg.py.
EXE, ARGV = camel_from_argv(ROOT)
CASE = ROOT / "test/cases/trans/cml/never_and_fallible.cml"
SPELLINGS = ("=> never", "=> int!")


def invoke(*args):
    return subprocess.run(
        [str(a) for a in (*ARGV, *args)], cwd=str(ROOT), capture_output=True, text=True
    )


def print_source(source):
    # `std::nop` after `std::cml`: the printer hands the graph on, and without a pass that drops
    # it the default pass would run the program and its output would land on the same stream as
    # the text.
    done = invoke(EXE, source, "std::cml", "std::nop")
    assert done.returncode == 0, (source, done.returncode, done.stdout, done.stderr)
    assert done.stdout.strip(), ("std::cml printed nothing", source, done.stderr)
    return done.stdout


def run_source(source):
    done = invoke(EXE, source, "std::nvm")
    return done.stdout, done.returncode


def first_difference(left, right):
    left_lines = left.splitlines()
    right_lines = right.splitlines()
    for index, (one, other) in enumerate(zip(left_lines, right_lines)):
        if one != other:
            return f"line {index + 1}: {one!r} != {other!r}"
    return f"line counts differ: {len(left_lines)} != {len(right_lines)}"


def main():
    printed = print_source(CASE)
    for spelling in SPELLINGS:
        assert spelling in printed, (
            "the printed program does not name this type",
            spelling,
            printed,
        )
        line = next(line.strip() for line in printed.splitlines() if spelling in line)
        print(f"spelling: {line}")
    print(f"text: printed {len(printed)} bytes")

    again = tempfile.NamedTemporaryFile(
        "w", suffix=".cml", prefix="never-and-fallible-", delete=False, encoding="utf-8"
    )
    again.write(printed)
    again.close()
    try:
        second = print_source(Path(again.name))
        assert second == printed, (
            "printing the printed program changed the text",
            first_difference(printed, second),
        )
        print(f"text: printed again {len(second)} bytes, identical")
        origin_out, origin_rc = run_source(CASE)
        printed_out, printed_rc = run_source(Path(again.name))
        assert (printed_rc, printed_out) == (origin_rc, origin_out), (
            "the printed program does not run as the original",
            (origin_rc, origin_out),
            (printed_rc, printed_out),
        )
        print(f"run: rc={printed_rc} stdout=identical")
    finally:
        Path(again.name).unlink(missing_ok=True)
    print("never and fallible: PASS")


if __name__ == "__main__":
    main()