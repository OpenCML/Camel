// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// C0 markov chain, the handwritten-C++ peer: one chain of `steps` rounds over a real-valued
// distribution of `states` states, the same algorithm as `benchmarks/parallel/cases/markov_chain.cml`.
//
// The row's work segment is `markov_chain(states, steps)`, which answers the checksum the Camel
// program prints. The matrix is built inside the segment, as it is inside the Camel program's body:
// the build is `states` squared once, the rounds are `steps` times that. The arithmetic is the
// program's integer and double arithmetic in the same order, so the checksum agrees exactly.
// `states` and `steps` come from the matrix table's `bench_args`.

#include <vector>

namespace {

std::vector<double> build_matrix(int states) {
    std::vector<double> t;
    t.reserve(static_cast<std::size_t>(states) * static_cast<std::size_t>(states));
    for (int k = 0; k < states * states; k += 1) {
        const int i = k / states;
        const int j = k % states;
        const double base = 16.0 + static_cast<double>((i * 7 + j * 13) % 5) - 2.0;
        t.push_back(base + (i % 2 == 0 ? 0.5 : -0.5));
    }
    return t;
}

std::vector<double> next_state(
    const std::vector<double> &p, const std::vector<double> &t, int states) {
    std::vector<double> q(static_cast<std::size_t>(states), 0.0);
    for (int j = 0; j < states; j += 1) {
        double sum = 0.0;
        for (int i = 0; i < states; i += 1) {
            sum = sum + p[static_cast<std::size_t>(i)] * t[static_cast<std::size_t>(i) * states + j];
        }
        q[static_cast<std::size_t>(j)] = sum;
    }
    double total = 0.0;
    for (int j = 0; j < states; j += 1) {
        total = total + q[static_cast<std::size_t>(j)];
    }
    const double scale = static_cast<double>(states) / total;
    std::vector<double> r(static_cast<std::size_t>(states), 0.0);
    for (int k = 0; k < states; k += 1) {
        r[static_cast<std::size_t>(k)] = q[static_cast<std::size_t>(k)] * scale;
    }
    return r;
}

long long markov_chain(int states, int steps) {
    const std::vector<double> t = build_matrix(states);
    std::vector<double> p(static_cast<std::size_t>(states), 1.0);
    for (int s = 0; s < steps; s += 1) {
        p = next_state(p, t, states);
    }
    long long checksum = 0;
    for (int k = 0; k < states; k += 1) {
        checksum += static_cast<long long>(p[static_cast<std::size_t>(k)] * 1000000.0) * (k + 1);
    }
    return checksum;
}

} // namespace

#ifdef PEER_STANDALONE_MAIN
#include <cstdio>
#include <cstdlib>

int main(int argc, char **argv) {
    const int states = argc > 1 ? std::atoi(argv[1]) : 64;
    const int steps = argc > 2 ? std::atoi(argv[2]) : 50;
    std::printf("%lld\n", markov_chain(states, steps));
    return 0;
}
#endif
