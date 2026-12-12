"""C7: a trained network as a model -- the same value as the plain call, and its parameters as
initializers.

trained_mlp.cml trains a two-layer network for three gradient-descent steps (the parameters are a
captured struct, not arguments), makes it into a model, saves it and runs it through ONNX Runtime.

This script runs the program and reports, in this order: the value the plain call gives and the value
the runtime gives (they must be equal element for element), and every initializer of the saved model
with its shape and its values -- each trained tensor the program printed has to appear there, which
is what "the parameters are initializers" means.

Usage: python trained_mlp.py   (needs onnx; numpy comes with it)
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
REPO_ROOT = HERE.parents[4]
sys.path.insert(0, str(REPO_ROOT / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

# `--camel <path>` names the install this case measures; without it the install is this tree's
# `out/latest/bin/camel`. One rule, in one place: test/tools/camel_arg.py.
EXE, ARGV = camel_from_argv(REPO_ROOT)
# The install that binary lives in: the child is given it as CAMEL_HOME, so the compiler this case
# runs and the standard library it reads are the same install whichever one `--camel` named.
INSTALL = str(Path(EXE).resolve().parents[1])
PROGRAM = HERE / "trained_mlp.cml"


def camel(cwd: Path) -> str:
    exe = EXE
    env = {**os.environ, "MODEL_DIR": str(cwd)}
    env["CAMEL_HOME"] = INSTALL
    proc = subprocess.run(
        [str(exe), str(PROGRAM), "std::nvm"], cwd=cwd, env=env, capture_output=True, text=True
    )
    if proc.returncode != 0:
        raise SystemExit(f"camel failed:\n{proc.stdout}\n{proc.stderr}")
    return proc.stdout


def numbers(text: str) -> list[float]:
    return [float(v) for v in re.findall(r"-?\d+\.?\d*(?:[eE][-+]?\d+)?", text.split(" ", 1)[1])]


def main() -> int:
    import onnx
    from onnx import numpy_helper

    with tempfile.TemporaryDirectory() as t:
        tmp = Path(t)
        out = camel(tmp)
        lines = {line.split(" ", 1)[0]: line for line in out.splitlines() if line}
        print(out.strip())
        direct = numbers(lines["direct"])
        via = numbers(lines["via_ort"])
        # The network's tanh is a libm call: the interpreter's and ONNX Runtime's last bit need not
        # agree. The reading is the gap itself, pinned at 8 ulp of f64 (~1.8e-15 relative).
        delta = max(abs(a - b) for a, b in zip(direct, via))
        scale = max(abs(a) for a in direct) or 1.0
        rel = delta / scale
        ulp = 2.220446049250313e-16
        same = rel <= 8 * ulp
        print(f"direct {direct} via_ort {via}")
        print(f"delta {delta:.3e} relative {rel:.3e} within 8 ulp: {same}")

        model_path = tmp / "trained_mlp.onnx"
        if not model_path.is_file():
            raise SystemExit("the program saved no model")
        model = onnx.load(str(model_path))
        onnx.checker.check_model(model, full_check=True)
        print("onnx.checker full_check ok")
        inits = {name: numpy_helper.to_array(init) for name, init in
                 ((init.name, init) for init in model.graph.initializer)}
        print(f"initializers: {len(inits)}")
        for name, value in inits.items():
            print(f"initializer {name} shape={list(np.shape(value))} values={value.reshape(-1).tolist()}")

        # The exporter folds a captured matrix into one scalar initializer per value, so the check
        # is per value: every number the program printed for a trained tensor has to be one of the
        # model's initializer values.
        flat = [float(v) for value in inits.values() for v in np.asarray(value).reshape(-1)]
        wanted = ["trained_w1", "trained_b1", "trained_w2", "trained_b2"]
        found = []
        for key in wanted:
            values = numbers(lines[key])
            hits = sum(1 for v in values if any(abs(v - f) <= 1e-12 for f in flat))
            print(f"{key}: {len(values)} value(s), {hits} found among initializer values")
            found.append(hits == len(values) and len(values) > 0)
        ok = same and all(found) and len(inits) >= 4
    print("trained mlp as a model: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())




