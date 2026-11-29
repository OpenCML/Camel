"""`std::run` is a pass: it runs the function it was handed, and the setting that names another
scheduling pass for it is checked before anything runs.

Three readings, all from the command line, because the point is what the pipeline does:

  A. One program, three pipelines: nothing written (the fallback scheduling pass), `std::run`
     written out, and `std::macro std::opt std::run`. The three standard outputs are compared byte
     for byte: the passes in front of `std::run` hand it a partially evaluated residual graph, and
     `std::run` executes what it was handed.
  B. `.opencmlrc`'s `passes.run` names the interpreter: running with nothing written gives the same
     bytes as writing `std::run` on the command line.
  C. `.opencmlrc`'s `passes.run` names `std::opt`, which is not a scheduling pass: the run is
     refused before anything executes -- the standard output is empty (the program's only effect
     never happens), the exit code is non-zero, and the diagnostic names both `passes.run` and
     `std::opt`.

Usage: python run_is_a_pass.py   (needs the built camel; no third-party modules)
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[3]

PROGRAM = """func work(n: int) => int {
    return n * n
}

func main() sync {
    let a = work(5)
    let b = work(6)
    let c = a + b
    'run a={} b={} sum={}'->format<a, b, c>->println
}
"""


def camel(cwd: Path, passes: list[str]) -> subprocess.CompletedProcess:
    exe = REPO_ROOT / "out" / "latest" / "bin" / ("camel.exe" if os.name == "nt" else "camel")
    env = {**os.environ}
    env.setdefault("CAMEL_HOME", str(REPO_ROOT / "out" / "latest"))
    return subprocess.run(
        [str(exe), "program.cml", *passes], cwd=cwd, env=env, capture_output=True, text=True
    )


def main() -> int:
    ok = True
    with tempfile.TemporaryDirectory() as t:
        tmp = Path(t)
        (tmp / "program.cml").write_text(PROGRAM, encoding="utf-8")

        # A: three pipelines over one program.
        paths = {
            "fallback": [],
            "std::run": ["std::run"],
            "std::macro std::opt std::run": ["std::macro", "std::opt", "std::run"],
        }
        out = {}
        for name, passes in paths.items():
            proc = camel(tmp, passes)
            if proc.returncode != 0:
                raise SystemExit(f"{name} failed:\n{proc.stdout}\n{proc.stderr}")
            out[name] = proc.stdout
            print(f"A {name}: {proc.stdout.strip()!r}")
        same = len(set(out.values())) == 1
        print(f"A three pipelines byte-identical: {same}")
        ok = ok and same

        # B: passes.run names the interpreter, written in .opencmlrc.
        (tmp / ".opencmlrc").write_text(
            json.dumps({"passes": {"run": "std::nvm"}}), encoding="utf-8"
        )
        with_rc = camel(tmp, [])
        with_cli = camel(tmp, ["std::run"])
        b_same = with_rc.stdout == with_cli.stdout and with_rc.returncode == 0 and with_cli.returncode == 0
        print(f"B .opencmlrc run=std::nvm: {with_rc.stdout.strip()!r}")
        print(f"B std::run on the command line: {with_cli.stdout.strip()!r}")
        print(f"B same bytes: {b_same}")
        ok = ok and b_same

        # C: passes.run names a pass that is not a scheduling pass.
        (tmp / ".opencmlrc").write_text(
            json.dumps({"passes": {"run": "std::opt"}}), encoding="utf-8"
        )
        refused = camel(tmp, ["std::run"])
        c_empty = refused.stdout == ""
        c_named = "passes.run" in refused.stderr and "std::opt" in refused.stderr
        c_exit = refused.returncode != 0
        print(f"C exit {refused.returncode}, stdout empty {c_empty}, names passes.run {c_named and 'and std::opt'}")
        print(f"C stderr: {refused.stderr.strip()}")
        ok = ok and c_empty and c_named and c_exit

    print("run is a pass: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
