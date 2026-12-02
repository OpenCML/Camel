#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Correctness and residual-size readings of the differentiation programs (counts, no timing).

  python3 check.py --camel <CAMEL_HOME>/bin/camel [--out readings.json]

For each of `rnn_varlen`, `adaptive_ode` and `early_stop_train` the Camel program prints the value and the
gradient three ways (the library's `vjp.with_grad`, the engine's `autodiff.with_grad`, a central difference
of the forward function made in Camel), and this script compares them with the JAX gradient of the same
function (`jax_programs.py`, eager and as a jitted `lax.scan`). Tolerance: an entry passes when the relative
error is at most 1e-5 or the absolute error at most 1e-6. The script also reads

  * the graph facts of the cut (`--trace transforms`: `residuals=`, `tape=`, `invariants=` of the `REINTERP split` lines),
  * the bytes that stay alive for the residuals of a recurrent network of hidden size 64 (`rnn_residual.cml`) beside
    the bytes of the residuals `jax.vjp` keeps for the same function,
  * the refusals and the wrong answers the programs in `refusals/` and `known_defects/` run into.

No clock is read. Needs `jax` (CPU) and `numpy`; runs the Camel programs with `std::fvm` and `std::nvm`.
"""
import argparse
import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

NUM = re.compile(r"[-+]?(?:\d+\.\d*|\.\d+|\d+)(?:[eE][-+]?\d+)?")
PROGRAMS = ["rnn_varlen", "adaptive_ode", "early_stop_train"]
ABS_TOL = 1e-6
REL_TOL = 1e-5


def run_camel(camel, home, args, timeout=900):
    env = dict(os.environ)
    if home:
        env["CAMEL_HOME"] = home
    p = subprocess.run([camel] + args, capture_output=True, text=True, env=env, timeout=timeout, cwd=HERE)
    return p.returncode, p.stdout, p.stderr


def floats(text):
    return [float(x) for x in NUM.findall(text)]


def parse_check(stdout):
    """The tagged lines of one `mode=0` run."""
    out = {}
    for line in stdout.splitlines():
        for tag in ("VALUE", "ENGINE_VALUE", "LIB", "ENGINE", "FD"):
            if line.startswith(tag + " "):
                rest = line[len(tag):]
                # the tensor field names (wh, wx, b, wo) carry no digit, so every number is a datum
                out[tag] = floats(rest)
        m = re.match(r"EFFECT library_writes=(\d+) engine_writes=(\d+)", line)
        if m:
            out["EFFECT"] = (int(m.group(1)), int(m.group(2)))
    return out


def compare(a, b):
    """Entry-wise comparison under the tolerance; `b` is the reference."""
    if len(a) != len(b):
        return {"ok": False, "reason": f"length {len(a)} vs {len(b)}"}
    max_abs = 0.0
    max_rel = 0.0
    ok = True
    for x, y in zip(a, b):
        d = abs(x - y)
        max_abs = max(max_abs, d)
        if abs(y) > ABS_TOL:
            max_rel = max(max_rel, d / abs(y))
        if not (d <= ABS_TOL or d <= REL_TOL * abs(y)):
            ok = False
    return {"ok": ok, "max_rel": max_rel, "max_abs": max_abs, "n": len(a)}


def jax_readings(name):
    import jax
    import jax.numpy as jnp
    import jax_programs as J

    spec = J.PROGRAMS[name]
    p = jnp.array(spec["p"])
    ve, ge = jax.value_and_grad(spec["eager"])(p)
    vs, gs = jax.jit(jax.value_and_grad(spec["scan"]))(p)
    # what jax.vjp keeps for the pullback of the eager function
    _, pullback = jax.vjp(spec["eager"], p)
    leaves = jax.tree_util.tree_leaves(pullback)
    return {
        "value_eager": float(ve), "grad_eager": [float(x) for x in ge],
        "value_scan": float(vs), "grad_scan": [float(x) for x in gs],
        "steps": getattr(spec["eager"], "steps", None),
        "vjp_residual_leaves": len(leaves), "vjp_residual_bytes": int(sum(x.nbytes for x in leaves)),
    }


def split_lines(stdout, stderr):
    keep = []
    for line in (stdout + "\n" + stderr).splitlines():
        if line.startswith("REINTERP split") and "residuals=" in line:
            m = re.search(r"function=(\S+).*?residuals=(\d+)(.*)$", line)
            if m:
                keep.append({"function": m.group(1), "residuals": int(m.group(2)), "rest": m.group(3).strip()})
    return keep


def program_reading(camel, home, name):
    res = {"name": name, "backends": {}}
    jx = jax_readings(name)
    res["jax"] = jx
    for backend in ("std::fvm", "std::nvm"):
        code, out, err = run_camel(camel, home, [os.path.join(HERE, name + ".cml"), backend, "--arg", "mode=0", "--arg", "reps=0"])
        got = parse_check(out)
        entry = {"exit": code}
        if code != 0 or "LIB" not in got:
            entry["error"] = (err.strip().splitlines() or [""])[0]
            res["backends"][backend] = entry
            continue
        entry["value"] = got["VALUE"][0]
        entry["effect_writes"] = got.get("EFFECT")
        entry["lib_vs_fd"] = compare(got["LIB"], got["FD"])
        entry["lib_vs_jax_eager"] = compare(got["LIB"], jx["grad_eager"])
        entry["lib_vs_jax_scan"] = compare(got["LIB"], jx["grad_scan"])
        entry["engine_vs_lib"] = compare(got["ENGINE"], got["LIB"])
        entry["value_vs_jax"] = abs(got["VALUE"][0] - jx["value_eager"])
        entry["value_lib_vs_engine"] = abs(got["VALUE"][0] - got["ENGINE_VALUE"][0])
        entry["jax_eager_vs_scan"] = compare(jx["grad_eager"], jx["grad_scan"])
        res["backends"][backend] = entry
    code, out, err = run_camel(camel, home, ["--trace", "transforms", os.path.join(HERE, name + ".cml"), "std::fvm", "--arg", "mode=0", "--arg", "reps=0"])
    res["split_readings"] = split_lines(out, err)
    return res


def ramp(n, s, o, q):
    return [s * (i % q) + o for i in range(n)]


def jax_rnn_residual(n):
    import jax
    import jax.numpy as jnp

    jax.config.update("jax_enable_x64", True)

    wh = jnp.array(ramp(4096, 0.001, -0.005, 13)).reshape(64, 64)
    wx = jnp.array(ramp(64, 0.0, 0.01, 1))
    b = jnp.array(ramp(64, 0.0, 0.0, 1))
    wo = jnp.array(ramp(64, 0.0, 0.02, 1))
    seq = ramp(n, 0.1, -0.2, 7)

    def f(params):
        wh, wx, b, wo = params
        h = jnp.zeros(64)
        for x in seq:
            h = jnp.tanh(h @ wh + wx * x + b)
        return jnp.sum(jnp.tanh(h) * wo)

    params = (wh, wx, b, wo)
    value, pullback = jax.vjp(f, params)
    leaves = jax.tree_util.tree_leaves(pullback)
    # a pullback keeps the parameters it multiplies by (wh for the matrix product): those leaves are the
    # inputs themselves, not values the forward pass made, and the Camel reading does not count them either
    made = [x for x in leaves if not any(x is q for q in params)]
    return {"value": float(value), "leaves": len(leaves), "bytes": int(sum(x.nbytes for x in leaves)),
            "leaves_made": len(made), "bytes_made": int(sum(x.nbytes for x in made))}


def residual_reading(camel, home):
    rows = []
    for n in (10, 40):
        code, out, err = run_camel(camel, home, [os.path.join(HERE, "rnn_residual.cml"), "std::fvm", "--arg", f"n={n}"])
        row = {"n": n, "exit": code}
        for line in out.splitlines():
            m = re.match(r"RESIDUAL n=(\d+) live_blocks=(\d+) bytes=(\d+)", line)
            if m:
                row.update(live_blocks=int(m.group(2)), bytes=int(m.group(3)))
            m = re.match(r"RESIDUAL forward_only live_blocks=(\d+) bytes=(\d+)", line)
            if m:
                row["control_live_blocks"] = int(m.group(1))
                row["control_bytes"] = int(m.group(2))
            m = re.match(r"RESIDUAL pullback_read value=(\S+)", line)
            if m:
                row["value"] = float(m.group(1))
        row["jax"] = jax_rnn_residual(n)
        rows.append(row)
    return rows


def first_error(stderr):
    for line in stderr.splitlines():
        if line.startswith("error[") or line.startswith("camel:"):
            return line.strip()
    return (stderr.strip().splitlines() or [""])[0]


def probe_reading(camel, home, sub):
    rows = []
    d = os.path.join(HERE, sub)
    for f in sorted(os.listdir(d)):
        if not f.endswith(".cml"):
            continue
        code, out, err = run_camel(camel, home, [os.path.join(d, f), "std::fvm"], timeout=300)
        refusal = [l for l in err.splitlines() if l.startswith("READING_REFUSAL")]
        rows.append({"file": f"{sub}/{f}", "exit": code, "stdout": out.strip()[:600],
                     "error": first_error(err) if code != 0 else "", "reading": refusal[:1]})
    return rows


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--camel", default="camel")
    ap.add_argument("--home", default=os.environ.get("CAMEL_HOME", ""))
    ap.add_argument("--out", default="")
    a = ap.parse_args()
    import jax

    info = {"jax": jax.__version__, "python": sys.version.split()[0]}
    bi = os.path.join(a.home, "build-info.json") if a.home else ""
    if bi and os.path.exists(bi):
        info["camel_build_info"] = json.load(open(bi))
    result = {"env": info, "programs": [program_reading(a.camel, a.home, n) for n in PROGRAMS]}
    result["residual"] = residual_reading(a.camel, a.home)
    result["refusals"] = probe_reading(a.camel, a.home, "refusals")
    result["known_defects"] = probe_reading(a.camel, a.home, "known_defects")
    text = json.dumps(result, indent=1)
    if a.out:
        with open(a.out, "w") as fh:
            fh.write(text)
    else:
        print(text)
    # a short table
    for prog in result["programs"]:
        for backend, e in prog["backends"].items():
            if "lib_vs_fd" not in e:
                print(f'{prog["name"]:18} {backend}: {e.get("error", "failed")}')
                continue
            cells = [f'{k}={"ok" if e[k]["ok"] else "FAIL"} (rel {e[k]["max_rel"]:.1e}, abs {e[k]["max_abs"]:.1e})'
                     for k in ("lib_vs_fd", "lib_vs_jax_eager", "lib_vs_jax_scan", "engine_vs_lib")]
            print(f'{prog["name"]:18} {backend}: ' + "; ".join(cells) + f' effect_writes={e["effect_writes"]}')


if __name__ == "__main__":
    main()
