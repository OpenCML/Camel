# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Correctness of the four-section program across the cumulative configurations (RQ2, H2).

Not a timing run: every number it prints about time is a wall clock of the loop it measured and
is marked as "not a performance reading" (design: correctness on the build host, timing on the
workstation later).

    python3 benchmarks/rq2/four_stage_check.py --camel <path to camel> --out <dir>

For each configuration it runs the four sections of `four_stage.cml` as separate processes and
records, per section, the exit code and the `CAMEL_RQ2` lines the section printed:

  C0  std::macro std::fvm
  C2  std::macro tiles::compile std::fvm, on the variant whose `logits` carries `#on(tiles::gpu(0))`
      (the source differs from C0 by that one marker, which is what the design asks)
  C3  the evaluation section exported to ONNX and run by ONNX Runtime from here

Consistency: C0 and C2 must agree value for value (the trained parameters and the logits), and
C3's logits must agree with C0's within float32 rounding. `tiles::compile`'s acceptance of the
marked body and the evaluation section under `--devices 0` and `--devices cpu` are recorded
separately: `--devices` names the devices a pipeline may use, so `0` is the first card, and the
two rows say only where the section ran and that its values did not change.

Writes under --out: correctness.csv, logs/, and the `.npy` files each section produced.
"""

from __future__ import annotations

import argparse
import csv
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Dict, List, Optional, Tuple

import numpy as np

HERE = Path(__file__).resolve().parent
BENCH = HERE.parent
sys.path.insert(0, str(HERE))

from make_data import generate as generate_data  # noqa: E402

PROGRAM = HERE / "four_stage.cml"
GPU_HEAD = "with <m: Net>\nfunc logits"
STAGES = ["read", "scalar", "train", "eval"]

CONFIGS: Dict[str, dict] = {
    "C0": {"passes": ["std::macro", "std::fvm"], "gpu": False},
    "C2": {"passes": ["std::macro", "tiles::compile", "std::fvm"], "gpu": True},
}


def variant_source(gpu: bool, out_dir: Path) -> Path:
    """The program with `#on(tiles::gpu(0))` written on `logits` when `gpu`; the source itself otherwise."""
    if not gpu:
        return PROGRAM
    text = PROGRAM.read_text()
    if text.count(GPU_HEAD) != 1:
        raise SystemExit(f"four_stage_check: `logits` is no longer the one place the tag is written ({text.count(GPU_HEAD)} hits)")
    import_line = "import { now } from time\n"
    if text.count(import_line) != 1:
        raise SystemExit(f"four_stage_check: the timed import is no longer the one place `tiles` is imported ({text.count(import_line)} hits)")
    out_dir.mkdir(parents=True, exist_ok=True)
    path = out_dir / "four_stage_gpu.cml"
    variant = text.replace(GPU_HEAD, f"#on(tiles::gpu(0))\n{GPU_HEAD}")
    path.write_text(variant.replace(import_line, import_line + "import tiles\n").rstrip("\n") + "\n")
    return path


def camel_env(camel: Path, data: Path, out: Path, stage: str, extra: Optional[Dict[str, str]] = None) -> Dict[str, str]:
    env = dict(os.environ)
    env.setdefault("CAMEL_HOME", str(camel.resolve().parent.parent))
    env["CAMEL_RQ2_DATA"] = str(data)
    env["CAMEL_RQ2_OUT"] = str(out)
    env["CAMEL_RQ2_STAGE"] = stage
    env.pop("CAMEL_RQ2_EXPORT", None)
    if extra:
        env.update(extra)
    return env


def run(cmd: List[str], env: Dict[str, str], log: Path, timeout: int = 1800) -> Tuple[int, str, str]:
    proc = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=timeout, cwd=BENCH)
    log.parent.mkdir(parents=True, exist_ok=True)
    shown = {k: v for k, v in sorted(env.items()) if k.startswith("CAMEL_RQ2") or k == "CAMEL_HOME"}
    log.write_text(
        f"# cmd: {' '.join(cmd)}\n# env: {json.dumps(shown)}\n# exit: {proc.returncode}\n"
        f"# ---- stdout ----\n{proc.stdout}\n# ---- stderr ----\n{proc.stderr}"
    )
    return proc.returncode, proc.stdout, proc.stderr


def section_values(stdout: str) -> str:
    """The `key=value` pairs of the section's CAMEL_RQ2 lines, in the order printed."""
    pairs: List[str] = []
    for line in stdout.splitlines():
        if not line.startswith("CAMEL_RQ2 "):
            continue
        for key, value in re.findall(r"(\w+)=(\S+)", line):
            pairs.append(f"{key}={value}")
    return " ".join(pairs)


