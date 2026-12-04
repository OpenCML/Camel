// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// C4 pfib, the Node peer: the recursive Fibonacci number with a grain size, the same algorithm as
// `benchmarks/rq1/matrix/c4_pfib.cml`.
//
// The work segment is `fibUnit(n, cutoff)`: above the cutoff the sum's two halves are the two
// recursive calls, at or below it the plain recursion answers. Single-threaded, it walks the same
// serial_fib tree in the same order, so the number agrees exactly. `n` and `cutoff` come from the
// matrix table's `bench_args`.

function serialFib(n) {
    return n <= 1 ? n : serialFib(n - 1) + serialFib(n - 2)
}

function pfib(n, cutoff) {
    return n <= cutoff ? serialFib(n) : pfib(n - 1, cutoff) + pfib(n - 2, cutoff)
}

function fibUnit(n, cutoff) {
    return pfib(n, cutoff)
}
