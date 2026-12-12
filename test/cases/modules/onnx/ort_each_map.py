"""A comprehension lowered to one EACH node, run on ONNX Runtime: every round is emitted once, on
its own element, and the array of the rounds' results is what the model returns.

`export_each_map.cml` is compiled with `--comprehension each`, so `[x * 2.0 for x in xs]` is one
EACH node and not the `filter`-then-`map` call pair, and the export emits one `Gather` and one
multiply per round. The expected values below are the analytic `2 * x` of each array, so the
comparison does not go through Camel's own run.

Usage: python ort_each_map.py   (needs numpy, onnx and onnxruntime)
"""

from __future__ import annotations

import os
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
PROGRAM = HERE / "export_each_map.cml"

# The program's own array, one whose elements are negative, and one with a fraction.
CASES = [
    [1.0, 2.0, 3.0, 4.0],
    [-1.5, 2.5, 0.0, 7.0],
    [0.25, 0.5, 0.75, 1.0],
]


def main() -> int:
    import onnxruntime as ort

    ort.set_default_logger_severity(4)
    exe = EXE
    failures = 0
    with tempfile.TemporaryDirectory() as t:
        model = Path(t) / "each_map.onnx"
        env = {**os.environ, "ONNX_OUT": str(model)}
        env["CAMEL_HOME"] = INSTALL
        proc = subprocess.run(
            [str(exe), str(PROGRAM)],
            env=env,
            capture_output=True,
            text=True,
        )
        if proc.returncode != 0:
            print(f"export failed: {(proc.stdout + proc.stderr)[-400:]}")
            print("ort each map: 1 failing")
            return 1
        session = ort.InferenceSession(str(model), providers=["CPUExecutionProvider"])
        names = [entry.name for entry in session.get_inputs()]
        for values in CASES:
            xs = np.array(values, np.float32)
            want = np.array([[2.0 * v for v in values]], np.float32).reshape(-1)
            (got,) = session.run(None, {names[0]: xs})
            ok = np.allclose(np.reshape(got, -1), want, atol=1e-6)
            print(f"xs={values}: got={np.reshape(got, -1)} want={want} {'ok' if ok else 'FAIL'}")
            failures += 0 if ok else 1
    print(f"ort each map: {failures} failing")
    if failures == 0:
        print("PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())