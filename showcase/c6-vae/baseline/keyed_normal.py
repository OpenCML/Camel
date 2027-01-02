# C6 -- the keyed normal draws the PyTorch counterpart trains on.
#
# The epsilons are the Camel library's own: `random::normal` draws Philox4x32-10 keyed by
# `key(seed)` and folded per element (`src/stdlib/random/operators.cpp#normalOf`), and turns two
# 53-bit uniforms into a standard normal by Box-Muller.  The integer core is the published Philox
# definition and wraps at 32 and 64 bits, so every draw is the bit the library draws; it is the
# same integer core as the Monte Carlo peer `benchmarks/rq1/peers/c1_monte_carlo.py`.  Keyed draws
# are portable by design, which is what lets both sides of the showcase train on the same
# epsilons from the same seed with no pre-generated file.

import math

import numpy as np

M0 = 0xD2511F53
M1 = 0xCD9E8D57
W0 = 0x9E3779B9
W1 = 0xBB67AE85
MASK32 = 0xFFFFFFFF
MASK64 = 0xFFFFFFFFFFFFFFFF
TWO_PI = 6.283185307179586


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


def _uniform53(k, counter):
    """A double in [0, 1): the high 27 bits of word 0 and the high 26 bits of word 1, times 2^-53."""
    w = _block(k[1], k[0], counter & MASK64)
    return float(((w[0] >> 5) * 67108864 + (w[1] >> 6)) * 1.1102230246251565e-16)


def normal_of(k):
    """The standard normal of one key: Box-Muller on the two 53-bit uniforms."""
    u = 1.0 - _uniform53(k, 0)
    v = _uniform53(k, 1)
    return math.sqrt(-2.0 * math.log(u)) * math.cos(TWO_PI * v)


def normal_array(seed, rows, cols):
    """`normal::<f32><shape: [rows, cols]>(fold_in(key(seed), 1))` as a float32 array.

    Element (r, c) is the scalar normal of `fold_in(fold_in(key(seed), 1), r * cols + c)`; each
    double value is rounded once into float32, as the library's array draw does.
    """
    root = _fold(_key(seed), 1)
    flat = [normal_of(_fold(root, i)) for i in range(rows * cols)]
    return np.asarray(flat, dtype=np.float32).reshape(rows, cols)
