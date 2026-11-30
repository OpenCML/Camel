# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""JAX versions of the three programs, with the same data, the same start and the same arithmetic.

Each program has two forms:

  `<name>_eager`  Python control flow on concrete values, which is what `jax.grad` allows without `jit`:
                  the loop runs as many rounds as the data asks for, as the Camel program does.
  `<name>_scan`   the form `jax.jit` needs: JAX cannot reverse-differentiate a `while_loop` (a loop whose
                  length is not known when the program is traced), so the loop becomes a `lax.scan` of a
                  fixed upper bound on the length with a mask that freezes the state after the stop.

Everything is float64 (`jax_enable_x64`), as the Camel programs are.
"""
import jax
import jax.numpy as jnp
from jax import lax

jax.config.update("jax_enable_x64", True)

# ---------------------------------------------------------------------------------------------
# rnn_varlen: three sequences, stop at the end marker (-9)

RNN_P = [0.3, -0.2, 0.1, 0.4, 0.25, -0.35, -0.15, 0.5, 0.2, 0.7, -0.4, 0.5, 0.1, -0.1, 0.05, 0.6, -0.3, 0.8]
RNN_SEQS = [
    [0.5, -1.0, 0.8, 0.3, 0.9, -9.0, 0.0, 0.0],
    [-0.7, 0.2, -9.0, 0.0, 0.0, 0.0, 0.0, 0.0],
    [0.1, 0.6, -0.4, 0.8, -9.0, 0.0, 0.0, 0.0],
]
RNN_TARGETS = [0.4, -0.3, 0.2]


def _rnn_unpack(p):
    return p[0:9].reshape(3, 3), p[9:12], p[12:15], p[15:18]


def rnn_eager(p, seqs=None):
    wh, wx, b, wo = _rnn_unpack(p)
    seqs = RNN_SEQS if seqs is None else seqs
    total = 0.0
    for seq, target in zip(seqs, RNN_TARGETS):
        h = jnp.zeros(3)
        i = 0
        while seq[i] >= -5.0:
            h = jnp.tanh(h @ wh + wx * seq[i] + b)
            i += 1
        d = jnp.sum(jnp.tanh(h) * wo) - target
        total = total + d * d
    return total


def rnn_scan(p, seqs=None):
    wh, wx, b, wo = _rnn_unpack(p)
    seqs = jnp.array(RNN_SEQS if seqs is None else seqs)
    targets = jnp.array(RNN_TARGETS)

    def one(seq, target):
        def step(carry, x):
            h, alive = carry
            alive = alive & (x >= -5.0)
            h = jnp.where(alive, jnp.tanh(h @ wh + wx * x + b), h)
            return (h, alive), None
        (h, _), _ = lax.scan(step, (jnp.zeros(3), jnp.array(True)), seq)
        d = jnp.sum(jnp.tanh(h) * wo) - target
        return d * d

    return jnp.sum(jax.vmap(one)(seqs, targets))


RNN = dict(p=RNN_P, eager=rnn_eager, scan=rnn_scan)

# ---------------------------------------------------------------------------------------------
# adaptive_ode: x'' = -k x - c x' - 0.5 x^3 + a, dt = 0.2 / (1 + v^2 + acc^2), until t > 2

ODE_P = [4.0, 0.3, 0.8]
ODE_MAX_STEPS = 400


def _ode_step(p, t, x, v):
    k, c, a = p[0], p[1], p[2]
    acc = 0.0 - k * x - c * v - 0.5 * x * x * x + a
    dt = 0.2 / (1.0 + v * v + acc * acc)
    v1 = v + dt * acc
    x1 = x + dt * v1
    return t + dt, x1, v1


def ode_eager(p):
    t, x, v = 0.0, 1.0, 0.0
    steps = 0
    while not (t > 2.0):
        t, x, v = _ode_step(p, t, x, v)
        steps += 1
    ode_eager.steps = steps
    return (x - 0.3) * (x - 0.3) + 0.1 * v * v


def ode_scan(p):
    def step(carry, _):
        t, x, v = carry
        done = t > 2.0
        t1, x1, v1 = _ode_step(p, t, x, v)
        return (jnp.where(done, t, t1), jnp.where(done, x, x1), jnp.where(done, v, v1)), None

    (t, x, v), _ = lax.scan(step, (0.0, 1.0, 0.0), None, length=ODE_MAX_STEPS)
    return (x - 0.3) * (x - 0.3) + 0.1 * v * v


ODE = dict(p=ODE_P, eager=ode_eager, scan=ode_scan)

# ---------------------------------------------------------------------------------------------
# early_stop_train: gradient descent on a linear model, stop below training loss 0.05 or after 40 steps

ES_P = [0.1, -0.2, 0.05]
ES_X = [[1.0, 0.5], [0.3, 1.2], [-0.8, 0.4], [0.9, -0.6], [-0.2, 0.7], [1.1, 0.1], [-1.0, -0.9], [0.6, 0.8]]
ES_Y = [1.2, 0.9, -0.2, 0.9, 0.2, 1.1, -1.4, 1.0]
ES_XV = [[0.5, 0.5], [-0.4, 0.9], [1.0, -0.3], [0.2, -0.7]]
ES_YV = [0.8, 0.4, 0.5, -0.1]
ES_MAX = 40


def _es_data():
    return (jnp.array(ES_X), jnp.array(ES_Y), jnp.array(ES_XV), jnp.array(ES_YV))


def _es_stop(l, i):
    return l < 0.05 + float(i // 40) * 1000.0


def es_eager(p):
    X, y, Xv, yv = _es_data()
    w, lr = p[0:2], p[2]
    i = 0
    while True:
        r = X @ w - y
        l = jnp.sum(r * r) / 8.0
        if _es_stop(l, i):
            break
        w = w - (X.T @ r) * lr * 0.5
        i += 1
    es_eager.steps = i
    r = Xv @ w - yv
    return jnp.sum(r * r) / 4.0


def es_scan(p):
    X, y, Xv, yv = _es_data()

    def step(carry, i):
        w, stopped = carry
        r = X @ w - y
        l = jnp.sum(r * r) / 8.0
        stopped = stopped | (l < 0.05 + (i // 40).astype(jnp.float64) * 1000.0)
        w = jnp.where(stopped, w, w - (X.T @ r) * p[2] * 0.5)
        return (w, stopped), None

    (w, _), _ = lax.scan(step, (p[0:2], jnp.array(False)), jnp.arange(ES_MAX + 1))
    r = Xv @ w - yv
    return jnp.sum(r * r) / 4.0


ES = dict(p=ES_P, eager=es_eager, scan=es_scan)

PROGRAMS = {"rnn_varlen": RNN, "adaptive_ode": ODE, "early_stop_train": ES}
