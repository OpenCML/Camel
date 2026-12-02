# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""The perf-e-size row in PyTorch eager: the same shapes, dtype and segment as `mlp-e-size.cml`.

The Camel program `mlp-e-size.cml` beside this file is the definition of the row: batch 32,
64 input features, 10 classes, two hidden layers of width n (the hidden-to-hidden weight is
n*n), loss mean(y*y), plain SGD, 8000 steps, f32. This script builds the same tensors with the
same starting values and times the same segment -- all 8000 steps with forward, backward and
the parameter update inside, everything else outside.

CPU only: the Lang side of the table is a CPU run, so this column is a CPU run as well; a GPU
run would not be the same measurement and cannot be placed beside the other three columns.
The thread count is printed on every run because it decides what the number means; set it with
OMP_NUM_THREADS to match the Lang side of the window.

Run: python mlp-e-size.pytorch.py --n 64
"""

import argparse
import time

import torch

ROWS = 32
FEATURES = 64
CLASSES = 10
STEPS = 8000
RATE = 0.0005
DTYPE = torch.float32
DEVICE = "cpu"


def main(n: int) -> None:
    x = torch.ones((ROWS, FEATURES), dtype=DTYPE, device=DEVICE)
    w1 = torch.ones((FEATURES, n), dtype=DTYPE, device=DEVICE) / FEATURES
    b1 = torch.zeros((n,), dtype=DTYPE, device=DEVICE)
    w2 = torch.ones((n, n), dtype=DTYPE, device=DEVICE) / n
    b2 = torch.zeros((n,), dtype=DTYPE, device=DEVICE)
    w3 = torch.ones((n, CLASSES), dtype=DTYPE, device=DEVICE) / n
    b3 = torch.zeros((CLASSES,), dtype=DTYPE, device=DEVICE)
    params = [w1, b1, w2, b2, w3, b3]
    for p in params:
        p.requires_grad_(True)

    first = 0.0
    last = 0.0
    start = time.perf_counter_ns()
    for i in range(STEPS):
        h1 = torch.relu(x @ w1 + b1)
        h2 = torch.relu(h1 @ w2 + b2)
        y = h2 @ w3 + b3
        loss = (y * y).mean()
        loss.backward()
        with torch.no_grad():
            for p in params:
                p.add_(p.grad, alpha=-RATE)
                p.grad = None
        if i == 0:
            first = loss.item()
        last = loss.item()
    nanoseconds = time.perf_counter_ns() - start

    print(
        f"BENCH n={n} steps={STEPS} loss_first={first} loss_last={last} train_ns={nanoseconds}"
    )
    print(
        f"PYTORCH version={torch.__version__} device={DEVICE} dtype={DTYPE} "
        f"threads={torch.get_num_threads()} eager=1"
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--n", type=int, required=True)
    main(parser.parse_args().n)