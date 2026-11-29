"""A3 queens after `std::opt`, on the five back ends.

The program is `test/cases/opt/queens_effect_order.cml` (A3 of the RQ1 matrix). `std::opt` used to
refuse it -- "committed a graph whose conflicting effects are not ordered" -- because the four
accesses of one `var` array inside `place`'s body reached the commit with no order between them.

Two readings, and they answer different questions:

- `refuse`: five back ends, no `--arg`, `std::opt` then the back end. Only the exit code and the
  diagnostic matter; the refusal is a property of the committed graph, not of the arguments, and
  binding an argument would let `std::opt` fold the whole search (2.66 s of readings became 881 s
  once, doing exactly that; that reading is on branch `lane/cpp-after-opt`, section 6.2 of its page).
- `values <n>`: five back ends with `--arg n=<n>`, and the printed value of each. Four of them
  return an empty graph and let the scheduling pass run the program; `std::cpp` prints source, so it
  is read with `std::nop` and the source is compiled and run to get its value. The five values are
  then compared byte for byte.

The C++ is compiled against the same include roots the harness uses (`test/tools/cppexec/run.py`
`CPP_INCLUDE_ROOTS`): the emitted file's own comment names `$CAMEL_HOME/include`, which an
installation of this tree does not carry.
"""

import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve()
REPO = HERE.parents[3]
CASE = REPO / "test" / "cases" / "opt" / "queens_effect_order.cml"
SCHEDULING = ("std::nvm", "std::fvm", "std::jit", "std::prl")

INCLUDE_ROOTS = (
    "src/stdlib/std/cpp/include",
    "src/kernel/include",
    "lib/std/cpp/include",
    "kernel/include",
    "include",
)


def include_flags() -> list[str]:
    dirs = [REPO / rel for rel in INCLUDE_ROOTS]
    found = [d for d in dirs if d.is_dir()]
    return [flag for d in (found or dirs[:1]) for flag in ("-I", str(d))]


def camel() -> Path:
    home = Path(os.environ.get("CAMEL_HOME") or str(REPO / "out" / "latest"))
    path = home / "bin" / "camel"
    if not path.exists():
        raise SystemExit(f"no compiler at {path}")
    return path


def compiler() -> str:
    for candidate in ("g++", "clang++", "c++"):
        found = shutil.which(candidate)
        if found:
            return found
    raise SystemExit("no C++ compiler on PATH")


CONTROL = REPO / "test" / "cases" / "opt" / "inline" / "var_array_loop_then_write.cml"


def run(passes: list[str], case: Path = CASE) -> subprocess.CompletedProcess:
    return subprocess.run(
        [str(camel()), str(case), *passes],
        capture_output=True,
        text=True,
        timeout=1800,
    )


def diagnostics(result: subprocess.CompletedProcess) -> list[str]:
    """The error lines of a run, without the `[Warn]` ones."""
    lines = []
    for line in (result.stderr or "").splitlines():
        if "[Error]" in line or "Error:" in line:
            lines.append(line.strip())
    return lines


def order_refusal(result: subprocess.CompletedProcess) -> bool:
    text = (result.stderr or "") + (result.stdout or "")
    return "conflicting effects are not ordered" in text or "PassEffectOrder" in text


def refuse() -> int:
    """Five back ends, `std::opt` in front, no arguments: does any of them refuse the graph?"""
    refused = []
    for backend in SCHEDULING:
        started = time.perf_counter()
        result = run(["std::opt", backend])
        elapsed = time.perf_counter() - started
        lines = diagnostics(result)
        print(f"[refuse {backend}] exit {result.returncode}, {elapsed:.2f} s, "
              f"stdout {len(result.stdout or '')} bytes")
        for line in lines[:2]:
            print(f"[refuse {backend}] stderr | {line[:520]}")
        if result.returncode != 0 or order_refusal(result):
            refused.append(backend)
    started = time.perf_counter()
    source = run(["std::opt", "std::cpp", "std::nop"])
    elapsed = time.perf_counter() - started
    lines = diagnostics(source)
    text = source.stdout or ""
    main_lines = [line for line in text.splitlines() if "int main(" in line or "int main (" in line]
    print(f"[refuse std::cpp] exit {source.returncode}, {elapsed:.2f} s, "
          f"stdout {len(text)} bytes, main lines {len(main_lines)}")
    for line in main_lines[:1]:
        print(f"[refuse std::cpp] main | {line.strip()[:200]}")
    for line in lines[:2]:
        print(f"[refuse std::cpp] stderr | {line[:520]}")
    if source.returncode != 0 or order_refusal(source):
        refused.append("std::cpp")
    print(f"[refuse] refused {len(refused)}/5: {' '.join(refused) if refused else '(none)'}")
    return 0


