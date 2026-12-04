# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Quantization reading for the paper (D-1202-261): a small trained network, its weights replaced
by s/2 fixed point, and the two errors asked for -- the largest weight relative error and the
largest output error against the f32 outputs.

`s/2` is read as the rounding-error bound of int8-grid fixed point, the bound the tree's own
quantization case uses (`rows * scale / 2` with `scale = max|w| / 127`,
test/cases/modules/rules/quant_int8.cml): a weight `w` is replaced by `round(w / s) * s` with
`s = max|w| / 127`, so `|q - w| <= s/2`.

No trained checkpoint exists in the tree (`git ls-files` has no *.onnx / *.ckpt / *.npz), so this
script trains its own two networks here, with a fixed seed, and says so in the meta. Two scales:
an 8-16-2 net and a 64-128-32-10 net. Written as a plain numeric experiment (not an engine
reading): the timing items are measured in Camel, this item is the arithmetic of quantization.
"""
import json
import sys

import numpy as np

SEED = 20261203
rng = np.random.default_rng(SEED)


def make_data(n, d, classes):
    # Two Gaussian blobs per class along a random direction, plus a little noise: a task a small
    # net can learn, so the weights are a trained net's and not random numbers.
    centres = rng.normal(size=(classes, d)) * 1.5
    labels = rng.integers(0, classes, size=n)
    x = centres[labels] + rng.normal(scale=0.7, size=(n, d))
    return x.astype(np.float32), labels


def train(x, labels, sizes, steps=1200, lr=0.05):
    classes = sizes[-1]
    params = []
    for i in range(len(sizes) - 1):
        w = (rng.normal(size=(sizes[i], sizes[i + 1])) * np.sqrt(2.0 / sizes[i])).astype(np.float32)
        b = np.zeros(sizes[i + 1], dtype=np.float32)
        params.append([w, b])
    y = np.eye(classes, dtype=np.float32)[labels]
    for _ in range(steps):
        acts = [x]
        for i, (w, b) in enumerate(params):
            z = acts[-1] @ w + b
            acts.append(np.maximum(z, 0.0) if i < len(params) - 1 else z)
        logits = acts[-1]
        logits = logits - logits.max(axis=1, keepdims=True)
        p = np.exp(logits)
        p /= p.sum(axis=1, keepdims=True)
        g = (p - y) / x.shape[0]
        for i in range(len(params) - 1, -1, -1):
            w, b = params[i]
            gw = acts[i].T @ g
            gb = g.sum(axis=0)
            if i > 0:
                g = (g @ w.T) * (acts[i] > 0)
            w -= lr * gw
            b -= lr * gb
    return params


def forward(x, params):
    a = x
    for i, (w, b) in enumerate(params):
        z = a @ w + b
        a = np.maximum(z, 0.0) if i < len(params) - 1 else z
    return a


def quantize(w):
    s = float(np.max(np.abs(w))) / 127.0
    q = np.round(w / s) * s
    return q.astype(np.float32), s


def measure(name, sizes, n, d):
    classes = sizes[-1]
    x, labels = make_data(n, d, classes)
    params = train(x, labels, sizes)
    y = forward(x, params)                       # the f32 output the errors are against
    qparams = []
    rows = []
    for i, (w, b) in enumerate(params):
        qw, s = quantize(w)
        qparams.append([qw, b])                  # biases left in f32; the item asks about weights
        err = np.abs(qw.astype(np.float64) - w.astype(np.float64))
        nonzero = np.abs(w) > 0
        rel = err[nonzero] / np.abs(w.astype(np.float64))[nonzero]
        # A weight below half a step rounds to zero, and its relative error is 1 by construction:
        # that count is reported separately so the largest relative error is also readable over the
        # weights that stay on the grid.
        zeros = int(np.count_nonzero(nonzero) - np.count_nonzero(qw[nonzero]))
        stay = np.abs(w).astype(np.float64) >= s / 2.0
        rel_stay = err[stay] / np.abs(w).astype(np.float64)[stay] if np.any(stay) else np.array([0.0])
        rows.append({
            'net': name,
            'tensor': f'w{i}',
            'shape': 'x'.join(str(v) for v in w.shape),
            'weights': int(w.size),
            'weights_rounded_to_zero': zeros,
            'scale_s': s,
            'max_abs_weight_error': float(err.max()),
            'max_abs_weight_error_over_wmax': float(err.max() / max(float(np.abs(w).max()), 1e-30)),
            'max_rel_weight_error': float(rel.max()),
            'max_rel_weight_error_kept': float(rel_stay.max()),
            'err_over_half_step': float(err.max() / (s / 2.0)),
        })
    yq = forward(x, qparams)
    diff = np.abs(yq.astype(np.float64) - y.astype(np.float64))
    scale_y = max(float(np.abs(y.astype(np.float64)).max()), 1e-30)
    rows.append({
        'net': name,
        'tensor': 'output',
        'shape': f'{n}x{classes}',
        'weights': 0,
        'weights_rounded_to_zero': 0,
        'scale_s': 0.0,
        'max_abs_weight_error': 0.0,
        'max_abs_weight_error_over_wmax': 0.0,
        'max_rel_weight_error': 0.0,
        'max_rel_weight_error_kept': 0.0,
        'err_over_half_step': 0.0,
        'y_max_abs_diff': float(diff.max()),
        'y_max_rel_diff': float(diff.max() / scale_y),
    })
    # One row per net with the two asked numbers side by side.
    agg = {
        'net': name,
        'tensor': 'net-aggregate',
        'shape': '-'.join(str(v) for v in sizes),
        'weights': int(sum(w.size for w, _ in params)),
        'weights_rounded_to_zero': int(sum(r.get('weights_rounded_to_zero', 0) for r in rows if r['tensor'] != 'output')),
        'scale_s': 0.0,
        'max_abs_weight_error': max(r['max_abs_weight_error'] for r in rows if r['tensor'] != 'output'),
        'max_abs_weight_error_over_wmax': max(r['max_abs_weight_error_over_wmax'] for r in rows if r['tensor'] != 'output'),
        'max_rel_weight_error': max(r['max_rel_weight_error'] for r in rows if r['tensor'] != 'output'),
        'max_rel_weight_error_kept': max(r['max_rel_weight_error_kept'] for r in rows if r['tensor'] != 'output'),
        'err_over_half_step': max(r['err_over_half_step'] for r in rows if r['tensor'] != 'output'),
        'y_max_abs_diff': float(diff.max()),
        'y_max_rel_diff': float(diff.max() / scale_y),
    }
    return rows + [agg]


def main():
    out = sys.argv[1]
    everything = []
    everything += measure('small 8-16-2', [8, 16, 2], n=256, d=8)
    everything += measure('large 64-128-32-10', [64, 128, 32, 10], n=512, d=64)
    cols = ['net', 'tensor', 'shape', 'weights', 'weights_rounded_to_zero', 'scale_s', 'max_abs_weight_error', 'max_abs_weight_error_over_wmax',
            'max_rel_weight_error', 'max_rel_weight_error_kept', 'err_over_half_step', 'y_max_abs_diff', 'y_max_rel_diff']
    import csv
    with open(out, 'w', newline='', encoding='utf-8') as f:
        w = csv.DictWriter(f, fieldnames=cols, extrasaction='ignore')
        w.writeheader()
        for r in everything:
            w.writerow({k: r.get(k, '') for k in cols})
    for r in everything:
        if r['tensor'] == 'net-aggregate':
            print(f"{r['net']:<20} weights={r['weights']:<6} max_rel_w={r['max_rel_weight_error']:.6e} "
                  f"y_max_abs={r['y_max_abs_diff']:.6e} y_max_rel={r['y_max_rel_diff']:.6e}")
    # The trained weights' own magnitudes, so the scale s is readable in the meta.
    print('numpy', np.__version__, 'seed', SEED)


if __name__ == '__main__':
    main()

