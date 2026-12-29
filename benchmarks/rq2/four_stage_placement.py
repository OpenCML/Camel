# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Compare explicit loss and optimizer placement on the same four-stage training program.

    python benchmarks/rq2/four_stage_placement.py --camel <profile camel> --data <rq2 data> --out <new directory>

Each process starts from the original f32 arrays. The zero-step run includes the
two endpoint loss observations and the checkpoint, just like a nonempty run.
The profiler JSON and the TILES_RESIDENCY lines in each log describe the same
process. The CSV records counts, with no wall-clock performance claim.

On the small 200-step workload on an RTX 4060 Ti, tagging SGD alongside logits
reduced transfers from 2215 to 823. Adding an explicit loss region brought device-to-host
traffic from 830104 to 4328 bytes, while synchronizations rose from 809 to 1211.
The logits-only control is retained so these effects can be remeasured independently.

Subtracting the 1-step row from the 2-step row excludes setup and final checkpoint costs.
Before loop-invariant batch residency, the per-step (upload, download) totals in bytes were
(23184, 6800) for logits, (20488, 4096) with SGD, and (20496, 8) with loss and SGD.

The lowered graph accounts for these boundaries. Host SGD reads the four gradient leaves
(2704 bytes in total). Host cross entropy reads scores (4096 bytes) and supplies a cotangent
of the same size to the device pullback. With loss and SGD on the device, a host-visible
loss takes 8 bytes. The other per-step traffic is a 16384-byte batch, two 2048-byte label
buffers and two 8-byte scalar uploads. Hoisting the batch retain removes its steady-state
upload. A CUDA memcpy trace of this last variant confirmed the payload sizes and directions
for the remaining five copies. The graph identifies the corresponding values.

TILES_RESIDENCY describes static placement before outlining. Its crossings cover local
normal-input edges. Calls, closure captures and tuple leaves can transfer values even when
that list is empty. The profiler counts payloads copied. Driver argument tables and fault
buffers appear separately in CUDA traces and are outside this count.
"""

import argparse
import csv
import json
import shutil
from pathlib import Path

import numpy as np

from four_stage_check import PROGRAM, camel_env, run, section_values, variant_source


def replace_once(source, old, new):
    if source.count(old) != 1:
        raise ValueError(f"expected one placement site in {PROGRAM.name}: {old!r}")
    return source.replace(old, new)


def variants(out):
    logits = variant_source(True, out)
    source = logits.read_text()
    step = "func step("
    update = """#on(tiles::gpu(0))
func placed_update(m: Net, g: Net, lr: float) => Net { return sgd(m, g, lr) }

"""
    source = replace_once(source, step, update + step)
    source = replace_once(source, "sgd(m, vg.1, lr)", "placed_update(m, vg.1, lr)")
    optimizer = out / "four_stage_gpu_optimizer.cml"
    optimizer.write_text(source)

    # The float-to-index conversion remains in the caller, in its original argument position.
    head = "with <m: Net>\nfunc cross_entropy"
    loss = """#on(tiles::gpu(0))
func placed_loss(scores: f32[...], labels: int[...]) => float {
    return softmax_cross_entropy(scores, labels)
}

"""
    source = replace_once(source, head, loss + head)
    source = replace_once(source, "softmax_cross_entropy(logits<m>(x), int(y))",
                          "placed_loss(logits<m>(x), int(y))")
    both = out / "four_stage_gpu_loss_optimizer.cml"
    both.write_text(source)
    return {"host": PROGRAM, "logits": logits, "logits_sgd": optimizer, "logits_loss_sgd": both}


def execute(camel, source, device, passes, data, work, stage, steps):
    env = camel_env(camel, data, work, stage, {
        "CAMEL_HOME": str(camel.parent.parent), "CAMEL_PROFILE": "1", "CAMEL_RQ2_STEPS": str(steps)
    })
    log = work / f"{stage}.log"
    code, stdout, _ = run([str(camel), "--devices", device, str(source), *passes], env, log)
    if code:
        raise RuntimeError(f"{stage} exited {code}, see {log}")
    return dict(word.split("=", 1) for word in section_values(stdout).split())


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--camel", type=Path, required=True)
    ap.add_argument("--data", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--steps", type=int, nargs="+", default=[0, 1, 2, 200])
    args = ap.parse_args()
    if not args.steps or any(n < 0 for n in args.steps) or len(set(args.steps)) != len(args.steps):
        ap.error("--steps requires distinct nonnegative counts")
    camel, data, out = (p.resolve() for p in (args.camel, args.data, args.out))
    out.mkdir(parents=True, exist_ok=False)
    sources = variants(out)
    execute(camel, PROGRAM, "cpu", ["std::macro", "std::fvm"], data, out, "scalar", 0)
    rows = []
    names = ("w1", "b1", "w2", "b2")
    initial = [np.load(data / f"{n}.npy") for n in names]
    for steps in args.steps:
        for name, source in sources.items():
            work = out / f"{name}-{steps}"
            (work / "params").mkdir(parents=True)
            shutil.copyfile(out / "x_std.npy", work / "x_std.npy")
            profile = work / "device.json"
            passes = ["std::macro"]
            if name != "host":
                passes.extend(["jit::compile", "tiles::compile"])
            passes.extend(["std::profile", f"json={profile}", "std::fvm"])
            result = execute(camel, source, "cpu" if name == "host" else "0", passes,
                             data, work, "train", steps)
            device = json.loads(profile.read_text())["device_work"]
            loss = float(result["loss_last"])
            params = [np.load(work / "params" / f"{n}.npy") for n in names]
            if name == "host":
                reference, host_loss = params, loss
            if int(result["steps"]) != steps or not np.isfinite(loss) or abs(loss - host_loss) > 1e-6:
                raise ValueError(f"{work.name}: unexpected step count or loss {result}")
            for actual, expected in zip(params, reference):
                if actual.dtype != expected.dtype or actual.shape != expected.shape:
                    raise ValueError(f"{work.name}: parameter shape or dtype changed")
                np.testing.assert_allclose(actual, expected, rtol=1e-6, atol=1e-6)
            updated = any(not np.array_equal(a, b) for a, b in zip(params, initial))
            if updated != (steps > 0) or (name != "host" and device["kernels"] == 0):
                raise ValueError(f"{work.name}: update or device execution missing")
            rows.append(dict(placement=name, steps=steps, loss=loss, updated=updated,
                             **{k: device[k] for k in ("kernels", "transfers", "syncs",
                                                       "to_device_bytes", "to_host_bytes")}))
    with (out / "placement.csv").open("w", newline="") as dest:
        writer = csv.DictWriter(dest, fieldnames=rows[0])
        writer.writeheader()
        writer.writerows(rows)


if __name__ == "__main__":
    main()