def values(n: int, with_opt: bool = True) -> int:
    """The printed value of the five back ends after `--arg n=<n>`, compared.

    `with_opt` puts `std::opt` in front; without it the reading says what the program itself does on
    the five back ends, which is the other half of "the refusal is `std::opt`'s, not a back end's".
    """
    arg = ["--arg", f"n={n}"]
    lead = ["std::opt"] if with_opt else []
    tag = "values" if with_opt else "plain"
    found: dict[str, str] = {}
    for backend in SCHEDULING:
        started = time.perf_counter()
        result = run([*lead, backend, *arg])
        elapsed = time.perf_counter() - started
        text = (result.stdout or "").strip()
        found[backend] = text
        print(f"[{tag} {backend}] exit {result.returncode}, {elapsed:.2f} s, "
              f"stdout {text[:80]!r}")
        for line in diagnostics(result)[:2]:
            print(f"[{tag} {backend}] stderr | {line[:520]}")
    started = time.perf_counter()
    emitted = run([*lead, "std::cpp", "std::nop", *arg])
    elapsed = time.perf_counter() - started
    source = emitted.stdout or ""
    print(f"[{tag} std::cpp] emits exit {emitted.returncode}, {elapsed:.2f} s, "
          f"{len(source)} bytes")
    for line in diagnostics(emitted)[:2]:
        print(f"[{tag} std::cpp] stderr | {line[:520]}")
    if source.strip():
        outdir = Path(tempfile.mkdtemp(prefix="a3-values-"))
        path = outdir / "queens.cpp"
        path.write_text(source)
        flags = [compiler(), "-std=c++20", "-O2", "-ffp-contract=off", *include_flags(),
                 str(path), "-o", str(path.with_suffix(""))]
        started = time.perf_counter()
        build = subprocess.run(flags, capture_output=True, text=True, timeout=1800)
        print(f"[{tag} std::cpp] build exit {build.returncode}, "
              f"{time.perf_counter() - started:.2f} s")
        for line in (build.stderr or "").strip().splitlines()[:4]:
            print(f"[{tag} std::cpp] compiler | {line.strip()[:300]}")
        if build.returncode == 0:
            started = time.perf_counter()
            done = subprocess.run([str(path.with_suffix(""))], capture_output=True, text=True,
                                  timeout=1800)
            print(f"[{tag} std::cpp] run exit {done.returncode}, "
                  f"{time.perf_counter() - started:.2f} s, "
                  f"stdout {(done.stdout or '').strip()[:80]!r}")
            found["std::cpp"] = (done.stdout or "").strip()
    distinct = {value for value in found.values() if value}
    print(f"[{tag}] five: {found}")
    print(f"[{tag}] distinct non-empty outputs: {len(distinct)} "
          f"{sorted(distinct)}")
    print(f"[{tag}] all five equal: {len(found) == 5 and len(distinct) == 1 and all(found.values())}")
    return 0


def control() -> int:
    """Positive control: W1's own sample, which that fix turned from refused to running."""
    for backend in ("std::nvm", "std::fvm"):
        result = run(["std::opt", backend], CONTROL)
        print(f"[control {backend}] exit {result.returncode}, "
              f"stdout {(result.stdout or '').strip()[:60]!r}")
        for line in diagnostics(result)[:1]:
            print(f"[control {backend}] stderr | {line[:300]}")
    print(f"[control] case {CONTROL.relative_to(REPO)}")
    return 0



TINY = {
    "local_var_arr": """
func g() sync {
    var a: int[] = [1]
    a[0] = a[0] + 1
    println(a[0])
}
func main() sync { g() }
""",
    "param_var_arr": """
func bump(var a: int[]) sync { a[0] = a[0] + 1 }
func main() sync {
    var x: int[] = [1]
    bump(x)
    println(x[0])
}
""",
    "param_var_arr_read_after_write": """
func f(var a: int[]) sync {
    a[0] = 7
    println(a[0])
}
func main() sync {
    var x: int[] = [1]
    f(x)
}
""",
    "param_var_scalar": """
func h(var k: int) sync { k = k + 1 }
func main() sync {
    var v: int = 1
    h(v)
    println(v)
}
""",
    "recursive_param_var_arr": """
func place(c: int, var rows: int[]) => int sync {
    rows[0] = c
    return rows[0]
}
func main() sync {
    var rows: int[] = [0]
    println(place(1, rows))
}
""",
    "recursive_param_var_arr_two_writes": """
func place(c: int, n: int, var rows: int[]) => int sync {
    return if c == n then 1 else {
        rows[c] = c
        let below = place(c + 1, n, rows)
        rows[c] = 0
        below + 1
    }
}
func main() sync {
    var rows: int[] = (0 .. 3)->map<func (i: int) => int { 0 }>
    println(place(0, 3, rows))
}
""",
}


def tiny() -> int:
    """Smallest programs around one `var` box, to see which shape the commit still refuses."""
    outdir = Path(tempfile.mkdtemp(prefix="a3-tiny-"))
    for name, text in TINY.items():
        path = outdir / f"{name}.cml"
        path.write_text(text)
        result = subprocess.run([str(camel()), str(path), "std::opt", "std::nvm"],
                                capture_output=True, text=True, timeout=600)
        first = ""
        for line in (result.stderr or "").splitlines():
            if "[Error]" in line:
                first = line.strip().replace(str(path), name)
                break
        print(f"[tiny {name}] exit {result.returncode}, stdout {(result.stdout or '').strip()[:40]!r}")
        if first:
            print(f"[tiny {name}] stderr | {first[:300]}")
    return 0

def main() -> int:
    which = sys.argv[1] if len(sys.argv) > 1 else "refuse"
    if which == "refuse":
        return refuse()
    if which == "control":
        return control()
    if which == "values":
        return values(int(sys.argv[2]) if len(sys.argv) > 2 else 6)
    if which == "plain":
        return values(int(sys.argv[2]) if len(sys.argv) > 2 else 6, with_opt=False)
    if which == "tiny":
        return tiny()
    print(f"unknown mode {which}")
    return 2


if __name__ == "__main__":
    sys.exit(main())





