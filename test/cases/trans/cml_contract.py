"""`std::cml` prints a program that compiles back to the same graph.

`std::cml` is a printing pass: it turns the runtime program into Camel source, and the property
that makes it a pass rather than a report is round trip. For every program in the corpus the
printed source must compile to a graph isomorphic to the original. This case pins:

  * round trip through the canonical version 2 document (`test/tools/cml_roundtrip.py`) for the
    straight-line corpus (the module-value capture in `linear.cml`, a small call program, and
    `hello`), for branches (`if`, `match`, nested branches, a `return` in an arm, and an arm whose
    value is the value its write wrote, `arm_write.cml`), for loops
    (`for`, `while`, `for ... while`, two states, a struct state, a body with effects), for the
    interval `a..b` in a value position (`interval.cml`: the graph holds the library's range value,
    so the printed source has to spell the interval again; a loop over a range is a stream walk and
    `std::cml` does not print it, which `feat.compile.stream` pins in `interval_loop` and
    `interval_loop_cml`), for
    closures (a lambda as a value, a block body, captured source names, a returned lambda, a
    closure over a cell), for `with` parameters (including one that also reads a module value),
    for a `var` parameter, for a body whose value is a write's value (`write_value.cml`: the
    tail `return v` and the implicit `v` are one graph, so each round trips), and for a named
    struct type (`named_type.cml`: a parameter, a return type and a `with` parameter, with the
    `type P = { ... }` declaration the printed program needs -- and only the printed program with
    that line removed fails, `UnresolvedTypeReference`);
  * execution: the printed program prints the same stdout and exits with the same status as the
    original, on all four back ends for `arm_write.cml` (a write in an arm's value position is what
    makes the write run) and on `std::nvm` for the rest;
  * determinism: printing the same program twice gives byte-identical source;
  * source names survive: every named node in the source graph appears in the recompiled graph
    and in the printed text, captured names included; the only new names are the printer's
    temporaries. Anonymous lambda graphs (`__g_<id>__`) are compared globally, because their
    graph name is an allocation, not a source name;
  * a named type the printed program uses is declared in it (`check_declarations`): the name
    without the declaration does not compile, so the declaration is part of the print;
  * the constructs outside S2 are refused with `SemanticDiag::CmlUnsupportedConstruct` and
    nothing of the program is written before the refusal, and a named type whose declaration
    cannot be written (a generic instance) keeps the refusal and the message says which half is
    missing;
  * a constant over `max_literal_bytes` is refused with `SemanticDiag::CmlBigConstant` and the
    message names the size and the limit.

The checker is the authority: a dump that merely looks readable does not count.
"""
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

# The install this case measures: `--camel <path>` names it; without it this tree's `out/latest/bin/camel`. One rule, in one place: test/tools/camel_arg.py.
EXE, ARGV = camel_from_argv(ROOT)
CHECKER = ROOT / "test/tools/cml_roundtrip.py"
PYTHON = sys.executable
CASES = ROOT / "test/cases"
CML = CASES / "trans/cml"
TMP = Path(tempfile.mkdtemp(prefix="cml-contract-"))

CORPUS = [
    CML / "linear.cml",
    CML / "branch.cml",
    CML / "arm_write.cml",
    CML / "arm_read.cml",
    CML / "unused_loop.cml",
    CML / "unused_if.cml",
    CML / "loop.cml",
    CML / "interval.cml",
    CML / "each.cml",
    CML / "closure.cml",
    CML / "with_param.cml",
    CML / "var_param.cml",
    CML / "write_value.cml",
    CML / "string_conversion.cml",
    CML / "named_type.cml",
    CML / "map_with_closure.cml",
    CML / "qualified_call.cml",
    CASES / "trans/jgir_duplicate.cml",
    CASES / "linear/nvm/hello.cml",
]
# The back ends every program runs on when the plan runs them all. `std::nvm` is the one the corpus
# runs on by default; a case whose graph is about a statement running at all (`arm_write.cml`: the
# value an arm hands on is what keeps its write alive) runs on all four, because a back end that
# read the value without the wait would drop the write.
BACKENDS = ("std::nvm", "std::fvm", "std::jit", "std::prl")
FOUR_BACKENDS = {"arm_write"}
# The printer's temporaries, and a parameter name it has to invent.
GENERATED = re.compile(r"^(cml|p|w)\d+$")
# The compiler names a lambda's graph after its own id; recompiling may allocate another id.
ANONYMOUS_GRAPH = re.compile(r"^__g_\d+__$")
# A name a source declaration can actually spell. A loop's state port may carry a path (`p.x`)
# or a compiler marker (`$tagged0`); those are not source names, and the printer may replace them.
SOURCE_NAME = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")

