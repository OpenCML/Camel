#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""C2 mandelbrot rows, the CPython peer: the computation of B1 with the rows as a loop, the same
algorithm as `benchmarks/rq1/matrix/c2_mandelbrot_rows.cml`.

The work segment is one sweep, `sweep_sums(size)`, which answers the xor the Camel program prints.
The escape iteration count, the per-row byte packing and the xor of the row sums are the Camel
program's, operation for operation, in double precision, so the number agrees bit for bit. `size`
comes from the matrix table's `bench_args`.
"""


def escapes(cr, ci):
    z = 0
    zrzr = 0.0
    zi = 0.0
    zizi = 0.0
    esc = 0
    while esc == 0 and z < 50:
        zr = zrzr - zizi + cr
        nzi = 2.0 * zr * zi + ci
        nzrzr = zr * zr
        nzizi = nzi * nzi
        z = z + 1
        zrzr = nzrzr
        zi = nzi
        zizi = nzizi
        esc = 1 if nzrzr + nzizi > 4.0 else 0
    return esc


def row_sum(y, size):
    ci = 2.0 * float(y) / float(size) - 1.0
    x = 0
    acc = 0
    bits = 0
    total = 0
    while x < size:
        cr = 2.0 * float(x) / float(size) - 1.5
        a = acc * 2 + escapes(cr, ci)
        b = bits + 1
        if b == 8:
            total = total ^ a
            acc = 0
            bits = 0
        elif x == size - 1:
            total = total ^ (a * (2 ** (8 - b)))
            acc = 0
            bits = 0
        else:
            acc = a
            bits = b
        x = x + 1
    return total


def sweep_sums(size):
    total = 0
    for y in range(size):
        total = total ^ row_sum(y, size)
    return total


if __name__ == '__main__':
    import sys

    print(sweep_sums(int(sys.argv[1])))
