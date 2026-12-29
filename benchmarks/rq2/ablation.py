# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Cumulative ablation of local rewriting on the `mlp` training program (benchmarks/README.md,
section "RQ2 ablation").

One command runs every configuration once and writes, under --out:
  segments.csv     per configuration: the program's segments in milliseconds (or why one is not measurable)
  consistency.csv  per configuration: whether its outputs equal the C0 outputs, value for value
  logs/            the raw command, stdout, stderr and profile of every run

    python3 benchmarks/rq2/ablation.py --camel <path to camel> --out <dir> [--reps 10] [--warmup 2] [--no-profile]

Configurations (each is the previous one plus one more local rewrite):
  C0  std::macro std::fvm
  C1  std::macro std::jit                       (`#jit` is not a declared tag yet: see the c1_tag row)
  C2  std::macro tiles::compile std::jit        with `#on(tiles::gpu(0))` on `forward`; needs a CUDA device
  C3  inference function exported to ONNX and run by ONNX Runtime (the run side is not in the language)

Segments of the training workload (one process, `std::profile` between the rewrites and the scheduler):
  read_data     time inside tensor:load_npy_* and env:get_env (weights, input, environment)
  scalar        time inside the scalar operators (`:op/*`, `:str/*`, `time:now`)
  tensor_ops    time inside the other tensor: and nn: operators except saving the parameters
  step_ms       median wall time of one timed training step, as the program's own driver reports it
  eval_ms       median wall time of one forward pass of the same program (inference workload)
  passes_ms    time of the passes written before the scheduler (std::macro, tiles::compile, std::profile)
  handoff       not measurable: the language cannot run an ONNX model yet
