# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""RQ2-3: the agreement table -- every printed output of each cumulative configuration against C0.

Not a timing run: the one span the program prints (`train_ms`) is left out of the comparison and
named in the summary instead, because a span is a wall clock and not a value the claim is about.

    python3 rq2-3-consistency.py --camel <install>/bin/camel --out <dir>

The cells are fixed by this file: for each configuration the printed keys of C0 plus the two arrays
the sections hand each other (and, for C3, the exported model's logits). Nothing is added or dropped
-- a key this run does not print is written `not_measured` with the reason, and a key the program
prints that is not in the cell list is named in the summary, never turned into a row.
"""

from __future__ import annotations

import argparse
import csv
import hashlib
import json
import os
import platform
import re
import subprocess
import sys
import time
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[3]
BENCH = REPO / "benchmarks"
RQ2 = BENCH / "rq2"
sys.path.insert(0, str(RQ2))

import four_stage_check as fsc  # noqa: E402

PROGRAM = RQ2 / "four_stage.cml"
DATA = BENCH / "artifacts" / "rq2"
STAGES = ["read", "scalar", "train", "eval"]
# `_s` is the seconds `time::timed` prints; `_ns`/`_ms` are the units older prints and the wall-clock
# span use. A span is excluded from the agreement cells whichever unit its key names.
TIMING = re.compile(r"_(ns|ms|us|s)$")

CONFIGS = [
    ("C0", ["std::fvm"], False),
    ("C1", ["std::macro", "std::fvm"], False),
    ("C2", ["std::macro", "jit::compile", "std::fvm"], False),
    ("C3", ["std::macro", "tiles::compile", "std::fvm"], True),
    ("auto", ["std::macro", "std::jit"], False),
]
ARRAYS = ["logits.npy", "x_std.npy"]
DISCRETE = {"samples", "features", "labels", "classes", "steps", "lr", "exported"}


def parse(stdout):
    out = {}
    for line in stdout.splitlines():
        if not line.startswith("CAMEL_RQ2 "):
            continue
        body = line[len("CAMEL_RQ2 "):]
        parts = body.split()
        if not parts:
            continue
        section = parts[0]
        for word in parts[1:]:
            if "=" in word:
                k, v = word.split("=", 1)
                out[(section, k)] = v
    return out


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--camel", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--no-onnx", action="store_true", help="do not export/run the ONNX model; the onnx cell is not_measured")
    a = ap.parse_args()
    camel = Path(a.camel).resolve()
    out = Path(a.out).resolve()
    logs = out / "logs"
    out.mkdir(parents=True, exist_ok=True)
    logs.mkdir(parents=True, exist_ok=True)

    version = subprocess.run([str(camel), "--version"], capture_output=True, text=True).stdout.strip()

    values, notes = {}, {}
    for name, passes, gpu in CONFIGS:
        program = fsc.variant_source(gpu, out / name / "src")
        d = out / name
        d.mkdir(parents=True, exist_ok=True)
        vals = {}
        for stage in STAGES:
            env = fsc.camel_env(camel, DATA, d, stage)
            code, so, se = fsc.run([str(camel), str(program), *passes], env, logs / f"{name}_{stage}.log")
            if code != 0:
                notes[name] = f"{stage} exited {code}: {((se or so).strip().splitlines() or [''])[0][:160]}"
            vals.update(parse(so))
        values[name] = vals

    # C3's exported model, run by ONNX Runtime.
    model = out / "C3" / "four_stage_logits.onnx"
    program = fsc.variant_source(True, out / "C3" / "src")
    env = fsc.camel_env(camel, DATA, out / "C3", "eval", {"CAMEL_RQ2_EXPORT": str(model)})
    code, so, se = fsc.run([str(camel), str(program), "std::macro", "tiles::compile", "std::fvm"], env, logs / "C3_export.log")
    onnx_equal, onnx_note, onnx_logits = None, "", None
    if a.no_onnx:
        onnx_note = "not measured: --no-onnx was given"
    elif code == 0 and model.exists():
        try:
            import onnxruntime as ort
        except Exception as exc:
            onnx_note = f"not measured: onnxruntime unavailable ({exc})"
        else:
            sess = ort.InferenceSession(str(model), providers=["CPUExecutionProvider"])
            feeds = {i.name: np.load(out / "C3" / "x_std.npy").astype(np.float32) for i in sess.get_inputs()}
            onnx_logits = sess.run(None, feeds)[0]
            ref = np.load(out / "C0" / "logits.npy")
            onnx_equal = bool(np.array_equal(np.asarray(onnx_logits).reshape(ref.shape), ref))
            onnx_note = f"providers={','.join(sess.get_providers())} runtime={ort.__version__}"
    else:
        onnx_note = f"export exited {code}"

    # The cell list: C0's printed keys (spans excluded) + the arrays, for every configuration.
    base = [(s, k) for (s, k) in values["C0"] if not TIMING.search(k)]
    cells = [(c, s, k) for c, _, _ in CONFIGS if c != "C0" for (s, k) in base]
    cells += [(c, "arrays", f) for c, _, _ in CONFIGS if c != "C0" for f in ARRAYS]
    cells += [("C3", "onnx", "logits")]

    rows = []
    for config, section, key in cells:
        c0 = values["C0"].get((section, key))
        v = values[config].get((section, key))
        kind = "discrete" if key in DISCRETE else ("float" if v is not None else "unknown")
        row = dict(config=config, section=section, key=key, kind=kind,
                   c0_value="" if c0 is None else c0, value="" if v is None else v,
                   abs_diff="", rel_diff="", agree="", note="")
        if section == "arrays" or section == "onnx":
            row["kind"] = "float_array"
            if section == "onnx":
                row["agree"] = "not_measured" if onnx_equal is None else ("yes" if onnx_equal else "no")
                row["note"] = onnx_note
                got, ref = onnx_logits, np.load(out / "C0" / "logits.npy")
            else:
                pa, pb = out / "C0" / key, out / config / key
                if pa.exists() and pb.exists():
                    got, ref = np.load(pb), np.load(pa)
                    row["agree"] = "yes" if np.array_equal(got, ref) else "no"
                else:
                    got = ref = None
                    row["agree"] = "not_measured"
                    row["note"] = "the file is missing from " + ("C0" if not pa.exists() else config)
            if got is not None and ref is not None:
                ref = np.asarray(ref)
                got = np.asarray(got).reshape(ref.shape)
                d = np.abs(got - ref)
                row["abs_diff"] = repr(float(np.max(d)))
                row["rel_diff"] = repr(float(np.max(d / np.maximum(np.abs(ref), 1e-300))))
        elif c0 is None or v is None:
            row["agree"] = "not_measured"
            row["note"] = "the printed value is missing from " + ("C0" if c0 is None else config)
        elif kind == "discrete":
            row["agree"] = "yes" if v == c0 else "no"
        else:
            d = abs(float(v) - float(c0))
            row["abs_diff"] = repr(d)
            row["rel_diff"] = repr(d / max(abs(float(v)), abs(float(c0)), 1e-300))
            row["agree"] = "yes" if d == 0.0 else "no"
        rows.append(row)

    fields = ["config", "section", "key", "kind", "c0_value", "value", "abs_diff", "rel_diff", "agree", "note"]
    table = out / "rq2-3-consistency.csv"
    with table.open("w", newline="", encoding="utf-8") as fh:
        w = csv.DictWriter(fh, fieldnames=fields)
        w.writeheader()
        for r in rows:
            w.writerow(r)

    known = {(s, k) for (s, k) in base}
    extra = {c: [f"{s}/{k}" for (s, k) in values[c] if (s, k) not in known and not TIMING.search(k)]
             for c, _, _ in CONFIGS}
    tree = subprocess.run(["git", "-C", str(REPO), "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
    dirty = subprocess.run(["git", "-C", str(REPO), "status", "--porcelain", "-uall"], capture_output=True, text=True).stdout
    summary = {
        "program": str(PROGRAM.relative_to(REPO)),
        "program_sha256": sha(PROGRAM),
        "camel": str(camel), "camel_version": version,
        "tree": tree, "dirty": bool(dirty.strip()),
        "host": platform.node(), "platform": platform.platform(), "cpu_count": os.cpu_count(),
        "python": sys.version.split()[0], "numpy": np.__version__,
        "started": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
        "cells": len(rows),
        "per_config": {c: sum(1 for r in rows if r["config"] == c) for c, _, _ in CONFIGS if c != "C0"},
        "agree": {k: sum(1 for r in rows if r["agree"] == k) for k in sorted({r["agree"] for r in rows})},
        "section_failures": notes,
        "timing_keys_excluded": sorted({f"{s}/{k}" for c in values.values() for (s, k) in c if TIMING.search(k)}),
        "extra_printed_keys": {k: v for k, v in extra.items() if v},
        "table_sha256": sha(table),
    }
    (out / "summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(f"[rq2-3] cells={len(rows)} per_config={summary['per_config']} agree={summary['agree']}")
    for k, v in notes.items():
        print(f"[rq2-3] FAIL {k}: {v}")
    print(f"[rq2-3] tree={tree} dirty={summary['dirty']} camel={version}")
    print(f"[rq2-3] table={table}")
    return 0


if __name__ == "__main__":
    sys.exit(main())