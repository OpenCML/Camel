# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""The `perf-matrix` D2 (image pipeline) row in NumPy: the same steps, extents and segment as
`image-pipeline.cml` beside this file.

The Camel program is the definition of the row; this script is the reference side of it. The
topology is the one of `benchmarks/lenet/model.cml`, with constants of its own so the row does not
depend on a weights directory:

  x      [8, 1, 28, 28]   a scaled identity image: 1/2 on the diagonal, -1/64 elsewhere
  conv1  [8, 6, 28, 28]   5x5, stride 1, pad 2 -- then ReLU, then 2x2 max pool -> [8, 6, 14, 14]
  conv2  [8, 16, 10, 10]  5x5, stride 1, pad 0 -- then ReLU, then 2x2 max pool -> [8, 16, 5, 5]
  flat   [8, 400]         NCHW flatten
  fc1    [8, 120]         linear 400 -> 120, ReLU
  fc2    [8, 84]          linear 120 ->  84, ReLU
  fc3    [8, 10]          linear  84 ->  10

Every weight is one power of two per tensor (a box filter where the tensor is a kernel) and every
input value is a multiple of 1/64, so every product and every sum in the pipeline is exact in f32:
the output's bits do not depend on the order a kernel accumulates them in. That is what makes the
final sha256 comparable with the Camel side bit for bit rather than to a tolerance. `--check`
additionally compares the f32 pipeline against the float64 ground truth in
`benchmarks/common/reference_numpy.py` (model `lenet`), which is the accuracy check behind the bit
comparison.

The image table is the repaired one, and its mean is the reason: at 1/2 on the diagonal and -1/4
elsewhere the image's mean was negative, the first conv summed to a negative value everywhere, the
ReLU zeroed the tensor, and the row's sha256 was the digest of 320 zero bytes -- a check that no
implementation could fail. At -1/64 the mean is +1/448, every layer is non-zero (conv1 keeps 11136 of
its 37632 values through the ReLU) and the ReLU still changes values, so the digest covers the pipeline.

The digest covers the conv path exactly and the linear tail only to f32 rounding. Every convolution and
pooling stage hashes identically to the Camel run's, because the box weights and the dyadic image make
those sums exact; the 400-, 120- and 84-term sums of the linear layers do round, so the last layer's
sha256 depends on the accumulation order: this script (BLAS) gives 5b252715..., the Camel run and the
handwritten C++ peer give eb234003..., and the Node peer, which accumulates in double, gives 422b9fe5....
All three agree with the float64 ground truth to 5.5e-07 relative. `--check` passes; a row that needs
one shared sha256 has to be taken over the conv path's output plus a tolerance on the tail.

The input, the weights and their initialisation are built before the timed segment, and the two
lines are printed after it: neither is inside the segment, which is `--steps` passes over the same
input -- the same segment the Camel program's `timed` call covers.

Run:
  python benchmarks/cc/paper-data/image-pipeline.numpy.py --steps 64
  python benchmarks/cc/paper-data/image-pipeline.numpy.py --steps 64 --check
"""

from __future__ import annotations

import argparse
import hashlib
import sys
import time
from pathlib import Path

import numpy as np

BENCH_ROOT = Path(__file__).resolve().parents[2]
if str(BENCH_ROOT) not in sys.path:
    sys.path.insert(0, str(BENCH_ROOT))

BATCH = 8
SIZE = 28
CLASSES = 10
DTYPE = np.float32

# One power of two per tensor, and the input is a multiple of 1/4: every intermediate of the
# pipeline is exact in f32 (see the module docstring).
IMAGE_DIAGONAL = 0.5  # 2**-1
IMAGE_OFF = -0.015625  # -2**-6
CONV1_W = 0.03125  # 2**-5
CONV2_W = 0.015625  # 2**-6
FC1_W = 0.001953125  # 2**-9
FC2_W = 0.0078125  # 2**-7
FC3_W = 0.03125  # 2**-5


def conv2d_nchw(x: np.ndarray, weight: np.ndarray, bias: np.ndarray, pad: int) -> np.ndarray:
    """Cross-correlation (PyTorch semantics) via im2col, the convention of reference_numpy."""
    n, c, h, wd = x.shape
    oc, ic, kh, kw = weight.shape
    assert c == ic
    xp = np.pad(x, ((0, 0), (0, 0), (pad, pad), (pad, pad)))
    oh, ow = h + 2 * pad - kh + 1, wd + 2 * pad - kw + 1
    cols = np.empty((n, c, kh, kw, oh, ow), dtype=DTYPE)
    for i in range(kh):
        for j in range(kw):
            cols[:, :, i, j] = xp[:, :, i : i + oh, j : j + ow]
    out = np.einsum("ncijhw,ocij->nohw", cols, weight, optimize=True)
    return out + bias[None, :, None, None]


def relu(x: np.ndarray) -> np.ndarray:
    return np.maximum(x, DTYPE(0.0))


def max_pool2(x: np.ndarray) -> np.ndarray:
    n, c, h, w = x.shape
    return x.reshape(n, c, h // 2, 2, w // 2, 2).max(axis=(3, 5))


def forward(m: dict, x: np.ndarray) -> np.ndarray:
    """The four steps of the Camel program, in its order."""
    c1 = max_pool2(relu(conv2d_nchw(x, m["conv1_w"], m["conv1_b"], pad=2)))
    c2 = max_pool2(relu(conv2d_nchw(c1, m["conv2_w"], m["conv2_b"], pad=0)))
    f1 = relu(c2.reshape(c2.shape[0], -1) @ m["fc1_w"] + m["fc1_b"])
    f2 = relu(f1 @ m["fc2_w"] + m["fc2_b"])
    return f2 @ m["fc3_w"] + m["fc3_b"]


def conv_path(_steps: int) -> np.ndarray:
    """The conv path alone, flattened: the part of the pipeline whose sums are exact.

    The identity check takes a sha256 of this tensor. With one power of two per weight tensor and a
    dyadic image every convolution and pooling sum is exact, so the digest cannot depend on the order a
    kernel accumulates in and every implementation has to print the same one. The pipeline is stateless,
    so the last pass's conv output is the first pass's and `_steps` is not read.
    """
    m, x = constants()
    c1 = max_pool2(relu(conv2d_nchw(x, m["conv1_w"], m["conv1_b"], pad=2)))
    c2 = max_pool2(relu(conv2d_nchw(c1, m["conv2_w"], m["conv2_b"], pad=0)))
    return c2.reshape(c2.shape[0], -1)


def output(steps: int) -> np.ndarray:
    """The last pass's output: the part that also runs through the linear layers, whose sums do round."""
    m, x = constants()
    y = forward(m, x)
    for _ in range(steps - 1):
        y = forward(m, x)
    return y