"""

from __future__ import annotations

import argparse
import csv
import json
import os
import re
import shutil
import statistics
import subprocess
import sys
from pathlib import Path
from typing import Dict, List, Optional, Tuple

import numpy as np

HERE = Path(__file__).resolve().parent
BENCH = HERE.parent
sys.path.insert(0, str(BENCH))

from common.weights import generate  # noqa: E402
from common.models import MODELS  # noqa: E402

MODEL = "mlp"
MODEL_SRC = BENCH / MODEL / "model.cml"
FORWARD_HEAD = "with <m: Mlp>\nfunc forward"
TIME_IMPORT = "import { now } from time\n"

CONFIGS: Dict[str, dict] = {
    "C0": {"passes": ["std::macro", "std::fvm"], "tag": None},
    "C1": {"passes": ["std::macro", "std::jit"], "tag": None},
    "C2": {
        "passes": ["std::macro", "tiles::compile", "std::jit"],
        "tag": "#on(tiles::gpu(0))",
        "imports": "import tiles\n",
        "stem": "gpu",
    },
}

SEGMENT_COLUMNS = [
    "config", "status", "read_data_ms", "scalar_ms", "tensor_ops_ms", "step_ms", "eval_ms",
    "passes_ms", "handoff_ms", "note",
]
SEGMENT_NOTE = (
    "evaluation is the forward pass timed alone (inference workload), it is not separable inside the training run; "
    "handoff exists only for C3"
)


def variant_source(tag: Optional[str], out_dir: Path, *, imports: str = "", stem: Optional[str] = None) -> Path:
    """The model source with `tag` written on `forward`; the untagged model is used as it stands."""
    if tag is None:
        return MODEL_SRC
    text = MODEL_SRC.read_text()
    assert text.count(FORWARD_HEAD) == 1, "forward is no longer where the tag is written"
    if imports:
        assert text.count(TIME_IMPORT) == 1, "the timed import is no longer the one place the tag's imports go"
        text = text.replace(TIME_IMPORT, TIME_IMPORT + imports)
    path = out_dir / f"model_{stem or tag.lstrip('#')}.cml"
    path.write_text(text.replace(FORWARD_HEAD, f"{tag}\n{FORWARD_HEAD}"))
    return path


def environment(camel: Path, extra: Dict[str, str], threads: int, warmup: int, reps: int) -> Dict[str, str]:
    art = BENCH / "artifacts" / MODEL
    env = dict(os.environ)
    env.setdefault("CAMEL_HOME", str(camel.resolve().parent.parent))
    env["CAMEL_PACKAGES"] = str(BENCH / "common")
    env.update(
        CAMEL_BENCH_WEIGHTS=str(art / "weights"),
        CAMEL_BENCH_INPUT=str(art / "input.npy"),
        CAMEL_BENCH_THREADS=str(threads),
        CAMEL_BENCH_WARMUP=str(warmup),
        CAMEL_BENCH_REPS=str(reps),
    )
    env.update(extra)
    return env


def run(cmd: List[str], env: Dict[str, str], log: Path, timeout: int = 1800) -> Tuple[int, str, str]:
    proc = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=timeout, cwd=BENCH / MODEL)
    log.parent.mkdir(parents=True, exist_ok=True)
    shown = {k: v for k, v in sorted(env.items()) if k.startswith("CAMEL_")}
    log.write_text(
        f"# cmd: {' '.join(cmd)}\n# env: {json.dumps(shown)}\n# exit: {proc.returncode}\n"
        f"# ---- stdout ----\n{proc.stdout}\n# ---- stderr ----\n{proc.stderr}"
    )
    return proc.returncode, proc.stdout, proc.stderr


def bench_lines(stdout: str, key: str) -> List[float]:
    return [float(m) for m in re.findall(rf"^CAMEL_BENCH {key}=(\S+)", stdout, re.M)]


def pass_ms(stdout: str) -> float:
    """Sum of the pass lines of the profile's compilation table (the passes before the scheduler's run)."""
    total = 0.0
    for name, val, unit in re.findall(r"^\s+pass (\S+).*?\s+([\d.]+) (ms|µs|s)\s*$", stdout, re.M):
        if name in ("std::fvm", "std::jit", "std::nvm", "std::prl"):
            continue
        total += float(val) * {"s": 1000.0, "ms": 1.0, "µs": 0.001}[unit]
    return total


def classify(rows: List[dict]) -> Dict[str, float]:
    seg = {"read_data": 0.0, "scalar": 0.0, "tensor_ops": 0.0, "other": 0.0}
    for r in rows:
        uri, ms = r["uri"], r["ns"] / 1e6
        if uri.startswith("tensor:load_npy") or uri == "env:get_env":
            seg["read_data"] += ms
        elif uri.startswith(":op/") or uri.startswith(":str/") or uri == "time:now":
            seg["scalar"] += ms
        elif uri in ("nn:save_params", ":io/println") or uri.startswith("tensor:save"):
            seg["other"] += ms
        elif uri.startswith("tensor:") or uri.startswith("nn:"):
            seg["tensor_ops"] += ms
        else:
            seg["other"] += ms
    return seg


def gpu_probe(camel: Path, model: Path, env: Dict[str, str], out: Path) -> str:
    """The program's own answer to "is there a device": naming device 0 either runs or is refused."""
    code, so, se = run([str(camel), "--devices", "0", str(model), "std::macro", "tiles::compile", "std::fvm"],
                       {**env, "CAMEL_BENCH_WORKLOAD": "train", "CAMEL_BENCH_REPS": "1", "CAMEL_BENCH_WARMUP": "1"},
                       out / "logs" / "gpu_probe.log")
    first = next((ln for ln in (so + se).splitlines() if "DeviceUnavailable" in ln), "")
    return first.strip() if code != 0 else ""


