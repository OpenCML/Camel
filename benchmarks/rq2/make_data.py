# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Deterministic data and initial parameters for the RQ2 four-section program.

`four_stage.cml` reads what this writes, so the program itself never draws a random number and
never reaches the network; the seed lives here, once:

    benchmarks/artifacts/rq2/x.npy    float32 [N, D]   the dataset's features
    benchmarks/artifacts/rq2/y.npy    float32 [N]      the class of each sample, 0 .. K-1
    benchmarks/artifacts/rq2/w1.npy   float32 [D, H]   the net's first layer
    benchmarks/artifacts/rq2/b1.npy   float32 [H]
    benchmarks/artifacts/rq2/w2.npy   float32 [H, K]   the net's second layer
    benchmarks/artifacts/rq2/b2.npy   float32 [K]
    benchmarks/artifacts/rq2/manifest.json             seed, shapes, dtype, files

The labels are the argmax of a fixed linear teacher over the same features, so the classification
task is learnable and its best achievable loss is small but not zero (the two classes' regions
overlap). The net starts from He-scaled draws with zero biases: a deterministic starting point,
not a good one, so that training has something to do.

Generation uses ``numpy.random.default_rng(seed)``; arrays are drawn in the order above and
written as float32, so the files are identical wherever the same NumPy major version runs.

Usage:  python benchmarks/rq2/make_data.py [--seed N] [--force]
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
BENCH = HERE.parent
OUT = BENCH / "artifacts" / "rq2"

SEED = 20261130
N, D, K, H = 256, 16, 4, 32


def generate(seed: int = SEED, out: Path = OUT, force: bool = False) -> Path:
    """Writes the dataset and the initial parameters; returns the directory."""
    manifest_path = out / "manifest.json"
    names = ["x", "y", "w1", "b1", "w2", "b2"]
    if manifest_path.exists() and not force:
        complete = all(
            # A `.npy` is a 128-byte header plus the payload; anything shorter is not a file.
            (out / f"{name}.npy").is_file() and (out / f"{name}.npy").stat().st_size > 128
            for name in names
        )
        if complete:
            return out

    out.mkdir(parents=True, exist_ok=True)
    rng = np.random.default_rng(seed)

    x = (rng.standard_normal((N, D)) * 1.5 + 0.5).astype(np.float32)
    w_true = rng.standard_normal((D, K)) * 0.8
    b_true = rng.standard_normal(K) * 0.2
    y = np.argmax(x.astype(np.float64) @ w_true + b_true, axis=1).astype(np.float32)

    w1 = (rng.standard_normal((D, H)) / np.sqrt(D)).astype(np.float32)
    b1 = np.zeros(H, dtype=np.float32)
    w2 = (rng.standard_normal((H, K)) / np.sqrt(H)).astype(np.float32)
    b2 = np.zeros(K, dtype=np.float32)

    arrays = {"x": x, "y": y, "w1": w1, "b1": b1, "w2": w2, "b2": b2}
    for name, arr in arrays.items():
        np.save(out / f"{name}.npy", arr)

    (out / "manifest.json").write_text(
        json.dumps(
            {
                "seed": seed,
                "dtype": "float32",
                "samples": N,
                "features": D,
                "classes": K,
                "hidden": H,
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
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--seed", type=int, default=SEED)
    ap.add_argument("--force", action="store_true", help="rewrite the files even if they exist")
    args = ap.parse_args()
    out = generate(args.seed, force=args.force)
    print(f"[rq2] data: {out} (seed {args.seed})")
    return 0


if __name__ == "__main__":
    sys.exit(main())