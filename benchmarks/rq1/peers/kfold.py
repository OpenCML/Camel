#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""C3 kfold, the CPython peer: eight-fold cross validation of a two-feature linear model, the same
algorithm as `benchmarks/parallel/cases/kfold.cml`.

The work segment is `kfold(n, epochs)`, the eight folds and the loss the Camel program prints in
micro-units. The data is the Camel program's integer arithmetic, the training rounds and the
evaluation walk the samples in the same order in double precision, so the printed integer agrees
exactly. `n` and `epochs` come from the matrix table's `bench_args`.
"""


def x0_at(i):
    return float((i * 37 + 11) % 23) / 23.0


def x1_at(i):
    return float((i * 53 + 7) % 29) / 29.0


def noise_at(i):
    return (float((i * 97 + 13) % 13) / 13.0 - 0.5) * 0.3


def y_at(i):
    return 2.0 * x0_at(i) - 1.5 * x1_at(i) + 0.25 + noise_at(i)


def train_fold(fold, n, epochs):
    block = n // 8
    lo = fold * block
    train_n = n - block
    w0 = 0.0
    w1 = 0.0
    b = 0.0
    end = epochs * train_n
    for g in range(end):
        idx = g % train_n
        i = idx if idx < lo else idx + block
        err = (w0 * x0_at(i) + w1 * x1_at(i) + b) - y_at(i)
        w0 = w0 - 0.01 * err * x0_at(i)
        w1 = w1 - 0.01 * err * x1_at(i)
        b = b - 0.01 * err
    loss = 0.0
    for j in range(block):
        i = lo + j
        d = (w0 * x0_at(i) + w1 * x1_at(i) + b) - y_at(i)
        loss = loss + d * d
    return loss / float(block)


def kfold(n, epochs):
    total = 0.0
    for fold in range(8):
        total = total + train_fold(fold, n, epochs)
    return int(total / 8.0 * 1000000.0)


if __name__ == '__main__':
    import sys

    print(kfold(int(sys.argv[1]), int(sys.argv[2])))
