"""The gradient the library builds, exported and run on ONNX Runtime.

export_library_gradient.cml differentiates `loss(x) = mean((x * w)^2)` with `vjp`'s `grad` (the
gradient with respect to the weight `w`) and exports the function that applies it. For several
inputs the result computed by ONNX Runtime must match (a) a NumPy reference, `x * x * w` for two
elements, and (b) the value the same program computes natively, within 2e-5 relative to the
largest element.

Usage: python ort_library_gradient.py   (needs numpy, onnx and onnxruntime)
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
PROGRAM = HERE / "export_library_gradient.cml"
TOL = 2e-5


def camel(onnx_out: str) -> str:
    exe = EXE
    env = {**os.environ, "ONNX_OUT": onnx_out}
    env["CAMEL_HOME"] = INSTALL
    proc = subprocess.run([str(exe), str(PROGRAM)], env=env, capture_output=True, text=True)
    if proc.returncode != 0:
        raise SystemExit(f"camel failed:\n{proc.stdout}\n{proc.stderr}")
    return proc.stdout


def rel(a, b) -> float:
    b = np.asarray(b, np.float64)
    a = np.asarray(a, np.float64).reshape(b.shape)
    return float(np.abs(a - b).max() / max(1.0, np.abs(b).max()))


def main() -> int:
    import onnx
    import onnxruntime as ort

    w = np.array([0.5, 1.5], np.float32)
    with tempfile.TemporaryDirectory() as t:
        model = Path(t) / "gradient.onnx"
        out = camel(str(model))
        found = re.search(r"lang_gradient ([-0-9.e+]+)", out)
        if found is None or "exported" not in out:
            raise SystemExit(f"the program did not export:\n{out}")
        native = float(found.group(1))
        onnx.checker.check_model(onnx.load(str(model)), full_check=True)
        sess = ort.InferenceSession(str(model), providers=["CPUExecutionProvider"])
        name = sess.get_inputs()[0].name
        worst_ref = 0.0
        for x in ([1.0, -2.0], [0.0, 3.0], [-1.5, 0.25], [2.0, 2.0]):
            x = np.array(x, np.float32)
            got = sess.run(None, {name: x})[0]
            err = rel(got, x * x * w)
            worst_ref = max(worst_ref, err)
            print(f"x {x.tolist()}: vs NumPy {err:.2e}")
        at_native = sess.run(None, {name: np.array([1.0, -2.0], np.float32)})[0]
        worst_native = abs(float(np.mean(at_native)) - native) / max(1.0, abs(native))
    ok = worst_ref < TOL and worst_native < TOL
    print(f"ort library gradient: worst vs NumPy {worst_ref:.2e}, vs native {worst_native:.2e}")
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
