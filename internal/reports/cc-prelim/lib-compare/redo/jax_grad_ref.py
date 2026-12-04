#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""JAX reference for the large MLP: same network, same f32 constants, same shapes as big_grad_n*.cml.

The paper's claim is that a gradient agrees with JAX; this file is the reference side of that, and its
timings give the multiple the reading reports. It does not try to match Camel's back end: both sides
take their default thread pool, which is reported next to the numbers.

Prints one JSON object on stdout, so the driver does not have to parse prose.
"""
import json
import statistics
import sys
import time

import jax
import jax.numpy as jnp

ROWS, FEATURES, CLASSES = 32, 64, 10


def build(n):
    x = jnp.ones((ROWS, FEATURES), dtype=jnp.float32) * jnp.float32(0.5)
    t = jnp.zeros((ROWS, CLASSES), dtype=jnp.float32)
    one = jnp.float32(1.0)
    m = {
        'w1': jnp.ones((FEATURES, n), dtype=jnp.float32) * (one / jnp.float32(FEATURES)),
        'b1': jnp.zeros((n,), dtype=jnp.float32),
        'w2': jnp.ones((n, n), dtype=jnp.float32) * (one / jnp.float32(n)),
        'b2': jnp.zeros((n,), dtype=jnp.float32),
        'w3': jnp.ones((n, CLASSES), dtype=jnp.float32) * (one / jnp.float32(n)),
        'b3': jnp.zeros((CLASSES,), dtype=jnp.float32),
    }
    return x, t, m


def forward(m, x):
    h1 = jax.nn.relu(x @ m['w1'] + m['b1'])
    h2 = jax.nn.relu(h1 @ m['w2'] + m['b2'])
    return h2 @ m['w3'] + m['b3']


def main():
    n = int(sys.argv[1])
    x, t, m = build(n)

    def loss(mm):
        d = forward(mm, x) - t
        return jnp.mean(d * d)

    fwd = jax.jit(lambda mm: loss(mm))
    grd = jax.jit(jax.grad(loss))

    # one warm-up of each leg (JIT compile + first execution are not part of the reading)
    v0 = fwd(m)
    g0 = grd(m)
    v0.block_until_ready()
    jax.tree_util.tree_map(lambda a: a.block_until_ready(), g0)

    def timed(fn, arg, reps=10):
        out = []
        for _ in range(reps):
            s = time.perf_counter_ns()
            r = fn(arg)
            jax.tree_util.tree_map(lambda a: a.block_until_ready(), r)
            out.append(time.perf_counter_ns() - s)
        return out

    fwd_ns = timed(fwd, m)
    grd_ns = timed(grd, m)

    print(json.dumps({
        'n': n,
        'jax_version': jax.__version__,
        'device': str(jax.devices()[0]),
        'default_backend': jax.default_backend(),
        'rows': ROWS, 'features': FEATURES, 'classes': CLASSES,
        'fval': float(v0),
        'gsum_w1': float(jnp.sum(g0['w1'])),
        'forward_ns': fwd_ns,
        'gradient_ns': grd_ns,
        'forward_median_ns': int(statistics.median(fwd_ns)),
        'gradient_median_ns': int(statistics.median(grd_ns)),
    }))
    return 0


if __name__ == '__main__':
    sys.exit(main())