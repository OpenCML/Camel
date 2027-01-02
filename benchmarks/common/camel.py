# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Plug-in driver for native Camel configurations (camel_native / camel_fvm / camel_jit).

Runs ``camel <camel_model(model)> [passes...]`` from the program's directory and
parses its stdout. Protocol expected from ``model.cml`` (see README.md):

Environment provided to the Camel process:
  CAMEL_HOME            <repo>/out/latest (unless already set)
  CAMEL_PACKAGES        <repo>/benchmarks/common (the shared camel_bench driver module)
  CAMEL_BENCH_WEIGHTS   absolute path of artifacts/<model>/weights/
  CAMEL_BENCH_INPUT     absolute path of artifacts/<model>/input.npy
  CAMEL_BENCH_OUTPUT    absolute path where the model may save its output .npy
  CAMEL_BENCH_WARMUP    number of untimed warmup iterations
  CAMEL_BENCH_REPS      number of timed iterations
  CAMEL_BENCH_THREADS   thread budget (OMP_NUM_THREADS etc. are also set)
  CAMEL_BENCH_HEADS     attention head count for a program shared between models
  CAMEL_TEST_TMPDIR     inherited: the plan runner's scratch directory for the case; when set, the
                        command line names it as the cache root (`--cache-dir`)

Stdout lines starting with ``CAMEL_BENCH`` carry ``key=value`` pairs:
  CAMEL_BENCH latency_ms=<float>        one line per timed rep (preferred), or a
                                        single summary line, optionally with
                                        p10_ms=<float> p90_ms=<float>
  CAMEL_BENCH compile_ms=<float>        optional: first-call overhead
  CAMEL_BENCH warmup_ms=<float>         optional: total warmup time
  CAMEL_BENCH export_ms=<float>         export mode only (CAMEL_BENCH_EXPORT=<path>):
                                        time spent in onnx.export_model
All other output is ignored.
"""

from __future__ import annotations

import os
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, List, Optional, Sequence

from common.configs import REPO_ROOT, camel_binary, camel_heads, camel_model
from common.memory import run_with_peak_rss
from common.weights import model_dir


@dataclass
class CamelResult:
    latencies_ms: List[float] = field(default_factory=list)
    summary: Dict[str, float] = field(default_factory=dict)
    wall_s: float = 0.0
    peak_rss_kb: Optional[int] = None
    output_path: Optional[Path] = None


def parse_bench_lines(stdout: str) -> CamelResult:
    res = CamelResult()
    for line in stdout.splitlines():
        line = line.strip()
        if not line.startswith("CAMEL_BENCH"):
            continue
        kv = dict(tok.split("=", 1) for tok in line.split()[1:] if "=" in tok)
        for key, val in kv.items():
            try:
                num = float(val)
            except ValueError:
                continue
            if key == "latency_ms":
                res.latencies_ms.append(num)
            else:
                res.summary[key] = num
    return res


def _camel_env(model: str, extra: Dict[str, str]) -> Dict[str, str]:
    """Child environment for running the model's Camel program."""
    mdir = model_dir(model)
    child_env = dict(os.environ)
    child_env.update(extra)
    child_env.setdefault("CAMEL_HOME", str(REPO_ROOT / "out" / "latest"))
    # Models import the shared driver module `camel_bench` from benchmarks/common.
    packages = str(REPO_ROOT / "benchmarks" / "common")
    existing = child_env.get("CAMEL_PACKAGES")
    child_env["CAMEL_PACKAGES"] = packages + (os.pathsep + existing if existing else "")
    child_env["CAMEL_BENCH_WEIGHTS"] = str(mdir / "weights")
    child_env["CAMEL_BENCH_INPUT"] = str(mdir / "input.npy")
    heads = camel_heads(model)
    if heads is not None:
        child_env["CAMEL_BENCH_HEADS"] = str(heads)
    return child_env


def _camel_command(cml: Path, passes: Sequence[str] = (), options: Sequence[str] = ()) -> List[str]:
    """The Camel command line for `cml`: the binary, `options`, the cache root, the program, the passes.

    `options` are switches that take a value and stand before the program (`--spaces block_mb=64`);
    they come first, and the cache root follows them. The plan runner gives every case a scratch
    directory under `tmp/test` and names it `--cache-dir` for a `camel` entry, so no case leaves a
    module cache beside a source in the checkout. A benchmark case starts Camel itself, and the
    runner names the same scratch directory in `CAMEL_TEST_TMPDIR`; the command line built here
    names it as the cache root too. A run by hand has no such variable and keeps the cache beside
    the source, and an option or a pass list that already names `--cache-dir` or `--no-cache`
    keeps that choice.
    """
    root = os.environ.get("CAMEL_TEST_TMPDIR")
    names_cache = any(
        word == "--cache-dir" or word.startswith("--cache-dir=") or word == "--no-cache"
        for word in (*options, *passes)
    )
    cache = ["--cache-dir", root] if root and not names_cache else []
    return [str(camel_binary()), *options, *cache, str(cml), *passes]


def export_onnx(model: str, path: Path) -> float:
    """Export the model's forward function to ONNX via ``onnx.export_model``.

    Returns the export time in seconds as measured inside Camel (weight loading
    and process start-up excluded).
    """
    if path.exists():
        path.unlink()
    env = _camel_env(model, {"CAMEL_BENCH_EXPORT": str(path)})
    cml = camel_model(model)
    returncode, stdout, stderr, _ = run_with_peak_rss(_camel_command(cml), cwd=cml.parent, env=env)
    if returncode != 0 or not path.exists():
        raise RuntimeError(f"camel export exited with {returncode}: {stderr.strip()[-2000:]}")
    res = parse_bench_lines(stdout)
    return res.summary.get("export_ms", float("nan")) / 1000.0


def run_camel(model: str, passes: Sequence[str], threads: int, warmup: int, reps: int, env: Dict[str, str]) -> CamelResult:
    mdir = model_dir(model)
    out_npy = mdir / "camel_output.npy"
    if out_npy.exists():
        out_npy.unlink()
    child_env = _camel_env(
        model,
        {
            **env,
            "CAMEL_BENCH_OUTPUT": str(out_npy),
            "CAMEL_BENCH_WARMUP": str(warmup),
            "CAMEL_BENCH_REPS": str(reps),
            "CAMEL_BENCH_THREADS": str(threads),
        },
    )
    child_env.pop("CAMEL_BENCH_EXPORT", None)
    cml = camel_model(model)
    cmd = _camel_command(cml, passes)
    t0 = time.perf_counter()
    returncode, stdout, stderr, peak_kb = run_with_peak_rss(cmd, cwd=cml.parent, env=child_env)
    wall = time.perf_counter() - t0
    if returncode != 0:
        raise RuntimeError(f"camel exited with {returncode}: {stderr.strip()[-2000:]}")
    res = parse_bench_lines(stdout)
    if not res.latencies_ms:
        raise RuntimeError("camel produced no `CAMEL_BENCH latency_ms=...` line")
    res.wall_s = wall
    res.peak_rss_kb = peak_kb
    res.output_path = out_npy if out_npy.exists() else None
    return res