# What the printed text must spell, per corpus program. The checker proves equivalence; these
# assert that the program was reached through the construct it exists to pin.
MARKERS = {
    "branch": ["if ", "else ", "match ", "case "],
    "arm_write": ["if ", "else "],
    "arm_read": ["if ", "else ", "let "],
    # `var ` is not a marker of this program. After SSA a local `var` is a spelling over values, not
    # an entity: `var t = 3` then `t += 1` is one name over a sequence of values, and the graph
    # records the values, not "this one is a write of `t`". The printed text therefore names each
    # value (`let cml1 = t + 1`) and keeps the read before the write reading the old value, which is
    # the same program -- the round trip below is what proves it: the printed program compiles, runs,
    # and answers what the original answers, byte for byte, on every back end. Requiring the text to
    # spell `var ` again was the cell era's expectation (a variable was a cell, and the cell had to
    # be written back); there is no cell now, and asking for the old spelling would fail a correct
    # print.
    # A discarded repetition is written in its eager form (`loop for`), not as a `while` whose value
    # nothing reads; the marker pins the statement form the case is written in now.
    "unused_loop": ["loop ", "for "],
    # The other region kind, on the same rule: a `JOIN` whose value nothing reads is a statement
    # the source wrote. The marker is the statement form, not any `if`: an `else` never appears,
    # and `then` is what separates the statement from an `if` expression whose value is read.
    "unused_if": ["if ", "then "],
    "loop": ["loop ", "for ", "while ", "sync {"],
    "interval": ["..", "let "],
    "closure": ["=>", "sync", "offset", "base"],
    "with_param": ["with <", "scale", "clamp"],
    "var_param": ["var "],
    # Not `var `: the body's value is the value its write wrote, and the cell's two writes are
    # the constant that value is -- `v = 1; v = 2; v` and `v = 1; v = 2; return v` print the same
    # body, which is the whole point of the pair of functions in this program. Pin that body.
    "write_value": ["return 2"],
    # The declaration is the half the printed program was missing: the name alone does not compile.
    # The result type stands after the arrow (design principles 4.4): the printed head is
    # `func mk(x: int) => P` and never a colon before the type.
    "named_type": ["type P = { x: int, y: int }", "with <m: P>", "p: P", ") => P"],
    "map_with_closure": ["map<", "=>", "let ys"],
    # A call of a function whose graph name is not a source identifier is written with the name a
    # program has: a namespace the program declares is written with it -- the printed file opens
    # that namespace as a block -- and a prelude name is written bare, because the prelude's names
    # are in scope without an import.
    "qualified_call": ["Tools::inc(", "len("],
}
# What the printed text must not spell, per corpus program: the defect each case pins. An arm whose
# value is the value its write wrote ends with the write; a `return <temp>` there hands the value on
# behind no wait at all, so the write is left behind a value that reaches nothing and does not run,
# which is a different graph from the one the source built.
NOT_MARKERS = {
    "arm_write": ["return cml"],
    # A call qualified with the prelude's module name is not a name a program can write: the prelude
    # is in scope by itself, and `prelude::len` is `UnresolvedReference`.
    "qualified_call": ["prelude::"],
}
VERDICTS = 0


def invoke(*args):
    return subprocess.run([str(a) for a in args], cwd=str(ROOT), capture_output=True, text=True)


def canonical(source):
    # Why the pipeline ends in `std::nop`: the document is what this helper returns and what the
    # case compares -- it is parsed as JSON here and fed to the round-trip checker further down. The
    # pass hands the graph on, so the fallback runs the program behind the document: measured on
    # `linear.cml`, `main` returns `shifted` and prints `bonus = 24 ...`, so that run is the exit
    # code (23) and the text after the document. The document is the subject; the run is not.
    done = invoke(EXE, source, "std::jgir canonical=true", "std::nop")
    assert done.returncode == 0, (source, done.stdout, done.stderr)
    body = "\n".join(
        line for line in done.stdout.splitlines() if not line.startswith("GRAPH_STATS")
    )
    document = json.loads(body)
    assert document["format"] == "camel.gir" and document["version"] == 2, document.keys()
    return body, document


def print_source(source):
    # Why the pipeline ends in `std::nop`: the printed source *is* this helper's return value, and
    # the case writes it out and compiles it again. With the graph handed on, the program's own
    # stdout is appended to the printed source, so the copy fails to compile for a reason that is
    # the run. The print is the subject; the run of the origin is a different reading.
    done = invoke(EXE, source, "std::cml", "std::nop")
    assert done.returncode == 0, (source, done.stdout, done.stderr)
    assert done.stdout.strip(), "std::cml printed nothing"
    return done.stdout


