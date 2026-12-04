# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Deterministic data and initial parameters for the RQ2 MNIST-scale program.

`train.cml` reads what this writes, so the program itself never draws a random number and never
reaches the network; the seed lives here, once and unchanged from `benchmarks/rq2/make_data.py`
(same generator, same drawing order, same dtype):

    benchmarks/artifacts/rq2/mnist/x_train.npy   float32 [N, 784]   train features
    benchmarks/artifacts/rq2/mnist/y_train.npy   float32 [N]        train labels, 0 .. 9
    benchmarks/artifacts/rq2/mnist/x_test.npy    float32 [M, 784]   test features
    benchmarks/artifacts/rq2/mnist/y_test.npy    float32 [M]        test labels, 0 .. 9
    benchmarks/artifacts/rq2/mnist/w1.npy        float32 [784, 256] first layer
    benchmarks/artifacts/rq2/mnist/b1.npy        float32 [256]
    benchmarks/artifacts/rq2/mnist/w2.npy        float32 [256, 10]  second layer
    benchmarks/artifacts/rq2/mnist/b2.npy        float32 [10]
    benchmarks/artifacts/rq2/mnist/manifest.json seed, shapes, dtype, sizes, files

The labels are the argmax of a fixed linear teacher over the same features, so the task is
learnable and its best achievable loss is small but not zero. The net starts from He-scaled draws
with zero biases.

Sizes: `N` (train) and `M` (test) are arguments, because the program's train section is a
mini-batch loop whose cost is set by the batch, while the scalar section's per-sample work and the
inference section's `onnx::run` overhead are set by `N` and `M`. The defaults are the pair the
program's readings are taken at; see the deliverable note for why.

Usage:  python benchmarks/rq2/mnist/make_data.py [--train N] [--test M] [--seed S] [--force]
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
BENCH = HERE.parents[1]
OUT = BENCH / "artifacts" / "rq2" / "mnist"

# The seed of `benchmarks/rq2/make_data.py`, kept: one seed for the two programs' data.
SEED = 20261130
D, K, H = 784, 10, 256
TRAIN, TEST = 40000, 60000


def generate(seed: int = SEED, train: int = TRAIN, test: int = TEST, out: Path = OUT,
             force: bool = False) -> Path:
    """Writes the dataset and the initial parameters; returns the directory."""
    manifest_path = out / "manifest.json"
    names = ["x_train", "y_train", "x_test", "y_test", "w1", "b1", "w2", "b2"]
    if manifest_path.exists() and not force:
        complete = all(
            (out / f"{name}.npy").is_file() and (out / f"{name}.npy").stat().st_size > 128
            for name in names
        )
        if complete:
            return out

    out.mkdir(parents=True, exist_ok=True)
    rng = np.random.default_rng(seed)

    # Drawn in the order the file lists: the same generator and order as the 256-sample program,
    # so a reader can check the recipe against that file.
    x_train = (rng.standard_normal((train, D)) * 1.5 + 0.5).astype(np.float32)
    x_test = (rng.standard_normal((test, D)) * 1.5 + 0.5).astype(np.float32)
    w_true = rng.standard_normal((D, K)) * 0.8
    b_true = rng.standard_normal(K) * 0.2
    # One teacher for both halves: the test set is the same task, not a second draw of the rule.
    y_train = np.argmax(x_train.astype(np.float64) @ w_true + b_true, axis=1).astype(np.float32)
    y_test = np.argmax(x_test.astype(np.float64) @ w_true + b_true, axis=1).astype(np.float32)

    w1 = (rng.standard_normal((D, H)) / np.sqrt(D)).astype(np.float32)
    b1 = np.zeros(H, dtype=np.float32)
    w2 = (rng.standard_normal((H, K)) / np.sqrt(H)).astype(np.float32)
    b2 = np.zeros(K, dtype=np.float32)

    arrays = {"x_train": x_train, "y_train": y_train, "x_test": x_test, "y_test": y_test,
              "w1": w1, "b1": b1, "w2": w2, "b2": b2}
    for name, arr in arrays.items():
        np.save(out / f"{name}.npy", arr)

    manifest_path.write_text(
        json.dumps(
            {
                "seed": seed,
                "dtype": "float32",
                "train_samples": train,
                "test_samples": test,
                "features": D,
                "classes": K,
                "hidden": H,
                "bytes_per_sample": D * 4,
                "files": {name: f"{name}.npy" for name in arrays},
                "shapes": {name: list(arr.shape) for name, arr in arrays.items()},
                "generator": "numpy.random.default_rng(seed), drawn in the order of `files`",
            },
            indent=2,
        )
        + "\n"
    )
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--seed", type=int, default=SEED)
    ap.add_argument("--train", type=int, default=TRAIN)
    ap.add_argument("--test", type=int, default=TEST)
    ap.add_argument("--force", action="store_true", help="rewrite the files even if they exist")
    args = ap.parse_args()
    out = generate(args.seed, args.train, args.test, force=args.force)
    print(f"[rq2-mnist] data: {out} (seed {args.seed}, train {args.train}, test {args.test})")
    return 0


if __name__ == "__main__":
    sys.exit(main())