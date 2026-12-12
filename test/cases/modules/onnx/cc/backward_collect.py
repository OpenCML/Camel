"""The CC main case, backward half: the residual-reading loop, exported and run on ONNX Runtime.

backward_collect.cml runs a loop whose rounds the budget decides, collects every round's residual
into an array and sums the squared residuals: the loss reads the array, so the residual the reverse
pass reads is the array the Loop hands out. The program prints its own readings (the gradient from
`with_grad`, the same gradient written by hand as a loop from the last residual back, and a central
finite difference), and this script runs it again with ONNX_OUT set to export the forward loop.

Then: onnx.checker's full check, the Loop's own shape (one Loop, its body's operators, the scan
output's length being the run's business), and the model's value on ONNX Runtime against Camel's
native value, within 1e-12 relative -- both sides compute in f64 and the only operations are sums
and products, so a different addition order is at most 4 ulp (8.9e-16 relative).

Usage: python backward_collect.py   (needs numpy, onnx and onnxruntime)
"""

from __future__ import annotations

import os
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[4]
sys.path.insert(0, str(REPO_ROOT / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

# `--camel <path>` names the install this case measures; without it the install is this tree's
# `out/latest/bin/camel`. One rule, in one place: test/tools/camel_arg.py.
EXE, ARGV = camel_from_argv(REPO_ROOT)
# The install that binary lives in: the child is given it as CAMEL_HOME, so the compiler this case
# runs and the standard library it reads are the same install whichever one `--camel` named.
INSTALL = str(Path(EXE).resolve().parents[1])
PROGRAM = HERE / "backward_collect.cml"
TOL = 1e-12

W = np.array([0.5, -1.0, 2.0, 0.25], np.float64)
XS = np.array(
    [
        [1.0, 2.0, 3.0, 4.0],
        [2.0, 0.0, -1.0, 1.0],
        [0.5, 0.5, 0.5, 0.5],
        [-1.0, 1.0, -1.0, 1.0],
        [3.0, 3.0, 3.0, 3.0],
        [0.0, 0.0, 0.0, 0.0],
    ],
    np.float64,
)
TS = np.array([5.0, 0.0, 1.0, -3.0, 5.0, 0.0], np.float64)
BUDGET = np.array([100.0], np.float64)


def camel(cwd: Path, onnx_out: str) -> str:
    exe = EXE
    env = {**os.environ, "ONNX_OUT": onnx_out}
    env["CAMEL_HOME"] = INSTALL
    proc = subprocess.run([str(exe), str(PROGRAM), "std::nvm"], cwd=cwd, env=env, capture_output=True, text=True)
    if proc.returncode != 0:
        raise SystemExit(f"camel failed:\n{proc.stdout}\n{proc.stderr}")
    return proc.stdout


def reading(stdout: str, key: str) -> str:
    for line in stdout.splitlines():
        if line.startswith(key + " "):
            return line[len(key) + 1 :].strip()
    raise SystemExit(f"the program printed no '{key}':\n{stdout}")


def rel(a, b) -> float:
    b = np.asarray(b, np.float64)
    a = np.asarray(a, np.float64).reshape(b.shape)
    return float(np.abs(a - b).max() / max(1.0, np.abs(b).max()))


def loop_fragment(model) -> list[str]:
    """The exported Loop in words: its body's operators and what the body gives back."""
    lines = []
    for node in model.graph.node:
        if node.op_type != "Loop":
            continue
        lines.append(f"loop inputs {list(node.input)}")
        lines.append(f"loop outputs {list(node.output)}")
        for attr in node.attribute:
            if attr.name in ("body", "then_branch", "else_branch"):
                lines.append(f"loop body operators {[n.op_type for n in attr.g.node]}")
                lines.append(f"loop body inputs {[v.name for v in attr.g.input]}")
                lines.append(f"loop body outputs {[v.name for v in attr.g.output]}")
    return lines


def main() -> int:
    import onnx
    import onnxruntime as ort

    with tempfile.TemporaryDirectory() as t:
        tmp = Path(t)
        model_path = tmp / "backward_collect.onnx"
        stdout = camel(tmp, str(model_path))
        native = float(reading(stdout, "value"))
        rounds = reading(stdout, "rounds")
        print(f"native readings: rounds {reading(stdout, 'rounds')}, residuals {reading(stdout, 'residuals')}")
        print(f"native readings: grad {reading(stdout, 'grad')}, by_hand {reading(stdout, 'by_hand')}")
        print(f"native readings: fd_err {reading(stdout, 'fd_err')}, hand_err {reading(stdout, 'hand_err')}")

        model = onnx.load(str(model_path))
        onnx.checker.check_model(model, full_check=True)
        print("onnx.checker full_check ok")
        for line in loop_fragment(model):
            print(line)

        sess = ort.InferenceSession(str(model_path), providers=["CPUExecutionProvider"])
        feed = {}
        names = [i.name for i in sess.get_inputs()]
        feed[names[0]] = W
        feed[names[1]] = XS
        feed[names[2]] = TS
        feed[names[3]] = BUDGET
        got = sess.run(None, feed)
        ort_value = float(np.asarray(got[0], np.float64).reshape(-1)[0])
        e = rel(ort_value, native)
        print(f"camel value {native!r}, ort value {ort_value!r}, relative {e:.2e}")

    ok = e < TOL
    print(f"cc backward ORT: rounds {rounds}, relative {e:.2e}, tolerance {TOL:.0e}")
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())

