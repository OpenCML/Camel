# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Third redo item: writes quant_predict.cml from the weights quant_train.cml printed.

The program embeds the trained weights as constants of the body (which is what makes the rule's
`when is_constant(w)` true), is written with #[change_precision], and applies rulesets.int8's
matmul_int8 through `rewrite`'s run<[matmul_int8]> on a held-out input, printing the unquantized
result beside the quantized one.
"""
import ast
import os
import subprocess

CAMEL = os.path.join(os.environ['CAMEL_HOME'], 'bin', 'camel.exe')
OUT = r'D:\Temp\cc-eval\lib-compare\redo'
ENV = {'CAMEL_HOME': os.environ['CAMEL_HOME'],
       'PATH': os.path.join(os.environ['CAMEL_HOME'], 'bin') + ';' + os.environ.get('PATH', '')}

ROWS, FEAT, HID, CLS = 16, 8, 16, 4


def lcg(seed, n, lo=-1.0, hi=1.0):
    state = seed
    out = []
    for _ in range(n):
        state = (1103515245 * state + 12345) & 0x7FFFFFFF
        out.append(lo + (hi - lo) * (state / 0x7FFFFFFF))
    return out


def flatten(t):
    if isinstance(t, list):
        out = []
        for v in t:
            out += flatten(v)
        return out
    return [t]


def mat(vals, r, c):
    vals = flatten(vals)
    return '[' + ',\n    '.join('[' + ', '.join(f'{v:.9f}' for v in vals[i * c:(i + 1) * c]) + ']' for i in range(r)) + ']'


def vec(vals):
    vals = flatten(vals)
    return '[' + ', '.join(f'{v:.9f}' for v in vals) + ']'


def parse_arrays(stdout):
    out = {}
    for line in stdout.splitlines():
        for key in ('W1', 'B1', 'W2', 'B2'):
            if line.startswith(key + ' '):
                out[key] = ast.literal_eval(line[len(key) + 1:].strip())
    return out


def main():
    p = subprocess.run([CAMEL, OUT + r'\quant_train.cml', 'std::fvm'], capture_output=True, text=True, env=ENV)
    if p.returncode != 0:
        print('train failed', p.stderr[:600])
        return 1
    w = parse_arrays(p.stdout)
    x_hold = lcg(31415926, ROWS * FEAT)

    L = []
    a = L.append
    a('// Stage 2: the trained weights are constants of the body, so the int8 rule sees a weight and not a')
    a('// port. This is the end state `std::opt` reaches when the trained weights are bound and folded;')
    a('// here the binding is the literal, so the reading does not depend on the binding path.')
    a('import rulesets.jvp')
    a('import rulesets.transpose')
    a('import { run } from rewrite')
    a('import { abs, matmul, max, relu } from tensor')
    a('import { matmul_int8 } from rulesets.int8')
    a('')
    a('let X2: float[' + str(ROWS) + ', ' + str(FEAT) + '] = ' + mat(x_hold, ROWS, FEAT))
    a('')
    a('#[change_precision]')
    a('func predict(x: float[' + str(ROWS) + ', ' + str(FEAT) + ']) => float[...] {')
    a('    let h = relu(x @ (' + mat(w['W1'], FEAT, HID) + ' as float[' + str(FEAT) + ', ' + str(HID) + '])'
      ' + (' + vec(w['B1']) + ' as float[' + str(HID) + ']))')
    a('    return h @ (' + mat(w['W2'], HID, CLS) + ' as float[' + str(HID) + ', ' + str(CLS) + '])'
      ' + (' + vec(w['B2']) + ' as float[' + str(CLS) + '])')
    a('}')
    a('')
    a('func main() sync {')
    a('    let reference = predict(X2)')
    a('    let res = match predict->run<[matmul_int8]> {')
    a('        case error e => (reference, -1)')
    a('        case r => (r.result(X2), r.rewrites)')
    a('    }')
    a('    `REF ${reference}`->println')
    a('    `QUANT ${res.0}`->println')
    a('    `REWRITES ${res.1}`->println')
    a('}')
    with open(OUT + r'\quant_predict.cml', 'w', encoding='utf-8') as f:
        f.write('\n'.join(L) + '\n')
    print('wrote quant_predict.cml')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())

