#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Gradient time against forward time: Camel's library gradient and JAX's, on the three programs.

This is the timing half of the differentiation readings and is meant for the measurement host, not for a
shared build machine (`check.py` is the counting half and needs no quiet machine).

Steps on the measurement host
  1. Install Camel at a pinned commit (`out/latest` of a Release build) and note `CAMEL_HOME`; install
     `jax` and `jaxlib` (CPU) into a virtual environment and note `pip freeze | grep jax`.
  2. Quiet the host: no other jobs, a fixed CPU frequency policy if the host allows it, and pin the
     process to a set of cores (`taskset -c 2-5 python3 timing.py ...` on Linux, a CPU affinity mask on
     Windows). Both systems then run under the same pin. `--threads 1` also sets the thread counts the two
     systems read (`OMP_NUM_THREADS`, XLA's intra-op threads, Camel's `tensor::set_num_threads` is not
     touched: the programs use 3-wide tensors).
  3. `python3 timing.py --camel $CAMEL_HOME/bin/camel --home $CAMEL_HOME --rounds 300 --processes 7 --out timing.json`
  4. A round is one forward call and one gradient call, interleaved, each timed on its own; the first
     `--warmup` rounds of every process are dropped. Per program and system the script reports the median
     of the per-round ratio gradient/forward, its interquartile range, the 5th-95th percentile, and the
     medians of the two times; over the processes (a fresh Camel process, a fresh Python process) it
     reports the median of the per-process medians and their range. Read the ratio of the medians, not
     the mean.

What is timed
  Camel   `mode=1` of each program: `core` (the pure function, no print, no write) called, and
          `with_grad(core)` (made once before the first round) called; each call timed by `time::timed`
          around the call, in nanoseconds, in the same process.
  JAX     `jax.value_and_grad` of the same function, in two forms: `eager` (Python control flow on concrete
          values; the loop runs as long as the data asks, as in Camel) and `scan` (`jax.jit` of a
          `lax.scan` with a fixed upper bound on the length and a mask; the compile is done before the
          first round and not counted). Forward is the same function without the gradient, in the same
          form; results are `block_until_ready`'d.
  The comparison JAX makes possible is the form the user would write: eager Python for a loop whose
  length the data decides, or the padded scan under `jit`. Both are reported.

