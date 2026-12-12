"""A slice with a model-dependent end exported to ONNX faults on ONNX Runtime where Camel faults.

ort_slice_bounds.cml slices x[0 : int(sum(x))]. A bound of that slice node is a position from 0 to
the length, so a negative one is the fault `SliceOutOfRange`, as an end past the length is (design
principles 3.9, 5.4). Each model (the slice alone, and inside a branch on the data) is run on ONNX
Runtime: in-range ends give the NumPy slice, out-of-range and negative ends must make the run
fail.

Usage: python ort_slice_bounds.py   (needs numpy, onnx and onnxruntime)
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
PROGRAM = HERE / "ort_slice_bounds.cml"

CASES = [
    ([1.0, 1.0, 1.0], 3),        # end 3 = n: the whole axis
    ([0.5, 0.5, 0.5], 1),        # end 1
    ([-0.5, -0.5, -1.0], None),  # end -2 is a negative bound: Camel faults
    ([-1.0, -1.0, -1.0], None),  # end -3 is a negative bound: Camel faults
    ([2.0, 2.0, 2.0], None),     # end 6 > n: Camel faults
    ([-2.0, -2.0, -1.0], None),  # end -5 < -n: Camel faults
    ([1.5, 1.5, 1.0], None),     # end 4 = n + 1: Camel faults
]


def main() -> int:
    import onnxruntime as ort

    ort.set_default_logger_severity(4)
    exe = EXE
    failures = 0
    with tempfile.TemporaryDirectory() as t:
        for mode in ("head", "branch"):
            model = Path(t) / f"{mode}.onnx"
            env = {**os.environ, "ONNX_OUT": str(model), "MODE": mode}
            env["CAMEL_HOME"] = INSTALL
            proc = subprocess.run([str(exe), str(PROGRAM)], env=env, capture_output=True, text=True)
            if proc.returncode != 0:
                print(f"{mode}: export failed: {(proc.stdout + proc.stderr)[-300:]}")
                failures += 1
                continue
            session = ort.InferenceSession(str(model), providers=["CPUExecutionProvider"])
            name = session.get_inputs()[0].name
            for values, end in CASES:
                x = np.array(values, np.float32)
                try:
                    got = session.run(None, {name: x})[0]
                except Exception:
                    got = None
                if end is None:
                    ok = got is None
                    what = "fails" if ok else f"returned {got} where Camel faults"
                else:
                    ok = got is not None and np.array_equal(got, x[:end])
                    what = f"{got}"
                print(f"{mode} {values}: {what} {'ok' if ok else 'FAIL'}")
                failures += 0 if ok else 1
    print(f"ort slice bounds: {failures} failing")
    if failures == 0:
        print("PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
