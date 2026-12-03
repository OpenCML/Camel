#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""A1 fib, the CPython peer: the recursive Fibonacci number, the same algorithm as `a1_fib.cml`.

The row's work segment is one call of `fib(n)`; this file defines it and nothing else, so the CPUython
driver can time exactly that call. `n` comes from the matrix table's `bench_args`, not from here.
"""


def fib(n):
    if n <= 1:
        return n
    return fib(n - 1) + fib(n - 2)