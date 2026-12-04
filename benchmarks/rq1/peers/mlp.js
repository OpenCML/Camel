// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// D1/D3 MLP, the Node peer: the training program of `benchmarks/cc/paper-data/mlp-e-size.cml`, the
// same shapes, dtype, step count and segment, plain loops over typed arrays, no library.
//
//   x  [32, 64]   batch, ones;  w1 [64, n];  b1 [n];  w2 [n, n];  b2 [n];  w3 [n, 10];  b3 [10]
//
// Forward is `relu(relu(x @ w1 + b1) @ w2 + b2) @ w3 + b3`, the loss is `mean(y * y)`, the backward is
// the same three products' gradients, and the update is plain SGD at the one rate. Everything is f32,
// as in the Camel program and the PyTorch peer, so the loss agrees with them to f32 rounding rather
// than bit for bit: the products' sums are accumulated in a different order here.
//
// `mlpRun(n, steps)` runs `steps` steps with forward, backward and the update inside -- the segment
// the Camel program's `timed` call covers -- and answers the loss of the last step. `steps` defaults
// to the program's 8000 so the table's entry is `mlpRun({n})`; `n` comes from the matrix table's
// `bench_args` (2048 and 64 for the two rows).

const ROWS = 32
const FEATURES = 64
const CLASSES = 10
const STEPS = 8000
const RATE = 0.0005

