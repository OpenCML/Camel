// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// D1/D3 MLP, the handwritten-C++ peer: the training program of
// `benchmarks/cc/paper-data/mlp-e-size.cml`, the same shapes, dtype, step count and segment, plain
// loops, no library.
//
//   x  [32, 64]   batch, ones;  w1 [64, n];  b1 [n];  w2 [n, n];  b2 [n];  w3 [n, 10];  b3 [10]
//
// Forward is `relu(relu(x @ w1 + b1) @ w2 + b2) @ w3 + b3`, the loss is `mean(y * y)`, the backward is
// the same three products' gradients, and the update is plain SGD at the one rate. Everything is f32,
// as in the Camel program and the PyTorch peer, so the loss agrees with them to f32 rounding rather
// than bit for bit: the products' sums are accumulated in a different order here.
//
// `mlp_run(n, steps)` runs `steps` steps with forward, backward and the update inside -- the segment
// the Camel program's `timed` call covers -- and answers the loss of the last step. `steps` defaults
// to the program's 8000 so the table's entry is `mlp_run({n})`; `n` comes from the matrix table's
// `bench_args` (2048 and 64 for the two rows).

#include <vector>

namespace {

constexpr int kRows = 32;
constexpr int kFeatures = 64;
constexpr int kClasses = 10;
constexpr int kSteps = 8000;
constexpr float kRate = 0.0005f;

float mlp_run(int n, int steps = kSteps) {
    std::vector<float> x(static_cast<std::size_t>(kRows) * kFeatures, 1.0f);
    std::vector<float> w1(static_cast<std::size_t>(kFeatures) * n, 1.0f / static_cast<float>(kFeatures));
    std::vector<float> b1(static_cast<std::size_t>(n), 0.0f);
    std::vector<float> w2(static_cast<std::size_t>(n) * n, 1.0f / static_cast<float>(n));
    std::vector<float> b2(static_cast<std::size_t>(n), 0.0f);
    std::vector<float> w3(static_cast<std::size_t>(n) * kClasses, 1.0f / static_cast<float>(n));
    std::vector<float> b3(kClasses, 0.0f);

    std::vector<float> h1(static_cast<std::size_t>(kRows) * n, 0.0f);
    std::vector<float> h2(static_cast<std::size_t>(kRows) * n, 0.0f);
    std::vector<float> y(static_cast<std::size_t>(kRows) * kClasses, 0.0f);
    std::vector<float> dy(static_cast<std::size_t>(kRows) * kClasses, 0.0f);
    std::vector<float> dh2(static_cast<std::size_t>(kRows) * n, 0.0f);
    std::vector<float> dh1(static_cast<std::size_t>(kRows) * n, 0.0f);
    std::vector<float> db1(static_cast<std::size_t>(n), 0.0f);
    std::vector<float> db2(static_cast<std::size_t>(n), 0.0f);
    std::vector<float> db3(kClasses, 0.0f);
    std::vector<float> dw1(static_cast<std::size_t>(kFeatures) * n, 0.0f);
    std::vector<float> dw3(static_cast<std::size_t>(n) * kClasses, 0.0f);
    std::vector<float> row(static_cast<std::size_t>(n), 0.0f);

    float loss = 0.0f;
    for (int step = 0; step < steps; step += 1) {
        // forward: h1 = relu(x @ w1 + b1), h2 = relu(h1 @ w2 + b2), y = h2 @ w3 + b3
        // Each product's weight rows are read straight through into the row's accumulator: the weights
        // are walked in memory order rather than by stride, which at n=2048 is the difference between
        // one pass over 16 MB and a cache miss per multiply.
        for (int r = 0; r < kRows; r += 1) {
            std::fill(row.begin(), row.end(), 0.0f);
            const float *xrow = &x[static_cast<std::size_t>(r) * kFeatures];
            for (int f = 0; f < kFeatures; f += 1) {
                const float value = xrow[f];
                const float *w = &w1[static_cast<std::size_t>(f) * n];
                for (int i = 0; i < n; i += 1) row[static_cast<std::size_t>(i)] += value * w[i];
            }
            for (int i = 0; i < n; i += 1) {
                const float sum = row[static_cast<std::size_t>(i)] + b1[static_cast<std::size_t>(i)];
                h1[static_cast<std::size_t>(r) * n + i] = sum > 0.0f ? sum : 0.0f;
            }
        }
        // h2 = relu(h1 @ w2 + b2). The row of `w2` is read straight through into the row's
        // accumulator, so the n*n weight is walked in memory order; taking `i` innermost instead would
        // step `w2` by n floats per multiply, and at n=2048 that is a cache miss per multiply.
        for (int r = 0; r < kRows; r += 1) {
            std::fill(row.begin(), row.end(), 0.0f);
            const float *h1row = &h1[static_cast<std::size_t>(r) * n];
            for (int j = 0; j < n; j += 1) {
                const float value = h1row[j];
                const float *w = &w2[static_cast<std::size_t>(j) * n];
                for (int i = 0; i < n; i += 1) row[static_cast<std::size_t>(i)] += value * w[i];
            }
            for (int i = 0; i < n; i += 1) {
                const float sum = row[static_cast<std::size_t>(i)] + b2[static_cast<std::size_t>(i)];
                h2[static_cast<std::size_t>(r) * n + i] = sum > 0.0f ? sum : 0.0f;
            }
        }
        float squared = 0.0f;
        for (int r = 0; r < kRows; r += 1) {
            for (int c = 0; c < kClasses; c += 1) {
                float sum = 0.0f;
                for (int i = 0; i < n; i += 1) {
                    sum = sum + h2[static_cast<std::size_t>(r) * n + i] * w3[static_cast<std::size_t>(i) * kClasses + c];
                }
                sum = sum + b3[static_cast<std::size_t>(c)];
                y[static_cast<std::size_t>(r) * kClasses + c] = sum;
                squared = squared + sum * sum;
            }
        }
        loss = squared / static_cast<float>(kRows * kClasses);

        // backward: the hidden gradients use the weights *before* this step's update, so they are
        // taken first.
        for (int r = 0; r < kRows; r += 1) {
            for (int c = 0; c < kClasses; c += 1) {
                dy[static_cast<std::size_t>(r) * kClasses + c] =
                    (2.0f * y[static_cast<std::size_t>(r) * kClasses + c]) / static_cast<float>(kRows * kClasses);
            }
        }
        for (int r = 0; r < kRows; r += 1) {
            for (int i = 0; i < n; i += 1) {
                float sum = 0.0f;
                for (int c = 0; c < kClasses; c += 1) {
                    sum = sum + dy[static_cast<std::size_t>(r) * kClasses + c] * w3[static_cast<std::size_t>(i) * kClasses + c];
                }
                dh2[static_cast<std::size_t>(r) * n + i] = h2[static_cast<std::size_t>(r) * n + i] > 0.0f ? sum : 0.0f;
            }
        }
        for (int r = 0; r < kRows; r += 1) {
            for (int i = 0; i < n; i += 1) {
                float sum = 0.0f;
                for (int j = 0; j < n; j += 1) {
                    sum = sum + dh2[static_cast<std::size_t>(r) * n + j] * w2[static_cast<std::size_t>(i) * n + j];
                }
                dh1[static_cast<std::size_t>(r) * n + i] = h1[static_cast<std::size_t>(r) * n + i] > 0.0f ? sum : 0.0f;
            }
        }

        // w3, b3
        std::fill(dw3.begin(), dw3.end(), 0.0f);
        std::fill(db3.begin(), db3.end(), 0.0f);
        for (int r = 0; r < kRows; r += 1) {
            for (int i = 0; i < n; i += 1) {
                const float value = h2[static_cast<std::size_t>(r) * n + i];
                for (int c = 0; c < kClasses; c += 1) {
                    dw3[static_cast<std::size_t>(i) * kClasses + c] += value * dy[static_cast<std::size_t>(r) * kClasses + c];
                }
            }
            for (int c = 0; c < kClasses; c += 1) db3[static_cast<std::size_t>(c)] += dy[static_cast<std::size_t>(r) * kClasses + c];
        }
        for (std::size_t i = 0; i < w3.size(); i += 1) w3[i] -= kRate * dw3[i];
        for (int c = 0; c < kClasses; c += 1) b3[static_cast<std::size_t>(c)] -= kRate * db3[static_cast<std::size_t>(c)];

        // w2, b2: one row of the n*n gradient at a time, into the step's own row buffer, so the
        // gradient is never held beside the weights.
        std::fill(db2.begin(), db2.end(), 0.0f);
        for (int r = 0; r < kRows; r += 1) {
            for (int j = 0; j < n; j += 1) db2[static_cast<std::size_t>(j)] += dh2[static_cast<std::size_t>(r) * n + j];
        }
        for (int i = 0; i < n; i += 1) {
            std::fill(row.begin(), row.end(), 0.0f);
            for (int r = 0; r < kRows; r += 1) {
                const float value = h1[static_cast<std::size_t>(r) * n + i];
                if (value == 0.0f) continue;
                for (int j = 0; j < n; j += 1) row[static_cast<std::size_t>(j)] += value * dh2[static_cast<std::size_t>(r) * n + j];
            }
            for (int j = 0; j < n; j += 1) w2[static_cast<std::size_t>(i) * n + j] -= kRate * row[static_cast<std::size_t>(j)];
        }
        for (int j = 0; j < n; j += 1) b2[static_cast<std::size_t>(j)] -= kRate * db2[static_cast<std::size_t>(j)];

        // w1, b1
        std::fill(dw1.begin(), dw1.end(), 0.0f);
        std::fill(db1.begin(), db1.end(), 0.0f);
        for (int r = 0; r < kRows; r += 1) {
            for (int f = 0; f < kFeatures; f += 1) {
                const float value = x[static_cast<std::size_t>(r) * kFeatures + f];
                for (int i = 0; i < n; i += 1) {
                    dw1[static_cast<std::size_t>(f) * n + i] += value * dh1[static_cast<std::size_t>(r) * n + i];
                }
            }
            for (int i = 0; i < n; i += 1) db1[static_cast<std::size_t>(i)] += dh1[static_cast<std::size_t>(r) * n + i];
        }
        for (std::size_t i = 0; i < w1.size(); i += 1) w1[i] -= kRate * dw1[i];
        for (int i = 0; i < n; i += 1) b1[static_cast<std::size_t>(i)] -= kRate * db1[static_cast<std::size_t>(i)];
    }
    return loss;
}

} // namespace

#ifdef PEER_STANDALONE_MAIN
#include <cstdio>
#include <cstdlib>

int main(int argc, char **argv) {
    const int n = argc > 1 ? std::atoi(argv[1]) : 64;
    const int steps = argc > 2 ? std::atoi(argv[2]) : kSteps;
    std::printf("%.17g\n", static_cast<double>(mlp_run(n, steps)));
    return 0;
}
#endif
