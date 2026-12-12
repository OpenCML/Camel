"""A fold over an array on ONNX Runtime: the model the export writes computes the sum of the
elements from left to right, for arrays of more than one length.

`export_array_fold.cml` folds `xs` with `add` (`xs->fold<add, 0.0>`), and the export rewrites the
fold into the loop it is. The expected values below are the analytic sums of the arrays, so the
comparison does not go through Camel's own fold: it checks that the loop the exporter wrote starts
at the first value and carries the accumulator through the array it is given.

The first axis is dynamic, so the same model is run for an array of four elements and one of seven.

Usage: python ort_array_fold.py   (needs numpy, onnx and onnxruntime)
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
PROGRAM = HERE / "export_array_fold.cml"

# The program's own array, one of seven elements (the trip count is the input's length), and one
# whose elements are negative.
CASES = [
    [1.0, 2.0, 3.0, 4.0],
    [0.5, -1.5, 2.0, 3.5, 4.0, -6.0, 7.0],
    [-1.0, -2.0, -3.0],
]


def main() -> int:
    import onnxruntime as ort

    ort.set_default_logger_severity(4)
    exe = EXE
    failures = 0
    with tempfile.TemporaryDirectory() as t:
        model = Path(t) / "array_fold.onnx"
        env = {**os.environ, "ONNX_OUT": str(model)}
        env["CAMEL_HOME"] = INSTALL
        proc = subprocess.run([str(exe), str(PROGRAM)], env=env, capture_output=True, text=True)
        if proc.returncode != 0:
            print(f"export failed: {(proc.stdout + proc.stderr)[-400:]}")
            print("ort array fold: 1 failing")
            return 1
        session = ort.InferenceSession(str(model), providers=["CPUExecutionProvider"])
        names = [entry.name for entry in session.get_inputs()]
        for values in CASES:
            xs = np.array(values, np.float32)
            want = np.array([np.float32(np.add.reduce(xs, dtype=np.float32))], np.float32)
            (got,) = session.run(None, {names[0]: xs})
            ok = np.allclose(got, want, atol=1e-6)
            print(f"xs={values}: sum={got} want={want} {'ok' if ok else 'FAIL'}")
            failures += 0 if ok else 1
    print(f"ort array fold: {failures} failing")
    if failures == 0:
        print("PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())