Records the versions (Camel build-info, jax, jaxlib, python, numpy), the pin and the number of cores.
"""
import argparse
import json
import os
import re
import statistics
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
PROGRAMS = ["rnn_varlen", "adaptive_ode", "early_stop_train"]


def quantile(xs, q):
    xs = sorted(xs)
    if not xs:
        return float("nan")
    k = (len(xs) - 1) * q
    lo = int(k)
    hi = min(lo + 1, len(xs) - 1)
    return xs[lo] + (xs[hi] - xs[lo]) * (k - lo)


def summarize(fwd, grd):
    ratios = [g / f for f, g in zip(fwd, grd) if f > 0]
    return {
        "rounds": len(ratios),
        "ratio_median": statistics.median(ratios),
        "ratio_iqr": [quantile(ratios, 0.25), quantile(ratios, 0.75)],
        "ratio_p5_p95": [quantile(ratios, 0.05), quantile(ratios, 0.95)],
        "forward_ns_median": statistics.median(fwd),
        "gradient_ns_median": statistics.median(grd),
    }


def camel_process(camel, home, name, rounds, warmup):
    env = dict(os.environ)
    if home:
        env["CAMEL_HOME"] = home
    p = subprocess.run([camel, os.path.join(HERE, name + ".cml"), "std::fvm", "--arg", "mode=1", "--arg", f"reps={rounds}"],
                       capture_output=True, text=True, env=env, cwd=HERE, timeout=3600)
    if p.returncode != 0:
        raise RuntimeError(f"{name}: camel exit {p.returncode}: {p.stderr[:300]}")
    fwd, grd = [], []
    for line in p.stdout.splitlines():
        m = re.match(r"TIME (\d+) (\d+)$", line)
        if m:
            fwd.append(int(m.group(1)))
            grd.append(int(m.group(2)))
    return fwd[warmup:], grd[warmup:]


def jax_process(name, form, rounds, warmup):
    import jax
    import jax.numpy as jnp
    import jax_programs as J

    spec = J.PROGRAMS[name]
    p = jnp.array(spec["p"])
    f = spec[form]
    fwd_fn = jax.jit(f) if form == "scan" else f
    grd_fn = jax.jit(jax.value_and_grad(f)) if form == "scan" else jax.value_and_grad(f)

    def ready(x):
        return jax.tree_util.tree_map(lambda a: a.block_until_ready(), x)

    for _ in range(3):  # compile and warm both
        ready(fwd_fn(p))
        ready(grd_fn(p))
    fwd, grd = [], []
    for _ in range(rounds):
        t0 = time.perf_counter_ns()
        ready(fwd_fn(p))
        t1 = time.perf_counter_ns()
        ready(grd_fn(p))
        t2 = time.perf_counter_ns()
        fwd.append(t1 - t0)
        grd.append(t2 - t1)
    return fwd[warmup:], grd[warmup:]


def over_processes(parts):
    meds = [p["ratio_median"] for p in parts]
    return {"processes": len(parts), "ratio_median_of_medians": statistics.median(meds),
            "ratio_median_range": [min(meds), max(meds)], "per_process": parts}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--camel", default="camel")
    ap.add_argument("--home", default=os.environ.get("CAMEL_HOME", ""))
    ap.add_argument("--rounds", type=int, default=300)
    ap.add_argument("--warmup", type=int, default=20)
    ap.add_argument("--processes", type=int, default=7)
    ap.add_argument("--threads", type=int, default=0, help="1: single-threaded XLA/OpenMP")
    ap.add_argument("--only", default="", help="comma-separated program names")
    ap.add_argument("--out", default="")
    a = ap.parse_args()
    if a.threads:
        os.environ["OMP_NUM_THREADS"] = str(a.threads)
        os.environ["XLA_FLAGS"] = os.environ.get("XLA_FLAGS", "") + f" --xla_cpu_multi_thread_eigen=false intra_op_parallelism_threads={a.threads}"
    import jax
    import numpy

    result = {"env": {"jax": jax.__version__, "numpy": numpy.__version__, "python": sys.version.split()[0],
                      "cores": os.cpu_count(), "affinity": sorted(os.sched_getaffinity(0)) if hasattr(os, "sched_getaffinity") else None,
                      "rounds": a.rounds, "warmup": a.warmup, "processes": a.processes, "threads": a.threads}}
    try:
        import jaxlib
        result["env"]["jaxlib"] = jaxlib.__version__
    except Exception:
        pass
    bi = os.path.join(a.home, "build-info.json") if a.home else ""
    if bi and os.path.exists(bi):
        result["env"]["camel_build_info"] = json.load(open(bi))
    result["programs"] = {}
    for name in (a.only.split(",") if a.only else PROGRAMS):
        entry = {}
        # processes are interleaved between the systems, so a slow minute hits all of them
        parts = {"camel": [], "jax_eager": [], "jax_scan": []}
        for _ in range(a.processes):
            parts["camel"].append(summarize(*camel_process(a.camel, a.home, name, a.rounds, a.warmup)))
            parts["jax_eager"].append(summarize(*jax_process(name, "eager", a.rounds, a.warmup)))
            parts["jax_scan"].append(summarize(*jax_process(name, "scan", a.rounds, a.warmup)))
        for k, v in parts.items():
            entry[k] = over_processes(v)
        result["programs"][name] = entry
        print(f'{name:18} ' + "  ".join(f'{k} grad/fwd {entry[k]["ratio_median_of_medians"]:.2f} '
                                         f'[{entry[k]["ratio_median_range"][0]:.2f}, {entry[k]["ratio_median_range"][1]:.2f}]'
                                         for k in entry))
    if a.out:
        with open(a.out, "w") as fh:
            json.dump(result, fh, indent=1)


if __name__ == "__main__":
    main()
