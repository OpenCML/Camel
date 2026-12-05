"""Function values on the text side: what `std::jgir` writes, what `println` does, and what the
printer says when a value has no text.

Three readings, all of them the question "is a function value data?":

- `jgir`: run `std::jgir std::nop` on small programs that hold a function value -- a top-level value,
  a closure a call hands back, a function value taken as a parameter, one printed -- and print the
  nodes: whether the value is a field of its own or a human text spliced into `label`, whether the
  document parses, and whether the process aborted.
- `print`: run each program as itself, so the `println` of a function value happens, and print the
  exit code and the first diagnostic.
- `refuse`: the one program in the tree whose printed value has no text (`stream_pull` under
  `std::opt`, where a pass wrote a function value into a slot that says Function). `std::gir` asks
  the printer for a text and the reading shows the refusal; `std::jgir` asks for none and writes the
  document.

The programs are written to a temporary directory and run from there; they are readings, not cases
(the programs that earn a place in the tree are the ones the plans pin).
"""

import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve()
# The directory that holds `test/cases`, found rather than counted: this program moved once already
# (`test/cases/probe` -> `test/cases/trans/jgir`), and a `parents[3]` here named `test` instead of the
# repository root after that move -- `stream_pull.cml` then read as `test/test/cases/...`, the three
# entries that run this program passed on their exit code alone, and the reading they exist for was
# not taken at all.
REPO = HERE.parent
while not (REPO / "test" / "cases").is_dir() and REPO != REPO.parent:
    REPO = REPO.parent

PROGRAMS = {
    # A function value nothing calls first: it is a top-level value, so the graph carries it.
    "top_level_fn": """
let add = func (a: int, b: int) => int { a + b }
func main() sync { println(add(1, 2)) }
""",
    # A function value a call hands back, called through the value afterwards.
    "returned_closure": """
func make(n: int) => (x: int) => int {
    return func (x: int) => int { x + n }
}
func main() sync {
    let f = make(10)
    println(f(1))
}
""",
    # A function value taken as a parameter and called.
    "param_closure": """
func apply(f: (x: int) => int, x: int) => int { return f(x) }
func main() sync { println(apply(func (x: int) => int { x * 2 }, 3)) }
""",
    # The one the second reading wants: the value itself is printed.
    "println_fn": """
let add = func (a: int, b: int) => int { a + b }
func main() sync { println(add) }
""",
}

# Programs already in the tree, run where they are: the abort this card is about was first seen on
# one of them (`std::opt` over a defun, then `std::jgir`).
TREE_PROGRAMS = {
    "stream_pull": Path("test/cases/opt/defun/stream_pull.cml"),
}


def camel() -> Path:
    home = Path(os.environ.get("CAMEL_HOME") or str(REPO / "out" / "latest"))
    path = home / "bin" / "camel"
    if not path.exists():
        raise SystemExit(f"no compiler at {path}")
    return path


def stage(outdir: Path) -> dict[str, Path]:
    paths = {}
    for name, text in PROGRAMS.items():
        path = outdir / f"{name}.cml"
        path.write_text(text)
        paths[name] = path
    for name, rel in TREE_PROGRAMS.items():
        paths[name] = REPO / rel
    return paths


def jgir() -> int:
    outdir = Path(tempfile.mkdtemp(prefix="funcvalue-jgir-"))
    for name, path in stage(outdir).items():
        passes = ["std::opt", "std::jgir", "std::nop"] if name in TREE_PROGRAMS else ["std::jgir", "std::nop"]
        result = subprocess.run([str(camel()), str(path), *passes],
                                capture_output=True, text=True, timeout=600)
        text = result.stdout or ""
        print(f"[jgir {name}] exit {result.returncode}, stdout {len(text)} bytes, "
              f"lines {len(text.splitlines())}")
        if result.returncode != 0:
            for line in (result.stderr or "").splitlines()[:3]:
                print(f"[jgir {name}] stderr | {line.strip()[:300]}")
            continue
        # Whether the document parses at all is the first question a structured field answers.
        try:
            document = json.loads(text)
            print(f"[jgir {name}] parses as JSON: keys {sorted(document.keys())}")
        except json.JSONDecodeError as error:
            print(f"[jgir {name}] does not parse as JSON: {error}")
            document = None
        for line in text.splitlines():
            if "Function(" in line or "StaticFunction(" in line:
                print(f"[jgir {name}] text-of-a-function | {line.strip()[:300]}")
        if document is not None:
            for node in walk_nodes(document):
                if "function" in node or "callee" in node:
                    print(f"[jgir {name}] structured | "
                          f"{json.dumps({k: node[k] for k in node if k in ('id', 'kind', 'label', 'callee', 'function')}, ensure_ascii=False)}")
    return 0


def walk_nodes(value):
    """Every dict in the document that looks like a node (it has an `id` and a `kind`)."""
    if isinstance(value, dict):
        if "id" in value and "kind" in value:
            yield value
        for item in value.values():
            yield from walk_nodes(item)
    elif isinstance(value, list):
        for item in value:
            yield from walk_nodes(item)


def refusal() -> int:
    """The reading the card asks for: the one program where a printed value has no text."""
    outdir = Path(tempfile.mkdtemp(prefix="funcvalue-refuse-"))
    for name, path in stage(outdir).items():
        if name not in TREE_PROGRAMS:
            continue
        # `std::gir` is the exporter that asks the printer for a value's text (DOT labels);
        # `std::jgir` asks for nothing textual any more and is checked in the same run.
        for passes in (["std::opt", "std::gir", "std::nop"],
                       ["std::opt", "std::jgir", "std::nop"]):
            result = subprocess.run([str(camel()), str(path), *passes],
                                    capture_output=True, text=True, timeout=600)
            print(f"[refuse {name} {' '.join(passes)}] exit {result.returncode}")
            for line in (result.stdout or "").splitlines():
                if "no text" in line or "Function(graph=" in line:
                    print(f"[refuse {name}] | {line.strip()[:400]}")
            for line in (result.stderr or "").splitlines()[:6]:
                print(f"[refuse {name}] stderr | {line.strip()[:300]}")
    return 0


def printing() -> int:
    outdir = Path(tempfile.mkdtemp(prefix="funcvalue-print-"))
    for name, path in stage(outdir).items():
        passes = ["std::opt"] if name in TREE_PROGRAMS else []
        result = subprocess.run([str(camel()), str(path), *passes],
                                capture_output=True, text=True, timeout=600)
        print(f"[print {name}] exit {result.returncode}, "
              f"stdout {(result.stdout or '').strip()[:120]!r}")
        for line in (result.stderr or "").splitlines()[:3]:
            print(f"[print {name}] stderr | {line.strip()[:300]}")
    return 0


def main() -> int:
    which = sys.argv[1] if len(sys.argv) > 1 else "jgir"
    if which == "jgir":
        return jgir()
    if which == "print":
        return printing()
    if which == "refuse":
        return refusal()
    print(f"unknown mode {which}")
    return 2


if __name__ == "__main__":
    sys.exit(main())