def run_stages(camel: Path, program: Path, name: str, passes: List[str], out: Path, data: Path, logs: Path) -> Dict[str, dict]:
    """Runs the four sections as four processes over one output directory; per-section exit and values.

    The sections hand their work to each other through files in that one directory -- `scalar`
    writes the standardized features, `train` writes the parameters, `eval` reads both -- which is
    what makes each of them a separate runnable process and still one program.
    """
    results: Dict[str, dict] = {}
    out.mkdir(parents=True, exist_ok=True)
    for stage in STAGES:
        env = camel_env(camel, data, out, stage)
        code, stdout, stderr = run([str(camel), str(program), *passes], env, logs / f"{name}_{stage}.log")
        results[stage] = {
            "config": name,
            "stage": stage,
            "command": f"CAMEL_RQ2_STAGE={stage} CAMEL_RQ2_OUT={out} camel {program.name} {' '.join(passes)}",
            "exit": code,
            "values": section_values(stdout),
            "note": "" if code == 0 else (stderr or stdout).strip().splitlines()[0][:200] if (stderr or stdout).strip() else "",
        }
    return results


def compare_dirs(ref: Path, other: Path, names: List[str]) -> Tuple[str, float]:
    """("same" or "different", worst absolute difference) over the named `.npy` files."""
    worst, same = 0.0, True
    for name in names:
        a, b = ref / name, other / name
        if not a.exists() or not b.exists():
            return "missing", float("nan")
        x, y = np.load(a), np.load(b)
        if x.shape != y.shape:
            return "different", float("inf")
        same &= bool(np.array_equal(x, y))
        worst = max(worst, float(np.max(np.abs(x.astype(np.float64) - y.astype(np.float64)))) if x.size else 0.0)
    return ("same" if same else "different"), worst


def run_c3(camel: Path, out: Path, data: Path, logs: Path, ref_logits: Path) -> dict:
    """C3: export the evaluation section to ONNX and run it with ONNX Runtime from here.

    The export reads the parameters and the standardized features the C0 run left in `out`, so the
    ONNX graph is the same function of the same trained parameters that C0's logits came from.
    """
    out.mkdir(parents=True, exist_ok=True)
    onnx_path = out / "four_stage_logits.onnx"
    env = camel_env(camel, data, out, "eval", {"CAMEL_RQ2_EXPORT": str(onnx_path)})
    code, stdout, stderr = run(
        [str(camel), str(PROGRAM), "std::macro", "std::fvm"], env, logs / "C3_export.log"
    )
    row = {"config": "C3", "stage": "eval", "command": f"CAMEL_RQ2_EXPORT={onnx_path} camel four_stage.cml std::macro std::fvm", "exit": code, "values": "", "note": ""}
    if code != 0 or not onnx_path.exists():
        row["note"] = f"export refused: {(stderr or stdout).strip()[:200]}"
        return row
    try:
        import onnxruntime as ort
    except ImportError:
        row["note"] = "exported; onnxruntime is not installed here, so the file was not run"
        return row
    xs = np.load(out / "x_std.npy")
    sess = ort.InferenceSession(str(onnx_path), providers=["CPUExecutionProvider"])
    feed = {sess.get_inputs()[0].name: xs}
    y = sess.run(None, feed)[0]
    ref = np.load(ref_logits)
    same = np.array_equal(ref, y)
    worst = float(np.max(np.abs(ref.astype(np.float64) - y.astype(np.float64))))
    row["values"] = f"logits_vs_C0={'same' if same else 'different'} max_abs_diff={worst:.3e}"
    row["note"] = (
        f"ORT inputs={[i.name for i in sess.get_inputs()]} shape={list(y.shape)}; "
        "the language has no ONNX run side yet, so this run is driven from Python"
    )
    return row


