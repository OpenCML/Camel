"""Runs the exported terminal-read loops on ONNX Runtime against Camel's own answers.

Three cases, one program each:
  * `while_collect_map_last.cml`: a comprehension over a `while` stream transforms each round
    (`v * 2`) and asks for `last`; the model must hand out the transformed element, not the source
    loop's final state.
  * `for_while_last_or.cml`: a `for ... while` loop whose input runs no round must take `last_or`'s
    replacement (`-1`), not the initial state.
  * `for_while_last_empty.cml`: a `for ... while` loop read through `last` must fault on an input
    that runs no round, as Camel does, instead of returning the initial state.

Usage: python ort_terminal_read.py --camel <camel>[ --camel-arg ...]  (needs numpy and onnxruntime)
"""

from __future__ import annotations

import os
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np
import onnxruntime as ort

HERE = Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[3]
sys.path.insert(0, str(REPO_ROOT / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

EXE, ARGV = camel_from_argv(REPO_ROOT)
INSTALL = str(Path(EXE).resolve().parents[1])


def run_camel(program: Path, x: np.ndarray, tmp: Path, export: Path | None):
    np.save(tmp / "x.npy", x)
    env = {**os.environ, "CAMEL_HOME": INSTALL}
    if export is not None:
        env["ONNX_OUT"] = str(export)
    else:
        env.pop("ONNX_OUT", None)
    return subprocess.run(
        [str(EXE), str(program), *ARGV], env=env, cwd=tmp, capture_output=True, text=True
    )


def run_ort(model: Path, x: np.ndarray):
    session = ort.InferenceSession(str(model), providers=["CPUExecutionProvider"])
    return session.run(None, {session.get_inputs()[0].name: x})


def main() -> int:
    ok = True
    with tempfile.TemporaryDirectory() as t:
        tmp = Path(t)
        model = tmp / "model.onnx"

        program = HERE / "loop_collect" / "while_collect_map_last.cml"
        for values, expected in (([2.0, 0.0, 0.0, 0.0], [4]), ([4.0, 0.0, 0.0, 0.0], [8])):
            model.unlink(missing_ok=True)
            x = np.array(values, dtype=np.float32)
            proc = run_camel(program, x, tmp, model)
            native = np.load(tmp / "y.npy") if (tmp / "y.npy").exists() else None
            text = proc.stdout + proc.stderr
            refused = (
                proc.returncode != 0
                and "last_arr" in text
                and "no ONNX lowering" in text
            )
            same = (
                native is not None
                and native.tolist() == expected
                and refused
            )
            print(
                f"while map last: x={values} camel {native.tolist() if native is not None else '?'} "
                f"export {'refused' if refused else 'accepted'} {'PASS' if same else 'MISMATCH'}"
            )
            if not same:
                print(text[-2000:])
            ok &= same

        program = HERE / "loop_collect" / "for_while_last_or.cml"
        for values, expected in (([], [-1]), ([1.0, 2.0], [2])):
            model.unlink(missing_ok=True)
            x = np.array(values, dtype=np.float32)
            proc = run_camel(program, x, tmp, model)
            if proc.returncode != 0:
                print(f"for while last_or: camel failed for {values}\n{proc.stdout}\n{proc.stderr}")
                ok = False
                continue
            native = np.load(tmp / "y.npy")
            got = run_ort(model, x)[0]
            same = native.shape == got.shape and np.array_equal(native, got)
            print(
                f"for while last_or: x={values} camel {native.tolist()} ort {got.tolist()} "
                f"{'PASS' if same else 'MISMATCH'}"
            )
            ok &= same

        program = HERE / "loop_collect" / "for_while_last_empty.cml"
        # First export and compare a non-empty input: one round, states ([0], 1).
        model.unlink(missing_ok=True)
        x = np.array([1.0, 0.0, 0.0, 0.0], dtype=np.float32)
        proc = run_camel(program, x, tmp, model)
        if proc.returncode != 0:
            print(f"for while last: camel failed for non-empty input\n{proc.stdout}\n{proc.stderr}")
            ok = False
        else:
            lines = [line.strip() for line in proc.stdout.splitlines()]
            if len(lines) < 2 or lines[0] != "1" or lines[1] != "1":
                print(f"for while last: camel printed {lines}, expected ['1', '1']")
                ok = False
            else:
                got = run_ort(model, x)
                same = np.array_equal(got[0], np.array([0])) and int(got[1]) == 1
                print(
                    f"for while last: non-empty camel 1 1 ort {got[0].tolist()} {int(got[1])} "
                    f"{'PASS' if same else 'MISMATCH'}"
                )
                ok &= same
        # An input that runs no round: Camel's `last` faults, so the model must fault too.
        x = np.array([0.0, 0.0, 0.0, 0.0], dtype=np.float32)
        proc = run_camel(program, x, tmp, None)
        camel_faults = proc.returncode != 0
        try:
            run_ort(model, x)
            ort_faults = False
        except Exception:
            ort_faults = True
        same = camel_faults and ort_faults
        print(
            f"for while last: empty camel rc {proc.returncode} ort {'faults' if ort_faults else 'returns'} "
            f"{'PASS' if same else 'MISMATCH'}"
        )
        ok &= same

    print("ort terminal read:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
