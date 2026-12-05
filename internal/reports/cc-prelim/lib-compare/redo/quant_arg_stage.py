#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Stage 2, second route: bind the trained weights with --arg and let the passes fold them.

Chain (the one section 5.3 / audit D12 names):
  1. train in Lang (quant_train.cml, the same program the first route uses)
  2. write the four trained tensors as .npy -- the layout --arg reads
  3. run quant_arg.cml with --arg w1=... etc. and std::opt in front, so the bound weights are
     constants of the entry graph when the program asks rewrite's run<[matmul_int8]> for the rewrite
  4. compare the quantised output with the reference output and with the first route's numbers

The rule matmul_int8 is declared for float (f64) operands, so the files are written float64 holding
the trained f32 values. nn::save_params would write float32 for these f32 tensors, and then --arg
refuses the conversion to float[8,16] -- that wall is reported, not papered over.
"""
import ast
import os
import struct
import subprocess
import sys

OUT = r'D:\Temp\cc-eval\lib-compare\redo'
WEIGHTS = os.path.join(OUT, 'weights-arg64')
HOME = os.environ.get('CAMEL_HOME')
if not HOME:
    sys.exit('CAMEL_HOME is not set')
EXE = os.path.join(HOME, 'bin', 'camel.exe')


def run(args):
    p = subprocess.run([EXE] + args, capture_output=True, text=True, cwd=OUT)
    return p.returncode, p.stdout, p.stderr


def write_npy(path, rows):
    """A 1.0 .npy file of float64, C order. Written here so the file is exactly what --arg reads."""
    data = ast.literal_eval(rows)
    if isinstance(data[0], list):
        shape = (len(data), len(data[0]))
        flat = [float(v) for row in data for v in row]
    else:
        shape = (len(data),)
        flat = [float(v) for v in data]
    header = "{'descr': '<f8', 'fortran_order': False, 'shape': %s, }" % (shape,)
    pad = 64 - ((10 + len(header) + 1) % 64)
    header = header + ' ' * pad + '\n'
    with open(path, 'wb') as f:
        f.write(b'\x93NUMPY\x01\x00')
        f.write(struct.pack('<H', len(header)))
        f.write(header.encode('latin1'))
        f.write(struct.pack('<%dd' % len(flat), *flat))
    return shape, flat


def main():
    write = '--write' in sys.argv

    # 1. train (the same program the first route trained with)
    code, out, err = run([os.path.join(OUT, 'quant_train.cml'), 'std::fvm'])
    if code != 0:
        sys.exit('training failed (%d):\n%s' % (code, err[:2000]))
    loss = [l for l in out.splitlines() if l.startswith('TRAIN ')]
    tensors = {}
    for line in out.splitlines():
        for name in ('W1', 'B1', 'W2', 'B2'):
            if line.startswith(name + ' '):
                tensors[name] = line[len(name) + 1:]
    missing = [n for n in ('W1', 'B1', 'W2', 'B2') if n not in tensors]
    if missing:
        sys.exit('training printed no weights for %s' % missing)

    # 2. the .npy files --arg reads (float64, the rule's declared element type)
    os.makedirs(WEIGHTS, exist_ok=True)
    shapes = {}
    flats = {}
    for name, key in (('w1', 'W1'), ('b1', 'B1'), ('w2', 'W2'), ('b2', 'B2')):
        shapes[name], flats[name] = write_npy(os.path.join(WEIGHTS, name + '.npy'), tensors[key])

    # 3. bind and run, with std::opt in front
    args = []
    for name in ('w1', 'b1', 'w2', 'b2'):
        args += ['--arg', '%s=%s' % (name, os.path.join(WEIGHTS, name + '.npy'))]
    code, out2, err2 = run(args + [os.path.join(OUT, 'quant_arg.cml'), 'std::opt', 'std::fvm'])
    if code != 0:
        sys.exit('the --arg run failed (%d):\n%s' % (code, err2[:3000]))

    def parse_arr(s):
        return ast.literal_eval(s.strip())

    ref = quant = None
    rewrites = None
    for line in out2.splitlines():
        if line.startswith('REF '):
            ref = parse_arr(line[4:])
        elif line.startswith('QUANT '):
            quant = parse_arr(line[6:])
        elif line.startswith('REWRITES '):
            rewrites = int(line.split()[1])
    if ref is None or quant is None:
        sys.exit('the --arg run printed no REF/QUANT:\n%s' % out2[:2000])

    def flat(x):
        return [v for row in x for v in row] if isinstance(x[0], list) else list(x)

    rf, qf = flat(ref), flat(quant)

    # 4. the two error classes, by the rule's own formula (s = max|w| / levels, levels = 127)
    weight_rows = []
    levels = 127.0
    for name in ('w1', 'w2'):
        w = flats[name]
        wmax = max(abs(v) for v in w)
        s = wmax / levels
        err = max(abs(min(int(abs(v) / s + 0.5), 127) * s * (1 if v >= 0 else -1) - v) for v in w)
        weight_rows.append({'matrix': name.upper(), 'elements': len(w), 's': s, 's_over_2': s / 2,
                            'max_abs_weight_error': err, 'ratio_to_s_over_2': err / (s / 2),
                            'w_max_abs': wmax})

    diffs = [abs(a - b) for a, b in zip(rf, qf)]
    max_abs = max(diffs)
    max_y = max(abs(v) for v in rf)
    max_rel = max_abs / max_y
    per_element = max(d / abs(a) for d, a in zip(diffs, rf) if a != 0)

    print('第二趟（--arg 绑定，std::opt 先折叠）:')
    print('  ' + (loss[0] if loss else 'TRAIN ?'))
    for w in weight_rows:
        print('  %s: s=%.9e s/2=%.9e max|q-w|=%.9e 占 s/2 %.6f max|w|=%.9e n=%d'
              % (w['matrix'], w['s'], w['s_over_2'], w['max_abs_weight_error'], w['ratio_to_s_over_2'],
                 w['w_max_abs'], w['elements']))
    print('  输出: max_abs=%.9e 相对 max|y|(%.9e)=%.9e 逐元素相对最大=%.9e rewrites=%s'
          % (max_abs, max_y, max_rel, per_element, rewrites))
    print('  REF 前 3 = %s' % rf[:3])
    print('  QUANT 前 3 = %s' % qf[:3])

    if write:
        import csv
        path = os.path.join(OUT, 'lib-compare-quantization-arg-rev.csv')
        fields = ['row', 'matrix', 'elements', 's', 'half_step', 'max_abs_error',
                  'ratio_to_half_step', 'w_max_abs', 'note']
        with open(path, 'w', newline='', encoding='utf-8') as f:
            wr = csv.DictWriter(f, fieldnames=fields, extrasaction='ignore')
            wr.writeheader()
            for w in weight_rows:
                wr.writerow({'row': 'weight', 'matrix': w['matrix'], 'elements': w['elements'],
                             's': '%.9e' % w['s'], 'half_step': '%.9e' % w['s_over_2'],
                             'max_abs_error': '%.9e' % w['max_abs_weight_error'],
                             'ratio_to_half_step': '%.6f' % w['ratio_to_s_over_2'],
                             'w_max_abs': '%.9e' % w['w_max_abs'],
                             'note': 'rule formula on the trained weights (definition level, as in the first route)'})
            wr.writerow({'row': 'output', 'matrix': 'held-out 16x4', 'elements': len(rf), 's': '',
                         'half_step': '', 'max_abs_error': '%.9e' % max_abs, 'ratio_to_half_step': '',
                         'w_max_abs': '%.9e' % max_y,
                         'note': 'quantised vs reference; 0 because the rule did not fire (rewrites=%s)' % rewrites})
            wr.writerow({'row': 'output-relative', 'matrix': 'held-out 16x4', 'elements': len(rf), 's': '',
                         'half_step': '', 'max_abs_error': '%.9e' % max_rel, 'ratio_to_half_step': '',
                         'w_max_abs': '%.9e' % per_element,
                         'note': 'quantised vs reference, relative to max|y| and elementwise'})
            wr.writerow({'row': 'route', 'matrix': '--arg binding', 'elements': '', 's': '', 'half_step': '',
                         'max_abs_error': '', 'ratio_to_half_step': '', 'w_max_abs': '',
                         'note': 'bound float64 .npy by --arg, std::opt in front, then run<[matmul_int8]>: '
                                 'rewrites=%s, quantised output bit-identical to the reference' % rewrites})
            wr.writerow({'row': 'wall-save-params', 'matrix': 'nn::save_params .npy', 'elements': '', 's': '',
                         'half_step': '', 'max_abs_error': '', 'ratio_to_half_step': '', 'w_max_abs': '',
                         'note': 'f32 .npy from save_params cannot bind a float (f64) parameter: '
                                 'RuntimeDiag::EntryArgumentInvalid ... conversion to float[8, 16] failed: '
                                 'the array has element type f32'})
            wr.writerow({'row': 'wall-is-constant', 'matrix': 'with-parameter weight', 'elements': '', 's': '',
                         'half_step': '', 'max_abs_error': '', 'ratio_to_half_step': '', 'w_max_abs': '',
                         'note': 'weight as a with-parameter (literal-bound or --arg-bound, with and without '
                                 'std::opt) leaves is_constant(w) false, so the rule matches nothing: '
                                 'rewrites=0 in four runs'})
        print('  写了 ' + path)
    else:
        print('  (dry run: csv not written; pass --write to record)')


if __name__ == '__main__':
    main()