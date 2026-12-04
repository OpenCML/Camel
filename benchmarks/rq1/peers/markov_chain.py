#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""C0 markov chain, the CPython peer: one chain of `steps` rounds over a real-valued distribution
of `states` states, the same algorithm as `benchmarks/parallel/cases/markov_chain.cml`.

The row's work segment is one run of `markov_chain(states, steps)`, which answers the checksum the
Camel program prints. The transition matrix is built inside the segment, as it is inside the Camel
program's body: the build is `states` squared once, the rounds are `steps` times that. The matrix and
the starting distribution are the Camel program's integer arithmetic, so the numbers agree bit for
bit. `states` and `steps` come from the matrix table's `bench_args`, not from here.
"""


def build_matrix(states):
    t = []
    for k in range(states * states):
        i = k // states
        j = k % states
        base = 16.0 + float((i * 7 + j * 13) % 5) - 2.0
        t.append(base + (0.5 if i % 2 == 0 else -0.5))
    return t


def next_state(p, t, states):
    q = []
    for j in range(states):
        total = 0.0
        for i in range(states):
            total = total + p[i] * t[i * states + j]
        q.append(total)
    norm = 0.0
    for value in q:
        norm = norm + value
    scale = float(states) / norm
    return [value * scale for value in q]


def markov_chain(states, steps):
    t = build_matrix(states)
    p = [1.0] * states
    for _ in range(steps):
        p = next_state(p, t, states)
    checksum = 0
    for k in range(states):
        checksum = checksum + int(p[k] * 1000000.0) * (k + 1)
    return checksum


if __name__ == '__main__':
    import sys

    print(markov_chain(int(sys.argv[1]), int(sys.argv[2])))
