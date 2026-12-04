#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""C1 monte carlo, the CPython peer: the estimate of pi from points in the unit square, the same
algorithm as `benchmarks/rq1/matrix/c1_monte_carlo.cml`.

The random numbers are the Camel library's own: Philox4x32-10 as `random.cml` uses it, with the key
of seed 42, `fold` deriving the s-th stream and the i-th draw's two keys, and the 53-bit double
`uniform`. The generators here are integer-only and wrap at 32 and 64 bits, so every draw is the bit
the library draws and the printed count agrees exactly. `streams` and `m` come from the matrix
table's `bench_args`.
"""

M0 = 0xD2511F53
M1 = 0xCD9E8D57
W0 = 0x9E3779B9
W1 = 0xBB67AE85
MASK32 = 0xFFFFFFFF
MASK64 = 0xFFFFFFFFFFFFFFFF


def _block(key, counter_lo, counter_hi):
    """The four words of Philox4x32-10 for one 64-bit key and a 128-bit counter."""
    c0 = counter_lo & MASK32
    c1 = (counter_lo >> 32) & MASK32
    c2 = counter_hi & MASK32
    c3 = (counter_hi >> 32) & MASK32
    k0 = key & MASK32
    k1 = (key >> 32) & MASK32
    for _ in range(10):
        p0 = M0 * c0
        p1 = M1 * c2
        hi0 = (p0 >> 32) & MASK32
        lo0 = p0 & MASK32
        hi1 = (p1 >> 32) & MASK32
        lo1 = p1 & MASK32
        c0 = (hi1 ^ c1 ^ k0) & MASK32
        c1 = lo1
        c2 = (hi0 ^ c3 ^ k1) & MASK32
        c3 = lo0
        k0 = (k0 + W0) & MASK32
        k1 = (k1 + W1) & MASK32
    return (c0, c1, c2, c3)


def _derive(k, counter):
    """The key derived from `k` at a counter: the words packed two by two, high word first."""
    w = _block(k[1], k[0], counter & MASK64)
    hi = ((w[0] << 32) | w[1]) & MASK64
    lo = ((w[2] << 32) | w[3]) & MASK64
    return (hi, lo)


def _key(seed):
    return (0, seed & MASK64)


def _fold(k, index):
    return _derive(k, (MASK64 - 2 - index) & MASK64)


def _uniform(k):
    """A double in [0, 1): the high 27 bits of word 0 and the high 26 bits of word 1, times 2^-53."""
    w = _block(k[1], k[0], 0)
    return float(((w[0] >> 5) * 67108864 + (w[1] >> 6)) * 1.1102230246251565e-16)


def hit(k, i):
    x = _uniform(_fold(k, 2 * i))
    y = _uniform(_fold(k, 2 * i + 1))
    return 1 if x * x + y * y < 1.0 else 0


def stream_hits(k, m):
    acc = 0
    for i in range(m):
        acc = acc + hit(k, i)
    return acc


def monte_carlo(streams, m):
    root = _key(42)
    total = 0
    for s in range(streams):
        total = total + stream_hits(_fold(root, s), m)
    return total


if __name__ == '__main__':
    import sys

    print(monte_carlo(int(sys.argv[1]), int(sys.argv[2])))
