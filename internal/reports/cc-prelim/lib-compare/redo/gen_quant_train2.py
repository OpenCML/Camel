# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Third redo item, stage 1: train a small net in Lang (library with_grad + nn's sgd).

Writes quant_train.cml. The program prints the trained weights in a parseable form; stage 2
(gen_quant_predict.py) embeds them as constants and applies the Lang quantization rule
(`rulesets.int8`'s matmul_int8) through `rewrite`'s `run<[matmul_int8]>`.
"""
import sys

ROWS = 16
FEAT = 8
HID = 16
CLS = 4
STEPS = 300
RATE = '0.02'


def lcg(seed, n, lo=-1.0, hi=1.0):
    state = seed
    out = []
    for _ in range(n):
        state = (1103515245 * state + 12345) & 0x7FFFFFFF
        out.append(lo + (hi - lo) * (state / 0x7FFFFFFF))
    return out


def lit(v):
    return f'{v:.8f}'


def mat(vals, r, c):
    return '[' + ',\n    '.join('[' + ', '.join(lit(v) for v in vals[i * c:(i + 1) * c]) + ']' for i in range(r)) + ']'


def main(out):
    x_train = lcg(20261203, ROWS * FEAT)
    w1_init = [0.4 * v for v in lcg(5550001, FEAT * HID)]
    w2_init = [0.4 * v for v in lcg(5550003, HID * CLS)]
    # targets: a fixed map of the row, so the net has something to learn
    t = []
    for i in range(ROWS):
        row = x_train[i * FEAT:(i + 1) * FEAT]
        for c in range(CLS):
            t.append(0.25 * (row[c] - row[(c + 1) % FEAT]) + 0.1 * c)

    L = []
    a = L.append
    a('// Stage 1: train the small net in Lang itself -- the library\'s with_grad (vjp) for the gradient,')
    a('// nn\'s sgd for the step. The weights it prints are stage 2\'s constants.')
    a('import rulesets.jvp')
    a('import rulesets.transpose')
    a('import { with_grad } from vjp')
    a('import { sgd } from nn')
    a('import tensor')
    a('import { mean, ones, relu, zeros } from tensor')
    a('')
    a('type Mlp = {')
    a('    w1: f32[...],')
    a('    b1: f32[...],')
    a('    w2: f32[...],')
    a('    b2: f32[...]')
    a('}')
    a('')
    a('let X: f32[' + str(ROWS) + ', ' + str(FEAT) + '] = ' + mat(x_train, ROWS, FEAT))
    a('let T: f32[' + str(ROWS) + ', ' + str(CLS) + '] = ' + mat(t, ROWS, CLS))
    a('')
    a('with <m: Mlp>')
    a('func predict(x: f32[' + str(ROWS) + ', ' + str(FEAT) + ']) => f32[...] {')
    a('    let h = relu(x @ m.w1 + m.b1)')
    a('    return h @ m.w2 + m.b2')
    a('}')
    a('')
    a('with <m: Mlp>')
    a('func loss() => f32 {')
    a('    let y = predict<m>(X)')
    a('    let d = y - T')
    a('    return mean(d * d)')
    a('}')
    a('')
    a('let g = with_grad(loss)')
    a('')
    a('func step(m: Mlp, i: int, total: int, rate: float, first: f32, last: f32) => (Mlp, f32, f32) {')
    a('    return if i >= total then (m, first, last) else sync {')
    a('        let vg = g<m>()')
    a('        let m2 = sgd(m, vg.1, rate)')
    a('        return step(m2, i + 1, total, rate, if i == 0 then vg.0 else first, vg.0)')
    a('    }')
    a('}')
    a('')
    a('func main() sync {')
    a('    let m: Mlp = {')
    a('        w1: ' + mat(w1_init, FEAT, HID) + ' as f32[' + str(FEAT) + ', ' + str(HID) + '],')
    a('        b1: zeros::<f32>([' + str(HID) + ']),')
    a('        w2: ' + mat(w2_init, HID, CLS) + ' as f32[' + str(HID) + ', ' + str(CLS) + '],')
    a('        b2: zeros::<f32>([' + str(CLS) + '])')
    a('    }')
    a('    let (m2, first, last) = step(m, 0, ' + str(STEPS) + ', float(' + RATE + '), f32(0.0), f32(0.0))')
    a('    `TRAIN steps={} loss_first={} loss_last={}`->format<' + str(STEPS) + ', first, last>->println')
    a('    `W1 ${m2.w1}`->println')
    a('    `B1 ${m2.b1}`->println')
    a('    `W2 ${m2.w2}`->println')
    a('    `B2 ${m2.b2}`->println')
    a('}')
    with open(out, 'w', encoding='utf-8') as f:
        f.write('\n'.join(L) + '\n')
    print('wrote', out)


if __name__ == '__main__':
    main(sys.argv[1])