def run_config(name: str, spec: dict, camel: Path, out: Path, args, gpu_missing: str) -> Tuple[dict, dict]:
    """Run the training workload (profiled) and the inference workload of one configuration."""
    model = variant_source(spec["tag"], out, imports=spec.get("imports", ""), stem=spec.get("stem"))
    work = out / "outputs" / name
    shutil.rmtree(work, ignore_errors=True)
    (work / "params").mkdir(parents=True)
    row = {"config": name, "status": "ran", "handoff_ms": "not measurable", "note": SEGMENT_NOTE}
    if name == "C2" and gpu_missing:
        row["status"] = "no GPU here, not measured"
    passes = list(spec["passes"])
    train_env = environment(camel, {"CAMEL_BENCH_WORKLOAD": "train", "CAMEL_BENCH_PARAMS": str(work / "params")},
                            args.threads, args.warmup, args.reps)
    profile_json = work / "profile.json"
    if args.no_profile:
        pipeline = passes
    else:
        pipeline = passes[:-1] + [f'std::profile top=0 json="{profile_json}"'] + passes[-1:]
    code, so, se = run([str(camel), str(model), *pipeline], train_env, out / "logs" / f"{name}_train.log")
    if code != 0:
        row["status"] = f"refused: {(se or so).strip().splitlines()[0][:200] if (se or so).strip() else code}"
        return row, {}
    steps = bench_lines(so, "latency_ms")
    row["step_ms"] = round(statistics.median(steps), 4) if steps else ""
    if profile_json.exists():
        seg = classify(json.loads(profile_json.read_text())["operator_rows"])
        row["read_data_ms"] = round(seg["read_data"], 4)
        row["scalar_ms"] = round(seg["scalar"], 4)
        row["tensor_ops_ms"] = round(seg["tensor_ops"], 4)
        row["passes_ms"] = round(pass_ms(so), 4)
    infer_env = environment(camel, {"CAMEL_BENCH_OUTPUT": str(work / "forward.npy")},
                            args.threads, args.warmup, args.reps)
    code, so2, se2 = run([str(camel), str(model), *passes], infer_env, out / "logs" / f"{name}_infer.log")
    if code != 0:
        row["status"] = f"inference refused: {(se2 or so2).strip().splitlines()[0][:200]}"
    else:
        ev = bench_lines(so2, "latency_ms")
        row["eval_ms"] = round(statistics.median(ev), 4) if ev else ""
    return row, {"params": work / "params", "forward": work / "forward.npy"}


def compare(ref: Dict[str, Path], other: Dict[str, Path]) -> Tuple[str, float]:
    """("same" or "different", largest absolute difference) over the final parameters and the inference output."""
    worst, same = 0.0, True
    pairs = [(ref["forward"], other["forward"])]
    for p in sorted(ref["params"].glob("*.npy")):
        pairs.append((p, other["params"] / p.name))
    for a, b in pairs:
        if not a.exists() or not b.exists():
            return "missing output", float("nan")
        x, y = np.load(a), np.load(b)
        same &= x.shape == y.shape and bool(np.array_equal(x, y))
        worst = max(worst, float(np.max(np.abs(x.astype(np.float64) - y.astype(np.float64)))) if x.shape == y.shape else float("inf"))
    return ("same" if same else "different"), worst


def run_c3(camel: Path, out: Path, args, ref: Dict[str, Path]) -> Tuple[dict, dict]:
    """C3: export the inference function (CAMEL_BENCH_EXPORT) and run it with ONNX Runtime from Python."""
    row = {"config": "C3", "status": "waits for the ONNX run", "handoff_ms": "not measurable", "note": SEGMENT_NOTE}
    cons = {"config": "C3", "outputs_vs_C0": "not run", "max_abs_diff": "", "note": ""}
    onnx_path = out / "outputs" / "C3" / "mlp_forward.onnx"
    onnx_path.parent.mkdir(parents=True, exist_ok=True)
    code, so, se = run([str(camel), str(MODEL_SRC)], environment(camel, {"CAMEL_BENCH_EXPORT": str(onnx_path)},
                       args.threads, args.warmup, args.reps), out / "logs" / "C3_export.log")
    if code != 0 or not onnx_path.exists():
        row["status"] = f"export refused: {(se or so).strip()[:200]}"
        return row, cons
    try:
        import onnxruntime as ort
    except ImportError:
        row["note"] += "; onnxruntime is not installed here, the exported file was not run"
        return row, cons
    x = np.load(BENCH / "artifacts" / MODEL / "input.npy")
    sess = ort.InferenceSession(str(onnx_path), providers=["CPUExecutionProvider"])
    feed = {sess.get_inputs()[0].name: x}
    y = sess.run(None, feed)[0]
    import time
    times = []
    for _ in range(args.reps):
        t0 = time.perf_counter()
        sess.run(None, feed)
        times.append((time.perf_counter() - t0) * 1000.0)
    row["status"] = "export ran; ORT run driven from Python (the language has no run side yet)"
    row["eval_ms"] = round(statistics.median(times), 4)
    ref_y = np.load(ref["forward"])
    cons["outputs_vs_C0"] = "same" if np.array_equal(ref_y, y) else "different"
    cons["max_abs_diff"] = float(np.max(np.abs(ref_y.astype(np.float64) - y.astype(np.float64))))
    cons["note"] = "inference at the initial weights only; the training step is not part of C3"
    return row, cons


