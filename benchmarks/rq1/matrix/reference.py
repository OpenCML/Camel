#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Reference answers of the RQ1 matrix programs, computed without the compiler.

Usage: reference.py <id> [name=value ...]     prints the expected output of the program.

Each function is a plain Python statement of the same problem, written from the problem's own
definition (or the published value it is checked against, named in the comment). Philox4x32-10 is
written from the published constants (Salmon et al., SC11, Random123) and the key layout of
src/kernel/include/camel/utils/philox.h.
"""
import sys


def fib(n):
    a, b = 0, 1
    for _ in range(n):
        a, b = b, a + b
    return a


def queens(n):
    # Number of solutions of the n-queens problem (OEIS A000170: 8 -> 92, 9 -> 352, 10 -> 724).
    cols, d1, d2 = set(), set(), set()

    def go(r):
        if r == n:
            return 1
        t = 0
        for c in range(n):
            if c in cols or r + c in d1 or r - c in d2:
                continue
            cols.add(c)
            d1.add(r + c)
            d2.add(r - c)
            t += go(r + 1)
            cols.remove(c)
            d1.remove(r + c)
            d2.remove(r - c)
        return t

    return go(0)


def permute_calls(n):
    # The AWFY permute makes 8660 calls for n = 6. A call at k > 0 makes one call at k - 1 and then
    # k more, one per position: c(0) = 1, c(k) = 1 + (k + 1) * c(k - 1). Checked against the
    # literal swapping algorithm (permute_literal) for small n, and against 8660 for n = 6.
    c = 1
    for k in range(1, n + 1):
        c = 1 + (k + 1) * c
    return c


def permute_literal(n):
    v = [0] * n
    count = 0

    def permute(k):
        nonlocal count
        count += 1
        if k != 0:
            k1 = k - 1
            permute(k1)
            for i in range(k1, -1, -1):
                v[k1], v[i] = v[i], v[k1]
                permute(k1)
                v[k1], v[i] = v[i], v[k1]

    permute(n)
    return count


def sieve(size, rounds):
    flags = [True] * (size + 1)
    for p in range(2, int(size ** 0.5) + 1):
        if flags[p]:
            for m in range(p * p, size + 1, p):
                flags[m] = False
    return rounds * sum(1 for p in range(2, size + 1) if flags[p])


def mandelbrot_awfy(size):
    # AWFY mandelbrot, as published: 500 -> 191, 750 -> 50, 1 -> 128.
    total = 0
    for y in range(size):
        ci = 2.0 * y / size - 1.0
        acc = bits = 0
        for x in range(size):
            zrzr = zi = zizi = 0.0
            cr = 2.0 * x / size - 1.5
            z = 0
            escape = 0
            while not escape and z < 50:
                zr = zrzr - zizi + cr
                zi = 2.0 * zr * zi + ci
                zrzr = zr * zr
                zizi = zi * zi
                if zrzr + zizi > 4.0:
                    escape = 1
                z += 1
            acc = (acc << 1) + escape
            bits += 1
            if bits == 8:
                total ^= acc
                acc = bits = 0
            elif x == size - 1:
                acc <<= 8 - bits
                total ^= acc
                acc = bits = 0
    return total


def binary_trees(max_depth):
    # CLBG binary-trees. Published for depth 10: "stretch tree of depth 11 / check: 4095",
    # "1024 trees of depth 4 / check: 31744", ..., "long lived tree of depth 10 / check: 2047".
    min_depth = 4
    top = max(min_depth + 2, max_depth)

    def nodes(d):
        return 2 ** (d + 1) - 1

    out = ['stretch tree of depth %d\t check: %d' % (top + 1, nodes(top + 1))]
    for d in range(min_depth, top + 1, 2):
        it = 2 ** (top - d + min_depth)
        out.append('%d\t trees of depth %d\t check: %d' % (it, d, it * nodes(d)))
    out.append('long lived tree of depth %d\t check: %d' % (top, nodes(top)))
    return '\n'.join(out)


def spectral_norm(n):
    # CLBG spectral-norm. Published: n = 100 -> 1.274219991, n = 5500 -> 1.274224153.
    def a(i, j):
        return 1.0 / ((i + j) * (i + j + 1) // 2 + i + 1)

    def av(v):
        return [sum(a(i, j) * v[j] for j in range(n)) for i in range(n)]

    def atv(v):
        return [sum(a(j, i) * v[j] for j in range(n)) for i in range(n)]

    u = [1.0] * n
    v = u
    for _ in range(10):
        v = atv(av(u))
        u = atv(av(v))
    vbv = sum(u[i] * v[i] for i in range(n))
    vv = sum(x * x for x in v)
    return '%.9f' % ((vbv / vv) ** 0.5)


def nbody(steps):
    # CLBG nbody. Published: 1000 steps -> -0.169075164 / -0.169087605; 50000000 -> -0.169059907.
    pi = 3.141592653589793
    sm = 4 * pi * pi
    dpy = 365.24
    b = [[0, 0, 0, 0, 0, 0, sm],
         [4.84143144246472090e+00, -1.16032004402742839e+00, -1.03622044471123109e-01,
          1.66007664274403694e-03 * dpy, 7.69901118419740425e-03 * dpy, -6.90460016972063023e-05 * dpy,
          9.54791938424326609e-04 * sm],
         [8.34336671824457987e+00, 4.12479856412430479e+00, -4.03523417114321381e-01,
          -2.76742510726862411e-03 * dpy, 4.99852801234917238e-03 * dpy, 2.30417297573763929e-05 * dpy,
          2.85885980666130812e-04 * sm],
         [1.28943695621391310e+01, -1.51111514016986312e+01, -2.23307578892655734e-01,
          2.96460137564761618e-03 * dpy, 2.37847173959480950e-03 * dpy, -2.96589568540237556e-05 * dpy,
          4.36624404335156298e-05 * sm],
         [1.53796971148509165e+01, -2.59193146099879641e+01, 1.79258772950371181e-01,
          2.68067772490389322e-03 * dpy, 1.62824170038242295e-03 * dpy, -9.51592254519715870e-05 * dpy,
          5.15138902046611451e-05 * sm]]
    b = [[float(x) for x in r] for r in b]
    for k in range(3):
        b[0][3 + k] = -sum(r[3 + k] * r[6] for r in b) / sm

    def energy():
        e = 0.0
        for i, r in enumerate(b):
            e += 0.5 * r[6] * (r[3] ** 2 + r[4] ** 2 + r[5] ** 2)
            for s in b[i + 1:]:
                d = ((r[0] - s[0]) ** 2 + (r[1] - s[1]) ** 2 + (r[2] - s[2]) ** 2) ** 0.5
                e -= r[6] * s[6] / d
        return e

    first = energy()
    dt = 0.01
    for _ in range(steps):
        for i in range(5):
            for j in range(i + 1, 5):
                dx = [b[i][k] - b[j][k] for k in range(3)]
                d2 = sum(x * x for x in dx)
                mag = dt / (d2 * d2 ** 0.5)
                for k in range(3):
                    b[i][3 + k] -= dx[k] * b[j][6] * mag
                    b[j][3 + k] += dx[k] * b[i][6] * mag
        for r in b:
            for k in range(3):
                r[k] += dt * r[3 + k]
    return '%.9f\n%.9f' % (first, energy())


def markov_chain(states, steps):
    # The program's own definition: the transition matrix from integer arithmetic, a distribution
    # advanced `steps` times and renormalised to sum `states`, then a weighted integer checksum.
    t = []
    for i in range(states):
        for j in range(states):
            base = 16.0 + float((i * 7 + j * 13) % 5) - 2.0
            t.append(base + (0.5 if i % 2 == 0 else -0.5))
    p = [1.0] * states
    for _ in range(steps):
        q = []
        for j in range(states):
            s = 0.0
            for i in range(states):
                s = s + p[i] * t[i * states + j]
            q.append(s)
        total = 0.0
        for v in q:
            total += v
        scale = float(states) / total
        p = [v * scale for v in q]
    return sum(int(p[k] * 1000000.0) * (k + 1) for k in range(states))


# ---- Philox4x32-10 (Random123) and the keys of c1_monte_carlo.cml ----

M32 = 0xFFFFFFFF
M64 = (1 << 64) - 1


def philox_block(key, lo, hi):
    c0, c1, c2, c3 = lo & M32, lo >> 32, hi & M32, hi >> 32
    k0, k1 = key & M32, key >> 32
    for _ in range(10):
        p0 = 0xD2511F53 * c0
        p1 = 0xCD9E8D57 * c2
        c0, c1, c2, c3 = ((p1 >> 32) ^ c1 ^ k0) & M32, p1 & M32, ((p0 >> 32) ^ c3 ^ k1) & M32, p0 & M32
        k0 = (k0 + 0x9E3779B9) & M32
        k1 = (k1 + 0xBB67AE85) & M32
    return c0, c1, c2, c3


def philox(k, counter):
    # random.cml: philox(k, counter) is the block of key = k.lo and counter = (k.hi, counter).
    return philox_block(k[1], k[0], counter & M64)


def fold(k, i):
    w = philox(k, -3 - i)
    return ((w[0] << 32) + w[1], (w[2] << 32) + w[3])


def uniform(k):
    w = philox(k, 0)
    return float((w[0] // 32) * 67108864 + w[1] // 64) * 1.1102230246251565e-16


def monte_carlo(streams, m):
    root = (0, 42)
    total = 0
    for s in range(streams):
        k = fold(root, s)
        for i in range(m):
            x = uniform(fold(k, 2 * i))
            y = uniform(fold(k, 2 * i + 1))
            total += 1 if x * x + y * y < 1.0 else 0
    return total


def main():
    prog, args = sys.argv[1], dict(a.split('=') for a in sys.argv[2:])

    def g(name):
        return int(args[name])

    if prog in ('a1', 'c4'):
        print(fib(g('n')))
    elif prog == 'a2':
        print(binary_trees(g('max_depth')))
    elif prog == 'a3':
        print(queens(g('n')))
    elif prog == 'a4':
        n = g('n')
        if n <= 8:
            assert permute_literal(n) == permute_calls(n)
        print(permute_calls(n))
    elif prog in ('b1', 'c2'):
        print(mandelbrot_awfy(g('size')))
    elif prog == 'b2':
        print(nbody(g('steps')))
    elif prog == 'b3':
        print(spectral_norm(g('n')))
    elif prog == 'b4':
        print(sieve(g('size'), g('rounds')))
    elif prog == 'c0':
        print(markov_chain(g('states'), g('steps')))
    elif prog == 'c1':
        print(monte_carlo(g('streams'), g('m')))
    else:
        sys.exit('unknown program ' + prog)


if __name__ == '__main__':
    main()
