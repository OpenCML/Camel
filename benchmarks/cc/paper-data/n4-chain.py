# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# The reading the spec's `RQ3-L5` names: the full Lang library chain with the ONNX run inside the
# program. This driver runs the program once, keeps the `N4 ` lines it printed, and puts the
# reference numbers beside them:
#
#   finite differences   central differences of the same loss (numpy, float64) at the named entries
#   JAX                  `jax.grad` of the same loss at the same parameters (float32), when the host
#                        has jax; when it does not, the cell stays empty and the reason says so
#
# It writes `out/readings-rq3-l5/n4-chain.csv` and `meta.json` and prints both, so one fetch carries
# the reading back. Every cell is a number the program printed or a number computed from the same
# `.npy` inputs; nothing is a duration.

import json
import os
import platform
import shlex
import socket
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

PROGRAM = 'benchmarks/cc/paper-data/training-chain-n4.cml'
DIR = 'benchmarks/artifacts/rq2'
CLAIM = ('"N1 checks the measured optimization and execution chain, while the full \\lang{} library '
         'chain has outcome \\mock{?}."')

# The entries `training-chain-n4.cml` prints, as (tensor, i, j); a scalar entry has j = None.
ENTRIES = [('w1', 0, 0), ('w1', 3, 7), ('b1', 5, None), ('w2', 1, 2), ('b2', 0, None)]


def entry_key(name, i, j):
    """The names the program prints: one index for a vector, two for a matrix."""
    return f'{name}_{i}' if j is None else f'{name}_{i}_{j}'


def tree_root():
    d = os.path.dirname(os.path.abspath(__file__))
    while True:
        if os.path.exists(os.path.join(d, '.git')):
            return d
        parent = os.path.dirname(d)
        if parent == d:
            raise SystemExit('no .git above ' + os.path.abspath(__file__))
        d = parent


def git(root, *args):
    return subprocess.run(['git', '-C', root] + list(args), capture_output=True, text=True).stdout.strip()


def parse_n4(stdout):
    """The `N4 ` lines kept as text, and the numbers they carry."""
    lines = [ln.strip() for ln in stdout.splitlines() if ln.strip().startswith('N4 ')]
    out = {'lines': lines}
    for line in lines:
        parts = line.split()
        fields = {}
        bare = []
        for part in parts[1:]:
            if '=' in part:
                key, _, value = part.partition('=')
                fields[key] = value
            else:
                bare.append(part)
        key = fields.pop('step', None) or (bare[0] if bare else None)
        if key:
            out.setdefault(key, []).append(fields)
    return out


def numpy_reference():
    """The loss and its gradient at the initial parameters: numpy, float64, central differences."""
    import numpy as np

    x = np.load(os.path.join(DIR, 'x.npy')).astype(np.float64)
    y = np.load(os.path.join(DIR, 'y.npy')).astype(np.int64)
    w1 = np.load(os.path.join(DIR, 'w1.npy')).astype(np.float64)
    b1 = np.load(os.path.join(DIR, 'b1.npy')).astype(np.float64)
    w2 = np.load(os.path.join(DIR, 'w2.npy')).astype(np.float64)
    b2 = np.load(os.path.join(DIR, 'b2.npy')).astype(np.float64)
    n = x.shape[0]

    def loss_at(p):
        logits = np.maximum(x @ p['w1'] + p['b1'], 0.0)
        o = logits @ p['w2'] + p['b2']
        o = o - o.max(axis=1, keepdims=True)
        logz = np.log(np.exp(o).sum(axis=1))
        return float(np.mean(logz - o[np.arange(n), y]))

    params = {'w1': w1, 'b1': b1, 'w2': w2, 'b2': b2}
    value = loss_at(params)
    h = 1e-2
    fd = {}
    for name, i, j in ENTRIES:
        base = params[name]
        plus = {k: v.copy() for k, v in params.items()}
        minus = {k: v.copy() for k, v in params.items()}
        if j is None:
            plus[name][i] += h
            minus[name][i] -= h
        else:
            plus[name][i][j] += h
            minus[name][i][j] -= h
        fd[entry_key(name, i, j)] = (loss_at(plus) - loss_at(minus)) / (2 * h)
    return {'loss': value, 'fd': fd}


