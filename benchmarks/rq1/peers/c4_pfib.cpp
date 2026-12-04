// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// C4 pfib, the handwritten-C++ peer: the recursive Fibonacci number with a grain size, the same
// algorithm as `benchmarks/rq1/matrix/c4_pfib.cml`.
//
// The work segment is `fib_unit(n, cutoff)`: above the cutoff the sum's two halves are the two
// recursive calls, at or below it the plain recursion answers. Single-threaded, it walks the same
// serial_fib tree in the same order, so the number agrees exactly. `n` and `cutoff` come from the
// matrix table's `bench_args`.

namespace {

long long serial_fib(int n) { return n <= 1 ? n : serial_fib(n - 1) + serial_fib(n - 2); }

long long pfib(int n, int cutoff) {
    return n <= cutoff ? serial_fib(n) : pfib(n - 1, cutoff) + pfib(n - 2, cutoff);
}

long long fib_unit(int n, int cutoff) { return pfib(n, cutoff); }

} // namespace

#ifdef PEER_STANDALONE_MAIN
#include <cstdio>
#include <cstdlib>

int main(int argc, char **argv) {
    const int n = argc > 1 ? std::atoi(argv[1]) : 33;
    const int cutoff = argc > 2 ? std::atoi(argv[2]) : 25;
    std::printf("%lld\n", fib_unit(n, cutoff));
    return 0;
}
#endif