def compare(left, right):
    global VERDICTS
    done = invoke(PYTHON, CHECKER, left, right)
    VERDICTS += 1
    assert done.returncode == 0, (left, right, done.stdout, done.stderr)
    assert done.stdout.startswith("EQUAL:"), done.stdout


def run_source(source, backend="std::nvm"):
    """What the program does: its stdout and its exit status, on one back end."""
    done = invoke(EXE, source, backend)
    return done.stdout, done.returncode


def named_nodes(source):
    """The node names `std::jgir` version 3 reports, per graph."""
    # Why the pipeline ends in `std::nop`: the default document is parsed here, and the pass hands
    # the graph on, so the run would write behind the document. Same reading as `canonical()`.
    done = invoke(EXE, source, "std::jgir", "std::nop")
    assert done.returncode == 0, (source, done.stdout, done.stderr)
    document = json.loads(done.stdout)
    assert document["version"] == 3, document["version"]
    result = {}
    for graph in document["graphs"]:
        result[graph["name"]] = {
            node["name"] for node in graph["nodes"] if node.get("name")
        }
    return result


def check_names(source, printed, printed_path):
    original = named_nodes(source)
    recompiled = named_nodes(printed_path)
    original_names = set().union(*original.values()) if original else set()
    recompiled_names = set().union(*recompiled.values()) if recompiled else set()
    required = {name for name in original_names if SOURCE_NAME.match(name)}

    missing = required - recompiled_names
    assert not missing, (source.name, sorted(missing))
    for name in required:
        assert re.search(rf"\b{re.escape(name)}\b", printed), (source.name, name)

    # A named graph is a source function and keeps its identity; a lambda's graph name is an
    # allocation, so its parameter and capture names are checked in the aggregate above.
    for graph, names in original.items():
        if ANONYMOUS_GRAPH.match(graph):
            continue
        assert graph in recompiled, (source.name, graph, sorted(recompiled))
        absent = {name for name in names if SOURCE_NAME.match(name)} - recompiled[graph]
        assert not absent, (source.name, graph, sorted(absent))

    extra = recompiled_names - required
    unexpected = {name for name in extra if not GENERATED.match(name)}
    assert not unexpected, (source.name, sorted(unexpected))


DECLARED_TYPE = re.compile(r"^\s*(?:export\s+)?type\s+([A-Za-z_][A-Za-z0-9_]*)", re.M)


def check_declarations(source, printed):
    """A type the source declares and the printed program uses in a type position is declared.

    The name alone is not enough: `func get(p: Point) => int` without `type Point = { ... }` is
    `UnresolvedTypeReference: 'Point'`, so the printer has to write the declaration too. Only a
    type the printed text actually uses is required, because a program may declare one that no
    printed position names.
    """
    wanted = set(DECLARED_TYPE.findall(source.read_text(encoding="utf-8")))
    for name in sorted(wanted):
        # A type position: after `:` (a parameter, a return type, a `let`/`var`, a field), after
        # `as`, or as a `with` parameter's type.
        if not re.search(rf"(:\s*{re.escape(name)}\b|\bas\s+{re.escape(name)}\b)", printed):
            continue
        assert re.search(rf"^\s*type\s+{re.escape(name)}\s*=", printed, re.M), (
            source.name,
            "the printed program uses a type it does not declare",
            name,
            printed,
        )


def check_round_trip(source):
    before_text, before = canonical(source)
    printed = print_source(source)
    assert printed == print_source(source), f"{source.name}: printing is not deterministic"

    printed_path = TMP / (source.stem + ".printed.cml")
    printed_path.write_text(printed, encoding="utf-8")
    after_text, after = canonical(printed_path)

    # The canonical documents are the input, not the rendered text: compare the files so a
    # failure points at the exact document pair.
    before_path = TMP / (source.stem + ".before.json")
    after_path = TMP / (source.stem + ".after.json")
    before_path.write_text(before_text, encoding="utf-8")
    after_path.write_text(after_text, encoding="utf-8")
    compare(before_path, after_path)
    assert before["entry"] == after["entry"], (before["entry"], after["entry"])

    check_names(source, printed, printed_path)
    check_declarations(source, printed)
    if source.stem == "string_conversion":
        # The eight per-type kernels are one operator now, and the printer names it: `string(x)`.
        # A kernel's own name in the text would be a spelling no source can read back.
        assert "string(" in printed, (source.name, "the conversion is not printed as string(x)", printed)
        for kernel in ("dtos", "itos", "ltos", "ftos", "stos", "ctos", "ztos", "atos"):
            assert kernel + "(" not in printed, (source.name, kernel, printed)

    original_run = run_source(source)
    printed_run = run_source(printed_path)
    assert original_run == printed_run, (
        source.name,
        "the printed program does not run like the original",
        original_run,
        printed_run,
    )
    if source.stem in FOUR_BACKENDS:
        # One program, one answer: every back end runs the printed program exactly as it runs the
        # original, byte for byte, and the back ends agree with each other.
        for backend in BACKENDS:
            original_on = run_source(source, backend)
            printed_on = run_source(printed_path, backend)
            assert original_on == printed_on, (
                source.name,
                backend,
                "the printed program does not run like the original",
                original_on,
                printed_on,
            )
            assert original_on == original_run, (source.name, backend, original_on, original_run)

    for marker in MARKERS.get(source.stem, []):
        assert marker in printed, (source.name, marker)
    for marker in NOT_MARKERS.get(source.stem, []):
        assert marker not in printed, (source.name, marker)


