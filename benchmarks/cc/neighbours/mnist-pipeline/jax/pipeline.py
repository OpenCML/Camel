# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""The six steps of section 5.3's MNIST pipeline, written six times over.

Each step is a separate mode of this one file: `--step 1` to `--step 6`. Where a step cannot be
written the way Lang writes it, the file keeps both forms -- `original` (the Lang shape, as close
as the framework allows) and `rewritten` (the least change that runs) -- and prints which one ran.
Nothing here is tuned for speed: the point of each mode is to print what the framework did, what
it refused and what it lost, so that a reading can quote it.

The data is the MNIST pair `benchmarks/rq2/mnist/make_data.py` writes at the paper's size:
40000 train and 60000 test rows, 784 features, one hidden layer of 256, ten classes.
"""
import argparse
import os
import sys
import time

import numpy as np

DATA = os.environ.get('MNIST_DATA', r'G:\Temp\mnist\data')
HIDDEN = 256
CLASSES = 10
FEATURES = 784


def banner(text):
    print('=' * 78)
    print(text)
    print('=' * 78)
    sys.stdout.flush()


def load():
    x = np.load(os.path.join(DATA, 'x_train.npy'))
    y = np.load(os.path.join(DATA, 'y_train.npy')).astype(np.int32)
    w1 = np.load(os.path.join(DATA, 'w1.npy'))
    b1 = np.load(os.path.join(DATA, 'b1.npy'))
    w2 = np.load(os.path.join(DATA, 'w2.npy'))
    b2 = np.load(os.path.join(DATA, 'b2.npy'))
    return x, y, (w1, b1, w2, b2)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--step', type=int, required=True, choices=(0, 1, 2, 3, 4, 5, 6))
    parser.add_argument('--form', choices=('original', 'rewritten', 'fori', 'vmap'), default='rewritten')
    parser.add_argument('--limit', type=int, default=2048, help='rows used by the small steps')
    args = parser.parse_args()

    import jax
    import jax.numpy as jnp
    import jaxlib

    banner(f'step {args.step} form {args.form}')
    print('jax', jax.__version__, 'jaxlib', jaxlib.__version__)
    print('devices', jax.devices(), 'default_backend', jax.default_backend())

    x, y, (w1, b1, w2, b2) = load()
    xb = jnp.asarray(x[:args.limit])
    yb = jnp.asarray(y[:args.limit])
    params = {'w1': jnp.asarray(w1), 'b1': jnp.asarray(b1),
              'w2': jnp.asarray(w2), 'b2': jnp.asarray(b2)}

    if args.step == 0:
        timed(jax, jnp, params, xb, yb)
    elif args.step == 1:
        step_cse(jax, jnp, params, xb, yb, args.form)
    elif args.step == 2:
        step_early_stop(jax, jnp, params, xb, yb, args.form)
    elif args.step == 3:
        step_progress(jax, jnp, params, xb, yb, args.form)
    elif args.step == 4:
        if args.form in ('original', 'fori', 'vmap'):
            step_scalar_loop(jax, jnp, x, args.form)
        else:
            step_scalar(jax, jnp, x, args.form)
    elif args.step == 5:
        step_gpu(jax, jnp, params, xb, yb, args.form)
    else:
        step_onnx(jax, jnp, params, xb, yb, args.form)


# ---------------------------------------------------------------- step 1: cse then differentiate

def loss_duplicate(p, x, y):
    """The normaliser and the one-hot encoding built twice, as the Lang programme first reads."""
    import jax
    import jax.numpy as jnp
    h = jnp.maximum(x @ p['w1'] + p['b1'], 0.0)
    logits = h @ p['w2'] + p['b2']
    lse_one = jax.scipy.special.logsumexp(logits, axis=-1)
    lse_two = jax.scipy.special.logsumexp(logits, axis=-1)
    one_hot_one = jax.nn.one_hot(y, logits.shape[-1])
    one_hot_two = jax.nn.one_hot(y, logits.shape[-1])
    picked = jnp.sum(one_hot_one * logits, axis=-1) + jnp.sum(one_hot_two * lse_two[:, None] * 0.0, axis=-1)
    return -jnp.mean(picked - lse_one), lse_one


def loss_shared(p, x, y):
    """The normaliser and the one-hot encoding built once and used twice."""
    import jax
    import jax.numpy as jnp
    h = jnp.maximum(x @ p['w1'] + p['b1'], 0.0)
    logits = h @ p['w2'] + p['b2']
    lse = jax.scipy.special.logsumexp(logits, axis=-1)
    one_hot = jax.nn.one_hot(y, logits.shape[-1])
    return -jnp.mean(jnp.sum(one_hot * logits, axis=-1) - lse), lse


def step_cse(jax, jnp, params, xb, yb, form):
    from jax import jit

    fn = loss_duplicate if form == 'original' else loss_shared
    print('\n--- jaxpr of the loss (as written, before differentiating) ---')
    jaxpr = jax.make_jaxpr(fn)(params, xb, yb)
    text = str(jaxpr)
    print(text[:6000])
    print('\n--- jaxpr counts ---')
    print('logsumexp sub-jaxprs in jaxpr:', text.count('logsumexp'))
    print('one_hot sub-jaxprs in jaxpr:   ', text.count('_one_hot'))
    print('equations in jaxpr:            ', len([ln for ln in text.splitlines() if ' = ' in ln]))

    print('\n--- StableHLO of the jitted loss ---')
    try:
        lowered = jit(fn).lower(params, xb, yb)
        hlo = lowered.as_text()
    except Exception as exc:                                   # noqa: BLE001
        print('lowering failed:', type(exc).__name__, exc)
        return
    print('StableHLO lines:', len(hlo.splitlines()))
    print('exponential ops in StableHLO:', hlo.count('exponential'))
    print('reduce ops in StableHLO:     ', hlo.count('reduce'))
    print('logsumexp ops in StableHLO:  ', hlo.count('logistic') + hlo.count('log('))
    print('\n--- first 30 lines of StableHLO ---')
    print('\n'.join(hlo.splitlines()[:30]))

    print('\n--- differentiating the loss (the paper\'s order: cse first, then with_grad) ---')
    try:
        (value, aux), grads = jax.value_and_grad(fn, argnums=0, has_aux=True)(params, xb, yb)
        print('value_and_grad with the auxiliary output ok: loss', float(value),
              'aux shape', getattr(aux, 'shape', None), 'grad w1 sum', float(jnp.sum(grads['w1'])))
    except Exception as exc:                                   # noqa: BLE001
        print('value_and_grad has_aux=True failed:', type(exc).__name__)
        print(str(exc)[:600])
        grads = jax.grad(lambda p: fn(p, xb, yb)[0])(params)
        print('grad through the loss only ok, w1 sum', float(jnp.sum(grads['w1'])))


# ------------------------------------------------------- step 2: early stop by the loss itself

def step_early_stop(jax, jnp, params, xb, yb, form):
    import jax
    from jax import jit
    import jax.lax as lax
    batch = 100
    target = 2.2
    steps_max = 8

    def one_step(p, i):
        b = lax.dynamic_slice(xb, (i * batch, 0), (batch, FEATURES))
        t = lax.dynamic_slice(yb, (i * batch,), (batch,))

        def loss_of(pp):
            h = jnp.maximum(b @ pp['w1'] + pp['b1'], 0.0)
            logits = h @ pp['w2'] + pp['b2']
            logp = logits - jax.scipy.special.logsumexp(logits, axis=-1)[:, None]
            one_hot = jax.nn.one_hot(t, CLASSES)
            return -jnp.mean(jnp.sum(one_hot * logp, axis=-1))

        loss, g = jax.value_and_grad(loss_of)(p)
        return jax.tree_util.tree_map(lambda a, g_: a - 0.05 * g_, p, g), loss

    if form == 'original':
        print('\n--- a python loop with break, traced under jit (the Lang shape) ---')
        try:
            @jit
            def run(p):
                i, loss = 0, jnp.array(1e9)
                while float(loss) > target and i < steps_max:
                    p, loss = one_step(p, i)
                    i += 1
                return i, loss
            print('result', run(params))
        except Exception as exc:                               # noqa: BLE001
            print('jit with a python while/break failed:', type(exc).__name__)
            print(str(exc)[:900])
        return

    print('\n--- lax.while_loop, forward only ---')
    try:
        def body(carry):
            p, i, _ = carry
            p, loss = one_step(p, i)
            return p, i + 1, loss

        def cond(carry):
            _, i, loss = carry
            return jnp.logical_and(i < steps_max, loss > target)

        @jit
        def run_while(p):
            return lax.while_loop(cond, body, (p, jnp.array(0), jnp.array(1e9)))

        out = run_while(params)
        print('steps taken', int(out[1]), 'final loss', float(out[2]))
    except Exception as exc:                                   # noqa: BLE001
        print('while_loop failed:', type(exc).__name__, str(exc)[:600])
        return

    print('\n--- differentiating through the early-stopping loop ---')
    try:
        def total(p):
            return run_while(p)[2]
        jax.grad(total)(params)
        print('grad through while_loop ok')
    except Exception as exc:                                   # noqa: BLE001
        print('grad through while_loop failed:', type(exc).__name__)
        print(str(exc)[:900])

    print('\n--- the same programme as lax.scan with a fixed upper bound and a mask ---')

    def scan_body(carry, i):
        p, loss = carry
        newp, this_loss = one_step(p, i)
        active = loss > target
        keep = jax.tree_util.tree_map(lambda a, n: jnp.where(active, n, a), p, newp)
        return (keep, this_loss), jnp.where(active, 1, 0)

    try:
        (p_final, last), took = lax.scan(scan_body, (params, jnp.array(1e9)), jnp.arange(steps_max))
        print('rounds that did work, by the mask:', int(jnp.sum(took)), 'last loss', float(last))
        grads = jax.grad(lambda p: jnp.sum(p['w1']))(p_final)
        print('grad through the masked scan', float(jnp.sum(grads['w1'])))
    except Exception as exc:                                   # noqa: BLE001
        print('masked scan failed:', type(exc).__name__, str(exc)[:600])


# ------------------------------------------------------ step 3: one progress line inside the loop

def step_progress(jax, jnp, params, xb, yb, form):
    import jax
    from jax import jit
    import jax.lax as lax
    steps = 5

    def loss_at(p, i):
        h = jnp.maximum(xb @ p['w1'] + p['b1'], 0.0)
        logits = h @ p['w2'] + p['b2']
        logp = logits - jax.scipy.special.logsumexp(logits, axis=-1)[:, None]
        one_hot = jax.nn.one_hot(yb, CLASSES)
        return -jnp.mean(jnp.sum(one_hot * logp, axis=-1))

    seen = []

    def body_with_python_print(carry, i):
        p, _ = carry
        loss = loss_at(p, i)
        seen.append(1)
        print('progress python-print', i, loss)
        return (p, loss), None

    def body_with_debug_print(carry, i):
        p, _ = carry
        loss = loss_at(p, i)
        jax.debug.print('progress debug-print {i} {loss}', i=i, loss=loss)
        return (p, loss), None

    if form == 'original':
        print('\n--- a python print inside a jitted loop body (the Lang shape) ---')
        run = jit(lambda p: lax.scan(body_with_python_print, (p, jnp.array(0.0)), jnp.arange(steps))[0][0])
        run(params)
        print('python print executed', len(seen), 'times for', steps, 'rounds')
        return

    print('\n--- jax.debug.print inside the same loop ---')
    run = jit(lambda p: lax.scan(body_with_debug_print, (p, jnp.array(0.0)), jnp.arange(steps))[0][0])
    run(params)
    print('(above: one line per round)')


# ------------------------------------------- step 4: the per-sample scalar feature under jit

def feature_one(x_row):
    """The per-sample hand feature: mean, standard deviation and maximum of one row."""
    import jax.numpy as jnp
    mean = jnp.mean(x_row)
    std = jnp.sqrt(jnp.mean((x_row - mean) ** 2))
    return jnp.stack([mean, std, jnp.max(x_row)])


# ------------------- step 4, the Lang shape: one loop over the row's own values, per sample

def sample_features_python_for(row):
    """The Lang `#jit` function's body, written as a python loop over the row's values."""
    import jax.numpy as jnp
    total = jnp.array(0.0)
    biggest = row[0]
    squares = jnp.array(0.0)
    for j in range(FEATURES):
        v = row[j]
        total = total + v
        biggest = jnp.maximum(biggest, v)
        squares = squares + v * v
    n = jnp.array(float(FEATURES), dtype=jnp.float32)
    mu = total / n
    return mu, biggest, squares / n - mu * mu


def sample_features_lang_while(x, sample, features):
    """The Lang function as it is written: a while loop whose bound is the runtime `features`."""
    import jax.numpy as jnp
    base = sample * features
    total = jnp.array(0.0)
    biggest = x[base]
    squares = jnp.array(0.0)
    j = 0
    while j < features:
        v = x[base + j]
        total = total + v
        biggest = jnp.maximum(biggest, v)
        squares = squares + v * v
        j = j + 1
    n = jnp.array(float(features), dtype=jnp.float32)
    mu = total / n
    return mu, biggest, squares / n - mu * mu


def sample_features_fori(x, sample, features):
    """The same pass with lax.fori_loop, which keeps one body instead of 784 copies."""
    import jax
    import jax.numpy as jnp
    import jax.lax as lax

    def body(j, carry):
        total, biggest, squares = carry
        v = x[sample * features + j]
        return total + v, jnp.maximum(biggest, v), squares + v * v

    total, biggest, squares = lax.fori_loop(
        0, features, body, (jnp.array(0.0), x[sample * features], jnp.array(0.0)))
    n = jnp.array(float(features), dtype=jnp.float32)
    mu = total / n
    return mu, biggest, squares / n - mu * mu


def step_scalar_loop(jax, jnp, x, form):
    """Step 4 in the Lang shape: a per-sample function containing the loop over the row."""
    import jax
    from jax import jit

    row = jnp.asarray(x[0])

    if form == 'original':
        print('\n--- the Lang function as written, a while on the runtime bound, under jit ---')
        try:
            run = jit(lambda r: sample_features_lang_while(r, 0, r.shape[0]))
            print('jit of the while-loop function:', run(row))
        except Exception as exc:                               # noqa: BLE001
            print('jit of the while-loop function failed:', type(exc).__name__)
            print(str(exc)[:900])

        print('\n--- the same while with the bound itself traced, under jit ---')
        try:
            run_traced = jit(lambda r, n: sample_features_lang_while(r, 0, n))
            print('result', run_traced(row, jnp.array(FEATURES)))
        except Exception as exc:                               # noqa: BLE001
            print('jit with a traced loop bound failed:', type(exc).__name__)
            print(str(exc)[:600])

        print('\n--- the same pass with a python for over a static bound, under jit ---')
        jaxpr = jax.make_jaxpr(sample_features_python_for)(row)
        text = str(jaxpr)
        lines = text.splitlines()
        print('jaxpr lines:', len(lines))
        print('equations in jaxpr:', len([ln for ln in lines if ' = ' in ln]))
        print('adds in jaxpr:', text.count(' add '))
        print('\n--- the first 12 and last 6 lines of that jaxpr ---')
        print('\n'.join(lines[:12]))
        print('...')
        print('\n'.join(lines[-6:]))
        out = jit(sample_features_python_for)(row)
        print('compiled result', [float(v) for v in out])
        return

    if form == 'fori':
        print('\n--- the same pass with lax.fori_loop ---')
        jaxpr = jax.make_jaxpr(lambda r: sample_features_fori(r, 0, r.shape[0]))(row)
        text = str(jaxpr)
        lines = text.splitlines()
        print('jaxpr lines:', len(lines))
        print('equations in jaxpr:', len([ln for ln in lines if ' = ' in ln]))
        print('\n--- the whole jaxpr ---')
        print(text)
        out = jit(lambda r: sample_features_fori(r, 0, r.shape[0]))(row)
        print('compiled result', [float(v) for v in out])
        return

    print('\n--- the loop body vectorised over the matrix with vmap ---')
    matrix = jnp.asarray(x[:512])
    mapped = jit(jax.vmap(lambda r: sample_features_fori(r, 0, r.shape[0])))
    mapped(matrix)
    jax.block_until_ready(mapped(matrix))
    t0 = time.perf_counter()
    out = jnp.stack(mapped(matrix), axis=-1)
    jax.block_until_ready(out)
    print('vmap over 512 rows: %.1f ms' % ((time.perf_counter() - t0) * 1000))
    print('first row features', [float(v) for v in out[0]])
    print('output shape', out.shape)

def step_scalar(jax, jnp, x, form):
    import jax
    from jax import jit
    matrix = jnp.asarray(x[:512])
    compiled = jit(feature_one)
    compiled(matrix[0])                                        # trace before timing

    if form == 'original':
        print('\n--- a python loop over the rows, each row through the compiled function ---')
        t0 = time.perf_counter()
        rows = [compiled(matrix[i]) for i in range(matrix.shape[0])]
        out = jnp.stack(rows)
        jax.block_until_ready(out)
        print('per-row python loop, one call per row: %d calls, %.1f ms'
              % (matrix.shape[0], (time.perf_counter() - t0) * 1000))
    else:
        print('\n--- the same function batched with vmap (one compiled call) ---')
        mapped = jax.vmap(compiled)
        mapped(matrix)
        jax.block_until_ready(mapped(matrix))
        t0 = time.perf_counter()
        out = mapped(matrix)
        jax.block_until_ready(out)
        print('vmap over the matrix: 1 call, %.1f ms' % ((time.perf_counter() - t0) * 1000))

    reference = np.stack([np.array(feature_one(np.asarray(row))) for row in np.asarray(matrix)[:8]])
    print('first row features', np.array(out[0]))
    print('maximum absolute difference against the numpy reference over 8 rows:',
          float(np.max(np.abs(np.array(out[:8]) - reference))))
    print('output shape', out.shape)


# ---------------------------------------------------------- step 5: the network on the device

def step_gpu(jax, jnp, params, xb, yb, form):
    import jax
    devices = jax.devices()
    print('\n--- devices and placement ---')
    print('jax.devices()', devices, 'default_backend', jax.default_backend())
    non_cpu = [d for d in devices if d.platform != 'cpu']
    if not non_cpu:
        print('no device other than the CPU is visible to this jaxlib')
        return
    device = non_cpu[0]
    print('placing the parameters and one batch on', device)
    p = jax.device_put(params, device)
    b = jax.device_put(xb, device)
    t = jax.device_put(yb, device)
    print('parameter placement', jax.tree_util.tree_map(lambda a: a.device, p)['w1'])
    print('batch placement', b.device)

    from jax import jit

    def train_step(p, x, y):
        def l(pp):
            h = jnp.maximum(x @ pp['w1'] + pp['b1'], 0.0)
            logits = h @ pp['w2'] + pp['b2']
            logp = logits - jax.scipy.special.logsumexp(logits, axis=-1)[:, None]
            one_hot = jax.nn.one_hot(y, CLASSES)
            return -jnp.mean(jnp.sum(one_hot * logp, axis=-1))

        loss, g = jax.value_and_grad(l)(p)
        return jax.tree_util.tree_map(lambda a, g_: a - 0.05 * g_, p, g), loss

    compiled = jit(train_step)
    p, loss = compiled(p, b, t)
    jax.block_until_ready(loss)
    t0 = time.perf_counter()
    for _ in range(5):
        p, loss = compiled(p, b, t)
    jax.block_until_ready(loss)
    print('five compiled steps on the device in %.1f ms, loss %.4f'
          % ((time.perf_counter() - t0) * 1000, float(loss)))
    print('result placement', p['w1'].device, 'platform', p['w1'].device.platform)


# ------------------------------------- step 6: export the trained forward pass and run it in ort

def step_onnx(jax, jnp, params, xb, yb, form):
    import jax

    def forward(p, x):
        h = jnp.maximum(x @ p['w1'] + p['b1'], 0.0)
        return h @ p['w2'] + p['b2']

    print('\n--- jax.export to StableHLO ---')
    exp = None
    try:
        from jax import export
        exp = export.export(jax.jit(forward))(params, xb[:4])
        mlir = exp.mlir_module()
        print('exported, StableHLO lines', len(mlir.splitlines()))
        print('\n'.join(mlir.splitlines()[:30]))
    except Exception as exc:                                   # noqa: BLE001
        print('jax.export failed:', type(exc).__name__)
        print(str(exc)[:900])
        return

    print('\n--- the StableHLO module, serialised ---')
    try:
        payload = exp.serialize()
        print('serialised StableHLO bytes', len(payload))
    except Exception as exc:                                   # noqa: BLE001
        print('serialise failed:', type(exc).__name__, str(exc)[:300])

    print('\n--- ONNX conversion path ---')
    for name in ('jax2tf', 'tensorflow', 'onnx', 'onnxruntime'):
        try:
            mod = __import__(name)
            print('import', name, 'ok', getattr(mod, '__version__', ''))
        except Exception as exc:                               # noqa: BLE001
            print('import', name, 'failed:', type(exc).__name__, str(exc)[:200])


# ------------------------------------------------------------------- the timed pass, step 0

def timed(jax, jnp, params, xb, yb):
    """The same five CPU-side shapes, repeated, with one print per shape in milliseconds."""
    import statistics
    import jax.lax as lax
    import jax.numpy as np_j
    from jax import jit

    def report(name, samples):
        print('TIMED %s %.3f' % (name, statistics.median(samples)))

    def timeit(fn, reps=5):
        fn()
        jax.block_until_ready(fn())
        out = []
        for _ in range(reps):
            t0 = time.perf_counter()
            fn()
            jax.block_until_ready(fn())
            out.append((time.perf_counter() - t0) * 1000.0)
        return out

    # step 1: one gradient of the loss over the batch
    def loss_of(p):
        h = jnp.maximum(xb @ p['w1'] + p['b1'], 0.0)
        logits = h @ p['w2'] + p['b2']
        lse = jax.scipy.special.logsumexp(logits, axis=-1)
        one_hot = jax.nn.one_hot(yb, CLASSES)
        return -jnp.mean(jnp.sum(one_hot * logits, axis=-1) - lse)

    grad_fn = jit(jax.value_and_grad(loss_of))
    report('jax-1-cse-then-grad', timeit(lambda: grad_fn(params)))

    # step 2: the masked scan over eight rounds
    def one_round(carry, i):
        p, _ = carry
        b = lax.dynamic_slice(xb, (i * 100, 0), (100, FEATURES))
        t = lax.dynamic_slice(yb, (i * 100,), (100,))

        def l(pp):
            h = np_j.maximum(b @ pp['w1'] + pp['b1'], 0.0)
            logits = h @ pp['w2'] + pp['b2']
            logp = logits - jax.scipy.special.logsumexp(logits, axis=-1)[:, None]
            return -np_j.mean(np_j.sum(jax.nn.one_hot(t, CLASSES) * logp, axis=-1))

        return (p, l(p)), None

    def scan_run(p):
        return lax.scan(one_round, (p, np_j.array(0.0)), np_j.arange(8))

    scan_jit = jit(scan_run)
    report('jax-2-early-stop-scan', timeit(lambda: scan_jit(params)))

    # step 3: five rounds each with one debug print
    def printed(p):
        def body(carry, i):
            p2, _ = carry
            loss = loss_of(p2)
            jax.debug.print('progress {i}', i=i)
            return (p2, loss), None
        return lax.scan(body, (p, np_j.array(0.0)), np_j.arange(5))

    report('jax-3-progress-print', timeit(lambda: jit(printed)(params)))

    # step 4: the scalar feature over 512 rows, vectorised
    matrix = jnp.asarray(np.zeros((512, FEATURES), dtype=np.float32))
    mapped = jit(jax.vmap(feature_one))
    report('jax-4-scalar-vmap', timeit(lambda: mapped(matrix)))


if __name__ == '__main__':
    main()







