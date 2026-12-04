// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// C3 kfold, the Node peer: eight-fold cross validation of a two-feature linear model, the same
// algorithm as `benchmarks/parallel/cases/kfold.cml`.
//
// The work segment is `kfold(n, epochs)`, the eight folds and the loss the Camel program prints in
// micro-units. The data is the Camel program's integer arithmetic, and the training rounds and the
// evaluation walk the samples in the same order in doubles, so the printed integer agrees exactly.
// `n` and `epochs` come from the matrix table's `bench_args`.

function x0At(i) {
    return ((i * 37 + 11) % 23) / 23.0
}

function x1At(i) {
    return ((i * 53 + 7) % 29) / 29.0
}

function noiseAt(i) {
    return (((i * 97 + 13) % 13) / 13.0 - 0.5) * 0.3
}

function yAt(i) {
    return 2.0 * x0At(i) - 1.5 * x1At(i) + 0.25 + noiseAt(i)
}

function trainFold(fold, n, epochs) {
    const block = (n / 8) | 0
    const lo = fold * block
    const trainN = n - block
    let w0 = 0.0
    let w1 = 0.0
    let b = 0.0
    const end = epochs * trainN
    for (let g = 0; g < end; g += 1) {
        const idx = g % trainN
        const i = idx < lo ? idx : idx + block
        const err = w0 * x0At(i) + w1 * x1At(i) + b - yAt(i)
        w0 = w0 - 0.01 * err * x0At(i)
        w1 = w1 - 0.01 * err * x1At(i)
        b = b - 0.01 * err
    }
    let loss = 0.0
    for (let j = 0; j < block; j += 1) {
        const i = lo + j
        const d = w0 * x0At(i) + w1 * x1At(i) + b - yAt(i)
        loss = loss + d * d
    }
    return loss / block
}

function kfold(n, epochs) {
    let total = 0.0
    for (let fold = 0; fold < 8; fold += 1) total = total + trainFold(fold, n, epochs)
    return Math.trunc((total / 8.0) * 1000000.0)
}