function mlpRun(n, steps = STEPS) {
    const x = new Float32Array(ROWS * FEATURES).fill(1.0)
    const w1 = new Float32Array(FEATURES * n).fill(1.0 / FEATURES)
    const b1 = new Float32Array(n)
    const w2 = new Float32Array(n * n).fill(1.0 / n)
    const b2 = new Float32Array(n)
    const w3 = new Float32Array(n * CLASSES).fill(1.0 / n)
    const b3 = new Float32Array(CLASSES)

    const h1 = new Float32Array(ROWS * n)
    const h2 = new Float32Array(ROWS * n)
    const y = new Float32Array(ROWS * CLASSES)
    const dy = new Float32Array(ROWS * CLASSES)
    const dh2 = new Float32Array(ROWS * n)
    const dh1 = new Float32Array(ROWS * n)
    const db1 = new Float32Array(n)
    const db2 = new Float32Array(n)
    const db3 = new Float32Array(CLASSES)
    const dw1 = new Float32Array(FEATURES * n)
    const dw3 = new Float32Array(n * CLASSES)
    const acc = new Float32Array(n)
    const row = new Float32Array(n)

    let loss = 0.0
    for (let step = 0; step < steps; step += 1) {
        // forward: h1 = relu(x @ w1 + b1), h2 = relu(h1 @ w2 + b2), y = h2 @ w3 + b3
        for (let r = 0; r < ROWS; r += 1) {
            acc.fill(0.0)
            for (let f = 0; f < FEATURES; f += 1) {
                const value = x[r * FEATURES + f]
                const w = f * n
                for (let i = 0; i < n; i += 1) acc[i] += value * w1[w + i]
            }
            const base = r * n
            for (let i = 0; i < n; i += 1) {
                const sum = acc[i] + b1[i]
                h1[base + i] = sum > 0.0 ? sum : 0.0
            }
        }
        // h2 = relu(h1 @ w2 + b2). Each row of `w2` is read straight through into the row's
        // accumulator, so the n*n weight is walked in memory order; taking `i` innermost would step
        // `w2` by n floats per multiply, which at n=2048 is a cache miss per multiply.
        for (let r = 0; r < ROWS; r += 1) {
            acc.fill(0.0)
            const base = r * n
            for (let j = 0; j < n; j += 1) {
                const value = h1[base + j]
                const w = j * n
                for (let i = 0; i < n; i += 1) acc[i] += value * w2[w + i]
            }
            for (let i = 0; i < n; i += 1) {
                const sum = acc[i] + b2[i]
                h2[base + i] = sum > 0.0 ? sum : 0.0
            }
        }
        let squared = 0.0
        for (let r = 0; r < ROWS; r += 1) {
            for (let c = 0; c < CLASSES; c += 1) {
                let sum = 0.0
                for (let i = 0; i < n; i += 1) sum = sum + h2[r * n + i] * w3[i * CLASSES + c]
                sum = sum + b3[c]
                y[r * CLASSES + c] = sum
                squared = squared + sum * sum
            }
        }
        loss = squared / (ROWS * CLASSES)

        // backward: dy = 2y / (rows * classes), then the three products' gradients. The hidden
        // gradients use the weights *before* this step's update, so they are taken first.
        for (let r = 0; r < ROWS; r += 1) {
            for (let c = 0; c < CLASSES; c += 1) dy[r * CLASSES + c] = (2.0 * y[r * CLASSES + c]) / (ROWS * CLASSES)
        }
        for (let r = 0; r < ROWS; r += 1) {
            for (let i = 0; i < n; i += 1) {
                let sum = 0.0
                for (let c = 0; c < CLASSES; c += 1) sum = sum + dy[r * CLASSES + c] * w3[i * CLASSES + c]
                dh2[r * n + i] = h2[r * n + i] > 0.0 ? sum : 0.0
            }
        }
        for (let r = 0; r < ROWS; r += 1) {
            for (let i = 0; i < n; i += 1) {
                let sum = 0.0
                for (let j = 0; j < n; j += 1) sum = sum + dh2[r * n + j] * w2[i * n + j]
                dh1[r * n + i] = h1[r * n + i] > 0.0 ? sum : 0.0
            }
        }

        // w3, b3: dw3[i][c] = sum_r h2[r][i] * dy[r][c], db3[c] = sum_r dy[r][c]
        dw3.fill(0.0)
        db3.fill(0.0)
        for (let r = 0; r < ROWS; r += 1) {
            for (let i = 0; i < n; i += 1) {
                const value = h2[r * n + i]
                for (let c = 0; c < CLASSES; c += 1) dw3[i * CLASSES + c] += value * dy[r * CLASSES + c]
            }
            for (let c = 0; c < CLASSES; c += 1) db3[c] += dy[r * CLASSES + c]
        }
        for (let i = 0; i < n * CLASSES; i += 1) w3[i] -= RATE * dw3[i]
        for (let c = 0; c < CLASSES; c += 1) b3[c] -= RATE * db3[c]

        // w2, b2: dw2[i][j] = sum_r h1[r][i] * dh2[r][j]; one row of dw2 at a time, into the step's
        // own row buffer, so the n*n gradient is never held beside the weights.
        db2.fill(0.0)
        for (let r = 0; r < ROWS; r += 1) {
            for (let j = 0; j < n; j += 1) db2[j] += dh2[r * n + j]
        }
        for (let i = 0; i < n; i += 1) {
            row.fill(0.0)
            for (let r = 0; r < ROWS; r += 1) {
                const value = h1[r * n + i]
                if (value === 0.0) continue
                for (let j = 0; j < n; j += 1) row[j] += value * dh2[r * n + j]
            }
            for (let j = 0; j < n; j += 1) w2[i * n + j] -= RATE * row[j]
        }
        for (let j = 0; j < n; j += 1) b2[j] -= RATE * db2[j]

        // w1, b1: dw1[f][i] = sum_r x[r][f] * dh1[r][i]
        dw1.fill(0.0)
        db1.fill(0.0)
        for (let r = 0; r < ROWS; r += 1) {
            for (let f = 0; f < FEATURES; f += 1) {
                const value = x[r * FEATURES + f]
                for (let i = 0; i < n; i += 1) dw1[f * n + i] += value * dh1[r * n + i]
            }
            for (let i = 0; i < n; i += 1) db1[i] += dh1[r * n + i]
        }
        for (let i = 0; i < FEATURES * n; i += 1) w1[i] -= RATE * dw1[i]
        for (let i = 0; i < n; i += 1) b1[i] -= RATE * db1[i]
    }
    return loss
}
