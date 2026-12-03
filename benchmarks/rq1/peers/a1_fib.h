// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A1 fib, the handwritten-C++ peer: the recursive Fibonacci number, the same algorithm as `a1_fib.cml`.
// The row's work segment is one call of `fib(n)`; this header defines it and nothing else, so the
// generated driver can time exactly that call. `n` comes from the matrix table's `bench_args`.

#pragma once

inline long long fib(int n) {
    return n <= 1 ? n : fib(n - 1) + fib(n - 2);
}