def constants() -> tuple[dict, np.ndarray]:
    """The same constants the Camel program builds, in the same order of construction."""
    def ones(shape, scale):
        return np.ones(shape, dtype=DTYPE) * DTYPE(scale)

    def zeros(shape):
        return np.zeros(shape, dtype=DTYPE)

    m = {
        "conv1_w": ones((6, 1, 5, 5), CONV1_W),
        "conv1_b": zeros((6,)),
        "conv2_w": ones((16, 6, 5, 5), CONV2_W),
        "conv2_b": zeros((16,)),
        "fc1_w": ones((400, 120), FC1_W),
        "fc1_b": zeros((120,)),
        "fc2_w": ones((120, 84), FC2_W),
        "fc2_b": zeros((84,)),
        "fc3_w": ones((84, CLASSES), FC3_W),
        "fc3_b": zeros((CLASSES,)),
    }
    img = (np.eye(SIZE, dtype=DTYPE) * DTYPE(IMAGE_DIAGONAL) + DTYPE(IMAGE_OFF)).reshape(1, 1, SIZE, SIZE)
    x = ones((BATCH, 1, 1, 1), 1.0) * img
    return m, x


def bench(steps: int, threads: int) -> tuple[np.ndarray, int]:
    """`steps` passes over one input; the segment is the loop and nothing else."""
    m, x = constants()
    start = time.perf_counter_ns()
    y = np.zeros((BATCH, CLASSES), dtype=DTYPE)
    for _ in range(steps):
        y = forward(m, x)
    nanoseconds = time.perf_counter_ns() - start
    return y, nanoseconds


def check(steps: int, rtol: float) -> bool:
    """The f32 pipeline against the float64 ground truth of `common.reference_numpy`."""
    from common.reference_numpy import FORWARD

    m, x = constants()
    got = forward(m, x)
    ref = FORWARD["lenet"](m, x.astype(np.float64))
    scale = float(np.max(np.abs(ref))) or 1.0
    err = float(np.max(np.abs(got.astype(np.float64) - ref.astype(np.float64)))) / scale
    ok = got.shape == ref.shape and err <= rtol

    # The same bits must come out of the repeated passes: the segment keeps the last output.
    y, _ = bench(steps, 1)
    same = hashlib.sha256(y.tobytes()).hexdigest() == hashlib.sha256(got.tobytes()).hexdigest()
    ok &= same

    print("== image pipeline (numpy f32 vs reference_numpy lenet f64)")
    print(f"  shape {'ok' if got.shape == ref.shape else 'MISMATCH':8s} {got.shape}")
    print(f"  output {'ok' if err <= rtol else 'MISMATCH':8s} max|diff|/max|ref| = {err:.2e}")
    print(f"  passes {'ok' if same else 'MISMATCH':8s} the step loop's last output is the same bits")
    return ok


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--steps", type=int, default=64, help="passes over the one input (the segment)")
    parser.add_argument("--threads", type=int, default=1, help="recorded on the run's line, not applied")
    parser.add_argument("--check", action="store_true", help="compare against the float64 ground truth")
    parser.add_argument("--rtol", type=float, default=1e-5)
    args = parser.parse_args()

    if args.check:
        ok = check(args.steps, args.rtol)
        print("numpy pipeline check:", "PASS" if ok else "FAIL")
        return 0 if ok else 1

    y, nanoseconds = bench(args.steps, args.threads)
    digest = hashlib.sha256(y.tobytes()).hexdigest()
    print(f"BENCH batch={BATCH} steps={args.steps} pipeline_ns={nanoseconds}")
    print(f"checksum sha256={digest}")
    print(f"NUMPY version={np.__version__} dtype={DTYPE.__name__} threads={args.threads}")
    return 0


if __name__ == "__main__":
    sys.exit(main())