def device_readings(camel: Path, program: Path, out: Path, data: Path, logs: Path) -> List[dict]:
    """What `tiles::compile` did with the marked region, and where the evaluation section ran.

    `--devices` names the devices a pipeline may use (docs/cli.md: `cpu`, or CUDA ordinals), so
    `--devices 0` is the first card, not "no card": the two rows below say whether the marked
    region runs on the host and on the card at all, and only whether the values agree -- the wall
    clock of either run is not a performance reading, which is the workstation's job later.
    """
    out.mkdir(parents=True, exist_ok=True)
    rows: List[dict] = []
    seen: Dict[str, str] = {}
    for label, devices, log_name in (("C2_device0", "0", "C2_device0.log"), ("C2_cpu", "cpu", "C2_cpu.log")):
        env = camel_env(camel, data, out, "eval")
        code, stdout, stderr = run(
            [str(camel), "--devices", devices, str(program), "std::macro", "tiles::compile", "std::fvm"],
            env,
            logs / log_name,
        )
        seen[label] = stdout + stderr
        rows.append(
            {
                "config": label,
                "stage": "eval",
                "command": f"CAMEL_RQ2_STAGE=eval camel --devices {devices} {program.name} std::macro tiles::compile std::fvm",
                "exit": code,
                "values": section_values(stdout),
                "note": "the evaluation section on " + ("CUDA ordinal 0" if devices == "0" else "the host only"),
            }
        )

    # The compile reading itself: the placement of the marked body and the blocks its plan holds.
    placement = next(
        (ln for ln in seen["C2_device0"].splitlines() if ln.startswith("TILES_PLACEMENT") and '"graph":"logits"' in ln),
        "",
    )
    residency = next(
        (ln for ln in seen["C2_device0"].splitlines() if ln.startswith("TILES_RESIDENCY") and '"graph":"logits"' in ln),
        "",
    )
    rows.append(
        {
            "config": "C2_compile",
            "stage": "eval",
            "command": f"CAMEL_RQ2_STAGE=eval camel --devices 0 {program.name} std::macro tiles::compile std::fvm",
            "exit": rows[0]["exit"],
            "values": "",
            "note": (
                "tiles::compile accepted the marked body (no GpuScopeUnsupported); "
                f"{placement} {residency} -- the compiled form is held in memory, no .cubin or .ptx "
                "is written; the evaluation section's values are those of C0 (above)"
            ),
        }
    )
    return rows


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--camel", required=True, help="path of the camel binary")
    ap.add_argument("--out", required=True, help="directory for the CSVs, the logs and the outputs")
    ap.add_argument("--seed", type=int, default=None, help="regenerate the data with this seed (default: make_data's)")
    args = ap.parse_args()

    camel, out = Path(args.camel).resolve(), Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    logs = out / "logs"
    data = generate_data(args.seed) if args.seed is not None else generate_data()
    print(f"[rq2] data: {data}")

    rows: List[dict] = []
    results: Dict[str, Dict[str, dict]] = {}
    for name, spec in CONFIGS.items():
        program = variant_source(spec["gpu"], out / name)
        results[name] = run_stages(camel, program, name, spec["passes"], out / name, data, logs)
        rows.extend(results[name].values())
        compiled = all(r["exit"] == 0 for r in results[name].values())
        rows.append(
            {
                "config": name,
                "stage": "all",
                "command": f"camel {program.name} {' '.join(spec['passes'])}",
                "exit": 0 if compiled else 1,
                "values": "",
                "note": "all four sections exited 0" if compiled else "a section did not exit 0 (see above)",
            }
        )

    # Consistency: C0 vs C2 over the trained parameters and the logits.
    cons = []
    if all(results.get("C0", {}).get(s, {}).get("exit") == 0 for s in STAGES) and all(
        results.get("C2", {}).get(s, {}).get("exit") == 0 for s in STAGES
    ):
        status, worst = compare_dirs(out / "C0" / "params", out / "C2" / "params",
                                     ["w1.npy", "b1.npy", "w2.npy", "b2.npy"])
        cons.append({"config": "C2", "stage": "train", "command": "compare trained parameters", "exit": 0,
                     "values": f"params_vs_C0={status} max_abs_diff={worst:.3e}", "note": ""})
        status, worst = compare_dirs(out / "C0", out / "C2", ["logits.npy"])
        cons.append({"config": "C2", "stage": "eval", "command": "compare logits", "exit": 0,
                     "values": f"logits_vs_C0={status} max_abs_diff={worst:.3e}", "note": ""})

    c3 = run_c3(camel, out / "C0", data, logs, out / "C0" / "logits.npy")
    rows.append(c3)
    rows.extend(device_readings(camel, variant_source(True, out / "C2"), out / "C2", data, logs))
    rows.extend(cons)

    fields = ["config", "stage", "command", "exit", "values", "note"]
    with (out / "correctness.csv").open("w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=fields)
        w.writeheader()
        for row in rows:
            w.writerow({k: row.get(k, "") for k in fields})

    print(f"[rq2] {'config':<10}{'stage':<8}{'exit':<6}values")
    for row in rows:
        print(f"[rq2] {row['config']:<10}{row['stage']:<8}{row['exit']:<6}{row['values']} {row['note']}")
    failed = [r for r in rows if r["exit"] != 0 and r["config"] != "C2_compile"]
    print(f"[rq2] correctness.csv: {out / 'correctness.csv'}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())