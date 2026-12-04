// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// C2 mandelbrot rows, the handwritten-C++ peer: the computation of B1 with the rows as a loop, the
// same algorithm as `benchmarks/rq1/matrix/c2_mandelbrot_rows.cml`.
//
// The work segment is `sweep_sums(size)`, which answers the xor the Camel program prints. The escape
// count, the per-row byte packing and the xor of the row sums are the Camel program's, operation for
// operation, in doubles, so the number agrees exactly. `size` comes from the matrix table's
// `bench_args`.

namespace {

int escapes(double cr, double ci) {
    int z = 0;
    double zrzr = 0.0;
    double zi = 0.0;
    double zizi = 0.0;
    int esc = 0;
    while (esc == 0 && z < 50) {
        const double zr = zrzr - zizi + cr;
        const double nzi = 2.0 * zr * zi + ci;
        const double nzrzr = zr * zr;
        const double nzizi = nzi * nzi;
        zrzr = nzrzr;
        zi = nzi;
        zizi = nzizi;
        z += 1;
        esc = nzrzr + nzizi > 4.0 ? 1 : 0;
    }
    return esc;
}

int row_sum(int y, int size) {
    const double ci = 2.0 * static_cast<double>(y) / static_cast<double>(size) - 1.0;
    int x = 0;
    int acc = 0;
    int bits = 0;
    int sum = 0;
    while (x < size) {
        const double cr = 2.0 * static_cast<double>(x) / static_cast<double>(size) - 1.5;
        const int a = acc * 2 + escapes(cr, ci);
        const int b = bits + 1;
        if (b == 8) {
            sum = sum ^ a;
            acc = 0;
            bits = 0;
        } else if (x == size - 1) {
            sum = sum ^ (a * (1 << (8 - b)));
            acc = 0;
            bits = 0;
        } else {
            acc = a;
            bits = b;
        }
        x += 1;
    }
    return sum;
}

long long sweep_sums(int size) {
    int total = 0;
    for (int y = 0; y < size; y += 1) {
        total = total ^ row_sum(y, size);
    }
    return total;
}

} // namespace

#ifdef PEER_STANDALONE_MAIN
#include <cstdio>
#include <cstdlib>

int main(int argc, char **argv) {
    const int size = argc > 1 ? std::atoi(argv[1]) : 340;
    std::printf("%lld\n", sweep_sums(size));
    return 0;
}
#endif
