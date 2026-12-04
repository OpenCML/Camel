# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Third redo item, stages 1-3, driven from here:
  1. run quant_train.cml (training in Lang) and read the trained weights it prints;
  2. compute the weight error against the rule's own scale -- the formula is the rule's, quoted from
     src/stdlib/rulesets/int8.cml (`matmul_int8`: code = min(int(|w| / s + 0.5), 127) with
     s = max|w| / levels, levels = 127; the operand the product sees is sign(w) * code * s);
  3. run quant_predict.cml, which embeds the trained weights as constants of the body, is written
     with #[change_precision], and applies the rule through `rewrite`'s run<[matmul_int8]> on a
     held-out input, and print the output error against the unquantized function.
"""
import ast
import csv
import os
import subprocess
import sys

CAMEL = os.path.join(os.environ['CAMEL_HOME'], 'bin', 'camel.exe')
OUT = r'D:\Temp\cc-eval\lib-compare\redo'
ENV = {'CAMEL_HOME': os.environ['CAMEL_HOME'],
       'PATH': os.path.join(os.environ['CAMEL_HOME'], 'bin') + ';' + os.environ.get('PATH', '')}

ROWS, FEAT, HID, CLS = 16, 8, 16, 4
LEVELS = 127.0


def run_camel(path):
    p = subprocess.run([CAMEL, path, 'std::fvm'], capture_output=True, text=True, env=ENV)
    return p.returncode, p.stdout, p.stderr


def parse_arrays(stdout):
    # `W1 [[...], [...]]` and the like; float tensors also print `[1.0, 2.0]`
    out = {}
    for line in stdout.splitlines():
        for key in ('W1', 'B1', 'W2', 'B2', 'REF', 'QUANT'):
            if line.startswith(key + ' '):
                out[key] = ast.literal_eval(line[len(key) + 1:].strip())
    for line in stdout.splitlines():
        if line.startswith('REWRITES '):
            out['REWRITES'] = int(line.split()[1])
        if line.startswith('TRAIN '):
            out['TRAIN'] = line
    return out


def flatten(t):
    if isinstance(t, list):
        flat = []
        for v in t:
            flat += flatten(v)
        return flat
    return [t]


def quantize(w):
    """The rule's own arithmetic, element by element: s = max|w|/levels, code = min(int(|w|/s+0.5),127),
    the operand = sign(w) * code * s."""
    flat = flatten(w)
    s = max(abs(v) for v in flat) / LEVELS
    q = []
    for v in flat:
        code = min(int(abs(v) / s + 0.5), 127)
        q.append((1.0 if v >= 0.0 else -1.0) * code * s)
    return s, q, flat


def main():
    # --- stage 1: training in Lang ---
    rc, out, err = run_camel(OUT + r'\quant_train.cml')
    if rc != 0:
        print('TRAIN RUN FAILED', rc, err[:800])
        return 1
    weights = parse_arrays(out)
    train_line = weights.get('TRAIN', '')
    print('训练（Lang）:', train_line)

    # --- stage 2: the weight error against the rule's scale ---
    wmetrics = []
    for name in ('W1', 'W2'):
        s, q, w = quantize(weights[name])
        errs = [abs(a - b) for a, b in zip(q, w)]
        wmetrics.append({
            'matrix': name,
            'elements': len(w),
            's': s,
            'half_step': s / 2.0,
            'max_abs_weight_error': max(errs),
            'max_rel_to_half_step': max(errs) / (s / 2.0),
            'w_max_abs': max(abs(v) for v in w),
        })

    # --- stage 3: the rule applied to the trained weights, on held-out inputs ---
    rc, out, err = run_camel(OUT + r'\quant_predict.cml')
    if rc != 0:
        print('PREDICT RUN FAILED', rc, err[:800])
        return 1
    pred = parse_arrays(out)
    ref, quant = flatten(pred['REF']), flatten(pred['QUANT'])
    diffs = [abs(a - b) for a, b in zip(ref, quant)]
    scale = max(abs(v) for v in ref)
    max_abs = max(diffs)
    max_rel = max(diffs) / scale
    per_element_rel = max((abs(a - b) / abs(a)) for a, b in zip(ref, quant) if a != 0.0)

    rows = []
    for m in wmetrics:
        rows.append({'row': 'weight', 'matrix': m['matrix'], 'elements': m['elements'], 's': f"{m['s']:.9e}",
                     'half_step': f"{m['half_step']:.9e}", 'max_abs_error': f"{m['max_abs_weight_error']:.9e}",
                     'ratio_to_half_step': f"{m['max_rel_to_half_step']:.6f}", 'w_max_abs': f"{m['w_max_abs']:.9e}"})
    rows.append({'row': 'output', 'matrix': 'held-out 16x4', 'elements': len(ref), 's': '', 'half_step': '',
                 'max_abs_error': f'{max_abs:.9e}', 'ratio_to_half_step': '', 'w_max_abs': f'{scale:.9e}'})
    rows.append({'row': 'output-relative', 'matrix': 'held-out 16x4', 'elements': len(ref), 's': '', 'half_step': '',
                 'max_abs_error': f'{max_rel:.9e}', 'ratio_to_half_step': '', 'w_max_abs': f'{per_element_rel:.9e}'})

    if '--write' not in sys.argv:
        print('(dry run: csv not written; pass --write to record)')
    else:
        with open(OUT + r'\lib-compare-quantization-redo.csv', 'w', newline='', encoding='utf-8') as f:
            wr = csv.DictWriter(f, fieldnames=['row', 'matrix', 'elements', 's', 'half_step', 'max_abs_error',
                                               'ratio_to_half_step', 'w_max_abs'], extrasaction='ignore')
            wr.writeheader()
            wr.writerows(rows)

    print('权重误差（相对 s/2）:')
    for m in wmetrics:
        print(f"  {m['matrix']}: s={m['s']:.9e} s/2={m['half_step']:.9e} max|q-w|={m['max_abs_weight_error']:.9e} "
              f"比值={m['max_rel_to_half_step']:.6f} max|w|={m['w_max_abs']:.9e} n={m['elements']}")
    print(f"留出输入上的网络输出误差: max_abs={max_abs:.9e}  max_rel(相对 max|y|)={max_rel:.9e}  "
          f"max_rel(逐元素)={per_element_rel:.9e}  rewrites={pred.get('REWRITES')}")
    return 0


if __name__ == '__main__':
    sys.exit(main())
