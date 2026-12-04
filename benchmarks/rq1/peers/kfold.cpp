// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// C3 kfold, the handwritten-C++ peer: eight-fold cross validation of a two-feature linear model, the
// same algorithm as `benchmarks/parallel/cases/kfold.cml`.
//
// The work segment is `kfold(n, epochs)`, the eight folds and the loss the Camel program prints in
// micro-units. The data is the Camel program's integer arithmetic, and the training rounds and the
// evaluation walk the samples in the same order in doubles, so the printed integer agrees exactly.
// `n` and `epochs` come from the matrix table's `bench_args`.

namespace {

double x0_at(int i) { return static_cast<double>((i * 37 + 11) % 23) / 23.0; }

double x1_at(int i) { return static_cast<double>((i * 53 + 7) % 29) / 29.0; }

double noise_at(int i) {
    return (static_cast<double>((i * 97 + 13) % 13) / 13.0 - 0.5) * 0.3;
}

double y_at(int i) { return 2.0 * x0_at(i) - 1.5 * x1_at(i) + 0.25 + noise_at(i); }

double train_fold(int fold, int n, int epochs) {
    const int block = n / 8;
    const int lo = fold * block;
    const int train_n = n - block;
    double w0 = 0.0;
    double w1 = 0.0;
    double b = 0.0;
    const int end = epochs * train_n;
    for (int g = 0; g < end; g += 1) {
        const int idx = g % train_n;
        const int i = idx < lo ? idx : idx + block;
        const double err = (w0 * x0_at(i) + w1 * x1_at(i) + b) - y_at(i);
        w0 = w0 - 0.01 * err * x0_at(i);
        w1 = w1 - 0.01 * err * x1_at(i);
        b = b - 0.01 * err;
    }
    double loss = 0.0;
    for (int j = 0; j < block; j += 1) {
        const int i = lo + j;
        const double d = (w0 * x0_at(i) + w1 * x1_at(i) + b) - y_at(i);
        loss = loss + d * d;
    }
    return loss / static_cast<double>(block);
}

long long kfold(int n, int epochs) {
    double total = 0.0;
    for (int fold = 0; fold < 8; fold += 1) {
        total = total + train_fold(fold, n, epochs);
    }
    return static_cast<long long>(total / 8.0 * 1000000.0);
}

} // namespace

#ifdef PEER_STANDALONE_MAIN
#include <cstdio>
#include <cstdlib>

int main(int argc, char **argv) {
    const int n = argc > 1 ? std::atoi(argv[1]) : 2000;
    const int epochs = argc > 2 ? std::atoi(argv[2]) : 100;
    std::printf("%lld\n", kfold(n, epochs));
    return 0;
}
#endif
