"""The onnx::export_model translation pass against the onnx.export_model convenience entry.

  equiv    each program is exported twice: by the operator (`camel m.cml` runs
           the program, which saves the model it asked `model` for) and by the
           pipeline `camel m.cml std::macro std::opt onnx::export_model` (its
           parameter out names the file; the program is not executed). A program
           whose `main` is the function the pass translates has no run of its
           own to be the operator door: its companion case -- named in
           SAVED_DOORS -- is that door, and it asks for the same function. Both
           models must pass onnx.checker.check_model(full_check=True) and give
           bit-identical ONNX Runtime outputs on the same inputs (numpy array_equal).
  bytes    the two doors into one translation -- the program the pass translates, and the
           program that saves the same function through the operator -- write the same
           model file, byte for byte.
  refuse   pipelines that lack a required simplification are refused: non-zero
           exit, the diagnostic RuntimeDiag::TranslationRefused raised in stage
           pass:onnx::export_model at a source position, and no model file.

Usage: python pass_export.py equiv|bytes|refuse [--keep DIR]
       (equiv needs numpy, onnx and onnxruntime; refuse needs nothing extra)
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
sys.path.insert(0, str(REPO_ROOT / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

# `--camel <path>` names the install this case measures; without it the install is this tree's
# `out/latest/bin/camel`. One rule, in one place: test/tools/camel_arg.py.
EXE, ARGV = camel_from_argv(REPO_ROOT)
# The install that binary lives in: the child is given it as CAMEL_HOME, so the compiler this case
# runs and the standard library it reads are the same install whichever one `--camel` named.
INSTALL = str(Path(EXE).resolve().parents[1])
# The export consumes the graph (see `equiv` below: the program's `println` must not have run), so
# the pipeline ends in `std::nop`: it says that nothing is left to run, and the pipeline does not fall
# through to the default scheduling pass.
PIPELINE = ["std::macro", "std::opt", "onnx::export_model", "std::nop"]
# Plain forward export (closure over the weights, unrolled recursion, shape arithmetic) and a
# training-step export (with_grad + sgd, parameters as graph inputs).
# The rest widen the coverage: an If, dynamic axes, and Adam / batch-norm / conv training steps.
PROGRAMS = [
    "export_fold.cml",
    "export_train_step.cml",
    # The branch is asked twice about the same function: by the pass, through the program that is
    # nothing but that function (`export_branch_pass.cml`), and by the operator, through the
    # companion that saves it from inside (`export_branch_pass_save.cml`, in SAVED_DOORS). The old
    # `export_branch.cml` is a program that does more than compute -- `main` prints and writes the
    # model with `onnx:save` -- so the pass refuses it by name (`TranslationRefused, 0x0400000B`),
    # which is the rule of the pass; it keeps its own entry in `modules.onnx`, where it is a run.
    "export_branch_pass.cml",
    "export_dynamic.cml",
    "export_train_step_dynamic.cml",
    "export_train_step_adam.cml",
    "export_train_step_bn.cml",
    "export_train_step_conv.cml",
    "export_train_step_frozen.cml",
    "export_dynamic_recursion.cml",
    "export_loop.cml",
    "export_slice_loop.cml",
    "export_var_compound.cml",
    "export_train_step_branch.cml",
    "export_train_step_branch_disjoint.cml",
    "export_train_step_branch_scalar.cml",
    "export_train_step_branch_tensor.cml",
    "export_gated_gru_forward.cml",
    "export_gated_gru_step.cml",
    "export_train_step_dynamic_mean.cml",
    "export_var_local.cml",
    "export_float_array.cml",
    "export_grad_mean.cml",
    "export_grad_matmul_vector.cml",
    "export_linear_recursion.cml",
    "export_loop_values.cml",
]
# A program whose `main` is the function the pass translates (the form the `Model<F>` migration put
# every program in) has no run of its own: running it would need `input`, which the pass supplies.
# Its operator door is the companion case that saves the same function from inside, with the same
# weights, the same example and the same declared shape; `equiv` exports through that door and the
# pair is compared as every other pair is. The key stays in PROGRAMS so the pipeline leg, the label
# and the pipeline-did-not-run assertion are the ones they always were.
SAVED_DOORS = {
    "export_fold.cml": "export_fold_save.cml",
    "export_branch_pass.cml": "export_branch_pass_save.cml",
    "export_dynamic_recursion.cml": "export_dynamic_recursion_save.cml",
    "export_var_compound.cml": "export_var_compound_save.cml",
    "export_var_local.cml": "export_var_local_save.cml",
    "export_float_array.cml": "export_float_array_save.cml",
}

# (program, passes, expected fragment of the message, expected 1-based line of the position)
REFUSALS = [
    ("export_train_step.cml", ["onnx::export_model"], "run std::opt before onnx::export_model", 28),
    ("export_train_step.cml", ["std::opt", "onnx::export_model"], "run std::macro", 24),
    ("export_nontail_recursion.cml", PIPELINE, "several branches decide whether a function calls itself", None),
]
DTYPES = {"tensor(float)": "float32", "tensor(double)": "float64", "tensor(int64)": "int64"}


def camel(args: list, env_extra: dict) -> subprocess.CompletedProcess:
    exe = EXE
    env = {**os.environ, **env_extra}
    env["CAMEL_HOME"] = INSTALL
    return subprocess.run([str(exe), *args], env=env, capture_output=True, text=True, cwd=REPO_ROOT)


def with_out(passes: list, model: Path) -> list:
    """The pass list with the model file given as the parameter out of onnx::export_model."""
    return [f'onnx::export_model out="{model.as_posix()}"' if p == "onnx::export_model" else p for p in passes]


def rel(program: str) -> str:
    return (HERE / program).relative_to(REPO_ROOT).as_posix()


def equiv(out: Path) -> bool:
    import numpy as np
    import onnx
    import onnxruntime as ort

    ok = True
    for program in PROGRAMS:
        stem = Path(program).stem
        by_op, by_pass = out / f"{stem}.export_model.onnx", out / f"{stem}.pass.onnx"
        # The operator door: the program itself, or the companion that saves the same function.
        door = SAVED_DOORS.get(program, program)
        proc = camel([rel(door)], {"ONNX_OUT": str(by_op)})
        if proc.returncode != 0 or not by_op.exists():
            raise SystemExit(f"{door}: export_model run failed:\n{proc.stdout}\n{proc.stderr}")
        proc = camel([rel(program), *with_out(PIPELINE, by_pass)], {"ONNX_OUT": ""})
        if proc.returncode != 0:
            raise SystemExit(f"{program}: pipeline failed:\n{proc.stdout}\n{proc.stderr}")
        # The pass consumes the graph: the program (its println) must not have run.
        lines = [l for l in proc.stdout.splitlines() if l.strip()]
        executed = lines != [f"onnx::export_model: wrote {by_pass.as_posix()}"]
        print(f"{program}: pipeline exit 0, program executed: {executed}")
        ok &= not executed

        for label, path in (("export_model", by_op), ("pass", by_pass)):
            onnx.checker.check_model(str(path), full_check=True)
            ops = [n.op_type for n in onnx.load(str(path)).graph.node]
            print(f"{program}: {label}: onnx.checker full_check ok, {len(ops)} nodes")

        a = ort.InferenceSession(str(by_op), providers=["CPUExecutionProvider"])
        b = ort.InferenceSession(str(by_pass), providers=["CPUExecutionProvider"])
        sig = lambda s: [(i.name, i.type, list(i.shape)) for i in s.get_inputs()]
        if sig(a) != sig(b) or [o.name for o in a.get_outputs()] != [o.name for o in b.get_outputs()]:
            print(f"{program}: graph inputs/outputs differ: {sig(a)} vs {sig(b)}")
            ok = False
            continue
        rng = np.random.default_rng(0)
        for trial in range(3):
            # A dynamic dimension (a name instead of an extent) takes a different size per trial.
            feeds = {
                name: rng.standard_normal(
                    [d if isinstance(d, int) else trial + 2 for d in shape]
                ).astype(DTYPES[ty])
                for name, ty, shape in sig(a)
            }
            # Keep the Adam state in its domain (second moments >= 0, a step count), so the
            # outputs are numbers rather than NaN on both sides.
            for name in feeds:
                if name.startswith("adam_v"):
                    feeds[name] = np.abs(feeds[name])
                elif name == "adam_t":
                    feeds[name] = np.array(trial, dtype=np.int64)
            ya, yb = a.run(None, feeds), b.run(None, feeds)
            for o, u, v in zip(a.get_outputs(), ya, yb):
                diff = float(np.max(np.abs(u.astype(np.float64) - v.astype(np.float64)))) if u.shape == v.shape and u.size else 0.0
                # The two routes must agree exactly, not within a tolerance: a model pair that
                # differs semantically usually differs in the last digit of one output, and a
                # tolerance would swallow exactly that.
                same = bool(np.array_equal(u, v)) and u.dtype == v.dtype
                same = same and u.tobytes() == v.tobytes() and diff == 0.0
                print(
                    f"{program}: trial {trial} output {o.name} shape {list(u.shape)} "
                    f"array_equal {same} max|diff| {diff:.3e}"
                )
                ok &= same
    return ok


# The two doors into one translation: the program the pass translates, and the door that saves the
# same function through the operator. Which door a caller uses must not decide which model it gets
# -- one rule table, not two -- so the two files are compared byte for byte. `export_train_step.cml`
# still makes the request itself, so its operator door is the program (the pass then translates the
# function the request names); the other two were moved to the pass form and their door is the
# companion next door.
BYTE_PAIRS = [
    ("export_minimal.cml", "export_minimal_save.cml"),
    ("export_fold.cml", "export_fold_save.cml"),
    ("export_train_step.cml", "export_train_step.cml"),
    ("export_dynamic_recursion.cml", "export_dynamic_recursion_save.cml"),
    ("export_var_compound.cml", "export_var_compound_save.cml"),
    ("export_var_local.cml", "export_var_local_save.cml"),
    ("export_float_array.cml", "export_float_array_save.cml"),
]


def bytes_same(out: Path) -> bool:
    import hashlib

    ok = True
    for program, saver in BYTE_PAIRS:
        stem = Path(program).stem
        by_save = out / f"{stem}.save.onnx"
        by_pass = out / f"{stem}.pass.onnx"
        proc = camel([rel(saver)], {"ONNX_OUT": str(by_save)})
        if proc.returncode != 0 or not by_save.exists():
            raise SystemExit(f"{saver}: save run failed:\n{proc.stdout}\n{proc.stderr}")
        proc = camel([rel(program), *with_out(PIPELINE, by_pass)], {"ONNX_OUT": ""})
        if proc.returncode != 0 or not by_pass.exists():
            raise SystemExit(f"{program}: pipeline failed:\n{proc.stdout}\n{proc.stderr}")
        a, b = by_save.read_bytes(), by_pass.read_bytes()
        same = len(a) == len(b) and hashlib.sha256(a).digest() == hashlib.sha256(b).digest()
        print(
            f"two entries, one model: {hashlib.sha256(a).hexdigest()} {len(a)} bytes, "
            f"byte-identical: {'PASS' if same else 'FAIL'}"
        )
        if not same:
            first = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
            print(
                f"{program}: pass wrote {hashlib.sha256(b).hexdigest()} {len(b)} bytes, "
                f"first difference at byte {first}"
            )
        ok &= same
    return ok

def refuse(out: Path) -> bool:
    ok = True
    for program, passes, fragment, line in REFUSALS:
        model = out / f"{Path(program).stem}.refused.onnx"
        proc = camel(
            ["--diag-format", "json", rel(program), *with_out(passes, model)],
            {"ONNX_OUT": str(model)},
        )
        label = f"{program} [{' '.join(passes)}]"
        try:
            diags = json.loads(proc.stdout[proc.stdout.index("[") :])
        except ValueError:
            print(f"{label}: no JSON diagnostics in output:\n{proc.stdout}\n{proc.stderr}")
            ok = False
            continue
        d = diags[0]
        start = d["range"]["start"]
        got_line = start["line"] + 1
        checks = {
            "exit non-zero": proc.returncode != 0,
            "name": d["data"]["name"] == "RuntimeDiag::TranslationRefused",
            "stage": d["data"]["stage"] == "pass:onnx::export_model",
            "position": d["data"]["modulePath"].endswith(program)
            and (got_line == line if line else got_line > 1),
            "message": fragment in d["message"],
            "no file": not model.exists(),
        }
        print(
            f"{label}: exit {proc.returncode} name {d['data']['name']} stage {d['data']['stage']} "
            f"at {Path(d['data']['modulePath']).name}:{got_line}:{start['character'] + 1} "
            f"file written: {model.exists()}"
        )
        print(f"  message: {d['message']}")
        for what, passed in checks.items():
            if not passed:
                print(f"  FAILED check: {what}")
                ok = False
    return ok


def main() -> int:
    mode = ARGV[0]
    keep = ARGV[ARGV.index("--keep") + 1] if "--keep" in ARGV else None
    with tempfile.TemporaryDirectory() as t:
        out = Path(keep).resolve() if keep else Path(t)
        out.mkdir(parents=True, exist_ok=True)
        if mode == "equiv":
            ok = equiv(out)
        elif mode == "bytes":
            ok = bytes_same(out)
        elif mode == "refuse":
            ok = refuse(out)
        else:
            raise SystemExit(f"unknown mode {mode}")
    print(f"onnx::export_model {mode}:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