def jax_reference():
    """The same gradient by `jax.grad`; None with the reason when the host has no jax."""
    try:
        import jax
        import jax.numpy as jnp
        import numpy as np
    except Exception as exc:  # noqa: BLE001 - the reason is the reading, whichever import failed
        return None, f'jax unavailable on the host: {type(exc).__name__}: {exc}'

    x = jnp.asarray(np.load(os.path.join(DIR, 'x.npy')))
    y = jnp.asarray(np.load(os.path.join(DIR, 'y.npy')).astype(np.int32))
    init = {k: jnp.asarray(np.load(os.path.join(DIR, f'{k}.npy')))
            for k in ('w1', 'b1', 'w2', 'b2')}

    def loss_at(p):
        logits = jax.nn.relu(x @ p['w1'] + p['b1'])
        o = logits @ p['w2'] + p['b2']
        logz = jax.nn.logsumexp(o, axis=1)
        picked = jnp.take_along_axis(o, y[:, None], axis=1)[:, 0]
        return jnp.mean(logz - picked)

    g = jax.grad(loss_at)(init)
    out = {}
    for name, i, j in ENTRIES:
        v = g[name][i] if j is None else g[name][i][j]
        out[entry_key(name, i, j)] = float(v)
    sums = {k: float(jnp.sum(g[k])) for k in ('w1', 'b1', 'w2', 'b2')}
    return {'value': float(loss_at(init)), 'grad': out, 'sum': sums}, None


