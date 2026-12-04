#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""C4 pfib, the CPython peer: the recursive Fibonacci number with a grain size, the same algorithm as
`benchmarks/rq1/matrix/c4_pfib.cml`.

The work segment is `fib_unit(n, cutoff)`: above the cutoff the two recursive calls are the sum's two
halves, at or below it the plain recursion answers. Single-threaded, the recursion is the Camel
program's serial_fib tree walked in the same order, so the number agrees exactly. `n` and `cutoff`
come from the matrix table's `bench_args`.
"""


def serial_fib(n):
    return n if n <= 1 else serial_fib(n - 1) + serial_fib(n - 2)


def pfib(n, cutoff):
    return serial_fib(n) if n <= cutoff else pfib(n - 1, cutoff) + pfib(n - 2, cutoff)


def fib_unit(n, cutoff):
    return pfib(n, cutoff)


if __name__ == '__main__':
    import sys

    print(fib_unit(int(sys.argv[1]), int(sys.argv[2])))