def tag_probe(camel: Path, out: Path, args) -> dict:
    """The `#jit` tag on `forward`, as the design writes C1: is it accepted today?"""
    model = variant_source("#jit", out)
    env = environment(camel, {"CAMEL_BENCH_WORKLOAD": "train", "CAMEL_BENCH_REPS": "1", "CAMEL_BENCH_WARMUP": "1"},
                      args.threads, 1, 1)
    code, so, se = run([str(camel), str(model), "std::macro", "std::jit"], env, out / "logs" / "C1_tag.log")
    diag = next((ln.strip() for ln in (so + se).splitlines() if "error" in ln.lower()), "")
    return {"config": "C1_tag", "status": "accepted" if code == 0 else "refused", "note": diag}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--camel", required=True, help="path of the camel binary")
    ap.add_argument("--out", required=True, help="directory for the CSVs and logs")
    ap.add_argument("--reps", type=int, default=10)
    ap.add_argument("--warmup", type=int, default=2)
    ap.add_argument("--threads", type=int, default=os.cpu_count() or 1)
    ap.add_argument("--no-profile", action="store_true", help="skip std::profile (only step_ms and eval_ms)")
    args = ap.parse_args()
    camel, out = Path(args.camel).resolve(), Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    generate(MODELS[MODEL])
    probe_env = environment(camel, {}, args.threads, args.warmup, args.reps)

    c2 = CONFIGS["C2"]
    gpu_missing = gpu_probe(
        camel,
        variant_source(c2["tag"], out, imports=c2["imports"], stem=c2["stem"]),
        probe_env,
        out,
    )
    seg_rows, outputs = [], {}
    for name, spec in CONFIGS.items():
        row, outs = run_config(name, spec, camel, out, args, gpu_missing)
        seg_rows.append(row)
        outputs[name] = outs

    cons_rows = []
    ref = outputs.get("C0")
    for name in ("C0", "C1", "C2"):
        if not ref or not outputs.get(name):
            cons_rows.append({"config": name, "outputs_vs_C0": "not run", "max_abs_diff": "", "note": ""})
            continue
        verdict, diff = compare(ref, outputs[name])
        note = "final parameters and inference output"
        if name == "C2" and gpu_missing:
            note += f"; ran on the host fallback: {gpu_missing}"
        cons_rows.append({"config": name, "outputs_vs_C0": verdict, "max_abs_diff": diff, "note": note})
    if ref:
        c3_row, c3_cons = run_c3(camel, out, args, ref)
        seg_rows.append(c3_row)
        cons_rows.append(c3_cons)
    probe = tag_probe(camel, out, args)
    seg_rows.append({"config": probe["config"], "status": probe["status"], "note": probe["note"]})

    with open(out / "segments.csv", "w", newline="") as f:
        w = csv.DictWriter(f, SEGMENT_COLUMNS, restval="")
        w.writeheader()
        w.writerows(seg_rows)
    with open(out / "consistency.csv", "w", newline="") as f:
        w = csv.DictWriter(f, ["config", "outputs_vs_C0", "max_abs_diff", "note"], restval="")
        w.writeheader()
        w.writerows(cons_rows)
    for r in seg_rows:
        print({k: v for k, v in r.items() if k != "note"})
    for r in cons_rows:
        print({k: v for k, v in r.items() if k != "note"})
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