def main():
    root = tree_root()
    out_dir = 'out/readings-rq3-l5'
    os.makedirs(os.path.join(root, out_dir), exist_ok=True)

    data = os.path.join(root, DIR, 'x.npy')
    if not os.path.exists(data):
        gen = subprocess.run([sys.executable, os.path.join(root, 'benchmarks', 'rq2', 'make_data.py')],
                             capture_output=True, text=True, cwd=root)
        if gen.returncode != 0:
            print('N4 make_data.py failed: ' + (gen.stderr.strip() or gen.stdout.strip()))
            raise SystemExit(1)

    binary = os.environ.get('CAMEL_BIN') or os.path.join(root, 'out', 'latest', 'bin', 'camel')
    if not os.path.exists(binary) and os.path.exists(binary + '.exe'):
        binary = binary + '.exe'
    if not os.path.exists(binary):
        raise SystemExit('no camel binary: set CAMEL_BIN or install one under out/latest/bin')
    command = [binary, PROGRAM, 'std::fvm']
    proc = subprocess.run(command, capture_output=True, text=True, cwd=root)
    n4 = parse_n4(proc.stdout)
    print(f'N4 program exit={proc.returncode} n4_lines={len(n4["lines"])}')
    for line in n4['lines']:
        print('    ' + line)
    if proc.returncode != 0 or not n4['lines']:
        for line in proc.stderr.strip().splitlines()[-40:]:
            print('    STDERR ' + line)

    ref = numpy_reference()
    jaxref, jax_reason = jax_reference()

    rows = [['row', 'implementation', 'value', 'unit', 'note']]
    cse = (n4.get('cse') or [{}])[0]
    vjp = (n4.get('vjp') or [{}])[0]
    rows.append(['cse nodes before', 'Lang opt::cse', cse.get('nodes_before', ''), 'nodes', 'loss graph'])
    rows.append(['cse nodes after', 'Lang opt::cse', cse.get('nodes_after', ''), 'nodes', 'committed'])
    rows.append(['vjp nodes', 'vjp library with_grad', vjp.get('nodes', ''), 'nodes', 'over the cse graph'])
    rows.append(['loss at initial parameters', 'vjp library with_grad', vjp.get('loss', ''), 'loss',
                 f'numpy reference {ref["loss"]:.9g}'])

    grad_line = (n4.get('grad') or [{}])[0]
    diffs_fd, diffs_jax = [], []
    for name, i, j in ENTRIES:
        key = entry_key(name, i, j)
        camel_v = float(grad_line[key]) if key in grad_line else None
        fd_v = ref['fd'][key]
        rows.append([f'grad {key}', 'vjp library with_grad', '' if camel_v is None else camel_v,
                     'd loss / d param', f'finite difference {fd_v:.9g}'])
        if camel_v is not None:
            diffs_fd.append(abs(camel_v - fd_v))
            if jaxref is not None:
                jax_v = jaxref['grad'][key]
                rows.append([f'jax grad {key}', 'jax.grad', jax_v, 'd loss / d param',
                             f'camel {camel_v:.9g}'])
                diffs_jax.append(abs(camel_v - jax_v))
    rows.append(['gradient vs finite differences, max abs over the named entries', 'numpy central difference',
                 f'{max(diffs_fd):.6g}' if diffs_fd else '', 'abs', 'h=1e-2, float64'])
    if jaxref is not None and vjp:
        for tensor, key in (('w1', 'gw1_sum'), ('b1', 'gb1_sum'), ('w2', 'gw2_sum'), ('b2', 'gb2_sum')):
            if key in vjp:
                note = 'jax %.9g' % float(jaxref['sum'][tensor])
                if tensor in ('w2', 'b2'):
                    note += ' (a near-zero sum by cancellation: the named entries carry the comparison)'
                rows.append(['gradient ' + tensor + ' sum, camel vs jax', 'vjp library with_grad vs jax.grad',
                             vjp[key], 'sum of d loss / d param', note])
    rows.append(['gradient vs JAX, max abs over the named entries', 'jax.grad',
                 f'{max(diffs_jax):.6g}' if diffs_jax else '', 'abs',
                 'jax unavailable, so the cell stays empty' if jaxref is None else 'float32'])

    runline = [e for e in n4.get('run', []) if 'maxabs' in e]
    if runline:
        rows.append(['onnx::run vs std::fvm forward, max abs', 'in-program onnx::run',
                     runline[0]['maxabs'], 'abs (float32)',
                     'over the whole answer, ' + runline[0].get('rows', '?') + ' rows x 4 classes'])
        rows.append(['the answer the run compared (max abs of the direct call)', 'vjp library with_grad',
                     runline[0].get('maxout', ''), 'abs (float32)',
                     'a zero here would mean the comparison saw nothing'])

    csv_text = '\n'.join(','.join('"%s"' % str(c).replace('"', "'") for c in row) for row in rows) + '\n'

    verdict = ' '.join(n4['lines'])[:400] if n4['lines'] else 'the program printed no N4 line'
    meta = {
        'claim_rq3_l5': CLAIM,
        'spec': 'Camel-Archive/CC2027/eval/results/prelim-2026-12-04/paper-data/READINGS-SPEC.md: RQ3-L5 N4, full Lang library chain with in-program ONNX',
        'program': PROGRAM,
        'command': ' '.join(shlex.quote(c) for c in command),
        'exit_code': proc.returncode,
        'stdout_lines': n4['lines'],
        'stderr_last200': proc.stderr.strip().splitlines()[-200:],
        'implementation': {
            'opt::cse': 'Lang, src/stdlib/opt.cml',
            'with_grad': 'Lang library vjp (src/stdlib/vjp.cml), not the autodiff engine',
            'onnx::model / onnx::run': 'native lib/onnx (src/stdlib/onnx/module.cpp), not Python ORT',
            'forward reference': 'std::fvm',
        },
        'references': {'numpy_finite_differences': ref,
                       'jax': jaxref if jaxref is not None else 'unavailable',
                       'jax_reason': jax_reason},
        'tree': git(root, 'rev-parse', 'HEAD'),
        'dirty': git(root, 'status', '--porcelain', '-uall') != '',
        'binary': binary,
        'machine': {'hostname': socket.gethostname(), 'platform': platform.platform(),
                    'cpu_count': os.cpu_count()},
        'verdict': verdict,
        'reading_kind': 'counts and errors (no timing is read from this run)',
    }
    with open(os.path.join(root, out_dir, 'n4-chain.csv'), 'w', encoding='utf-8') as f:
        f.write(csv_text)
    with open(os.path.join(root, out_dir, 'meta.json'), 'w', encoding='utf-8') as f:
        json.dump(meta, f, indent=2, ensure_ascii=False)
        f.write('\n')
    print('===N4-CSV===')
    print(csv_text.strip())
    print('===N4-META===')
    print(json.dumps(meta, indent=2, ensure_ascii=False))
    print('N4 tree=' + meta['tree'] + ' exit=' + str(proc.returncode))


if __name__ == '__main__':
    main()