def check_refusal(source, diagnostic, passes=("std::cml",), contains=()):
    done = invoke(EXE, source, *passes)
    assert done.returncode != 0, (source, done.stdout, done.stderr)
    message = done.stdout + done.stderr
    assert diagnostic in message, (source, message)
    for text in contains:
        assert text in message, (source, text, message)
    assert "func " not in done.stdout, (
        "a refusal must not leave half a program on the stream",
        source,
        done.stdout,
    )


def main():
    for source in CORPUS:
        check_round_trip(source)
    assert VERDICTS >= len(CORPUS), VERDICTS

    # S1 keeps its big-constant refusal: a literal the printer will not write.
    big = TMP / "big.cml"
    big.write_text(
        "let text = '" + "a" * 80 + "'\n"
        "func main() => int sync {\n"
        "    println(text)\n"
        "    return 0\n"
        "}\n",
        encoding="utf-8",
    )
    check_refusal(
        big, "CmlBigConstant", ("std::cml max_literal_bytes=64",), ("over max_literal_bytes",)
    )
    done = invoke(EXE, big, "std::cml max_literal_bytes=64")  # camel-pass-scan: keep -- the pass refuses the constant (`CmlBigConstant`), so nothing is handed on
    message = done.stdout + done.stderr
    assert "max_literal_bytes (64)" in message, message

    # The constructs S2 deliberately leaves to a later step stay refusals with a diagnostic.
    check_refusal(
        CML / "refuse/tagged_node.cml", "CmlUnsupportedConstruct", contains=("attributes",)
    )
    # An operator whose declaration is body-less *and not exported* is still a refusal, and the
# message says which: `array:sort_l` is the kernel behind `array::sort`, which the module keeps
# to itself. "Body-less" alone is not the test -- `map` states its shape in a declaration with no
# body too, and that one the module exports, so the printer writes the call (see
# `map_with_closure.cml`, which used to be this fixture).
    check_refusal(
        CASES / "modules/stdlib/array_kernels_read_back.cml",
        "CmlUnsupportedConstruct",
        contains=("body-less kernel declaration", "array:sort_l"),
    )
    check_refusal(CML / "refuse/partial_value.cml", "CmlUnsupportedConstruct")
    check_refusal(
        CML / "refuse/inline_region.cml",
        "CmlUnsupportedConstruct",
        ("std::cxx::inline", "std::cml"),
    )
    # A named struct type whose declaration cannot be written is still a refusal, and the message
    # says which half is missing: this one is a generic declaration, and the printer writes no
    # type parameters, so it can write neither the declaration nor an import.
    check_refusal(
        CML / "refuse/generic_named_type.cml",
        "CmlUnsupportedConstruct",
        contains=("named type", "declaration cannot be printed", "generic declaration"),
    )

    # The declaration is load-bearing, not decoration: the same printed program with its `type`
    # line removed does not compile. This is the reading that says the emitter is what closes the
    # family, and it fails if the emitter stops writing the line.
    printed = print_source(CML / "named_type.cml")
    stripped = "\n".join(line for line in printed.splitlines() if not line.startswith("type "))
    assert stripped != printed, (printed, "the case declares no type to remove")
    without = TMP / "named_type.without_declaration.cml"
    without.write_text(stripped, encoding="utf-8")
    done = invoke(EXE, without, "std::jgir", "canonical=true")  # camel-pass-scan: keep -- the program does not compile, so nothing is handed on
    message = done.stdout + done.stderr
    assert done.returncode != 0 and "UnresolvedTypeReference" in message, (
        "the type declaration is not what makes the printed program compile",
        message,
    )

    print("cml round trip: PASS")


if __name__ == "__main__":
    main()