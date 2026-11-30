# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""The same three loops written in JAX, in the form Python control flow gives them.

This is the JAX column's control: each function below is its port with `torch` replaced by
`jax.numpy` and the loop left as written. Tracing it under `jit` is what the column measures: a loop
whose length is the run's cannot be traced, and the exception says which line asked for the value.
"""
import jax
import jax.numpy as jnp
from jax import lax

jax.config.update("jax_enable_x64", True)


# ---- reinforce: the episode loop stops when the episode ends ------------------------------------
def reinforce_episode(p, length):
    """`for t in range(1, 10000)` with `if t >= length: break`, over a two-state stand-in."""
    state = jnp.zeros(4)
    total = jnp.zeros(())
    t = 1
    while t < 10000:
        x = jnp.tanh(state @ p[0:16].reshape(4, 4) + p[16:20])
        state = jnp.roll(state, shift=1)
        total = total + x[0]
        if t >= length:
            break
        t += 1
    return total


def reinforce_episode_scan(p, length, bound=64):
    """The form `jit` needs: a fixed bound with a mask that freezes the state after the stop."""
    def body(carry, step):
        state, total, live = carry
        x = jnp.tanh(state @ p[0:16].reshape(4, 4) + p[16:20])
        total = jnp.where(live, total + x[0], total)
        live = live & (step + 1 < length)
        state = jnp.where(live, jnp.roll(state, shift=1), state)
        return (state, total, live), None
    (_, total, _), _ = lax.scan(body, (jnp.zeros(4), jnp.zeros(()), jnp.bool_(True)), jnp.arange(bound))
    return total


# ---- minGPT generate: one token per round, the context grows ----------------------------------
def generate(p, idx, max_new_tokens, block_size=16, vocab=32):
    """`for _ in range(max_new_tokens)` with the crop, the softmax and the concatenation."""
    for _ in range(max_new_tokens):
        idx_cond = idx if idx.shape[1] <= block_size else idx[:, -block_size:]
        h = jnp.tanh(idx_cond @ p[0 : vocab * 8].reshape(vocab, 8))
        logits = h[:, -1, :] @ p[vocab * 8 :].reshape(8, vocab)
        probs = jax.nn.softmax(logits, axis=-1)
        idx_next = jnp.argmax(probs, axis=-1, keepdims=True)
        idx = jnp.concatenate((idx, idx_next), axis=1)
    return idx


def generate_scan(p, idx, max_new_tokens, block_size=16, vocab=32):
    """The `jit` form: a fixed-shape window carried by `lax.scan`.

    The growing `cat` of the source cannot be a `scan` carry -- a carry's shape is fixed, and the
    sequence grows every round. The form `jit` needs therefore keeps a window of `block_size`
    indices and slides it, collecting the sampled tokens in the scan's outputs.
    """
    window = jnp.zeros((1, block_size), dtype=jnp.int64).at[:, -idx.shape[1] :].set(idx)

    def body(carry, _):
        emb = p[0 : vocab * 8].reshape(vocab, 8)
        h = jnp.tanh(emb[carry])
        logits = h[:, -1, :] @ p[vocab * 8 :].reshape(8, vocab)
        idx_next = jnp.argmax(jax.nn.softmax(logits, axis=-1), axis=-1, keepdims=True)
        slid = jnp.concatenate((carry[:, 1:], idx_next), axis=1)
        return slid, idx_next

    _, tokens = lax.scan(body, window, jnp.arange(max_new_tokens))
    return jnp.concatenate((idx, tokens.reshape(1, -1)), axis=1)


# ---- odeint: the step size is the error estimate's ---------------------------------------------
def ode_advance(p, next_t, dt=0.25):
    """`while next_t > t1: t0, t1, y, dt = adaptive_step(...)`."""
    y = jnp.ones(1)
    t = 0.0
    while next_t > t:
        f0 = -p[0] * y
        y_new = y + dt * f0
        err = jnp.abs(dt * (f0 - (-p[0] * y_new))).max()
        if err <= 1e-6:
            y = y_new
            t = t + dt
            dt = dt * 1.2
        else:
            dt = dt * 0.5
    return y


def ode_advance_scan(p, next_t, bound=256, dt=0.25):
    """The `jit` form: a fixed bound of rounds with a mask that keeps the state after the end."""
    def body(carry, _):
        y, t, dt, live = carry
        f0 = -p[0] * y
        y_new = y + dt * f0
        err = jnp.abs(dt * (f0 - (-p[0] * y_new))).max()
        ok = err <= 1e-6
        y = jnp.where(live & ok, y_new, y)
        t = jnp.where(live & ok, t + dt, t)
        dt = jnp.where(live & ok, dt * 1.2, jnp.where(live, dt * 0.5, dt))
        live = live & (t < next_t)
        return (y, t, dt, live), None
    (y, _, _, _), _ = lax.scan(body, (jnp.ones(1), jnp.float64(0.0), jnp.float64(dt), jnp.bool_(True)), jnp.arange(bound))
    return y