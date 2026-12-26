#!/usr/bin/env python3
"""A loop state whose initial value states no extent while the body states one of its own.

ort_loop_state_unknown_extent.cml is a linear recursion: its carried state `h` starts as the
model input with a dynamic axis (the declared type states no extent) and every call hands the
next one the two-element `a` (length 2). A one-element input of 0.5 ends the recursion before
its first round -- the state is the initial value, of length 1 -- and a three-element input of
2.0 runs two rounds -- the state is the body's value, of length 2. The length the body states
is therefore not the state's length on every round: every Loop the export builds for that
recursion must state no extent for a carried state, on the body's input or its output, and the
model must pass onnx.checker's full check; the result's extent is the state's, which varies
with the input, so the model's output states none either. On ONNX Runtime, for the input that
runs 0 rounds and the one that runs 2, the result must match both a NumPy reference and Camel's
native run of the same program, in shape and in value. The exporter builds three Loops for the
recursion: the forward one that takes the rounds, the fold of the enclosing expression, and a
third one inside the fold that recomputes the arguments of call number `steps` -- that last
one is where the body's stated length 2 was written onto the state, which is the model input
and so has no stated length.

Usage: python ort_loop_state_unknown_extent.py   (needs numpy, onnx and onnxruntime)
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
PROGRAM = HERE / "ort_loop_state_unknown_extent.cml"
TOL = 2e-5
# `(input, rounds the recursion takes on it)`: `[0.5]` stops before the first round (its sum is
# below the 1.0 the condition asks); `[2, 2, 2]` runs two -- `g`'s sum 6 -> 1.5 -> 0.375 -- and
# each round replaces `h` by `a` and scales the result by 0.5.
CASES = [
    (np.array([0.5], np.float32), 0),
    (np.array([2.0, 2.0, 2.0], np.float32), 2),
]


def reference(x):
    """The recursion of `shrink`: `while sum(g) > 1.0`, `h` becomes `a`, `g` shrinks by 0.25."""
    a = np.array([1.0, 2.0], np.float32)
    h = x.astype(np.float32)
    g = x.astype(np.float32)
    rounds = 0
    while float(np.sum(g)) > 1.0:
        h = a
        g = g * np.float32(0.25)
        rounds += 1
    # Every round taken scales the result by 0.5: the enclosing `* f32(0.5)` of the recursion.
    return h * np.float32(0.5) ** rounds, rounds


def camel(cwd: Path, onnx_out: str) -> None:
    exe = EXE
    env = {**os.environ, "ONNX_OUT": onnx_out}
    env["CAMEL_HOME"] = INSTALL
    proc = subprocess.run([str(exe), str(PROGRAM)], cwd=cwd, env=env, capture_output=True, text=True)
    if proc.returncode != 0:
        raise SystemExit(f"camel failed:\n{proc.stdout}\n{proc.stderr}")


def rel(a, b) -> float:
    b = np.asarray(b, np.float64)
    a = np.asarray(a, np.float64).reshape(b.shape)
    return float(np.abs(a - b).max() / max(1.0, np.abs(b).max()))


def declared_dims(vi) -> list:
    """A tensor ValueInfo's extents: an int where the model states one, a name where it does not."""
    dims = []
    for d in vi.type.tensor_type.shape.dim:
        dims.append(d.dim_value if d.HasField("dim_value") else (d.dim_param or "?"))
    return dims


def loops_of(graph):
    """Every Loop of the model, the ones inside another Loop's body included."""
    for node in graph.node:
        if node.op_type != "Loop":
            continue
        body = next(a.g for a in node.attribute if a.name == "body")
        yield node, body
        yield from loops_of(body)


def check_statements(model) -> list:
    """What the model states about every Loop's carried states: no state extent is a number."""
    loops = list(loops_of(model.graph))
    if len(loops) < 2:
        raise AssertionError(f"expected the recursion as Loops, got {[n.op_type for n in model.graph.node]}")
    statements = []
    for index, (loop, body) in enumerate(loops):
        # Body inputs: iter, cond, then the carried leaves. Body outputs: the condition, then one
        # output per carried leaf.
        states = len(body.input) - 2
        if len(body.output) != states + 1:
            raise AssertionError(
                f"loop {index + 1}: {states} state inputs but {len(body.output) - 1} state outputs")
        for k in range(states):
            for where, vi in (
                (f"loop {index + 1} state {k} input", body.input[2 + k]),
                (f"loop {index + 1} state {k} output", body.output[1 + k]),
            ):
                dims = declared_dims(vi)
                if dims:  # a scalar state (the round counter) states no extent
                    statements.append((where, dims))
    # The value the last Loop hands out is the model's result: its ValueInfo is the model output.
    statements.append(("model output", declared_dims(model.graph.output[0])))
    return statements


def main() -> int:
    import onnx
    import onnxruntime as ort

    ok = True
    with tempfile.TemporaryDirectory() as t:
        tmp = Path(t)
        model_path = tmp / "shrink.onnx"
        np.save(tmp / "x.npy", CASES[0][0])
        camel(tmp, str(model_path))
        model = onnx.load(str(model_path))
        onnx.checker.check_model(model, full_check=True)
        for where, dims in check_statements(model):
            print(f"{where} dims {dims}")
            # The state's length is not one number: the model may name it, not state it.
            ok &= bool(dims) and not isinstance(dims[0], int)
        quiet = ort.SessionOptions()
        quiet.log_severity_level = 3
        sess = ort.InferenceSession(str(model_path), quiet, providers=["CPUExecutionProvider"])
        dims = sess.get_inputs()[0].shape
        out_shape = sess.get_outputs()[0].shape
        print(f"input dims {dims}, output dims {out_shape}")
        ok &= isinstance(dims[0], str) and isinstance(out_shape[0], str)
        rounds = set()
        for x, want_rounds in CASES:
            np.save(tmp / "x.npy", x)
            camel(tmp, "")
            native = np.load(tmp / "native_0.npy")
            got = np.asarray(sess.run(None, {sess.get_inputs()[0].name: x})[0])
            h, count = reference(x)
            same = count == want_rounds
            shapes = got.shape == h.shape == native.shape
            e_ref = rel(got, h)
            e_native = rel(got, native)
            rounds.add(count)
            ok &= same and shapes and e_ref < TOL and e_native < TOL
            print(
                f"input length {len(x)}, {count} rounds: state {got.shape} "
                f"{'ok' if same and shapes else 'MISMATCH'}, vs NumPy {e_ref:.2e}, "
                f"vs native {e_native:.2e}")
        covered = rounds == {0, 2}
        print(f"ort loop state unknown extent: rounds {sorted(rounds)}")
        print("PASS" if ok and covered else "FAIL")
        return 0 if ok and covered else 1


if __name__ == "__main__":
    sys.exit(main())
