"""A comprehension with an `if`, exported and run on ONNX Runtime.

`export_each_if.cml` prints the interpreter's answer for three conditions before it exports, and the
exported model is of the same function with the condition's bound as an input. The three are the two
boundaries a filter can have and the ordinary case between them:

- a condition no round accepts -- nothing is appended, the answer is the empty array;
- a condition every round accepts -- every round appends, the answer is the whole space doubled;
- a condition that accepts the larger half.

So the comparison is the exported model against the interpreter's own printed values, value by value,
which is what says the model keeps the rounds the interpreter keeps. Running the model for the
boundary of no round at all is the shape a `Loop` with nothing to collect has, and it is read here
rather than assumed.

Usage: python ort_each_if.py   (needs numpy, onnx and onnxruntime)
"""

from __future__ import annotations

import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[3]
sys.path.insert(0, str(REPO_ROOT / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

# `--camel <path>` names the install this case measures; without it the install is this tree's
# `out/latest/bin/camel`. One rule, in one place: test/tools/camel_arg.py.
EXE, ARGV = camel_from_argv(REPO_ROOT)
# The install that binary lives in: the child is given it as CAMEL_HOME, so the compiler this case
# runs and the standard library it reads are the same install whichever one `--camel` named.
INSTALL = str(Path(EXE).resolve().parents[1])
PROGRAM = HERE / "export_each_if.cml"

# The bounds the program prints for, in the order it prints them, with the array it feeds the model.
XS = [1.0, 2.0, 3.0, 4.0]
BOUNDS = [1000.0, -1000.0, 2.0]


def interpreter_lines(stdout: str) -> list[list[float]]:
    """The arrays the program printed before its export line, as the interpreter's answers."""
    arrays = []
    for line in stdout.splitlines():
        line = line.strip()
        if not line.startswith("["):
            continue
        arrays.append([float(v) for v in re.findall(r"-?\d+\.\d+", line)])
    return arrays[: len(BOUNDS)]


def main() -> int:
    import onnx
    import onnxruntime as ort

    ort.set_default_logger_severity(4)
    exe = EXE
    with tempfile.TemporaryDirectory() as t:
        model = Path(t) / "each_if.onnx"
        env = {**os.environ, "ONNX_OUT": str(model)}
        env["CAMEL_HOME"] = INSTALL
        proc = subprocess.run([str(exe), str(PROGRAM)], env=env, capture_output=True, text=True)
        if proc.returncode != 0 or "exported" not in proc.stdout:
            print(f"export failed: {(proc.stdout + proc.stderr)[-600:]}")
            print("ort each if: 1 failing")
            return 1
        want = interpreter_lines(proc.stdout)
        if len(want) != len(BOUNDS):
            print(f"the program printed {len(want)} array(s): {(proc.stdout)[-400:]}")
            print("ort each if: 1 failing")
            return 1
        loaded = onnx.load(str(model))
        ops = [node.op_type for node in loaded.graph.node]
        failures = 0
        if ops.count("Loop") != 1 or ops.count("Mul") != 0:
            print(f"the model is not one loop with the round inside it: {ops}")
            failures += 1
        session = ort.InferenceSession(str(model), providers=["CPUExecutionProvider"])
        names = [entry.name for entry in session.get_inputs()]
        for keep, expected in zip(BOUNDS, want):
            xs = np.array(XS, np.float32)
            bound = np.array([keep], np.float32)
            (got,) = session.run(None, {names[0]: xs, names[1]: bound})
            got = list(np.reshape(got, -1))
            ok = len(got) == len(expected) and np.allclose(got, np.array(expected, np.float32), atol=1e-6)
            print(f"keep={keep}: model={got} interpreter={expected} {'ok' if ok else 'FAIL'}")
            failures += 0 if ok else 1
    print(f"ort each if: {failures} failing")
    if failures == 0:
        print("PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())