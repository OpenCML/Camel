# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Reads the capture table: for each sample, what the language needs, what JAX under `jit` needs, and
what `torch.compile` does to the same program.

The samples are ports of public code, taken a few functions at a time; each port names its source,
commit and license. The three columns describe one program read three ways, and no interpreter here
has both jax and torch, so the columns are read by two: the JAX column under the interpreter that has
jax, the torch column under the one that has torch. `--column` picks what this process reads.

The Lang column is the table's premise: the language's loops are language constructs, not Python
control flow, so a loop whose length the run decides is captured as written. The column states that
reading; it does not compare the three systems.

The torch column's `explain` readings are the loose tracing mode: `torch._dynamo.explain` reports
without lowering, and `torch.compile` with its default backend also lowers. On this workstation that
backend fails for want of a C++ compiler (`InvalidCxxCompiler`, `(None, 'g++')`), which is a fact
about the machine and not about these programs; the build host has g++ 12.3.0 but no torch, so the
question is open there rather than answered.

A cell that cannot be read in the program''s original form is read in the form the tool needs, and
carries `form: rewritten` with what was changed. A rewritten reading never fills an original cell.
"""
import argparse
import json
import pathlib
import re
import subprocess
import sys
import traceback

HERE = pathlib.Path(__file__).resolve().parent
SAMPLES = HERE / "capture_samples.json"

TORCH_COLUMN = """
import json, sys, torch
sys.path.insert(0, {here!r})
import torch_column
print("TORCH_JSON " + json.dumps(torch_column.read({name!r})))
"""


def read_manifest():
    return json.loads(SAMPLES.read_text(encoding="utf-8"))


# ------------------------------------------------------------------------------------------------
# Lang column. Read the port's control flow: a loop whose length the run decides is the shape the
# language keeps as written, and an effect in a loop body is the other half of the question. There is
# no Camel translation of these ports, so what this column says is which construct the translation
# would have to carry, and the line it is on.

LOOP = re.compile(r"^\s*(while|for)\b")


def lang_column(port):
    lines = (HERE / port).read_text(encoding="utf-8").splitlines()
    loops = [(i + 1, line.strip()) for i, line in enumerate(lines) if LOOP.search(line)]
    breaks = [(i + 1, line.strip()) for i, line in enumerate(lines) if re.match(r"^\s*(if .*)?break\b", line)]
    effects = [
        (i + 1, line.strip())
        for i, line in enumerate(lines)
        if re.search(r"^\s*(print|episode|optimizer\.step|backward)\b", line)
    ]
    data_dependent = [pos for pos, text in loops if text.startswith("while")] or [
        pos for pos, _ in breaks if pos
    ]
    return {
        "loops": loops,
        "breaks": breaks,
        "effects": effects,
        "needs_rewrite": False,
        "why": "the language's loops are as long as the run's, so a loop whose length the data "
        "decides is written as it stands; no directive or staged call is needed",
        "evidence": [f"{pos}: {text}" for pos, text in (loops[:2] + breaks[:2])],
        "data_dependent_lines": data_dependent[:4],
    }


# ------------------------------------------------------------------------------------------------
# JAX column: trace the twin as written. A loop whose length is the run's raises, and the exception
# is the reading; the twin's rewritten form is then traced to show what `jit` needs instead.


def jax_column(sample, form):
    import jax
    import jax.numpy as jnp
    import jax_twins as twins

    out = {"interpreter": sys.executable, "jax": jax.__version__, "form": form}
    name = sample["jax"] if form == "original" else sample["jax_rewritten"]
    fn = getattr(twins, name)
    args = build_jax_args(sample, jnp)
    try:
        # The size arguments are Python ints the loop bounds are read from; traced, `arange` would
        # ask for a concrete stop and the trace would stop on the harness instead of the program.
        static = tuple(i for i, a in enumerate(args) if isinstance(a, int))
        traced = jax.jit(lambda *a: fn(*a), static_argnums=static)(*args)
        jax.block_until_ready(traced)
        out["jit_ok"] = True
        out["needs_rewrite"] = False
    except Exception as exc:  # the exception is the reading
        out["jit_ok"] = False
        out["needs_rewrite"] = True
        out["exception"] = type(exc).__name__
        out["message"] = " ".join(str(exc).split())[:400]
        out["traceback_tail"] = [" ".join(l.split()) for l in traceback.format_exc().splitlines()[-6:]]
    return out


def build_jax_args(sample, jnp):
    kind = sample["args"]
    if kind == "reinforce":
        return (jnp.zeros(20, dtype=jnp.float64), 8)
    if kind == "generate":
        return (
            jnp.zeros(8 * 32 + 8 * 32, dtype=jnp.float64),
            jnp.zeros((1, 2), dtype=jnp.int64),
            4,
        )
    if kind == "odeint":
        return (jnp.array([0.7], dtype=jnp.float64), 1.0)
    raise SystemExit(f"no argument builder for {kind}")


# ------------------------------------------------------------------------------------------------


def torch_column(sample):
    code = TORCH_COLUMN.format(here=str(HERE), name=sample["name"])
    proc = subprocess.run([sys.executable, "-c", code], capture_output=True, text=True, cwd=str(HERE))
    out = {"interpreter": sys.executable}
    for line in proc.stdout.splitlines():
        if line.startswith("TORCH_JSON "):
            out.update(json.loads(line[len("TORCH_JSON "):]))
    if "graph_break_count" not in out:
        out["failed"] = True
        out["stdout"] = proc.stdout[-600:]
        out["stderr"] = proc.stderr[-600:]
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--column", default="all", choices=["lang", "jax", "torch", "all"])
    ap.add_argument("--form", default="original", choices=["original", "rewritten"])
    ap.add_argument("--only", default="")
    ap.add_argument("--out", default="")
    args = ap.parse_args()

    wanted = [n for n in args.only.split(",") if n]
    table = {}
    for sample in read_manifest()["samples"]:
        if wanted and sample["name"] not in wanted:
            continue
        row = {"source": sample["source"], "what": sample["what"]}
        if args.column in ("lang", "all"):
            row["lang"] = lang_column(sample["port"])
        if args.column in ("jax", "all"):
            try:
                row["jax"] = jax_column(sample, args.form)
            except Exception as exc:
                row["jax"] = {"failed": True, "error": f"{type(exc).__name__}: {exc}"}
        if args.column in ("torch", "all"):
            try:
                row["torch"] = torch_column(sample)
            except Exception as exc:
                row["torch"] = {"failed": True, "error": f"{type(exc).__name__}: {exc}"}
        table[sample["name"]] = row

    text = json.dumps(table, indent=2, sort_keys=True)
    print(text)
    if args.out:
        pathlib.Path(args.out).write_text(text + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()